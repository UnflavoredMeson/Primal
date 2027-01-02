// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Guid.h"
#include "Scene.h"

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// Every change of the open project. Each is one undo step. A refused edit changes nothing, and one that would change
// nothing succeeds without a step. Actors are those of the active scene. An instance of a prefab has only its own name,
// state, attachment, root transform and fields; the rest is refused.
namespace primal::editor::model
{

struct EditorState;

enum class EditError : u8
{
    not_found, // no project, or the object isn't in the active scene
    scene_not_open,
    last_scene,
    empty_name,
    name_taken, // another part of the actor has it
    loop,       // the object would hang on itself
    made_by_class,
    already_there,
    wrong_class, // unknown, or not one that goes there
    unknown_field,
    refused_value,
    from_prefab,    // only the prefab has it
    is_instance,    // of a prefab already
    prefab_missing, // its file couldn't be opened, or it isn't an instance
    cannot_write,
    nothing_to_paste, // the text isn't of copied actors, or can't be read
    in_prefab,        // it belongs to the project's scenes, and a prefab is edited now
};
[[nodiscard]] auto to_message(EditError error) -> std::string_view;

using edit_result = std::expected<void, EditError>;

// Adds a scene with a light and makes it the active one. Its file gets a name that no other scene and no file there
// has.
[[nodiscard]] auto add_scene(EditorState &state, std::string_view name) -> edit_result;
// Its file stays on the disk.
[[nodiscard]] auto remove_scene(EditorState &state, u32 index) -> edit_result;
[[nodiscard]] auto rename_scene(EditorState &state, u32 index, std::string name) -> edit_result;
[[nodiscard]] auto set_active_scene(EditorState &state, u32 index) -> edit_result;

// Adds the actor, see NewActor.h, and selects it. Its name gets a number when another actor has it.
[[nodiscard]] auto add_actor(EditorState &state, Actor actor) -> std::expected<Guid, EditError>;
// Actors that hang on it stay where they are, and references to it become empty.
[[nodiscard]] auto remove_actor(EditorState &state, const Guid &actor) -> edit_result;
// All of them, or none when one can't be removed.
[[nodiscard]] auto remove_actors(EditorState &state, std::span<const Guid> actors) -> edit_result;
// Copies of the actors at the end of the scene, which are selected then. What hangs on one isn't copied with it. See
// ActorCopies.h for where references and attachments go.
[[nodiscard]] auto duplicate_actors(EditorState &state, std::span<const Guid> actors) -> edit_result;
// The actors as text for the clipboard. Changes nothing.
[[nodiscard]] auto copy_actors(const EditorState &state, std::span<const Guid> actors)
    -> std::expected<std::string, EditError>;
// Removes them too.
[[nodiscard]] auto cut_actors(EditorState &state, std::span<const Guid> actors)
    -> std::expected<std::string, EditError>;
// Adds the actors in the text, as duplicate_actors() does.
[[nodiscard]] auto paste_actors(EditorState &state, std::string_view text) -> edit_result;
[[nodiscard]] auto rename_actor(EditorState &state, const Guid &actor, const std::string &name) -> edit_result;
[[nodiscard]] auto set_actor_enabled(EditorState &state, const Guid &actor, bool is_enabled) -> edit_result;
[[nodiscard]] auto set_actors_enabled(EditorState &state, std::span<const Guid> actors, bool is_enabled) -> edit_result;
// Hangs the actor on a part of another one, or on none. It stays where it is in the world.
[[nodiscard]] auto attach_actor(EditorState &state, const Guid &actor, const Guid &part) -> edit_result;
// The same with several. An actor that hangs on another one of them goes with it.
[[nodiscard]] auto attach_actors(EditorState &state, std::span<const Guid> actors, const Guid &part) -> edit_result;

// Adds a part under `parent`, or under the root, and selects it.
[[nodiscard]] auto add_part(EditorState &state, const Guid &actor, const Guid &parent, std::string_view class_name)
    -> std::expected<Guid, EditError>;
// With the parts on it. Those that the actor's class makes can't be removed, renamed or moved to another parent.
[[nodiscard]] auto remove_part(EditorState &state, const Guid &part) -> edit_result;
[[nodiscard]] auto rename_part(EditorState &state, const Guid &part, const std::string &name) -> edit_result;
[[nodiscard]] auto set_part_enabled(EditorState &state, const Guid &part, bool is_enabled) -> edit_result;
// Another part of the same actor. The part stays where it is in the world.
[[nodiscard]] auto set_part_parent(EditorState &state, const Guid &part, const Guid &parent) -> edit_result;
// Merges with the ones before it until end_merge().
[[nodiscard]] auto set_transform(EditorState &state, const Guid &part, const Transform &transform) -> edit_result;
struct PartTransform
{
    Guid part{};
    Transform transform{};
};
[[nodiscard]] auto set_transforms(EditorState &state, std::span<const PartTransform> transforms) -> edit_result;

// Adds a behavior at the end, and selects it.
[[nodiscard]] auto add_behavior(EditorState &state, const Guid &actor, std::string_view class_name) -> edit_result;
[[nodiscard]] auto remove_behavior(EditorState &state, const Guid &actor, u32 index) -> edit_result;
[[nodiscard]] auto add_component(EditorState &state, const Guid &part, std::string_view type) -> edit_result;
[[nodiscard]] auto remove_component(EditorState &state, const Guid &part, std::string_view type) -> edit_result;

// What has the field: an actor or a part, one of the actor's behaviors, or one of the part's components.
struct FieldOwner
{
    Guid object{};
    std::optional<u32> behavior;
    std::string component;
};
// The value is JSON text, see FieldValues.h. Merges like set_transform().
[[nodiscard]] auto set_field(EditorState &state, const FieldOwner &owner, std::string_view name, std::string value)
    -> edit_result;
// The field of several objects, each with a value of its own.
struct FieldChange
{
    FieldOwner owner{};
    std::string value;
};
[[nodiscard]] auto set_fields(EditorState &state, std::span<const FieldChange> changes, std::string_view name)
    -> edit_result;
// Back to the class's default.
[[nodiscard]] auto reset_field(EditorState &state, const FieldOwner &owner, std::string_view name) -> edit_result;
[[nodiscard]] auto reset_fields(EditorState &state, std::span<const FieldOwner> owners, std::string_view name)
    -> edit_result;

// Which asset the content id of the components is, see asset_kind_of(). None with an invalid GUID.
[[nodiscard]] auto set_assets(
    EditorState &state,
    std::span<const FieldOwner> owners,
    std::string_view name,
    const Guid &asset) -> edit_result;

// Whether the actor's class makes the part, or the part's class the component.
[[nodiscard]] auto is_made_by_class(const Actor &actor, const Part &part) -> bool;
[[nodiscard]] auto is_made_by_class(const Part &part, std::string_view component) -> bool;

[[nodiscard]] auto remove_selected(EditorState &state) -> edit_result;
// Shows the user why an edit was refused, or that all is well again.
auto report(EditorState &state, const edit_result &result) -> void;

// A drag or typing in a field is over: the next edit is a step of its own.
auto end_merge(EditorState &state) -> void;
// False when there is nothing to undo or redo.
auto undo(EditorState &state) -> bool;
auto redo(EditorState &state) -> bool;

}
