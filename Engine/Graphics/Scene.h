// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/CommonDefinitions.h"
#include "Common/PrimitiveTypes.h"
#include "Graphics/Renderer.h"

namespace primal::graphics::scene
{

struct Stats
{
    u32 render_items{0}; // meshes with a MeshRenderer, visible or not
    u32 visible_render_items{0};
    u32 lights{0};     // enabled lights
    u32 light_sets{0}; // sets with at least one enabled light
};

// Reads the render components for this frame: rebuilds the light sets, and makes, changes or releases the meshes'
// render items. Call it once a frame before rendering, and once more after removing entities and before destroying
// the content (geometry, materials, textures) they used.
PRIMAL_API auto prepare() -> void;
// Releases every render item prepare() made. graphics::shutdown() calls it; call it earlier to release them before
// their content goes.
PRIMAL_API auto release() -> void;
[[nodiscard]] PRIMAL_API auto stats() -> Stats;

// For render_frame(): the visible render items of the last prepare() and their LOD thresholds (distance to the
// camera of info.camera_entity). surface_index is the surface's place in the frame; each place keeps its own
// thresholds, so one surface's camera does not overwrite another's. The ids and the thresholds stay valid until the
// next prepare().
PRIMAL_API auto fill_frame_info(FrameInfo &info, u32 surface_index) -> void;

// The backend render item of an entity with a render::MeshRenderer (invalid when it has none).
[[nodiscard]] PRIMAL_API auto render_item_of(id::id_type entity) -> id::id_type;

}
