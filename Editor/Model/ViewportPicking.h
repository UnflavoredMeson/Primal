// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/Id.h"
#include "EditorCamera.h"
#include "Guid.h"
#include "Scene.h"
#include "Selection.h"
#include "ShownMesh.h"
#include "Utilities/MathTypes.h"
#include "ViewportState.h"

#include <optional>
#include <vector>

// Selecting with a click in a view. The renderer knows which mesh is under a pixel, and answers some frames later.
// Lights, cameras and parts without a mesh are lines over the picture, which are found here.
namespace primal::editor::model
{

struct EditorState;
class SceneView;

// The part whose symbol is under the point, or a few pixels beside it. `size` is the view's; both in pixels.
[[nodiscard]] auto marker_at(
    const Scene &scene,
    const EditorCamera &camera,
    const shown_meshes &meshes,
    math::v2 position,
    math::v2 size) -> std::optional<Guid>;

// What has a symbol is selected at once: it is drawn over the meshes. Otherwise the click waits in
// ViewportState::pick for the app, which asks the renderer.
auto click_view(EditorState &state, const ViewPick &pick) -> void;
// The renderer's answer: the entity whose mesh was there, or an invalid id for none. An entity that is gone since the
// click changes nothing.
auto answer_pick(EditorState &state, const SceneView &view, const ViewPick &pick, id::id_type entity) -> void;

// The parts that the outline goes around: those of the selected actors, or the selected part. What hangs on them isn't
// selected.
[[nodiscard]] auto selected_parts(const Scene &scene, const Selection &selection) -> std::vector<Guid>;

}
