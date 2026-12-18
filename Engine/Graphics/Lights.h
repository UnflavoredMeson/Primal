// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported from Arash Khatami's Direct3D12/D3D12Light.h (moved from Direct3D12/D3D12Light.h); shared by both backends.
// The light sets are rebuilt each frame from the light components instead of being kept as objects.
#pragma once

#include "Common/CommonDefinitions.h"
#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "Utilities/MathTypes.h"

namespace primal::graphics::hlsl
{
struct AmbientLightParameters;
}

namespace primal::graphics::light
{

// The backend's shader descriptor indices of textures, in the order of the ids (the ambient light's cube maps and its
// BRDF lookup table).
using texture_indices_function = auto (*)(const id::id_type *texture_ids, u32 id_count, u32 *indices) -> void;

// The backend calls initialize() and shutdown() (from its light module).
[[nodiscard]] PRIMAL_API auto initialize(texture_indices_function get_texture_descriptor_indices) -> bool;
PRIMAL_API auto shutdown() -> void;

// Rebuilds every light set from the light components (render::DirectionalLight, PointLight, SpotLight, AmbientLight;
// enabled ones only), with their entities' world transforms. Once a frame, before the surfaces render. A light set
// exists while a light names it; the queries below see an empty set for any other key.
PRIMAL_API auto rebuild() -> void;

[[nodiscard]] PRIMAL_API auto ambient_light(u64 light_set_key) -> hlsl::AmbientLightParameters;
[[nodiscard]] PRIMAL_API auto non_cullable_light_count(u64 light_set_key) -> u32;
[[nodiscard]] PRIMAL_API auto cullable_light_count(u64 light_set_key) -> u32;
// This frame's enabled lights in every set, and the sets that have any (statistics).
[[nodiscard]] PRIMAL_API auto light_count() -> u32;
[[nodiscard]] PRIMAL_API auto light_set_count() -> u32;

// The tiled culling's sizes, shared by both backends so they cannot drift apart.
// The tile count of a surface: its size rounded up to the tile size, in tiles (both axes). The tile size is the light
// culling module's (CommonConstants.hlsli).
[[nodiscard]] PRIMAL_API auto tile_count(u32 width, u32 height) -> math::u32v2;
// The light grid's size in bytes: one uint2 per tile (the tile's start offset in the index list and its light counts).
[[nodiscard]] PRIMAL_API auto light_grid_bytes(math::u32v2 tiles) -> u32;
// The light index list's size in bytes: the light indices of the tiles, MaxAverageLightsPerTile per tile.
[[nodiscard]] PRIMAL_API auto index_list_bytes(math::u32v2 tiles) -> u32;

// The GPU copies of a light set for one frame in flight. A backend derives its buffer class from this, owns the
// buffers, and calls update() once a frame on the copy of that frame's index.
// The class is exported (a test derives from it): it has no data members, so no C4251.
class PRIMAL_API LightBuffers
{
  public:
    // Copies the light set's shader data of this frame (after rebuild()) into the buffers, growing them as needed.
    auto update(u64 light_set_key) -> void;

  protected:
    enum Type : u32
    {
        non_cullable_light,
        cullable_light,
        culling_info,
        bounding_spheres,

        count
    };

    LightBuffers() = default;
    virtual ~LightBuffers() = default;
    DISABLE_COPY_AND_MOVE(LightBuffers);

    // The buffer's size in bytes (0 before the first resize()).
    [[nodiscard]] virtual auto size(Type type) const -> u32 = 0;
    // Makes the buffer at least `size` bytes, mapped for CPU writes; keeps it when it's large enough already.
    virtual auto resize(Type type, u32 size) -> void = 0;
    // Where the CPU writes the buffer's contents (valid after resize()).
    [[nodiscard]] virtual auto cpu_address(Type type) const -> u8 * = 0;
};

}
