// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "VulkanHelpers.h"
#include "VulkanResources.h"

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

// Releases the content the user did not remove: the device goes with the backend.
auto shutdown() -> void;

// Creates a mesh and a texture from a blob, reads them back and compares the bytes. The unit tests link the
// engine's shared library, whose Vulkan internals are hidden, so the test calls this.
[[nodiscard]] PRIMAL_API auto content_self_test() -> bool;

}
