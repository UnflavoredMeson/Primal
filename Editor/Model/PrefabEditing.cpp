// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "PrefabEditing.h"

#include "GizmoDrag.h"
#include "NewActor.h"
#include "PathText.h"
#include "PrefabEdits.h"
#include "PrefabInstances.h"

#include <expected>
#include <string>
#include <utility>

namespace primal::editor::model
{
namespace
{

// What is open and what waits take each other's place.
auto swap_scenes(EditorState &state, Project &project, PrefabSession &session) -> void
{
    std::swap(project.scenes, session.scenes);
    std::swap(project.active_scene, session.active_scene);
    std::swap(state.history, session.history);
    std::swap(state.saved_version, session.saved_version);
    std::swap(state.selection, session.selection);
}

// Drags, typing and renaming belong to the scene that goes away.
auto end_input(EditorState &state) -> void
{
    end_gizmo_drag(state);
    end_merge(state);
    state.outliner = {};
}

auto reset_camera(EditorState &state, const EditorCamera &camera) -> void
{
    const f32 fly_speed{state.camera.fly_speed}; // a setting of the user, not of the scene
    state.camera = camera;
    state.camera.set_fly_speed(fly_speed);
}

}

auto open_prefab(EditorState &state, const Guid &prefab) -> edit_result
{
    if (state.prefab_session)
    {
        return std::unexpected{EditError::in_prefab};
    }
    const Prefab *const found{state.project ? find_prefab(state.project->prefabs, prefab) : nullptr};
    if (!state.project || found == nullptr)
    {
        return std::unexpected{EditError::prefab_missing};
    }
    end_input(state);
    Actor light{make_actor_of_part("actor::DirectionalLightPart")};
    light.parts.front().transform = make_scene({}).actors.front().parts.front().transform;
    PrefabSession session{
        .prefab = prefab,
        .light = std::move(light),
        .scenes =
            {{.path = to_utf8(
                  prefab_file(*state.project, found->name).lexically_relative(state.project->file.parent_path())),
              .scene = {.name = found->name, .actors = {found->actor}}}},
        .selection = select_actor(found->actor.guid),
        .camera = state.camera};
    swap_scenes(state, *state.project, session);
    reset_camera(state, {});
    state.prefab_session = std::move(session);
    return {};
}

auto save_opened_prefab(EditorState &state) -> bool
{
    if (!state.project || !state.prefab_session)
    {
        return false;
    }
    end_merge(state);
    Prefab prefab{.guid = state.prefab_session->prefab, .actor = state.project->scenes.front().scene.actors.front()};
    // The project's instances change, not the scene that the prefab is edited in.
    swap_scenes(state, *state.project, *state.prefab_session);
    const edit_result saved{update_prefab(state, std::move(prefab))};
    swap_scenes(state, *state.project, *state.prefab_session);
    if (!saved)
    {
        state.problem = to_message(saved.error());
        return false;
    }
    state.saved_version = state.history.version();
    state.problem.clear();
    return true;
}

auto close_prefab(EditorState &state) -> void
{
    if (!state.project || !state.prefab_session)
    {
        return;
    }
    end_input(state);
    PrefabSession session{*std::move(state.prefab_session)};
    state.prefab_session.reset();
    swap_scenes(state, *state.project, session);
    reset_camera(state, session.camera);
}

auto opened_prefab(const EditorState &state) -> const Prefab *
{
    return state.project && state.prefab_session ? find_prefab(state.project->prefabs, state.prefab_session->prefab)
                                                 : nullptr;
}

auto is_prefab_modified(const EditorState &state) -> bool
{
    return state.prefab_session.has_value() && state.history.version() != state.saved_version;
}

auto scene_to_show(const EditorState &state, Scene &storage) -> const Scene *
{
    const Scene *const scene{active_scene(state)};
    if (scene == nullptr || !state.prefab_session)
    {
        return scene;
    }
    storage = *scene;
    storage.actors.push_back(state.prefab_session->light);
    return &storage;
}

}
