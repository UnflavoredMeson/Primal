// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ECS/Ecs.h"
#include "Utilities/Utilities.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>

import primal.jobs;

namespace primal::ecs::detail
{

namespace
{

// One registry in the engine library gives component types the same id in the engine and loaded game binaries.
struct ComponentRegistry
{
    std::mutex mutex;
    utl::vector<ComponentInfo> infos;
    std::unordered_map<u64, u32> by_name;
    std::unordered_map<u64, u32> by_identity;
};

auto component_registry() -> ComponentRegistry &
{
    static ComponentRegistry registry{};
    return registry;
}

}

auto register_component(const ComponentInfo info) -> u32
{
    auto &registry{component_registry()};
    const std::scoped_lock lock{registry.mutex};
    const bool reflected{info.type != nullptr};
    const u64 key{reflected ? info.type->name_hash : info.identity};
    if (!reflected && key == 0)
    {
        assert(false && "An unreflected component needs a non-zero type identity.");
        return u32_invalid_id;
    }
    auto &components_by_key{reflected ? registry.by_name : registry.by_identity};
    if (const auto found{components_by_key.find(key)}; found != components_by_key.end())
    {
        const ComponentInfo &registered_info{registry.infos[found->second]};
        if (registered_info.size != info.size || registered_info.alignment != info.alignment)
        {
            assert(false && "Different component layouts share a reflected name or type identity.");
            return u32_invalid_id;
        }
        return found->second;
    }

    assert(registry.infos.size() < max_component_types);
    if (registry.infos.size() >= max_component_types)
    {
        return u32_invalid_id;
    }

    const u32 registered_id{static_cast<u32>(registry.infos.size())};
    registry.infos.emplace_back(info);
    components_by_key.emplace(key, registered_id);
    return registered_id;
}

auto register_component(std::atomic<u32> &id, const ComponentInfo info) -> u32
{
    if (const u32 registered_id{id.load(std::memory_order_relaxed)}; registered_id != u32_invalid_id)
    {
        return registered_id;
    }

    const u32 registered_id{register_component(info)};
    if (registered_id != u32_invalid_id)
    {
        id.store(registered_id, std::memory_order_release);
    }
    return registered_id;
}

[[nodiscard]] auto component_info(const u32 id) -> ComponentInfo
{
    auto &registry{component_registry()};
    const std::scoped_lock lock{registry.mutex};
    assert(id < registry.infos.size());
    if (id >= registry.infos.size())
    {
        return {};
    }
    return registry.infos[id];
}

[[nodiscard]] auto component_count() -> u32
{
    auto &registry{component_registry()};
    const std::scoped_lock lock{registry.mutex};
    return static_cast<u32>(registry.infos.size());
}

}

namespace primal::ecs
{

auto find_component(const u64 name_hash) -> u32
{
    const reflect::TypeInfo *const type{reflect::find_type(name_hash)};
    if (type == nullptr || type->kind != reflect::TypeKind::component || type->size == 0 || type->alignment == 0 ||
        type->alignment > max_component_alignment)
    {
        return u32_invalid_id;
    }
    return detail::register_component(
        ComponentInfo{
            .size = type->size,
            .alignment = type->alignment,
            .name_hash = type->name_hash,
            .type = type,
            .identity = type->identity});
}

auto component_type(const u32 id) -> const reflect::TypeInfo *
{
    return detail::component_info(id).type;
}

struct World::Internals
{
    static constexpr u32 worker_queue_count{64};
    static constexpr u32 shared_queue_index{worker_queue_count};

    struct CommandQueue
    {
        std::mutex mutex;
        utl::vector<std::byte> data;
    };

    struct CommandHeader
    {
        entity_id entity;
        u32 component;
        u32 size;
        World::Command command;
    };
    struct QueryKey
    {
        ComponentMask required;
        ComponentMask excluded;

        auto operator==(const QueryKey &) const -> bool = default;
    };

    struct QueryHash
    {
        auto operator()(const QueryKey key) const -> std::size_t
        {
            const std::size_t required{std::hash<ComponentMask>{}(key.required)};
            const std::size_t excluded{std::hash<ComponentMask>{}(key.excluded)};
            return required ^ (excluded << 1);
        }
    };

    struct QueryCache
    {
        utl::vector<detail::Archetype *> archetypes;
        std::size_t checked{0};
    };

    struct SystemEntry
    {
        std::string name;
        u32 group;
        ComponentMask access;
        ComponentMask writable;
        ComponentMask excluded;
        std::function<void(const ChunkView &)> function;
        u32 last_version{0};
    };

    struct SystemWork
    {
        SystemEntry *system;
        ChunkView view;
    };

    explicit Internals(World &owner)
        : world{&owner}
    {
    }

    ~Internals()
    {
        for (std::byte *const chunk : free_chunks)
        {
            ::operator delete(chunk, std::align_val_t{64});
        }
    }

    auto find_or_create_archetype(const ComponentMask mask) const -> u32
    {
        // Archetypes are immutable after construction, so their addresses stay stable for query-cache entries.
        for (u32 index{0}; index < world->_archetypes.size(); ++index)
        {
            if (world->_archetypes[index]->mask == mask)
            {
                return index;
            }
        }

        auto archetype{std::make_unique<detail::Archetype>()};
        archetype->mask = mask;
        u64 row_bytes{sizeof(entity_id)};
        for (u32 component{0}; component < max_component_types; ++component)
        {
            if ((mask & (ComponentMask{1} << component)) == 0)
            {
                continue;
            }

            const u8 slot{static_cast<u8>(archetype->types.size())};
            const ComponentInfo info{detail::component_info(component)};
            archetype->types.emplace_back(component);
            archetype->sizes.emplace_back(info.size);
            archetype->slot_of[component] = slot;
            row_bytes += info.size;
        }

        const u32 alignment_reserve{16 * (static_cast<u32>(archetype->types.size()) + 1)};
        const u32 usable_bytes{chunk_bytes - alignment_reserve};
        archetype->capacity = static_cast<u32>(usable_bytes / row_bytes);
        assert(archetype->capacity > 0 && "An archetype's components must fit in a chunk.");
        if (archetype->capacity == 0)
        {
            return u32_invalid_id;
        }

        u32 offset{align_up(archetype->capacity * static_cast<u32>(sizeof(entity_id)), 16)};
        for (u32 slot{0}; slot < archetype->types.size(); ++slot)
        {
            archetype->offsets.emplace_back(offset);
            offset = align_up(offset + archetype->capacity * archetype->sizes[slot], 16);
        }
        assert(offset <= chunk_bytes);

        world->_archetypes.emplace_back(std::move(archetype));
        return static_cast<u32>(world->_archetypes.size() - 1);
    }

    auto allocate_chunk() -> std::byte *
    {
        if (free_chunks.empty())
        {
            return static_cast<std::byte *>(::operator new(chunk_bytes, std::align_val_t{64}));
        }

        std::byte *const chunk{free_chunks.back()};
        free_chunks.erase_unordered(free_chunks.size() - 1);
        return chunk;
    }

    auto release_chunk(std::byte *const chunk) -> void
    {
        free_chunks.emplace_back(chunk);
    }

    auto matching_archetypes(const ComponentMask required, const ComponentMask excluded)
        -> const utl::vector<detail::Archetype *> &
    {
        // A cache records how many archetypes it has checked and examines newly created archetypes on later queries.
        QueryCache &cache{query_cache[QueryKey{.required = required, .excluded = excluded}]};
        while (cache.checked < world->_archetypes.size())
        {
            detail::Archetype *const archetype{world->_archetypes[cache.checked].get()};
            if ((archetype->mask & required) == required && (archetype->mask & excluded) == 0)
            {
                cache.archetypes.emplace_back(archetype);
            }
            ++cache.checked;
        }
        return cache.archetypes;
    }

    template <class Work>
    auto run_work(
        const Work *const work,
        const u32 count,
        void (*const function)(void *, const Work &),
        void *const context) -> void
    {
        if (count == 0)
        {
            return;
        }

        // Jobs capture only the work array and callback context, which remain alive until parallel_for returns.
        const u32 workers{std::max(1u, jobs::worker_count())};
        const u32 batch_size{std::max(1u, (count + workers - 1) / workers)};
        jobs::parallel_for(
            count,
            batch_size,
            [work, function, context](const u32 begin, const u32 end)
            {
                for (u32 index{begin}; index < end; ++index)
                {
                    function(context, work[index]);
                }
            });
    }

    auto place_entity(const entity_id entity, const u32 archetype_index) -> void
    {
        // Append to the final chunk, allocating from the pool only when the archetype has no free row.
        detail::Archetype &archetype{*world->_archetypes[archetype_index]};
        if (archetype.chunks.empty() || archetype.chunks.back().count == archetype.capacity)
        {
            detail::Chunk chunk{};
            chunk.memory = allocate_chunk();
            chunk.versions.fill(0);
            archetype.chunks.emplace_back(chunk);
        }

        const u32 chunk_index{static_cast<u32>(archetype.chunks.size() - 1)};
        detail::Chunk &chunk{archetype.chunks.back()};
        const u32 row{chunk.count++};
        std::memcpy(chunk.memory + row * sizeof(entity_id), &entity, sizeof(entity_id));
        for (u32 slot{0}; slot < archetype.types.size(); ++slot)
        {
            chunk.versions[slot] = world->_version;
        }

        const u32 index{id::index(entity)};
        world->_records[index] = Record{.archetype = archetype_index, .chunk = chunk_index, .row = row};
    }

    // Keep archetype rows dense by moving the last row into the removed slot, then repair its entity record.
    auto remove_row(const Record location, const entity_id removed_entity) -> void
    {
        detail::Archetype &archetype{*world->_archetypes[location.archetype]};
        const u32 last_chunk_index{static_cast<u32>(archetype.chunks.size() - 1)};
        detail::Chunk &last_chunk{archetype.chunks.back()};
        const u32 last_row{last_chunk.count - 1};
        entity_id stored_entity{};
        const detail::Chunk &location_chunk{archetype.chunks[location.chunk]};
        std::memcpy(&stored_entity, location_chunk.memory + location.row * sizeof(entity_id), sizeof(entity_id));
        if (stored_entity != removed_entity)
        {
            assert(false && "Entity record does not match the stored row.");
            return;
        }
        assert(stored_entity == removed_entity);

        if (location.chunk != last_chunk_index || location.row != last_row)
        {
            detail::Chunk &destination_chunk{archetype.chunks[location.chunk]};
            entity_id moved_entity{};
            std::memcpy(&moved_entity, last_chunk.memory + last_row * sizeof(entity_id), sizeof(entity_id));
            std::memcpy(destination_chunk.memory + location.row * sizeof(entity_id), &moved_entity, sizeof(entity_id));

            for (u32 slot{0}; slot < archetype.types.size(); ++slot)
            {
                const u32 size{archetype.sizes[slot]};
                const u32 offset{archetype.offsets[slot]};
                std::memcpy(
                    destination_chunk.memory + offset + location.row * size,
                    last_chunk.memory + offset + last_row * size,
                    size);
                destination_chunk.versions[slot] = world->_version;
            }

            const u32 moved_index{id::index(moved_entity)};
            world->_records[moved_index] =
                Record{.archetype = location.archetype, .chunk = location.chunk, .row = location.row};
        }

        --last_chunk.count;
        if (last_chunk.count == 0)
        {
            release_chunk(last_chunk.memory);
            archetype.chunks.erase_unordered(last_chunk_index);
        }
    }

    // Structural changes append to the destination first, copy shared components, then compact the source row.
    auto move_entity(const entity_id entity, const u32 destination_archetype_index) -> void
    {
        const u32 index{id::index(entity)};
        const Record source_location{world->_records[index]};
        const detail::Archetype &source_archetype{*world->_archetypes[source_location.archetype]};
        detail::Archetype &destination_archetype{*world->_archetypes[destination_archetype_index]};

        place_entity(entity, destination_archetype_index);
        const Record destination_location{world->_records[index]};
        const detail::Chunk &source_chunk{source_archetype.chunks[source_location.chunk]};
        const detail::Chunk &destination_chunk{destination_archetype.chunks[destination_location.chunk]};

        for (u32 source_slot{0}; source_slot < source_archetype.types.size(); ++source_slot)
        {
            const u32 component{source_archetype.types[source_slot]};
            const u8 destination_slot{destination_archetype.slot_of[component]};
            if (destination_slot == no_slot)
            {
                continue;
            }

            const u32 size{source_archetype.sizes[source_slot]};
            const u32 source_offset{source_archetype.offsets[source_slot]};
            const u32 destination_offset{destination_archetype.offsets[destination_slot]};
            std::memcpy(
                destination_chunk.memory + destination_offset + destination_location.row * size,
                source_chunk.memory + source_offset + source_location.row * size,
                size);
        }

        remove_row(source_location, entity);
    }

    static auto align_up(const u32 value, const u32 alignment) -> u32
    {
        return (value + alignment - 1) & ~(alignment - 1);
    }

    World *world;
    utl::vector<std::byte *> free_chunks;
    utl::deque<entity_id> free_ids;
    std::unordered_map<QueryKey, QueryCache, QueryHash> query_cache;
    std::array<CommandQueue, worker_queue_count + 1> command_queues;
    utl::vector<SystemEntry> systems;
    std::atomic<bool> running_systems{false};
};

World::World()
    : _internals{std::make_unique<Internals>(*this)}
{
    const u32 empty_archetype{_internals->find_or_create_archetype(0)};
    assert(empty_archetype == 0);
    static_cast<void>(empty_archetype);
}

World::~World()
{
    for (const auto &archetype : _archetypes)
    {
        for (const detail::Chunk &chunk : archetype->chunks)
        {
            ::operator delete(chunk.memory, std::align_val_t{64});
        }
    }
}

auto World::create_entity(
    const ComponentMask mask,
    const u32 *const types,
    const void *const *const data,
    const u32 count) -> entity_id
{
    assert(!_internals->running_systems.load(std::memory_order_acquire));
    u32 index{};
    entity_id entity{};
    if (_internals->free_ids.size() > id::min_deleted_elements)
    {
        const entity_id previous_id{_internals->free_ids.front()};
        _internals->free_ids.pop_front();
        entity = id::new_generation(previous_id);
        index = id::index(entity);
        _generations[index] = static_cast<id::generation_type>(id::generation(entity));
    }
    else
    {
        index = static_cast<u32>(_records.size());
        assert(index < id::detail::index_mask && "The entity index space is exhausted.");
        if (index >= id::detail::index_mask)
        {
            return id::invalid_id;
        }
        _records.emplace_back();
        _generations.emplace_back(id::generation_type{0});
        entity = index;
    }

    const u32 archetype_index{_internals->find_or_create_archetype(mask)};
    if (archetype_index == u32_invalid_id)
    {
        return id::invalid_id;
    }

    _internals->place_entity(entity, archetype_index);
    const Record location{_records[index]};
    detail::Archetype &archetype{*_archetypes[archetype_index]};
    const detail::Chunk &chunk{archetype.chunks[location.chunk]};
    for (u32 i{0}; i < count; ++i)
    {
        const u8 slot{archetype.slot_of[types[i]]};
        assert(slot != no_slot);
        const u32 size{archetype.sizes[slot]};
        std::memcpy(chunk.memory + archetype.offsets[slot] + location.row * size, data[i], size);
    }

    ++_entity_count;
    return entity;
}

auto World::destroy(const entity_id entity) -> void
{
    assert(!_internals->running_systems.load(std::memory_order_acquire));
    assert(is_alive(entity) && "Cannot destroy an invalid or dead entity.");
    if (!is_alive(entity))
    {
        return;
    }

    const u32 index{id::index(entity)};
    const Record location{_records[index]};
    _internals->remove_row(location, entity);
    _records[index] = {};
    --_entity_count;
    if (id::generation(entity) < id::max_generation)
    {
        _internals->free_ids.emplace_back(entity);
    }
}

auto World::get(const entity_id entity, const u32 component) const -> const void *
{
    if (!is_alive(entity) || component >= max_component_types)
    {
        return nullptr;
    }

    const Record &location{_records[id::index(entity)]};
    const detail::Archetype &archetype{*_archetypes[location.archetype]};
    const u8 slot{archetype.slot_of[component]};
    if (slot == no_slot)
    {
        return nullptr;
    }

    const detail::Chunk &chunk{archetype.chunks[location.chunk]};
    const u32 size{archetype.sizes[slot]};
    return chunk.memory + archetype.offsets[slot] + location.row * size;
}

auto World::add_component(const entity_id entity, const u32 component, const void *const data) -> void
{
    assert(!_internals->running_systems.load(std::memory_order_acquire));
    assert(is_alive(entity) && "Cannot add a component to an invalid or dead entity.");
    if (!is_alive(entity))
    {
        return;
    }

    const u32 index{id::index(entity)};
    const u32 source_index{_records[index].archetype};
    detail::Archetype &source{*_archetypes[source_index]};
    const u8 source_slot{source.slot_of[component]};
    if (source_slot != no_slot)
    {
        const Record location{_records[index]};
        detail::Chunk &chunk{source.chunks[location.chunk]};
        const u32 size{source.sizes[source_slot]};
        std::memcpy(chunk.memory + source.offsets[source_slot] + location.row * size, data, size);
        chunk.versions[source_slot] = _version;
        return;
    }

    u32 destination_index{source.add_edge[component]};
    if (destination_index == u32_invalid_id)
    {
        destination_index = _internals->find_or_create_archetype(source.mask | (ComponentMask{1} << component));
        source.add_edge[component] = destination_index;
        _archetypes[destination_index]->remove_edge[component] = source_index;
    }

    _internals->move_entity(entity, destination_index);
    const Record location{_records[index]};
    detail::Archetype &destination{*_archetypes[destination_index]};
    detail::Chunk &chunk{destination.chunks[location.chunk]};
    const u8 slot{destination.slot_of[component]};
    const u32 size{destination.sizes[slot]};
    std::memcpy(chunk.memory + destination.offsets[slot] + location.row * size, data, size);
    chunk.versions[slot] = _version;
}

auto World::add(const entity_id entity, const u32 component, const void *const data) -> void
{
    if (!is_alive(entity) || component >= max_component_types || component >= detail::component_count() ||
        data == nullptr)
    {
        return;
    }
    const ComponentInfo info{detail::component_info(component)};
    if (info.size == 0 || info.alignment == 0 || info.alignment > max_component_alignment)
    {
        return;
    }
    add_component(entity, component, data);
}

auto World::get(const entity_id entity, const u32 component) const -> const void *
{
    if (!is_alive(entity) || component >= max_component_types || component >= detail::component_count())
    {
        return nullptr;
    }
    const Record &location{_records[id::index(entity)]};
    const detail::Archetype &archetype{*_archetypes[location.archetype]};
    const u8 slot{archetype.slot_of[component]};
    if (slot == no_slot)
    {
        return nullptr;
    }
    const detail::Chunk &chunk{archetype.chunks[location.chunk]};
    return chunk.memory + archetype.offsets[slot] + location.row * archetype.sizes[slot];
}

auto World::remove_component(const entity_id entity, const u32 component) -> void
{
    assert(!_internals->running_systems.load(std::memory_order_acquire));
    assert(is_alive(entity) && "Cannot remove a component from an invalid or dead entity.");
    if (!is_alive(entity))
    {
        return;
    }

    const u32 index{id::index(entity)};
    const u32 source_index{_records[index].archetype};
    detail::Archetype &source{*_archetypes[source_index]};
    if (source.slot_of[component] == no_slot)
    {
        return;
    }

    u32 destination_index{source.remove_edge[component]};
    if (destination_index == u32_invalid_id)
    {
        destination_index = _internals->find_or_create_archetype(source.mask & ~(ComponentMask{1} << component));
        source.remove_edge[component] = destination_index;
        _archetypes[destination_index]->add_edge[component] = source_index;
    }
    _internals->move_entity(entity, destination_index);
}

auto World::matching_archetypes(const ComponentMask required, const ComponentMask excluded)
    -> const utl::vector<detail::Archetype *> &
{
    return _internals->matching_archetypes(required, excluded);
}

auto World::parallel_chunks(
    const ComponentMask required,
    const ComponentMask excluded,
    const ComponentMask writable,
    const u32 since,
    void (*const function)(void *, const ChunkView &),
    void *const context) -> void
{
    utl::vector<ChunkView> work{};
    for (detail::Archetype *const archetype : matching_archetypes(required, excluded))
    {
        for (detail::Chunk &chunk : archetype->chunks)
        {
            if (chunk.count == 0)
            {
                continue;
            }
            work.emplace_back(ChunkView{*archetype, chunk, required, writable, since, _version});
        }
    }
    _internals->run_work(work.data(), static_cast<u32>(work.size()), function, context);
}

auto World::end_frame() -> void
{
    _frame_version = ++_version;
}

auto World::add_system_entry(
    const std::string_view name,
    const u32 group,
    const ComponentMask access,
    const ComponentMask writable,
    const ComponentMask excluded,
    std::function<void(const ChunkView &)> function) -> SystemId
{
    assert(!_internals->running_systems.load(std::memory_order_acquire));
    if (_internals->running_systems.load(std::memory_order_acquire))
    {
        return u32_invalid_id;
    }

    _internals->systems.emplace_back(
        Internals::SystemEntry{
            .name = std::string{name},
            .group = group,
            .access = access,
            .writable = writable,
            .excluded = excluded,
            .function = std::move(function)});
    return static_cast<SystemId>(_internals->systems.size() - 1);
}

auto World::system_steps(const u32 group) const -> std::vector<u32>
{
    // Preserve registration order while placing each system after earlier systems whose read/write sets conflict.
    const auto &systems{_internals->systems};
    std::vector<u32> all_steps(systems.size(), 0);
    std::vector<u32> steps{};
    for (std::size_t index{0}; index < systems.size(); ++index)
    {
        const Internals::SystemEntry &system{systems[index]};
        if (system.group != group)
        {
            continue;
        }

        u32 step{0};
        for (std::size_t previous{0}; previous < index; ++previous)
        {
            const Internals::SystemEntry &earlier{systems[previous]};
            if (earlier.group == group &&
                ((earlier.writable & system.access) != 0 || (system.writable & earlier.access) != 0))
            {
                step = std::max(step, all_steps[previous] + 1);
            }
        }
        all_steps[index] = step;
        steps.emplace_back(step);
    }
    return steps;
}

auto World::run_systems(const u32 group) -> void
{
    const bool was_running{_internals->running_systems.exchange(true, std::memory_order_acq_rel)};
    assert(!was_running && "Systems cannot be run recursively.");
    if (was_running)
    {
        return;
    }

    const std::vector<u32> steps{system_steps(group)};
    if (steps.empty())
    {
        _internals->running_systems.store(false, std::memory_order_release);
        return;
    }

    const u32 max_step{*std::max_element(steps.begin(), steps.end())};
    for (u32 step{0}; step <= max_step; ++step)
    {
        const u32 write_version{++_version};
        utl::vector<Internals::SystemWork> work{};
        std::size_t group_index{0};
        for (Internals::SystemEntry &system : _internals->systems)
        {
            if (system.group != group)
            {
                continue;
            }
            if (steps[group_index++] != step)
            {
                continue;
            }

            for (detail::Archetype *const archetype : matching_archetypes(system.access, system.excluded))
            {
                for (detail::Chunk &chunk : archetype->chunks)
                {
                    if (chunk.count == 0)
                    {
                        continue;
                    }
                    work.emplace_back(
                        Internals::SystemWork{
                            .system = &system,
                            .view = ChunkView{
                                *archetype,
                                chunk,
                                system.access,
                                system.writable,
                                system.last_version,
                                write_version}});
                }
            }
        }

        const auto run_system_work = [](void *, const Internals::SystemWork &item)
        { item.system->function(item.view); };
        _internals->run_work(work.data(), static_cast<u32>(work.size()), +run_system_work, nullptr);

        group_index = 0;
        for (Internals::SystemEntry &system : _internals->systems)
        {
            if (system.group != group)
            {
                continue;
            }
            if (steps[group_index] == step)
            {
                system.last_version = write_version;
            }
            ++group_index;
        }
        ++_version;
    }
    _internals->running_systems.store(false, std::memory_order_release);
}

auto World::queue_command(
    const Command command,
    const entity_id entity,
    const u32 component,
    const void *const data,
    const u32 size) -> void
{
    // Jobs use their own queue when their worker index fits the fixed pool; external threads share a locked queue.
    const u32 worker{jobs::worker_index()};
    const u32 queue_index{worker < Internals::worker_queue_count ? worker : Internals::shared_queue_index};
    Internals::CommandQueue &queue{_internals->command_queues[queue_index]};
    const std::scoped_lock lock{queue.mutex};

    const Internals::CommandHeader header{.entity = entity, .component = component, .size = size, .command = command};
    const u32 record_size{Internals::align_up(
        static_cast<u32>(sizeof(header)) + size, static_cast<u32>(alignof(Internals::CommandHeader)))};
    const u64 offset{queue.data.size()};
    queue.data.resize(offset + record_size);
    std::memcpy(queue.data.data() + offset, &header, sizeof(header));
    if (size != 0)
    {
        assert(data);
        std::memcpy(queue.data.data() + offset + sizeof(header), data, size);
    }
}

auto World::queue_destroy(const entity_id entity) -> void
{
    queue_command(Command::destroy, entity, u32_invalid_id, nullptr, 0);
}

auto World::apply_commands() -> void
{
    assert(!_internals->running_systems.load(std::memory_order_acquire));
    utl::vector<std::byte> running{};
    // Swap each queue under its lock: producers can continue enqueueing commands for the next sync point.
    for (u32 queue_index{0}; queue_index <= Internals::shared_queue_index; ++queue_index)
    {
        Internals::CommandQueue &queue{_internals->command_queues[queue_index]};
        running.clear();
        {
            const std::scoped_lock lock{queue.mutex};
            running.swap(queue.data);
        }

        u64 offset{0};
        while (offset + sizeof(Internals::CommandHeader) <= running.size())
        {
            Internals::CommandHeader header{};
            std::memcpy(&header, running.data() + offset, sizeof(header));
            const u64 data_offset{offset + sizeof(header)};
            const u64 raw_size{sizeof(header) + header.size};
            const u64 record_size{
                (raw_size + alignof(Internals::CommandHeader) - 1) & ~(alignof(Internals::CommandHeader) - 1)};
            assert(record_size <= running.size() - offset);
            if (record_size > running.size() - offset)
            {
                break;
            }

            if (is_alive(header.entity))
            {
                const void *const data{running.data() + data_offset};
                switch (header.command)
                {
                    case Command::add: add_component(header.entity, header.component, data); break;
                    case Command::remove: remove_component(header.entity, header.component); break;
                    case Command::destroy: destroy(header.entity); break;
                }
            }
            offset += record_size;
        }
    }
}

auto World::entity_count() const -> u32
{
    return _entity_count;
}

auto World::chunk_count() const -> u32
{
    u32 count{0};
    for (const auto &archetype : _archetypes)
    {
        count += static_cast<u32>(archetype->chunks.size());
    }
    return count;
}

}
