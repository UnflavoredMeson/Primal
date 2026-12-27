// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "PrefabEdits.h"

#include "Core/Log.h"
#include "EditorState.h"
#include "FileNames.h"
#include "History.h"
#include "PathText.h"
#include "PrefabInstances.h"
#include "SceneFile.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace primal::editor::model
{
namespace
{

// The actor and its place in the active scene.
struct Found
{
    Project *project{nullptr};
    const Scene *scene{nullptr};
    const Actor *actor{nullptr};
    u32 index{0};
};

auto find(EditorState &state, const Guid &guid) -> std::expected<Found, EditError>
{
    const Scene *const scene{active_scene(state)};
    const Actor *const actor{scene != nullptr ? find_actor(*scene, guid) : nullptr};
    if (!state.project || actor == nullptr)
    {
        return std::unexpected{EditError::not_found};
    }
    return Found{
        .project = &*state.project,
        .scene = scene,
        .actor = actor,
        .index = static_cast<u32>(actor - scene->actors.data())};
}

// One step that changes actors of the active scene.
auto run(
    EditorState &state,
    Project &project,
    std::string label,
    std::vector<ActorChange> changes,
    std::optional<Selection> selection = std::nullopt) -> void
{
    const u32 active{project.active_scene};
    state.history.execute(
        project,
        state.selection,
        {.label = std::move(label),
         .active_scene_before = active,
         .active_scene_after = active,
         .actors = std::move(changes),
         .selection_after = std::move(selection)});
}

auto new_prefab_name(const Project &project, std::string_view name) -> std::string
{
    // "#" and digits are a hash where a field names a prefab.
    name.remove_prefix(std::min(name.find_first_not_of("# "), name.size()));
    const std::string file_name{name.empty() ? "Prefab" : file_name_from(name)};
    return numbered_name(
        file_name,
        [&](const std::string &candidate)
        {
            std::error_code error{};
            return std::ranges::any_of(
                       project.prefabs,
                       [&](const Prefab &prefab) { return is_same_file_name(prefab.name, candidate); }) ||
                   std::filesystem::exists(prefab_file(project, candidate), error);
        });
}

// Every other object of the scene: a prefab can't refer to them.
auto objects_outside(const Scene &scene, const Guid &actor) -> std::map<Guid, Guid>
{
    std::map<Guid, Guid> outside;
    for (const Actor &other : scene.actors)
    {
        if (other.guid == actor)
        {
            continue;
        }
        outside.emplace(other.guid, Guid{});
        for (const Part &part : other.parts)
        {
            outside.emplace(part.guid, Guid{});
        }
    }
    return outside;
}

auto keep_changed(std::vector<Field> &fields, const std::vector<Field> &in_prefab) -> void
{
    std::erase_if(fields, [&](const Field &field) { return std::ranges::contains(in_prefab, field); });
}

// The actor's fields that name something outside of it, which the prefab has emptied.
auto only_overrides(Actor actor, const Prefab &prefab) -> Actor
{
    keep_changed(actor.fields, prefab.actor.fields);
    for (size_t i{0}; i < actor.behaviors.size(); ++i)
    {
        keep_changed(actor.behaviors[i].fields, prefab.actor.behaviors[i].fields);
    }
    for (size_t i{0}; i < actor.parts.size(); ++i)
    {
        const Part &saved{prefab.actor.parts[i]};
        if (actor.parts[i].fields != saved.fields || actor.parts[i].components != saved.components)
        {
            log::warning(
                log::Category::editor,
                R"(The part "{}" of "{}" referred to something outside of the actor. A prefab's part can't.)",
                saved.name,
                actor.name);
        }
    }
    return actor;
}

// One step that is `forget(Actor &)`, which drops overrides of the instance.
template <class Forget>
auto revert(EditorState &state, const Guid &actor, const std::string_view label, const Forget &forget) -> edit_result
{
    const auto found{find(state, actor)};
    if (!found)
    {
        return std::unexpected{found.error()};
    }
    const Prefab *const prefab{find_prefab(found->project->prefabs, found->actor->prefab)};
    if (prefab == nullptr)
    {
        return std::unexpected{EditError::prefab_missing};
    }
    Actor after{*found->actor};
    forget(after);
    fill_instance(*prefab, after);
    if (after != *found->actor)
    {
        run(state,
            *found->project,
            std::string{label},
            {{.index = found->index, .before = *found->actor, .after = std::move(after)}});
    }
    return {};
}

}

auto save_as_prefab(EditorState &state, const Guid &actor) -> std::expected<Guid, EditError>
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    const auto found{find(state, actor)};
    if (!found)
    {
        return std::unexpected{found.error()};
    }
    const Actor &original{*found->actor};
    if (original.prefab.is_valid())
    {
        return std::unexpected{EditError::is_instance};
    }
    Project &project{*found->project};
    Prefab prefab{.guid = new_guid(), .name = new_prefab_name(project, original.name), .actor = original};
    prefab.actor.name = prefab.name;
    prefab.actor.is_enabled = true;
    prefab.actor.attached_to = {};
    prefab.actor.parts.front().transform.position = {};
    replace_guids(prefab.actor, objects_outside(*found->scene, actor));
    if (!save_prefab(prefab_file(project, prefab.name), prefab))
    {
        return std::unexpected{EditError::cannot_write};
    }

    std::map<Guid, Guid> new_guids;
    for (const Part &part : original.parts)
    {
        new_guids.emplace(part.guid, instance_part_guid(actor, part.guid));
    }
    std::vector<ActorChange> changes;
    for (u32 i{0}; i < found->scene->actors.size(); ++i)
    {
        const Actor &before{found->scene->actors[i]};
        Actor after{i == found->index ? only_overrides(before, prefab) : before};
        replace_guids(after, new_guids);
        if (const auto holder{new_guids.find(after.attached_to)}; holder != new_guids.end())
        {
            after.attached_to = holder->second;
        }
        if (i == found->index)
        {
            fill_instance(prefab, after);
        }
        if (after != before)
        {
            changes.push_back({.index = i, .before = before, .after = std::move(after)});
        }
    }
    const Guid guid{prefab.guid};
    project.prefabs.push_back(std::move(prefab));
    std::ranges::sort(project.prefabs, {}, &Prefab::name);
    std::optional<Selection> selection;
    if (state.selection.actor == actor && state.selection.kind == SelectionKind::part)
    {
        selection = select_actor(actor);
    }
    run(state, project, "Save as Prefab", std::move(changes), std::move(selection));
    return guid;
}

auto add_instance(EditorState &state, const Guid &prefab, const math::v3 position) -> std::expected<Guid, EditError>
{
    const Prefab *const found{state.project ? find_prefab(state.project->prefabs, prefab) : nullptr};
    if (found == nullptr)
    {
        return std::unexpected{EditError::prefab_missing};
    }
    Actor instance{make_instance(*found)};
    instance.parts.front().transform.position = position;
    return add_actor(state, std::move(instance));
}

auto revert_instance(EditorState &state, const Guid &actor) -> edit_result
{
    return revert(
        state,
        actor,
        "Revert to Prefab",
        [](Actor &instance)
        {
            instance.has_own_rotation = false;
            instance.has_own_scale = false;
            instance.fields.clear();
            for (Behavior &behavior : instance.behaviors)
            {
                behavior.fields.clear();
            }
        });
}

auto revert_rotation(EditorState &state, const Guid &actor) -> edit_result
{
    return revert(state, actor, "Reset Rotation", [](Actor &instance) { instance.has_own_rotation = false; });
}

auto revert_scale(EditorState &state, const Guid &actor) -> edit_result
{
    return revert(state, actor, "Reset Scale", [](Actor &instance) { instance.has_own_scale = false; });
}

auto unpack_instance(EditorState &state, const Guid &actor) -> edit_result
{
    const auto found{find(state, actor)};
    if (!found)
    {
        return std::unexpected{found.error()};
    }
    const Prefab *const prefab{find_prefab(found->project->prefabs, found->actor->prefab)};
    if (prefab == nullptr)
    {
        return std::unexpected{EditError::prefab_missing};
    }
    // The prefab's fields, with the instance's in place of those that it set.
    const auto add_inherited{[](std::vector<Field> &fields, const std::vector<Field> &inherited)
                             {
                                 std::ranges::copy_if(
                                     inherited,
                                     std::back_inserter(fields),
                                     [&](const Field &field)
                                     { return !std::ranges::contains(fields, field.name, &Field::name); });
                             }};
    Actor after{*found->actor};
    after.prefab = {};
    after.has_own_rotation = false;
    after.has_own_scale = false;
    add_inherited(after.fields, inherited_fields(*prefab, *found->actor));
    for (u32 i{0}; i < after.behaviors.size(); ++i)
    {
        add_inherited(after.behaviors[i].fields, inherited_fields(*prefab, *found->actor, i));
    }
    run(state,
        *found->project,
        "Unpack Prefab",
        {{.index = found->index, .before = *found->actor, .after = std::move(after)}});
    return {};
}

auto update_prefab(EditorState &state, Prefab prefab) -> edit_result
{
    if (!state.project)
    {
        return std::unexpected{EditError::not_found};
    }
    Project &project{*state.project};
    const auto old{std::ranges::find(project.prefabs, prefab.guid, &Prefab::guid)};
    if (old == project.prefabs.end())
    {
        return std::unexpected{EditError::prefab_missing};
    }
    prefab.name = old->name; // its file's
    const std::filesystem::path file{prefab_file(project, prefab.name)};
    drop_dead_references({&prefab.actor, 1}, to_utf8(file));
    if (!save_prefab(file, prefab))
    {
        return std::unexpected{EditError::cannot_write};
    }
    end_merge(state);
    *old = std::move(prefab);
    if (!update_all_instances(project))
    {
        state.saved_version = EditorState::never_saved;
    }
    state.selection = closest_selection(project, state.selection);
    return {};
}

}
