// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/CommonDefinitions.h"
#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"
#include "Utilities/Vector.h"

#include <functional>
#include <span>

// Which mesh is under a pixel (graphics::request_pick()), and an outline around chosen meshes (SurfaceFrame::outline).
namespace primal::graphics
{

// The entity whose mesh is under the pixel, invalid when there is none. It may have been removed since.
using pick_callback = std::function<void(id::id_type entity)>;

// A line around the entities' meshes, as one shape. What stands in front of them doesn't hide it. Entities without a
// visible mesh change nothing.
struct Outline
{
    std::span<const id::id_type> entities; // must stay valid until render_frame() returns
    math::v4 color{};                      // linear, with alpha
};

// For the backends: the places in `item_entities` (the entity of each render item) of the outline's entities.
PRIMAL_API auto find_outlined_items(
    std::span<const id::id_type> item_entities,
    std::span<const id::id_type> outlined,
    utl::vector<u32> &items) -> void;

}
