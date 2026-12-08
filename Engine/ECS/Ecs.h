// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "../Common/CommonDefinitions.h"
#include "../Common/Id.h"
#include "../Common/PrimitiveTypes.h"
#include "../EngineAPI/Reflection.h"
#include "../Utilities/Vector.h"

#include <array>
#include <atomic>
#include <cassert>
#include <cstddef>
#include <functional>
#include <memory>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace primal::ecs
{

// Archetype ECS: entities with the same component set are stored in packed, fixed-size chunks. World owns entity
// records, archetypes, component data, deferred structural commands, and systems.
using entity_id = id::id_type;
using ComponentMask = u64; // NOLINT(readability-identifier-naming)
using SystemId = u32;

// Component masks support up to 64 registered types; chunks are 16 KiB and component arrays are aligned to 16 bytes.
inline constexpr u32 max_component_types{64};
inline constexpr u32 chunk_bytes{16 * 1024};
inline constexpr u32 max_component_alignment{16};
inline constexpr u8 no_slot{0xff};

// Components are plain data because archetype moves copy their bytes. Keep component types trivially copyable and
// naturally aligned to no more than max_component_alignment.
template <class T>
concept ComponentData = !std::is_reference_v<T> && std::is_trivially_copyable_v<std::remove_const_t<T>> &&
                        alignof(std::remove_const_t<T>) <= max_component_alignment;

struct ComponentInfo
{
    u32 size{0};
    u32 alignment{0};
    u64 name_hash{0};
    const reflect::TypeInfo *type{nullptr};
    u64 identity{0};
};

namespace detail
{

PRIMAL_API auto register_component(std::atomic<u32> &id, ComponentInfo info) -> u32;
PRIMAL_API auto register_component(ComponentInfo info) -> u32;
[[nodiscard]] PRIMAL_API auto component_info(u32 id) -> ComponentInfo;
[[nodiscard]] PRIMAL_API auto component_count() -> u32;

template <class T>
inline std::atomic<u32> component_id_of{u32_invalid_id};

template <class T>
PRIMAL_NOINLINE auto register_component() -> u32
{
    const reflect::TypeInfo *const type{reflect::type_at(reflect::detail::type_index<T>)};
    return register_component(
        component_id_of<T>,
        ComponentInfo{
            .size = static_cast<u32>(sizeof(T)),
            .alignment = static_cast<u32>(alignof(T)),
            .name_hash = type == nullptr ? 0 : type->name_hash,
            .type = type,
            .identity = type == nullptr ? reflect::detail::type_identity<T>() : type->identity});
}

}

// Reflected component ids use the registered name hash; unreflected components use their compiler-generated type
// identity. Do not use anonymous-namespace component types. Layouts are checked by size and alignment.
[[nodiscard]] PRIMAL_API auto find_component(u64 name_hash) -> u32;
[[nodiscard]] PRIMAL_API auto component_type(u32 id) -> const reflect::TypeInfo *;

template <ComponentData T>
[[nodiscard]] auto component_id() -> u32
{
    using type = std::remove_const_t<T>;
    u32 id{detail::component_id_of<type>.load(std::memory_order_acquire)};
    if (id == u32_invalid_id)
    {
        id = detail::register_component<type>();
    }
    return id;
}

template <ComponentData... T>
[[nodiscard]] auto component_mask() -> ComponentMask
{
    return (ComponentMask{0} | ... | (ComponentMask{1} << component_id<T>()));
}

template <ComponentData... T>
[[nodiscard]] auto write_mask() -> ComponentMask
{
    return (ComponentMask{0} | ... | (std::is_const_v<T> ? ComponentMask{0} : (ComponentMask{1} << component_id<T>())));
}

namespace detail
{

struct Chunk
{
    std::byte *memory{nullptr};
    u32 count{0};
    std::array<u32, max_component_types> versions{};
};

struct Archetype
{
    Archetype()
    {
        slot_of.fill(no_slot);
        add_edge.fill(u32_invalid_id);
        remove_edge.fill(u32_invalid_id);
    }

    ComponentMask mask{0};
    utl::vector<u32> types;
    utl::vector<u32> sizes;
    utl::vector<u32> offsets;
    std::array<u8, max_component_types> slot_of{};
    u32 capacity{0};
    utl::vector<Chunk> chunks;
    std::array<u32, max_component_types> add_edge{};
    std::array<u32, max_component_types> remove_edge{};
};

}

// A non-owning view of one chunk, valid only for the duration of its query/system callback. Query template arguments
// declare access: const T is read-only and T is writable. Component pointers must not be retained past the callback.
class ChunkView
{
  public:
    // Number of entity rows in this chunk.
    [[nodiscard]] auto count() const -> u32
    {
        return _chunk->count;
    }

    // Entity ids in row order; the returned storage is owned by the world.
    [[nodiscard]] auto entities() const -> const entity_id *
    {
        return reinterpret_cast<const entity_id *>(_chunk->memory);
    }

    // Whether this archetype contains T, independent of whether the query declared access to it.
    template <ComponentData T>
    [[nodiscard]] auto has() const -> bool
    {
        return _archetype->slot_of[component_id<T>()] != no_slot;
    }

    // Read the chunk's T array. T must have been declared in the query; debug builds assert for undeclared access.
    template <ComponentData T>
    [[nodiscard]] auto read() const -> const std::remove_const_t<T> *
    {
        const u32 component{component_id<T>()};
        if ((_declared_mask & (ComponentMask{1} << component)) == 0)
        {
            assert(false && "ChunkView::read component was not declared by the query.");
            return nullptr;
        }
        const u8 slot{_archetype->slot_of[component]};
        if (slot == no_slot)
        {
            assert(false && "ChunkView::read component is not present in the archetype.");
            return nullptr;
        }
        using type = std::remove_const_t<T>;
        return reinterpret_cast<const type *>(_chunk->memory + _archetype->offsets[slot]);
    }

    // Mark T's entire chunk array as written in this query/system version and return its mutable array.
    template <ComponentData T>
    [[nodiscard]] auto write() const -> std::remove_const_t<T> *
    {
        static_assert(!std::is_const_v<T>, "ChunkView::write requires a non-const query component.");
        const u32 component{component_id<T>()};
        const ComponentMask bit{ComponentMask{1} << component};
        if ((_declared_mask & bit) == 0 || (_writable_mask & bit) == 0)
        {
            assert(false && "ChunkView::write component was not declared writable by the query.");
            return nullptr;
        }
        const u8 slot{_archetype->slot_of[component]};
        if (slot == no_slot)
        {
            assert(false && "ChunkView::write component is not present in the archetype.");
            return nullptr;
        }
        _chunk->versions[slot] = _version;
        using type = std::remove_const_t<T>;
        return reinterpret_cast<type *>(_chunk->memory + _archetype->offsets[slot]);
    }

    // True when this chunk's T array has a write version newer than the query's since value.
    template <ComponentData T>
    [[nodiscard]] auto changed() const -> bool
    {
        const u32 component{component_id<T>()};
        if ((_declared_mask & (ComponentMask{1} << component)) == 0)
        {
            assert(false && "ChunkView::changed component was not declared by the query.");
            return false;
        }
        const u8 slot{_archetype->slot_of[component]};
        return slot != no_slot && _chunk->versions[slot] > _since;
    }

  private:
    friend class World;

    ChunkView(
        detail::Archetype &archetype,
        detail::Chunk &chunk,
        const ComponentMask declared_mask,
        const ComponentMask writable_mask,
        const u32 since,
        const u32 write_version)
        : _archetype{&archetype}
        , _chunk{&chunk}
        , _declared_mask{declared_mask}
        , _writable_mask{writable_mask}
        , _since{since}
        , _version{write_version}
    {
    }

    detail::Archetype *_archetype;
    detail::Chunk *_chunk;
    ComponentMask _declared_mask;
    ComponentMask _writable_mask;
    u32 _since;
    u32 _version;
};

// Owns entities and their component data. Immediate structural operations and queries are frame-thread operations;
// queue_* methods are the supported entry points from jobs/other producer threads. Do not mutate structure while a
// query or system callback is using chunk storage.
class World
{
    struct Record
    {
        u32 archetype{u32_invalid_id};
        u32 chunk{0};
        u32 row{0};
    };

    struct Internals;

  public:
    PRIMAL_API World();
    PRIMAL_API ~World();

    World(const World &) = delete;
    auto operator=(const World &) -> World & = delete;
    World(World &&) = delete;
    auto operator=(World &&) -> World & = delete;

    // Create an entity and copy the supplied component values into its archetype. Returns an invalid id if the entity
    // or component-type capacity is exhausted.
    template <ComponentData... T>
    auto create(const T &...values) -> entity_id
    {
        const std::array<u32, sizeof...(T)> types{component_id<T>()...};
        const std::array<const void *, sizeof...(T)> data{static_cast<const void *>(std::addressof(values))...};
        return create_entity(component_mask<T...>(), types.data(), data.data(), static_cast<u32>(sizeof...(T)));
    }

    // Destroy immediately; the id becomes invalid and may later be reused with a new generation.
    PRIMAL_API auto destroy(entity_id entity) -> void;

    [[nodiscard]] auto is_alive(const entity_id entity) const -> bool
    {
        if (!id::is_valid(entity))
        {
            return false;
        }

        const u32 index{id::index(entity)};
        return index < _records.size() && _generations[index] == id::generation(entity) &&
               _records[index].archetype != u32_invalid_id;
    }

    // Add T immediately, replacing its value in place if the entity already has T.
    template <ComponentData T>
    auto add(const entity_id entity, const T &value) -> void
    {
        add_component(entity, component_id<T>(), static_cast<const void *>(std::addressof(value)));
    }

    // Add a reflected component value. Invalid entities, component ids, or data pointers are ignored.
    PRIMAL_API auto add(entity_id entity, u32 component, const void *data) -> void;

    // Remove T immediately; removing a component the entity does not have is a no-op.
    template <ComponentData T>
    auto remove(const entity_id entity) -> void
    {
        remove_component(entity, component_id<T>());
    }

    template <ComponentData T>
    [[nodiscard]] auto has(const entity_id entity) const -> bool
    {
        if (!is_alive(entity))
        {
            return false;
        }

        const Record &record{_records[id::index(entity)]};
        const detail::Archetype &archetype{*_archetypes[record.archetype]};
        return archetype.slot_of[component_id<T>()] != no_slot;
    }

    // Return a read-only pointer, or null when the entity is dead or lacks T. The pointer is invalidated by a
    // structural change to this entity or the world.
    template <ComponentData T>
    [[nodiscard]] auto get(const entity_id entity) const -> const std::remove_const_t<T> *
    {
        if (!is_alive(entity))
        {
            return nullptr;
        }

        using type = std::remove_const_t<T>;
        const Record &record{_records[id::index(entity)]};
        const detail::Archetype &archetype{*_archetypes[record.archetype]};
        const u8 slot{archetype.slot_of[component_id<T>()]};
        if (slot == no_slot)
        {
            return nullptr;
        }

        const detail::Chunk &chunk{archetype.chunks[record.chunk]};
        const auto *components{reinterpret_cast<const type *>(chunk.memory + archetype.offsets[slot])};
        return components + record.row;
    }

    // Return a read-only reflected component value, or null when the entity lacks the component or either id is
    // invalid.
    [[nodiscard]] PRIMAL_API auto get(entity_id entity, u32 component) const -> const void *;

    // Return a mutable pointer and mark T's chunk version as written; returns null when the entity is dead or lacks T.
    // The pointer is invalidated by a structural change to this entity or the world.
    template <ComponentData T>
    [[nodiscard]] auto write(const entity_id entity) -> std::remove_const_t<T> *
    {
        static_assert(!std::is_const_v<T>);
        if (!is_alive(entity))
        {
            return nullptr;
        }

        using type = std::remove_const_t<T>;
        const Record &record{_records[id::index(entity)]};
        detail::Archetype &archetype{*_archetypes[record.archetype]};
        const u8 slot{archetype.slot_of[component_id<T>()]};
        if (slot == no_slot)
        {
            return nullptr;
        }

        detail::Chunk &chunk{archetype.chunks[record.chunk]};
        chunk.versions[slot] = _version;
        auto *components{reinterpret_cast<type *>(chunk.memory + archetype.offsets[slot])};
        return components + record.row;
    }

    // Return a mutable pointer without changing the chunk version; use when separate jobs write different rows.
    template <ComponentData T>
    [[nodiscard]] auto write_unmarked(const entity_id entity) -> std::remove_const_t<T> *
    {
        static_assert(!std::is_const_v<T>);
        if (!is_alive(entity))
        {
            return nullptr;
        }

        using type = std::remove_const_t<T>;
        const Record &record{_records[id::index(entity)]};
        detail::Archetype &archetype{*_archetypes[record.archetype]};
        const u8 slot{archetype.slot_of[component_id<T>()]};
        if (slot == no_slot)
        {
            return nullptr;
        }

        const detail::Chunk &chunk{archetype.chunks[record.chunk]};
        auto *components{reinterpret_cast<type *>(chunk.memory + archetype.offsets[slot])};
        return components + record.row;
    }

    // Mark T's chunk array as written in the current world version; missing components are ignored.
    template <ComponentData T>
    auto mark_written(const entity_id entity) -> void
    {
        if (!is_alive(entity))
        {
            return;
        }

        const Record &record{_records[id::index(entity)]};
        detail::Archetype &archetype{*_archetypes[record.archetype]};
        const u8 slot{archetype.slot_of[component_id<T>()]};
        if (slot == no_slot)
        {
            return;
        }

        archetype.chunks[record.chunk].versions[slot] = _version;
    }

    template <ComponentData T>
    [[nodiscard]] auto component_version(const entity_id entity) const -> u32
    {
        if (!is_alive(entity))
        {
            return 0;
        }

        const Record &record{_records[id::index(entity)]};
        const detail::Archetype &archetype{*_archetypes[record.archetype]};
        const u8 slot{archetype.slot_of[component_id<T>()]};
        if (slot == no_slot)
        {
            return 0;
        }
        return archetype.chunks[record.chunk].versions[slot];
    }

    // Deferred structural changes copy the supplied value. Per-queue order is preserved; different queues have no
    // relative ordering guarantee. Apply them on the frame thread with apply_commands() at a synchronization point.
    template <ComponentData T>
    auto queue_add(const entity_id entity, const T &value) -> void
    {
        using type = std::remove_const_t<T>;
        queue_command(Command::add, entity, component_id<T>(), std::addressof(value), static_cast<u32>(sizeof(type)));
    }

    template <ComponentData T>
    auto queue_remove(const entity_id entity) -> void
    {
        queue_command(Command::remove, entity, component_id<T>(), nullptr, 0);
    }

    // Enqueue structural changes from any thread; these take effect only when apply_commands() processes the queues.
    PRIMAL_API auto queue_destroy(entity_id entity) -> void;
    PRIMAL_API auto apply_commands() -> void;

    // Visit matching chunks on the calling thread. Every T must be present; excluded masks reject any archetype that
    // contains an excluded component. The since value is passed to ChunkView::changed<T>().
    template <ComponentData... T, class F>
    auto each_chunk(F &&function, const ComponentMask excluded = 0, const u32 since = 0) -> void
    {
        const ComponentMask required{component_mask<T...>()};
        const ComponentMask writable{write_mask<T...>()};
        for (detail::Archetype *const archetype : matching_archetypes(required, excluded))
        {
            for (detail::Chunk &chunk : archetype->chunks)
            {
                if (chunk.count == 0)
                {
                    continue;
                }
                const ChunkView view{*archetype, chunk, required, writable, since, _version};
                std::invoke(function, view);
            }
        }
    }

    // Visit each matching entity on the calling thread, invoking function(entity_id, component pointers...).
    template <ComponentData... T, class F>
    auto each(F &&function, const ComponentMask excluded = 0) -> void
    {
        each_chunk<T...>(
            [&function](const ChunkView &view)
            {
                const entity_id *const entities{view.entities()};
                const auto arrays{std::tuple{component_array<T>(view)...}};

                for (u32 row{0}; row < view.count(); ++row)
                {
                    std::apply(
                        [&function, &entities, row](auto *...components)
                        { std::invoke(function, entities[row], components[row]...); },
                        arrays);
                }
            },
            excluded);
    }

    // Visit matching chunks through the job system. Callbacks for different chunks may run concurrently, so captured
    // state must be synchronized; use only the supplied view for component writes.
    template <ComponentData... T, class F>
    auto parallel_each_chunk(F &&function, const ComponentMask excluded = 0) -> void
    {
        using callable = std::remove_reference_t<F>;
        const auto callback = [](void *context, const ChunkView &view)
        { std::invoke(*static_cast<callable *>(context), view); };
        parallel_chunks(
            component_mask<T...>(),
            excluded,
            write_mask<T...>(),
            0,
            callback,
            const_cast<void *>(static_cast<const void *>(std::addressof(function))));
    }

    // Register a system in a scheduling group. Its template arguments declare its read/write set; systems in a group
    // with conflicting access are placed in later steps, while independent steps run concurrently.
    template <ComponentData... T, class F>
    auto add_system(const std::string_view name, const u32 group, F &&system_function, const ComponentMask excluded = 0)
        -> SystemId
    {
        using callable = std::decay_t<F>;
        return add_system_entry(
            name,
            group,
            component_mask<T...>(),
            write_mask<T...>(),
            excluded,
            std::function<void(const ChunkView &)>{
                [callback = callable(std::forward<F>(system_function))](const ChunkView &view) mutable
                { std::invoke(callback, view); }});
    }

    // Run one group's conflict-free steps on the job system. Call from the frame thread, not recursively or from a
    // system callback; queue structural changes for the next synchronization point.
    PRIMAL_API auto run_systems(u32 group) -> void;
    [[nodiscard]] PRIMAL_API auto system_steps(u32 group) const -> std::vector<u32>;

    [[nodiscard]] auto version() const -> u32
    {
        return _version;
    }
    auto advance_version() -> void
    {
        ++_version;
    }
    [[nodiscard]] auto frame_version() const -> u32
    {
        return _frame_version;
    }
    // Advance the frame version used by frame-level change detection.
    PRIMAL_API auto end_frame() -> void;

    [[nodiscard]] PRIMAL_API auto entity_count() const -> u32;
    [[nodiscard]] auto archetype_count() const -> u32
    {
        return static_cast<u32>(_archetypes.size());
    }
    [[nodiscard]] PRIMAL_API auto chunk_count() const -> u32;

  private:
    // Systems run chunks concurrently. Use the supplied ChunkView and queue_* within a system; direct World::write()
    // from concurrent callbacks can race on a chunk's version metadata.
    template <ComponentData T>
    [[nodiscard]] static auto component_array(const ChunkView &view)
    {
        if constexpr (std::is_const_v<T>)
        {
            return view.read<T>();
        }
        else
        {
            return view.write<T>();
        }
    }

    enum class Command : u8
    {
        add,
        remove,
        destroy,
    };

    PRIMAL_API auto create_entity(ComponentMask mask, const u32 *types, const void *const *data, u32 count)
        -> entity_id;
    PRIMAL_API auto add_component(entity_id entity, u32 component, const void *data) -> void;
    PRIMAL_API auto remove_component(entity_id entity, u32 component) -> void;
    PRIMAL_API auto queue_command(Command command, entity_id entity, u32 component, const void *data, u32 size) -> void;
    PRIMAL_API auto add_system_entry(
        std::string_view name,
        u32 group,
        ComponentMask access,
        ComponentMask writable,
        ComponentMask excluded,
        std::function<void(const ChunkView &)> function) -> SystemId;
    [[nodiscard]] PRIMAL_API auto matching_archetypes(ComponentMask required, ComponentMask excluded)
        -> const utl::vector<detail::Archetype *> &;
    PRIMAL_API auto parallel_chunks(
        ComponentMask required,
        ComponentMask excluded,
        ComponentMask writable,
        u32 since,
        void (*function)(void *, const ChunkView &),
        void *context) -> void;

    utl::vector<std::unique_ptr<detail::Archetype>> _archetypes;
    utl::vector<Record> _records;
    utl::vector<id::generation_type> _generations;
    u32 _version{1};
    [[maybe_unused]] u32 _frame_version{1};
    u32 _entity_count{0};
    std::unique_ptr<Internals> _internals;
};

}
