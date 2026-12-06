// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Script.h"

#include "../Core/Log.h"
#include "Entity.h"
#include "Transform.h"

#include <utility>

#define USE_TRANSFORM_CACHE_MAP 0

import primal.jobs;
import primal.frame;

namespace primal::script
{
namespace
{

utl::vector<detail::script_ptr> entity_scripts;
utl::vector<id::id_type> id_mapping;

utl::vector<id::generation_type> generations;
utl::deque<ScriptId> free_ids;
// Per script id slot: 1 once begin_play() was called (end_play() is called only then).
utl::vector<u8> has_begun_play;
// Scripts created since the last begin_play_new_scripts().
utl::vector<ScriptId> new_scripts;

// One cache per job system thread (jobs::worker_index()), so that scripts can later run in parallel without
// locking. They run one after another for now.
utl::vector<utl::vector<transform::ComponentCache>> transform_caches;
#if USE_TRANSFORM_CACHE_MAP
std::unordered_map<id::id_type, u32> cache_map;
#endif

using script_registry = std::unordered_map<size_t, detail::script_creator>;

auto registry() -> script_registry &
{
    // NOTE: we put this static variable in a function because of
    //       the initialization order of static data. This way, we can
    //       be certain that the data is initialized before accessing it.
    static script_registry reg;
    return reg;
}

// Class names of the registered script types (string literals from REGISTER_SCRIPT), in a function for the same
// reason as registry().
auto script_type_names() -> utl::vector<const char *> &
{
    static utl::vector<const char *> names;
    return names;
}

#ifdef USE_WITH_EDITOR
utl::vector<std::string> &script_names()
{
    // NOTE: we put this static variable in a function because of
    //       the initialization order of static data. This way, we can
    //       be certain that the data is initialized before accessing it.
    static utl::vector<std::string> names;
    return names;
}
#endif

// The script of this id hasn't been removed (Release too, unlike exists()).
auto is_alive(ScriptId id) -> bool
{
    const id::id_type index{id::index(id)};
    return index < generations.size() && generations[index] == id::generation(id) && id::is_valid(id_mapping[index]);
}

auto script_of(ScriptId id) -> EntityScript &
{
    return *entity_scripts[id_mapping[id::index(id)]];
}

#if _DEBUG
auto exists(ScriptId id) -> bool
{
    assert(id::is_valid(id));
    const id::id_type index{id::index(id)};
    assert(
        index < generations.size() && (!id::is_valid(id_mapping[index]) || id_mapping[index] < entity_scripts.size()));
    assert(generations[index] == id::generation(id));
    return (id::is_valid(id_mapping[index]) && generations[index] == id::generation(id)) &&
           entity_scripts[id_mapping[index]] && entity_scripts[id_mapping[index]]->is_valid();
}
#endif

// The cache of the calling thread. Only threads of the job system have one.
auto this_thread_cache() -> utl::vector<transform::ComponentCache> &
{
    assert(
        frame::phase() != frame::Phase::transform_update && frame::phase() != frame::Phase::render &&
        "Scripts may only change transforms before the transform update.");
    const u32 worker{jobs::worker_index()};
    assert(worker != u32_invalid_id && "Scripts may only change transforms on a thread of the job system.");
    if (worker >= transform_caches.size())
    {
        // NOTE: only the frame thread gets here (scripts run on it): script::update() sizes the caches for every
        //       thread before scripts could run on others.
        transform_caches.resize(worker + 1);
    }
    return transform_caches[worker];
}

#if USE_TRANSFORM_CACHE_MAP
transform::ComponentCache *get_cache_ptr(const game_entity::Entity *const entity)
{
    assert(game_entity::is_alive((*entity).get_id()));
    const transform::TransformId id{(*entity).transform().get_id()};
    utl::vector<transform::ComponentCache> &transform_cache{this_thread_cache()};

    u32 index{u32_invalid_id};
    auto pair = cache_map.try_emplace(id, id::invalid_id);

    // cache_map didn't have an entry for this id, new entry inserted
    if (pair.second)
    {
        index = static_cast<u32>(transform_cache.size());
        transform_cache.emplace_back();
        transform_cache.back().id = id;
        cache_map[id] = index;
    }
    else
    {
        index = cache_map[id];
    }

    assert(index < transform_cache.size());
    return &transform_cache[index];
}
#else
auto get_cache_ptr(const game_entity::Entity *const entity) -> transform::ComponentCache *
{
    assert(game_entity::is_alive((*entity).get_id()));
    const transform::TransformId id{(*entity).transform().get_id()};
    utl::vector<transform::ComponentCache> &transform_cache{this_thread_cache()};

    for (auto &cache : transform_cache)
    {
        if (cache.id == id)
        {
            return &cache;
        }
    }

    transform_cache.emplace_back();
    transform_cache.back().id = id;

    return &transform_cache.back();
}
#endif
}

namespace detail
{

auto register_script(size_t tag, script_creator func) -> u8
{
    const bool result{registry().insert(script_registry::value_type{tag, func}).second};
    assert(result);
    return result;
}

auto get_script_creator(size_t tag) -> script_creator
{
    // NOTE: nullptr for a name that isn't registered (a game.bin or an editor project that names a script the
    //       game code no longer has). The callers check for it.
    const auto script = primal::script::registry().find(tag);
    return script != primal::script::registry().end() ? script->second : nullptr;
}

auto add_script_type_name(const char *name) -> u32
{
    assert(name);
    script_type_names().push_back(name);
    return static_cast<u32>(script_type_names().size() - 1);
}

auto script_type_name(u32 index) -> const char *
{
    return index < script_type_names().size() ? script_type_names()[index] : nullptr;
}

#ifdef USE_WITH_EDITOR
u8 add_script_name(const char *name)
{
    script_names().emplace_back(name);
    return true;
}
#endif

}

auto create(const InitInfo info, const game_entity::Entity entity) -> Component
{
    assert(entity.is_valid());
    assert(info.script_creator);

    ScriptId id{};
    if (free_ids.size() > id::min_deleted_elements)
    {
        id = free_ids.front();
        assert(!exists(id));
        free_ids.pop_front();
        id = ScriptId{id::new_generation(id)};
        ++generations[id::index(id)];
    }
    else
    {
        id = ScriptId{static_cast<id::id_type>(id_mapping.size())};
        id_mapping.emplace_back();
        generations.push_back(0);
        has_begun_play.push_back(0);
    }
    has_begun_play[id::index(id)] = 0;

    assert(id::is_valid(id));
    const id::id_type index{static_cast<id::id_type>(entity_scripts.size())};
    entity_scripts.emplace_back(info.script_creator(entity));
    assert(entity_scripts.back()->get_id() == entity.get_id());
    id_mapping[id::index(id)] = index;
    new_scripts.push_back(id);
    return Component{id};
}

auto remove(const Component c) -> void
{
    assert(c.is_valid() && exists(c.get_id()));
    const ScriptId id{c.get_id()};
    if (has_begun_play[id::index(id)])
    {
        has_begun_play[id::index(id)] = 0;
        // NOTE: before the index is read: end_play() may create or remove other scripts, which moves them.
        script_of(id).end_play();
    }
    const id::id_type index{id_mapping[id::index(id)]};
    const ScriptId last_id{entity_scripts.back()->script().get_id()};
    utl::erase_unordered(entity_scripts, index);
    id_mapping[id::index(last_id)] = index;
    id_mapping[id::index(id)] = id::invalid_id;

    if (generations[id::index(id)] < id::max_generation)
    {
        free_ids.push_back(id);
    }
}

auto begin_play_new_scripts() -> void
{
    // By index: a begin_play() may create scripts, which are added to the list and begin play here too.
    for (u32 i{0}; i < new_scripts.size(); ++i)
    {
        const ScriptId id{new_scripts[i]};
        // Removed again before it could begin play: skipped (and no end_play()).
        if (is_alive(id) && !has_begun_play[id::index(id)])
        {
            has_begun_play[id::index(id)] = 1;
            script_of(id).begin_play();
        }
    }
    new_scripts.clear();
}

auto update_scripts(f32 dt) -> void
{
    if (transform_caches.size() < jobs::worker_count())
    {
        transform_caches.resize(jobs::worker_count());
    }

    for (const auto &ptr : entity_scripts)
    {
        ptr->update(dt);
    }
}

auto apply_transform_changes() -> void
{
    for (utl::vector<transform::ComponentCache> &transform_cache : transform_caches)
    {
        if (!transform_cache.empty())
        {
            transform::update(transform_cache.data(), static_cast<u32>(transform_cache.size()));
            transform_cache.clear();
        }
    }
#if USE_TRANSFORM_CACHE_MAP
    cache_map.clear();
#endif
}

auto update(f32 dt) -> void
{
    begin_play_new_scripts();
    update_scripts(dt);
    apply_transform_changes();
}

auto EntityScript::set_rotation(const game_entity::Entity *const entity, const math::v4 rotation_quaternion) -> void
{
    transform::ComponentCache &cache{*get_cache_ptr(entity)};
    cache.flags |= std::to_underlying(transform::ComponentFlag::rotation);
    cache.rotation = rotation_quaternion;
}

auto EntityScript::set_position(const game_entity::Entity *const entity, const math::v3 position) -> void
{
    transform::ComponentCache &cache{*get_cache_ptr(entity)};
    cache.flags |= std::to_underlying(transform::ComponentFlag::position);
    cache.position = position;
}

auto EntityScript::set_scale(const game_entity::Entity *const entity, const math::v3 scale) -> void
{
    transform::ComponentCache &cache{*get_cache_ptr(entity)};
    cache.flags |= std::to_underlying(transform::ComponentFlag::scale);
    cache.scale = scale;
}

auto EntityScript::script_name() const -> std::string_view
{
    const char *const name{detail::script_type_name(_script_type)};
    return name ? name : "script";
}

auto EntityScript::log_message(log::Level level, const std::source_location &location, std::string_view text) const
    -> void
{
    const std::string_view name{script_name()};
    log::detail::write(level, log::Category::script, location, "{}: {}", std::make_format_args(name, text));
}

}

#ifdef USE_WITH_EDITOR
#include <atlsafe.h>

extern "C" __declspec(dllexport) LPSAFEARRAY get_script_names()
{
    const u32 size{static_cast<u32>(primal::script::script_names().size())};
    if (!size)
    {
        return nullptr;
    }
    CComSafeArray<BSTR> names(size);
    for (u32 i{0}; i < size; ++i)
    {
        names.SetAt(i, A2BSTR_EX(primal::script::script_names()[i].c_str()), false);
    }
    return names.Detach();
}

// The editor (EngineDLL) calls this in the game DLL it loads, so that the game's log messages reach the editor's log
// (see log::detail::set_forward()).
extern "C" __declspec(dllexport) auto set_log_forward(primal::log::detail::forward_function function) -> void
{
    primal::log::detail::set_forward(function);
}
#endif
