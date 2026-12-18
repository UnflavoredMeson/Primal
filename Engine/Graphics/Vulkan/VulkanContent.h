// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Utilities/Vector.h"
#include "VulkanHelpers.h"
#include "VulkanResources.h"

#include <expected>
#include <span>

// The content layer (the counterpart of D3D12Content.cpp): the meshes, the textures, the materials and the
// render items that the shared content pipeline hands over.
namespace primal::graphics::vulkan::content
{

//// MESHES //////////////////////////////////////////////////////////////////////////////////////
namespace submesh
{

// The index buffer of a submesh: the buffer, where the indices are in it and how wide they are.
struct IndexBufferView
{
    VkBuffer buffer{VK_NULL_HANDLE};
    u64 offset{0};
    u32 size_in_bytes{0};
    VkIndexType index_type{VK_INDEX_TYPE_UINT16};
};

// What a draw needs to know about a submesh (the counterpart of D3D12's SubmeshView).
struct View
{
    vkx::BufferRange position_buffer{}; // the positions, as a storage buffer
    vkx::BufferRange element_buffer{};  // the elements, as a storage buffer (empty for a position-only mesh)
    IndexBufferView index_buffer{};
    VkPrimitiveTopology primitive_topology{VK_PRIMITIVE_TOPOLOGY_MAX_ENUM};
    u32 elements_type{0};
    u32 resource_index{u32_invalid_id}; // the mesh buffer's id
};

// The draw's views (the counterpart of D3D12's ViewsCache).
struct ViewsCache
{
    vkx::BufferRange *const position_buffers;
    vkx::BufferRange *const element_buffers;
    IndexBufferView *const index_buffers;
    VkPrimitiveTopology *const primitive_topologies;
    u32 *const elements_types;
};

// Reads the mesh blob and makes the buffer. The gpu ids are the ids the content pipeline gets back.
auto add(const u8 *data, id::id_type *ids, u32 count) -> void;

// Frees the meshes' buffers.
auto remove(const id::id_type *ids, u32 count) -> void;

// Fills the draw's views (the gpass).
auto get_views(const id::id_type *gpu_ids, u32 id_count, const ViewsCache &cache) -> void;

}

//// TEXTURES /////////////////////////////////////////////////////////////////////////////////////
namespace texture
{

// Reads the texture blob and makes the image, the view and the heap slot.
auto add(const u8 *data) -> id::id_type;

// Frees the texture's slot, its view and its image.
auto remove(id::id_type id) -> void;

// The descriptor indices the shaders use (the counterpart of D3D12's function, with the same name and shape).
auto get_descriptor_indices(const id::id_type *texture_ids, u32 id_count, u32 *indices) -> void;

}

//// MATERIALS ///////////////////////////////////////////////////////////////////////////////////
namespace material
{

// The materials the draw needs (the counterpart of D3D12's MaterialsCache).
struct MaterialsCache
{
    const vkx::RootSignature **const root_signatures;
    MaterialType::Type *const material_types;
    const u32 **const descriptor_indices;
    u32 *const texture_count;
    const MaterialSurface **const material_surfaces;
};

// Makes the material: its textures, its descriptor indices and its shader modules.
auto add(const MaterialInitInfo &info) -> id::id_type;

// Frees the material's modules and its data.
auto remove(id::id_type id) -> void;

// Fills the cache with the materials (for the gpass).
auto get_materials(
    const id::id_type *material_ids,
    u32 material_count,
    const MaterialsCache &cache,
    u32 &descriptor_index_count) -> void;

// The material's vertex module for a vertex format. The vertex shader's variant depends on the mesh's vertex
// format, so the module is made when a render item asks for it.
auto vertex_module(id::id_type material_id, u32 elements_type) -> VkShaderModule;

// The gpass pipeline of a material for a mesh's vertex format and topology: the vertex shader of that format and the
// material's pixel shader. The depth-only pipeline: the position-only vertex shader (the variant with the key 0) and
// no pixel shader. Both are made when a render item asks for them.
[[nodiscard]] auto gpass_pipeline(id::id_type material_id, u32 elements_type, VkPrimitiveTopology topology)
    -> VkPipeline;
[[nodiscard]] auto depth_pipeline(id::id_type material_id, u32 elements_type, VkPrimitiveTopology topology)
    -> VkPipeline;

}

//// RENDER ITEMS ////////////////////////////////////////////////////////////////////////////////
namespace render_item
{

// The render items the draw needs (the counterpart of D3D12's ItemsCache).
struct ItemsCache
{
    id::id_type *const entity_ids;
    id::id_type *const submesh_gpu_ids;
    id::id_type *const material_ids;
    VkPipeline *const gpass_pipelines;
    VkPipeline *const depth_pipelines;
    u32 *const elements_types;
    VkPrimitiveTopology *const primitive_topologies;
};

// Adds the render items of an entity: its submeshes and its materials.
auto add(id::id_type entity_id, id::id_type geometry_content_id, u32 material_count, const id::id_type *material_ids)
    -> id::id_type;

// Removes the render items of an entity.
auto remove(id::id_type id) -> void;

// The render items of the frame: the LODs are chosen by the thresholds.
auto get_render_item_ids(const FrameInfo &info, utl::vector<id::id_type> &render_item_ids) -> void;

// Fills the cache with the render items (for the gpass).
auto get_items(const id::id_type *render_item_ids, u32 id_count, const ItemsCache &cache) -> void;

}

// Why a content operation failed.
enum class ContentError : u8
{
    no_such_texture,
    no_such_material,
    the_device_refused,
    the_shader_failed,
};

// Samples the texture through its slot in the bindless heap with a compute shader the caller supplies (the
// SPIR-V) and returns the sampled texel. The shader reads the texture's descriptor index from the storage buffer
// at binding 100 (t0), writes the texel to the storage buffer at binding 200 (u0) and samples with the point
// sampler at binding 300 (s0): the contract's numbers.
[[nodiscard]] PRIMAL_API auto sample_texture(id::id_type texture_id, std::span<const u8> spirv, math::v2 uv)
    -> std::expected<math::v4, ContentError>;

// The material entry the content pipeline calls. The content pipeline asserts that the id is valid, so the tests
// use this to reach the refusal path.
[[nodiscard]] PRIMAL_API auto add_material(const MaterialInitInfo &info) -> id::id_type;

// The material's descriptor index for one of its textures: the texture's slot in the bindless heap.
[[nodiscard]] PRIMAL_API auto material_descriptor_index(id::id_type material_id, u32 texture_index)
    -> std::expected<u32, ContentError>;

// Releases the content the user did not remove: the device goes with the backend.
auto shutdown() -> void;

// Creates a mesh and a texture from a blob, reads them back and compares the bytes. The unit tests link the
// engine's shared library, whose Vulkan internals are hidden, so the test calls this.
[[nodiscard]] PRIMAL_API auto content_self_test() -> bool;

}
