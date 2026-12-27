// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Edits.h"

#include "ActorCopies.h"
#include "AssetFile.h"
#include "AssetLibrary.h"
#include "ClassFields.h"
#include "ClassProbe.h"
#include "EditorState.h"
#include "EngineAPI/Reflection.h"
#include "FieldValues.h"
#include "FileNames.h"
#include "History.h"
#include "JsonFile.h"
#include "NewActor.h"
#include "PathText.h"
#include "PrefabInstances.h"
#include "SceneFile.h"
#include "WorldTransforms.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

namespace primal::editor::model
{
namespace
{

auto active_scene_of(const EditorState &state) -> std::expected<const Scene *, EditError>
{
    if (!state.project || state.project->active_scene >= state.project->scenes.size())
    {
        return std::unexpected{EditError::not_found};
    }
    const ProjectScene &scene{state.project->scenes[state.project->active_scene]};
    if (scene.problem)
    {
        return std::unexpected{EditError::scene_not_open};
    }
    return &scene.scene;
}

auto run(EditorState &state, Command command) -> void
{
    if (state.project)
    {
        state.history.execute(*state.project, state.selection, std::move(command));
    }
}

// A command that leaves the active scene the active one.
auto make_command(const EditorState &state, std::string label) -> Command
{
    const u32 active{state.project ? state.project->active_scene : 0};
    return {.label = std::move(label), .active_scene_before = active, .active_scene_after = active};
}

// What edit_actor() needs besides the change.
struct ActorEdit
{
    std::string label;
    u64 merge_key{0};
    std::optional<Selection> selection;
    bool is_for_instances{true}; // or only for what isn't an instance of a prefab
};

// One step that is `change(Actor &) -> edit_result`, made on a copy of each actor. Refused for one, none changes.
template <class Change>
auto edit_actors(EditorState &state, const std::span<const Actor *const> actors, ActorEdit edit, const Change &change)
    -> edit_result
{
    const auto scene{active_scene_of(state)};
    if (!scene)
    {
        return std::unexpected{scene.error()};
    }
    Command command{make_command(state, std::move(edit.label))};
    command.merge_key = edit.merge_key;
    command.selection_after = std::move(edit.selection);
    for (const Actor *const actor : actors)
    {
        if (actor == nullptr)
        {
            return std::unexpected{EditError::not_found};
        }
        if (actor->prefab.is_valid() && !edit.is_for_instances)
        {
            return std::unexpected{EditError::from_prefab};
        }
        Actor after{*actor};
        if (const edit_result changed{change(after)}; !changed)
        {
            return changed;
        }
        if (after != *actor)
        {
            command.actors.push_back(
                {.index = static_cast<u32>(actor - (*scene)->actors.data()),
                 .before = *actor,
                 .after = std::move(after)});
        }
    }
    if (!command.actors.empty())
    {
        run(state, std::move(command));
    }
    return {};
}

template <class Change>
auto edit_actor(EditorState &state, const Actor *const actor, ActorEdit edit, const Change &change) -> edit_result
{
    return edit_actors(state, std::span{&actor, 1}, std::move(edit), change);
}

auto actor_in(const EditorState &state, const Guid &actor) -> const Actor *
{
    const auto scene{active_scene_of(state)};
    return scene ? find_actor(**scene, actor) : nullptr;
}

auto owner_in(const EditorState &state, const Guid &part) -> const Actor *
{
    const auto scene{active_scene_of(state)};
    return scene ? owner_of(**scene, part) : nullptr;
}

auto is_root(const EditorState &state, const Guid &part) -> bool
{
    const Actor *const owner{owner_in(state, part)};
    return owner != nullptr && owner->parts.front().guid == part;
}

auto part_in(Actor &actor, const Guid &part) -> Part &
{
    return *std::ranges::find(actor.parts, part, &Part::guid);
}

// One step that is `change(Actor &, Part &) -> edit_result`.
template <class Change>
auto edit_part(EditorState &state, const Guid &part, ActorEdit edit, const Change &change) -> edit_result
{
    return edit_actor(
        state,
        owner_in(state, part),
        std::move(edit),
        [&](Actor &actor) { return change(actor, part_in(actor, part)); });
}

auto clear_references(const std::string_view class_name, std::vector<Field> &fields, const std::set<Guid> &removed)
    -> void
{
    const reflect::TypeInfo *const type{reflect::find_type(class_name)};
    if (type == nullptr)
    {
        return;
    }
    const auto clear{[&](json_value &value)
                     {
                         const auto guid{value.is_string() ? guid_from_text(value.get<std::string>()) : std::nullopt};
                         if (!guid || !removed.contains(*guid))
                         {
                             return false;
                         }
                         value = "";
                         return true;
                     }};
    for (Field &field : fields)
    {
        const reflect::FieldInfo *const info{reflect::find_field(*type, field.name)};
        if (info == nullptr || !is_reference(*info))
        {
            continue;
        }
        json_value value = json_value::parse(field.value, nullptr, false);
        bool is_changed{false};
        if (value.is_array())
        {
            for (json_value &element : value)
            {
                is_changed = clear(element) || is_changed;
            }
        }
        else
        {
            is_changed = clear(value);
        }
        if (is_changed)
        {
            field.value = to_compact_text(value);
        }
    }
}

// Whatever in the actor names one of the removed objects.
auto forget(const Scene &scene, Actor &actor, const std::set<Guid> &removed) -> void
{
    if (removed.contains(actor.attached_to))
    {
        const Part &root{actor.parts.front()};
        const Transform before{root.transform};
        keep_root_in_place(
            actor, before, local_transform(world_matrix(scene, root.guid), world_matrix(scene, {})).value_or(before));
        actor.attached_to = {};
    }
    clear_references(actor.class_name, actor.fields, removed);
    for (Behavior &behavior : actor.behaviors)
    {
        clear_references(behavior.class_name, behavior.fields, removed);
    }
    for (Part &part : actor.parts)
    {
        clear_references(part.class_name, part.fields, removed);
        for (Component &component : part.components)
        {
            clear_references(component.type, component.fields, removed);
        }
    }
}

// The changes of the scene's actors, but for the removed ones, when the objects go.
auto forget_everywhere(const Scene &scene, const std::set<Guid> &removed) -> std::vector<ActorChange>
{
    std::vector<ActorChange> changes;
    for (u32 i{0}; i < scene.actors.size(); ++i)
    {
        const Actor &before{scene.actors[i]};
        if (removed.contains(before.guid))
        {
            continue;
        }
        Actor after{before};
        forget(scene, after, removed);
        if (after != before)
        {
            changes.push_back({.index = i, .before = before, .after = std::move(after)});
        }
    }
    return changes;
}

// The part and every part on it, at any depth.
auto with_children(const Actor &actor, const Guid &part) -> std::set<Guid>
{
    std::set<Guid> found{part};
    for (size_t size{0}; size != found.size();)
    {
        size = found.size();
        for (const Part &other : actor.parts)
        {
            if (found.contains(other.parent))
            {
                found.insert(other.guid);
            }
        }
    }
    return found;
}

auto check_value(const Scene &scene, const reflect::FieldInfo &field, const std::string_view text) -> bool
{
    if (!check_field(field, text))
    {
        return false;
    }
    if (!is_reference(field))
    {
        return true;
    }
    const json_value value = json_value::parse(text, nullptr, false);
    const auto is_good{[&](const json_value &element, const reflect::FieldType type)
                       {
                           const std::string name{element.is_string() ? element.get<std::string>() : std::string{}};
                           const auto guid{guid_from_text(name)};
                           return name.empty() || (guid && can_refer_to(scene, field, type, *guid));
                       }};
    return value.is_array()
               ? std::ranges::all_of(
                     value, [&](const json_value &element) { return is_good(element, field.element_type); })
               : is_good(value, field.type);
}

// The owner's class and its fields in the actor. A component of the part's class that has no values yet is added.
struct FieldList
{
    std::string class_name;
    std::vector<Field> *fields{nullptr};
};

auto fields_of(Actor &actor, const FieldOwner &owner) -> std::optional<FieldList>
{
    if (owner.object == actor.guid)
    {
        if (!owner.behavior)
        {
            return FieldList{.class_name = actor.class_name, .fields = &actor.fields};
        }
        if (*owner.behavior >= actor.behaviors.size())
        {
            return std::nullopt;
        }
        Behavior &behavior{actor.behaviors[*owner.behavior]};
        return FieldList{.class_name = behavior.class_name, .fields = &behavior.fields};
    }
    Part &part{part_in(actor, owner.object)};
    if (owner.component.empty())
    {
        return FieldList{.class_name = part.class_name, .fields = &part.fields};
    }
    auto component{std::ranges::find(part.components, owner.component, &Component::type)};
    if (component == part.components.end())
    {
        if (!is_made_by_class(part, owner.component))
        {
            return std::nullopt;
        }
        component = part.components.insert(component, {.type = owner.component});
    }
    return FieldList{.class_name = owner.component, .fields = &component->fields};
}

auto owner_of_field(const EditorState &state, const FieldOwner &owner) -> const Actor *
{
    const Actor *const actor{actor_in(state, owner.object)};
    return actor != nullptr ? actor : owner_in(state, owner.object);
}

auto merge_key(const std::string_view what, const std::span<const FieldOwner> owners, const std::string_view name)
    -> u64
{
    std::string text{std::format("{}|{}", what, name)};
    for (const FieldOwner &owner : owners)
    {
        const std::string behavior{owner.behavior ? std::to_string(*owner.behavior) : std::string{}};
        text += std::format("|{}|{}|{}", to_text(owner.object), behavior, owner.component);
    }
    const u64 hash{reflect::name_hash(text)};
    return hash != 0 ? hash : 1;
}

// A component of the part's class that has nothing of its own is as if it weren't in the scene.
auto drop_empty_component(Actor &actor, const FieldOwner &owner) -> void
{
    if (owner.component.empty())
    {
        return;
    }
    Part &part{part_in(actor, owner.object)};
    std::erase_if(
        part.components,
        [&](const Component &component)
        {
            return component.type == owner.component && component.fields.empty() && component.assets.empty() &&
                   is_made_by_class(part, component.type);
        });
}

// One step that is `change(Actor &, const FieldList &, size_t index) -> edit_result` for each of the owners.
template <class Change>
auto edit_fields(EditorState &state, const std::span<const FieldOwner> owners, ActorEdit edit, const Change &change)
    -> edit_result
{
    std::vector<const Actor *> actors;
    std::multimap<Guid, size_t> owners_of; // by their actor
    for (size_t i{0}; i < owners.size(); ++i)
    {
        const Actor *const actor{owner_of_field(state, owners[i])};
        if (actor == nullptr)
        {
            return std::unexpected{EditError::not_found};
        }
        if (!owners_of.contains(actor->guid))
        {
            actors.push_back(actor);
        }
        owners_of.emplace(actor->guid, i);
        // Of an instance's parts nothing is its own.
        edit.is_for_instances = edit.is_for_instances && owners[i].object == actor->guid;
    }
    return edit_actors(
        state,
        actors,
        std::move(edit),
        [&](Actor &changed) -> edit_result
        {
            const auto [first, last]{owners_of.equal_range(changed.guid)};
            for (auto it{first}; it != last; ++it)
            {
                const std::optional<FieldList> list{fields_of(changed, owners[it->second])};
                if (!list)
                {
                    return std::unexpected{EditError::not_found};
                }
                if (const edit_result result{change(changed, *list, it->second)}; !result)
                {
                    return result;
                }
            }
            return {};
        });
}

// After an undo or redo: a step remembers its actors as they were, and a prefab may have changed since.
auto settle(EditorState &state, Project &project) -> bool
{
    if (!update_all_instances(project))
    {
        state.saved_version = EditorState::never_saved;
    }
    state.selection = closest_selection(project, state.selection);
    return true;
}

auto new_scene_path(const Project &project, const std::string_view name) -> std::string
{
    const auto path_of{[](const std::string &file_name) { return "Scenes/" + file_name + ".scene"; }};
    return path_of(numbered_name(
        file_name_from(name),
        [&](const std::string &file_name)
        {
            const std::string path{path_of(file_name)};
            std::error_code error{};
            return std::ranges::any_of(
                       project.scenes,
                       [&](const ProjectScene &scene) { return is_same_file_name(scene.path, path); }) ||
                   std::filesystem::exists(project.file.parent_path() / path_from_utf8(path), error);
        }));
}

auto label_of(const std::string_view verb, const size_t actor_count) -> std::string
{
    return std::format("{} Actor{}", verb, actor_count == 1 ? "" : "s");
}

auto remove_actors(EditorState &state, const std::span<const Guid> actors, const std::string_view verb) -> edit_result
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    const auto scene{active_scene_of(state)};
    if (!scene)
    {
        return std::unexpected{scene.error()};
    }
    std::set<u32, std::greater<>> indices;
    std::set<Guid> removed;
    for (const Guid &actor : actors)
    {
        const Actor *const found{find_actor(**scene, actor)};
        if (found == nullptr)
        {
            return std::unexpected{EditError::not_found};
        }
        indices.insert(static_cast<u32>(found - (*scene)->actors.data()));
        removed.merge(missing_parts(**scene, *found));
        removed.insert(actor);
        for (const Part &part : found->parts)
        {
            removed.insert(part.guid);
        }
    }
    if (indices.empty())
    {
        return std::unexpected{EditError::not_found};
    }
    Command command{make_command(state, label_of(verb, indices.size()))};
    command.actors = forget_everywhere(**scene, removed);
    // From the last one: the others keep their places.
    for (const u32 index : indices)
    {
        command.actors.push_back({.index = index, .before = (*scene)->actors[index], .after = {}});
    }
    run(state, std::move(command));
    return {};
}

// The scene, when all of the actors are in it.
auto scene_of(const EditorState &state, const std::span<const Guid> actors) -> std::expected<const Scene *, EditError>
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    const auto scene{active_scene_of(state)};
    if (scene &&
        (actors.empty() ||
         !std::ranges::all_of(actors, [&](const Guid &actor) { return find_actor(**scene, actor) != nullptr; })))
    {
        return std::unexpected{EditError::not_found};
    }
    return scene;
}

// One step that adds copies for the scene at its end, and selects them. The copies of `chosen` in that order.
auto add_copies(
    EditorState &state,
    const std::string_view verb,
    const std::span<const CopiedActor> copied,
    const std::span<const Guid> chosen) -> void
{
    const Scene *const scene{active_scene(state)};
    if (scene == nullptr || !state.project)
    {
        return;
    }
    std::vector<Actor> copies{make_copies(copied, *scene, state.project->prefabs)};
    std::map<Guid, Guid> new_guids;
    for (size_t i{0}; i < copies.size(); ++i)
    {
        new_guids.emplace(copied[i].actor.guid, copies[i].guid);
    }
    std::vector<Guid> selected;
    for (const Guid &guid : chosen)
    {
        if (const Guid copy{new_guids.at(guid)}; !std::ranges::contains(selected, copy))
        {
            selected.push_back(copy);
        }
    }
    Command command{make_command(state, label_of(verb, copies.size()))};
    command.selection_after = select_actors(selected);
    u32 index{static_cast<u32>(scene->actors.size())};
    for (Actor &copy : copies)
    {
        command.actors.push_back({.index = index++, .before = {}, .after = std::move(copy)});
    }
    run(state, std::move(command));
}

}

auto to_message(const EditError error) -> std::string_view
{
    switch (error)
    {
        case EditError::not_found: return "It isn't there any more.";
        case EditError::scene_not_open: return "The scene's file couldn't be opened, so it can't be changed.";
        case EditError::last_scene: return "A project keeps at least one scene.";
        case EditError::empty_name: return "Type a name.";
        case EditError::name_taken: return "Another part of the actor has this name.";
        case EditError::loop: return "It can't hang on itself.";
        case EditError::made_by_class: return "Its class makes it, so it stays as it is.";
        case EditError::already_there: return "It has one already.";
        case EditError::wrong_class: return "A class of this name can't be added there.";
        case EditError::unknown_field: return "The class has no such field.";
        case EditError::refused_value: return "The field can't have this value.";
        case EditError::from_prefab: return "It belongs to the prefab. Edit the prefab, or unpack the actor.";
        case EditError::is_instance: return "It is an instance of a prefab. Unpack it first.";
        case EditError::prefab_missing: return "Its prefab isn't there.";
        case EditError::cannot_write: return "The prefab can't be written. The log says why.";
        case EditError::nothing_to_paste: return "There are no copied actors on the clipboard.";
        case EditError::in_prefab: return "Close the prefab first. It is one actor, and has its file's name.";
    }
    return {};
}

auto add_scene(EditorState &state, const std::string_view name) -> edit_result
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    if (!state.project)
    {
        return std::unexpected{EditError::not_found};
    }
    const std::string scene_name{trim(name)};
    if (scene_name.empty())
    {
        return std::unexpected{EditError::empty_name};
    }
    ProjectScene scene{.path = new_scene_path(*state.project, scene_name), .scene = make_scene(scene_name)};
    Command command{make_command(state, "Add Scene")};
    command.selection_after = select_scene(scene.path);
    command.active_scene_after = static_cast<u32>(state.project->scenes.size());
    command.scene = {.index = command.active_scene_after, .before = {}, .after = std::move(scene)};
    run(state, std::move(command));
    return {};
}

auto remove_scene(EditorState &state, const u32 index) -> edit_result
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    if (!state.project || index >= state.project->scenes.size())
    {
        return std::unexpected{EditError::not_found};
    }
    const std::vector<ProjectScene> &scenes{state.project->scenes};
    if (scenes.size() == 1)
    {
        return std::unexpected{EditError::last_scene};
    }
    Command command{make_command(state, "Remove Scene")};
    // The same scene stays active. When it is the one that goes, the next takes its place, or the last one.
    const u32 active{command.active_scene_before};
    command.active_scene_after = active > index ? active - 1 : std::min(active, static_cast<u32>(scenes.size() - 2));
    command.scene = {.index = index, .before = scenes[index], .after = {}};
    run(state, std::move(command));
    return {};
}

auto rename_scene(EditorState &state, const u32 index, std::string name) -> edit_result
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    if (!state.project || index >= state.project->scenes.size())
    {
        return std::unexpected{EditError::not_found};
    }
    const ProjectScene &before{state.project->scenes[index]};
    if (before.problem)
    {
        return std::unexpected{EditError::scene_not_open};
    }
    if (trim(name).empty())
    {
        return std::unexpected{EditError::empty_name};
    }
    if (before.scene.name == name)
    {
        return {};
    }
    ProjectScene after{before};
    after.scene.name = std::move(name);
    Command command{make_command(state, "Rename Scene")};
    command.scene = {.index = index, .before = before, .after = std::move(after)};
    run(state, std::move(command));
    return {};
}

auto set_active_scene(EditorState &state, const u32 index) -> edit_result
{
    if (!state.project || index >= state.project->scenes.size())
    {
        return std::unexpected{EditError::not_found};
    }
    if (state.project->active_scene == index)
    {
        return {};
    }
    Command command{make_command(state, "Open Scene")};
    command.active_scene_after = index;
    run(state, std::move(command));
    return {};
}

auto add_actor(EditorState &state, Actor actor) -> std::expected<Guid, EditError>
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    const auto scene{active_scene_of(state)};
    if (!scene)
    {
        return std::unexpected{scene.error()};
    }
    const std::vector<Actor> &actors{(*scene)->actors};
    actor.name = numbered_name(
        actor.name, [&](const std::string &name) { return std::ranges::contains(actors, name, &Actor::name); });
    const Guid guid{actor.guid};
    Command command{make_command(state, "Add Actor")};
    command.selection_after = select_actor(guid);
    command.actors.push_back({.index = static_cast<u32>(actors.size()), .before = {}, .after = std::move(actor)});
    run(state, std::move(command));
    return guid;
}

auto remove_actor(EditorState &state, const Guid &actor) -> edit_result
{
    return remove_actors(state, std::span{&actor, 1});
}

auto remove_actors(EditorState &state, const std::span<const Guid> actors) -> edit_result
{
    return remove_actors(state, actors, "Remove");
}

auto duplicate_actors(EditorState &state, const std::span<const Guid> actors) -> edit_result
{
    const auto scene{scene_of(state, actors)};
    if (!scene)
    {
        return std::unexpected{scene.error()};
    }
    add_copies(state, "Duplicate", take_actors(**scene, actors), actors);
    return {};
}

auto copy_actors(const EditorState &state, const std::span<const Guid> actors) -> std::expected<std::string, EditError>
{
    const auto scene{scene_of(state, actors)};
    if (!scene)
    {
        return std::unexpected{scene.error()};
    }
    std::optional<std::string> text{write_copied(take_actors(**scene, actors))};
    if (!text)
    {
        return std::unexpected{EditError::refused_value};
    }
    return *std::move(text);
}

auto cut_actors(EditorState &state, const std::span<const Guid> actors) -> std::expected<std::string, EditError>
{
    std::expected<std::string, EditError> text{copy_actors(state, actors)};
    if (text)
    {
        if (const edit_result removed{remove_actors(state, actors, "Cut")}; !removed)
        {
            return std::unexpected{removed.error()};
        }
    }
    return text;
}

auto paste_actors(EditorState &state, const std::string_view text) -> edit_result
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    if (const auto scene{active_scene_of(state)}; !scene)
    {
        return std::unexpected{scene.error()};
    }
    const std::span<const Prefab> prefabs{
        state.project ? std::span<const Prefab>{state.project->prefabs} : std::span<const Prefab>{}};
    const auto copied{read_copied(text, prefabs)};
    if (!copied)
    {
        return std::unexpected{EditError::nothing_to_paste};
    }
    std::vector<Guid> chosen;
    std::ranges::transform(*copied, std::back_inserter(chosen), [](const CopiedActor &one) { return one.actor.guid; });
    add_copies(state, "Paste", *copied, chosen);
    return {};
}

auto rename_actor(EditorState &state, const Guid &actor, const std::string &name) -> edit_result
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    return edit_actor(
        state,
        actor_in(state, actor),
        {.label = "Rename Actor"},
        [&](Actor &changed) -> edit_result
        {
            if (trim(name).empty())
            {
                return std::unexpected{EditError::empty_name};
            }
            changed.name = name;
            return {};
        });
}

auto set_actor_enabled(EditorState &state, const Guid &actor, const bool is_enabled) -> edit_result
{
    return set_actors_enabled(state, std::span{&actor, 1}, is_enabled);
}

auto set_actors_enabled(EditorState &state, const std::span<const Guid> actors, const bool is_enabled) -> edit_result
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    std::vector<const Actor *> found;
    std::ranges::transform(
        actors, std::back_inserter(found), [&](const Guid &actor) { return actor_in(state, actor); });
    return edit_actors(
        state,
        found,
        {.label = std::format("{} Actor{}", is_enabled ? "Enable" : "Disable", actors.size() == 1 ? "" : "s")},
        [&](Actor &changed) -> edit_result
        {
            changed.is_enabled = is_enabled;
            return {};
        });
}

auto attach_actor(EditorState &state, const Guid &actor, const Guid &part) -> edit_result
{
    return attach_actors(state, std::span{&actor, 1}, part);
}

auto attach_actors(EditorState &state, const std::span<const Guid> actors, const Guid &part) -> edit_result
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    const auto active{active_scene_of(state)};
    if (!active)
    {
        return std::unexpected{active.error()};
    }
    std::vector<const Actor *> found;
    for (const Guid &actor : topmost_actors(**active, actors))
    {
        found.push_back(actor_in(state, actor));
    }
    const std::string label{part.is_valid() ? "Attach Actor" : "Detach Actor"};
    return edit_actors(
        state,
        found,
        {.label = found.size() == 1 ? label : label + "s"},
        [&](Actor &changed) -> edit_result
        {
            if (changed.attached_to == part)
            {
                return {};
            }
            const Scene &scene{**active_scene_of(state)};
            if (part.is_valid() && owner_of(scene, part) == nullptr)
            {
                return std::unexpected{EditError::not_found};
            }
            for (Guid at{part}; at.is_valid();)
            {
                const Actor *const seen{owner_of(scene, at)};
                const Actor *const owner{seen != nullptr ? seen : owner_of_missing_part(scene.actors, at)};
                if (owner == nullptr)
                {
                    break;
                }
                if (owner->guid == changed.guid)
                {
                    return std::unexpected{EditError::loop};
                }
                at = owner->attached_to;
            }
            const Part &root{changed.parts.front()};
            const Transform before{root.transform};
            keep_root_in_place(
                changed,
                before,
                local_transform(world_matrix(scene, root.guid), world_matrix(scene, part)).value_or(before));
            changed.attached_to = part;
            return {};
        });
}

auto add_part(EditorState &state, const Guid &actor, const Guid &parent, const std::string_view class_name)
    -> std::expected<Guid, EditError>
{
    const Guid guid{new_guid()};
    const edit_result added{edit_actor(
        state,
        actor_in(state, actor),
        {.label = "Add Part", .selection = select_part(actor, guid), .is_for_instances = false},
        [&](Actor &changed) -> edit_result
        {
            const reflect::TypeInfo *const type{reflect::find_type(class_name)};
            if (type == nullptr || type->add_part == nullptr)
            {
                return std::unexpected{EditError::wrong_class};
            }
            if (parent.is_valid() && !std::ranges::contains(changed.parts, parent, &Part::guid))
            {
                return std::unexpected{EditError::not_found};
            }
            const auto is_taken{[&](const std::string &name)
                                { return std::ranges::contains(changed.parts, name, &Part::name); }};
            changed.parts.push_back(
                {.guid = guid,
                 .name = numbered_name(display_name(class_name), is_taken),
                 .class_name = std::string{class_name},
                 .parent = parent.is_valid() ? parent : changed.parts.front().guid});
            return {};
        })};
    if (!added)
    {
        return std::unexpected{added.error()};
    }
    return guid;
}

auto remove_part(EditorState &state, const Guid &part) -> edit_result
{
    const auto scene{active_scene_of(state)};
    if (!scene)
    {
        return std::unexpected{scene.error()};
    }
    const Actor *const owner{owner_of(**scene, part)};
    if (owner == nullptr)
    {
        return std::unexpected{EditError::not_found};
    }
    if (owner->prefab.is_valid())
    {
        return std::unexpected{EditError::from_prefab};
    }
    const std::set<Guid> removed{with_children(*owner, part)};
    if (std::ranges::any_of(
            owner->parts,
            [&](const Part &other) { return removed.contains(other.guid) && is_made_by_class(*owner, other); }))
    {
        return std::unexpected{EditError::made_by_class};
    }
    const u32 index{static_cast<u32>(owner - (*scene)->actors.data())};
    Actor after{*owner};
    std::erase_if(after.parts, [&](const Part &other) { return removed.contains(other.guid); });
    forget(**scene, after, removed);
    Command command{make_command(state, "Remove Part")};
    command.actors = forget_everywhere(**scene, removed);
    std::erase_if(command.actors, [&](const ActorChange &change) { return change.index == index; });
    command.actors.push_back({.index = index, .before = *owner, .after = std::move(after)});
    run(state, std::move(command));
    return {};
}

auto rename_part(EditorState &state, const Guid &part, const std::string &name) -> edit_result
{
    return edit_part(
        state,
        part,
        {.label = "Rename Part", .is_for_instances = false},
        [&](const Actor &actor, Part &changed) -> edit_result
        {
            if (changed.name == name)
            {
                return {};
            }
            if (trim(name).empty())
            {
                return std::unexpected{EditError::empty_name};
            }
            if (is_made_by_class(actor, changed))
            {
                return std::unexpected{EditError::made_by_class};
            }
            if (std::ranges::contains(actor.parts, name, &Part::name))
            {
                return std::unexpected{EditError::name_taken};
            }
            changed.name = name;
            return {};
        });
}

auto set_part_enabled(EditorState &state, const Guid &part, const bool is_enabled) -> edit_result
{
    return edit_part(
        state,
        part,
        {.label = is_enabled ? "Enable Part" : "Disable Part", .is_for_instances = false},
        [&](const Actor &, Part &changed) -> edit_result
        {
            changed.is_enabled = is_enabled;
            return {};
        });
}

auto set_part_parent(EditorState &state, const Guid &part, const Guid &parent) -> edit_result
{
    return edit_part(
        state,
        part,
        {.label = "Move Part", .is_for_instances = false},
        [&](const Actor &actor, Part &changed) -> edit_result
        {
            if (!std::ranges::contains(actor.parts, parent, &Part::guid))
            {
                return std::unexpected{EditError::not_found};
            }
            if (is_made_by_class(actor, changed))
            {
                return std::unexpected{EditError::made_by_class};
            }
            if (with_children(actor, part).contains(parent))
            {
                return std::unexpected{EditError::loop};
            }
            if (changed.parent != parent)
            {
                const Scene &scene{**active_scene_of(state)};
                changed.transform =
                    local_transform(world_matrix(scene, part), world_matrix(scene, parent)).value_or(changed.transform);
                changed.parent = parent;
            }
            return {};
        });
}

auto set_transform(EditorState &state, const Guid &part, const Transform &transform) -> edit_result
{
    return set_transforms(state, std::array{PartTransform{.part = part, .transform = transform}});
}

auto set_transforms(EditorState &state, const std::span<const PartTransform> transforms) -> edit_result
{
    std::vector<const Actor *> actors;
    std::string keys;
    bool are_roots{true};
    for (const auto &[part, transform] : transforms)
    {
        if (!is_finite(transform))
        {
            return std::unexpected{EditError::refused_value};
        }
        if (const Actor *const owner{owner_in(state, part)}; !std::ranges::contains(actors, owner))
        {
            actors.push_back(owner);
        }
        are_roots = are_roots && is_root(state, part);
        keys += to_text(part);
    }
    return edit_actors(
        state,
        actors,
        {.label = "Transform",
         .merge_key = merge_key("transform", {}, keys),
         // Of an instance only the root is its own.
         .is_for_instances = are_roots},
        [&](Actor &changed) -> edit_result
        {
            for (const auto &[part, transform] : transforms)
            {
                if (changed.parts.front().guid == part)
                {
                    set_root_transform(changed, transform);
                }
                else if (std::ranges::contains(changed.parts, part, &Part::guid))
                {
                    part_in(changed, part).transform = transform;
                }
            }
            return {};
        });
}

auto add_behavior(EditorState &state, const Guid &actor, const std::string_view class_name) -> edit_result
{
    const Actor *const found{actor_in(state, actor)};
    const u32 index{found != nullptr ? static_cast<u32>(found->behaviors.size()) : 0};
    return edit_actor(
        state,
        found,
        {.label = "Add Behavior", .selection = select_behavior(actor, index), .is_for_instances = false},
        [&](Actor &changed) -> edit_result
        {
            const reflect::TypeInfo *const type{reflect::find_type(class_name)};
            if (type == nullptr || type->add_behavior == nullptr)
            {
                return std::unexpected{EditError::wrong_class};
            }
            changed.behaviors.push_back({.class_name = std::string{class_name}});
            return {};
        });
}

auto remove_behavior(EditorState &state, const Guid &actor, const u32 index) -> edit_result
{
    // The selection knows a behavior by its place.
    std::optional<Selection> selection;
    if (state.selection.kind == SelectionKind::behavior && state.selection.actor == actor)
    {
        if (state.selection.behavior == index)
        {
            selection = select_actor(actor);
        }
        else if (state.selection.behavior > index)
        {
            selection = select_behavior(actor, state.selection.behavior - 1);
        }
    }
    return edit_actor(
        state,
        actor_in(state, actor),
        {.label = "Remove Behavior", .selection = std::move(selection), .is_for_instances = false},
        [&](Actor &changed) -> edit_result
        {
            if (index >= changed.behaviors.size())
            {
                return std::unexpected{EditError::not_found};
            }
            changed.behaviors.erase(changed.behaviors.begin() + index);
            return {};
        });
}

auto add_component(EditorState &state, const Guid &part, const std::string_view type) -> edit_result
{
    return edit_part(
        state,
        part,
        {.label = "Add Component", .is_for_instances = false},
        [&](const Actor &, Part &changed) -> edit_result
        {
            if (component_defaults(type) == nullptr)
            {
                return std::unexpected{EditError::wrong_class};
            }
            if (is_made_by_class(changed, type) || std::ranges::contains(changed.components, type, &Component::type))
            {
                return std::unexpected{EditError::already_there};
            }
            changed.components.push_back({.type = std::string{type}});
            return {};
        });
}

auto remove_component(EditorState &state, const Guid &part, const std::string_view type) -> edit_result
{
    return edit_part(
        state,
        part,
        {.label = "Remove Component", .is_for_instances = false},
        [&](const Actor &, Part &changed) -> edit_result
        {
            if (is_made_by_class(changed, type))
            {
                return std::unexpected{EditError::made_by_class};
            }
            return std::erase_if(changed.components, [&](const Component &c) { return c.type == type; }) != 0
                       ? edit_result{}
                       : std::unexpected{EditError::not_found};
        });
}

auto set_field(EditorState &state, const FieldOwner &owner, const std::string_view name, std::string value)
    -> edit_result
{
    return set_fields(state, std::array{FieldChange{.owner = owner, .value = std::move(value)}}, name);
}

auto set_fields(EditorState &state, const std::span<const FieldChange> changes, const std::string_view name)
    -> edit_result
{
    std::vector<FieldOwner> owners;
    std::ranges::transform(changes, std::back_inserter(owners), &FieldChange::owner);
    return edit_fields(
        state,
        owners,
        {.label = std::format("Set {}", name), .merge_key = merge_key("field", owners, name)},
        [&](Actor &, const FieldList &list, const size_t index) -> edit_result
        {
            const std::string &value{changes[index].value};
            const reflect::TypeInfo *const type{reflect::find_type(list.class_name)};
            const reflect::FieldInfo *const field{type != nullptr ? reflect::find_field(*type, name) : nullptr};
            if (field == nullptr)
            {
                return std::unexpected{EditError::unknown_field};
            }
            if (!check_value(**active_scene_of(state), *field, value))
            {
                return std::unexpected{EditError::refused_value};
            }
            const auto found{std::ranges::find(*list.fields, name, &Field::name)};
            if (found != list.fields->end())
            {
                found->value = value;
            }
            else
            {
                list.fields->push_back({.name = std::string{name}, .value = value});
            }
            return {};
        });
}

auto reset_field(EditorState &state, const FieldOwner &owner, const std::string_view name) -> edit_result
{
    return reset_fields(state, std::span{&owner, 1}, name);
}

auto reset_fields(EditorState &state, const std::span<const FieldOwner> owners, const std::string_view name)
    -> edit_result
{
    return edit_fields(
        state,
        owners,
        {.label = std::format("Reset {}", name)},
        [&](Actor &changed, const FieldList &list, const size_t index) -> edit_result
        {
            const FieldOwner &owner{owners[index]};
            std::erase_if(*list.fields, [&](const Field &field) { return field.name == name; });
            drop_empty_component(changed, owner);
            return {};
        });
}

auto set_assets(
    EditorState &state,
    const std::span<const FieldOwner> owners,
    const std::string_view name,
    const Guid &asset) -> edit_result
{
    const LibraryAsset *const known{state.assets.library.find(asset)};
    return edit_fields(
        state,
        owners,
        {.label = std::format("Set {}", name)},
        [&](Actor &changed, const FieldList &, const size_t index) -> edit_result
        {
            const FieldOwner &owner{owners[index]};
            const std::optional<AssetKind> kind{asset_kind_of(owner.component, name)};
            if (!kind)
            {
                return std::unexpected{EditError::unknown_field};
            }
            // One that the library doesn't know may just have been imported.
            if (known != nullptr && known->info.kind != *kind)
            {
                return std::unexpected{EditError::refused_value};
            }
            Part &part{part_in(changed, owner.object)};
            Component &component{*std::ranges::find(part.components, owner.component, &Component::type)};
            std::erase_if(component.assets, [&](const AssetField &field) { return field.name == name; });
            if (asset.is_valid())
            {
                component.assets.push_back({.name = std::string{name}, .assets = {asset}});
            }
            drop_empty_component(changed, owner);
            return {};
        });
}

auto is_made_by_class(const Actor &actor, const Part &part) -> bool
{
    if (!part.parent.is_valid())
    {
        return true;
    }
    const ProbedClass *const probed{probe_class(actor.class_name)};
    return probed != nullptr && std::ranges::contains(probed->parts, part.name, &ProbedPart::name);
}

auto is_made_by_class(const Part &part, const std::string_view component) -> bool
{
    const ProbedClass *const probed{probe_class(part.class_name)};
    return probed != nullptr && !probed->parts.empty() &&
           std::ranges::contains(probed->parts.front().components, component, &ProbedComponent::type);
}

auto report(EditorState &state, const edit_result &result) -> void
{
    state.problem = result ? std::string{} : std::string{to_message(result.error())};
}

auto remove_selected(EditorState &state) -> edit_result
{
    const Selection selection{state.selection};
    switch (selection.kind)
    {
        case SelectionKind::scene:
            if (state.project)
            {
                const auto scene{std::ranges::find(state.project->scenes, selection.scene, &ProjectScene::path)};
                return remove_scene(state, static_cast<u32>(scene - state.project->scenes.begin()));
            }
            break;
        case SelectionKind::actor: return remove_actors(state, selected_actors(selection));
        case SelectionKind::part: return remove_part(state, selection.part);
        case SelectionKind::behavior: return remove_behavior(state, selection.actor, selection.behavior);
        case SelectionKind::none: break;
    }
    return std::unexpected{EditError::not_found};
}

auto end_merge(EditorState &state) -> void
{
    state.history.end_merge();
}

auto undo(EditorState &state) -> bool
{
    return state.project && state.history.undo(*state.project, state.selection) && settle(state, *state.project);
}

auto redo(EditorState &state) -> bool
{
    return state.project && state.history.redo(*state.project, state.selection) && settle(state, *state.project);
}

}
