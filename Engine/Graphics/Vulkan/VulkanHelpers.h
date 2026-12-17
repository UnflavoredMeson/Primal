// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Graphics/Shaders/ShaderBindings.h"
#include "VulkanCommonHeaders.h"

#include <array>
#include <format>
#include <string>

// Counterpart of d3d12::d3dx (D3D12Helpers.h): sampler states, barriers, and "root signatures"
// (pipeline layouts) with their root descriptors.
namespace primal::graphics::vulkan::vkx
{

//// SHADER BINDINGS //////////////////////////////////////////////////////////////////////////////
// HLSL register(xN, space0) -> descriptor set 0 (root parameters, a push descriptor set), binding N + shift; the
// bindless resource heap (ResourceDescriptorHeap[]) is set 1. The contract and the values: Graphics/Shaders/
// ShaderBindings.h, which the DXC arguments use too.
using shader_bindings::cbv_binding_shift;
using shader_bindings::resource_heap_set;
using shader_bindings::root_descriptor_set;
using shader_bindings::sampler_binding_shift;
using shader_bindings::srv_binding_shift;
using shader_bindings::uav_binding_shift;

// Push descriptors are core in Vulkan 1.4; on 1.3 devices they come from VK_KHR_push_descriptor.
// Every set-0 binding counts against maxPushDescriptors (spec minimum: 32).
constexpr u32 max_root_parameters{32};

//// SAMPLERS /////////////////////////////////////////////////////////////////////////////////////
// The D3D12 static samplers (d3dx::sampler_state). They're immutable samplers in Vulkan, created
// once by core (core::static_sampler()).
struct StaticSampler
{
    enum Type : u32
    {
        point,
        linear,
        anisotropic,

        count
    };
};

[[nodiscard]] constexpr auto sampler_info(StaticSampler::Type type) -> VkSamplerCreateInfo
{
    const bool point{type == StaticSampler::point};
    VkSamplerCreateInfo info{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.magFilter = point ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    info.minFilter = info.magFilter;
    info.mipmapMode = point ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
    info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.mipLodBias = 0.f;
    info.anisotropyEnable = type == StaticSampler::anisotropic ? VK_TRUE : VK_FALSE;
    info.maxAnisotropy = type == StaticSampler::anisotropic ? 16.f : 1.f;
    info.compareEnable = VK_FALSE;
    info.compareOp = VK_COMPARE_OP_NEVER;
    info.minLod = 0.f;
    info.maxLod = VK_LOD_CLAMP_NONE; // D3D12_FLOAT32_MAX
    info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    info.unnormalizedCoordinates = VK_FALSE;
    return info;
}

//// BUFFER RANGE /////////////////////////////////////////////////////////////////////////////////
// What a D3D12_GPU_VIRTUAL_ADDRESS is used for in the D3D12 backend: a buffer (or a part of one)
// bound as a root CBV/SRV/UAV. Vulkan descriptors take the buffer, an offset and a size.
struct BufferRange
{
    VkBuffer buffer{VK_NULL_HANDLE};
    u64 offset{0};
    u64 size{VK_WHOLE_SIZE};

    [[nodiscard]] constexpr auto is_valid() const -> bool
    {
        return buffer != VK_NULL_HANDLE;
    }
};

//// BARRIERS /////////////////////////////////////////////////////////////////////////////////////
// The Vulkan counterpart of a D3D12 resource state: where (stage) and how (access) a resource is
// used, plus the image layout. Transitions go from one state to another (vulkan_barrier).
struct ResourceState
{
    VkPipelineStageFlags2 stage{VK_PIPELINE_STAGE_2_NONE};
    VkAccessFlags2 access{VK_ACCESS_2_NONE};
    VkImageLayout layout{VK_IMAGE_LAYOUT_UNDEFINED}; // ignored for buffers
};

// NOTE: shader reads use VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL (Vulkan 1.3), which is valid for color and
//       depth images alike, so descriptors in the resource heap don't depend on the image's aspect.
constexpr struct
{
    // Previous contents aren't needed (the D3D12 equivalent is a discard or a full overwrite).
    const ResourceState undefined{
        .stage = VK_PIPELINE_STAGE_2_NONE,
        .access = VK_ACCESS_2_NONE,
        .layout = VK_IMAGE_LAYOUT_UNDEFINED};
    const ResourceState render_target{
        .stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .access = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const ResourceState depth_write{
        .stage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL};
    // Depth test without writes, and sampling in the same pass (D3D12_RESOURCE_STATE_DEPTH_READ | *_SHADER_RESOURCE).
    // READ_ONLY_OPTIMAL (not DEPTH_READ_ONLY_OPTIMAL): it's valid for a read-only depth attachment too, and it's the
    // layout the depth buffer's SRV descriptor is written with.
    const ResourceState depth_read{
        .stage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT |
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .layout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL};
    const ResourceState pixel_shader_resource{
        .stage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .access = VK_ACCESS_2_SHADER_READ_BIT,
        .layout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL};
    const ResourceState non_pixel_shader_resource{
        .stage = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .access = VK_ACCESS_2_SHADER_READ_BIT,
        .layout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL};
    const ResourceState all_shader_resource{
        .stage = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .access = VK_ACCESS_2_SHADER_READ_BIT,
        .layout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL};
    const ResourceState unordered_access{
        .stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
        .layout = VK_IMAGE_LAYOUT_GENERAL};
    const ResourceState indirect_argument{
        .stage = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
        .access = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT,
        .layout = VK_IMAGE_LAYOUT_UNDEFINED};
    const ResourceState copy_source{
        .stage = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
        .access = VK_ACCESS_2_TRANSFER_READ_BIT,
        .layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
    const ResourceState copy_dest{
        .stage = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
        .access = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
    // Swapchain images. The present waits on the frame's render finished semaphore, which the submit
    // signals after all commands, so nothing needs to be made available to a later stage.
    const ResourceState present{
        .stage = VK_PIPELINE_STAGE_2_NONE,
        .access = VK_ACCESS_2_NONE,
        .layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
} resource_states;

// Collects image/buffer barriers and records them with one vkCmdPipelineBarrier2
// (counterpart of d3dx::D3D12ResourceBarrier).
class VulkanBarrier
{
  public:
    constexpr static u32 max_barriers{64};

    // Transitions an image (or some of its mips) from one state to another.
    auto add(
        VkImage image,
        VkImageAspectFlags aspect,
        const ResourceState &before,
        const ResourceState &after,
        u32 base_mip = 0,
        u32 mip_count = VK_REMAINING_MIP_LEVELS) -> void;

    // Makes writes to a buffer visible to a later use (D3D12 UAV barrier / state transition).
    auto add(
        VkBuffer buffer,
        const ResourceState &before,
        const ResourceState &after,
        u64 offset = 0,
        u64 size = VK_WHOLE_SIZE) -> void;

    auto apply(VkCommandBuffer cmd) -> void;

  private:
    VkImageMemoryBarrier2 _image_barriers[max_barriers]{};
    VkBufferMemoryBarrier2 _buffer_barriers[max_barriers]{};
    u32 _image_count{0};
    u32 _buffer_count{0};
};

auto transition_image(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageAspectFlags aspect,
    const ResourceState &before,
    const ResourceState &after,
    u32 base_mip = 0,
    u32 mip_count = VK_REMAINING_MIP_LEVELS) -> void;

//// ROOT SIGNATURES //////////////////////////////////////////////////////////////////////////////
// A D3D12 root parameter as a set-0 binding. Root CBVs/SRVs/UAVs become push descriptors (set per
// draw/dispatch with root_descriptors, like SetGraphicsRoot*View), and static samplers become
// immutable samplers.
// NOTE: root constants don't exist here. The shaders declare them as ConstantBuffer<T> (b1), which
//       DXC compiles to a uniform buffer, so they're written to the frame's constant buffer and bound
//       as a root CBV. (Push constants would need [[vk::push_constant]] in the shaders.)
struct RootParameter
{
    VkDescriptorType type{VK_DESCRIPTOR_TYPE_MAX_ENUM};
    u32 binding{u32_invalid_id};
    VkShaderStageFlags stages{VK_SHADER_STAGE_ALL};
    StaticSampler::Type sampler_type{StaticSampler::count}; // VK_DESCRIPTOR_TYPE_SAMPLER only

    // ConstantBuffer<T> : register(bN)
    [[nodiscard]] constexpr static auto cbv(u32 shader_register, VkShaderStageFlags visibility = VK_SHADER_STAGE_ALL)
        -> RootParameter
    {
        return {
            .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .binding = cbv_binding_shift + shader_register,
            .stages = visibility};
    }

    // StructuredBuffer<T> : register(tN). (Texture SRVs come from the resource heap, not root parameters.)
    [[nodiscard]] constexpr static auto srv(u32 shader_register, VkShaderStageFlags visibility = VK_SHADER_STAGE_ALL)
        -> RootParameter
    {
        return {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .binding = srv_binding_shift + shader_register,
            .stages = visibility};
    }

    // RWStructuredBuffer<T> : register(uN)
    [[nodiscard]] constexpr static auto uav(u32 shader_register, VkShaderStageFlags visibility = VK_SHADER_STAGE_ALL)
        -> RootParameter
    {
        return {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .binding = uav_binding_shift + shader_register,
            .stages = visibility};
    }

    // SamplerState : register(sN), a D3D12 static sampler.
    [[nodiscard]] constexpr static auto sampler(
        StaticSampler::Type sampler_kind,
        u32 shader_register,
        VkShaderStageFlags visibility = VK_SHADER_STAGE_ALL) -> RootParameter
    {
        return {
            .type = VK_DESCRIPTOR_TYPE_SAMPLER,
            .binding = sampler_binding_shift + shader_register,
            .stages = visibility,
            .sampler_type = sampler_kind};
    }
};

// Counterpart of ID3D12RootSignature: a pipeline layout with the root parameters in set 0 (push
// descriptors) and the resource heap in set 1.
struct RootSignature
{
    VkPipelineLayout layout{VK_NULL_HANDLE};
    VkDescriptorSetLayout root_set_layout{VK_NULL_HANDLE};

    [[nodiscard]] constexpr auto is_valid() const -> bool
    {
        return layout != VK_NULL_HANDLE;
    }
};

[[nodiscard]] auto create_root_signature(const RootParameter *parameters, u32 count, const char *name) -> RootSignature;

// Deferred release of the pipeline layout and its set-0 layout.
auto release(const RootSignature &signature) -> void;

// Records the root CBVs/SRVs/UAVs for the next draws/dispatches with one vkCmdPushDescriptorSetKHR
// (counterpart of SetGraphicsRoot*View / SetComputeRoot*View). Bindings that aren't set keep the
// values pushed before for the same pipeline layout.
class RootDescriptors
{
  public:
    auto cbv(u32 shader_register, const BufferRange &range) -> void
    {
        add(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, cbv_binding_shift + shader_register, range);
    }

    auto srv(u32 shader_register, const BufferRange &range) -> void
    {
        add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, srv_binding_shift + shader_register, range);
    }

    auto uav(u32 shader_register, const BufferRange &range) -> void
    {
        add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, uav_binding_shift + shader_register, range);
    }

    auto push(VkCommandBuffer cmd, VkPipelineBindPoint bind_point, const RootSignature &signature) -> void;

  private:
    auto add(VkDescriptorType type, u32 binding, const BufferRange &range) -> void;

    VkWriteDescriptorSet _writes[max_root_parameters]{};
    VkDescriptorBufferInfo _buffers[max_root_parameters]{};
    u32 _count{0};
};

// Binds the resource heap (set 1) for a pipeline layout (counterpart of SetDescriptorHeaps). Needed
// once per command buffer and bind point, as long as the next layouts are compatible with set 1.
auto bind_resource_heap(VkCommandBuffer cmd, VkPipelineBindPoint bind_point, const RootSignature &signature) -> void;

// The set-0 parameters of the opaque material (the counterpart of D3D12's gpass::OpaqueRootParameter). The
// enum is the index in the parameter list, not the shader register: the registers are the numbers the binding
// contract gives them (Graphics/Shaders/ShaderBindings.h).
struct OpaqueRootParameter
{
    enum Parameter : u32
    {
        global_shader_data,
        per_object_data,
        position_buffer,
        element_buffer,
        material_data,
        directional_lights,
        cullable_lights,
        light_grid,
        light_index_list,

        count
    };
};

// The nine root parameters and the three static samplers.
constexpr u32 opaque_parameter_count{OpaqueRootParameter::count + 3};

// The set-0 parameters of the opaque material, in the order of OpaqueRootParameter (the samplers come last).
[[nodiscard]] auto opaque_root_parameters(ShaderFlags::Flags flags)
    -> std::array<RootParameter, opaque_parameter_count>;

// The set-0 layout and the pipeline layout of a material type, cached per type and shader flags (the
// counterpart of D3D12's root signature cache). Null when the layout could not be made.
[[nodiscard]] auto root_signature(MaterialType::Type type, ShaderFlags::Flags flags) -> const RootSignature *;

// Releases the cached layouts (the backend's shutdown).
auto release_root_signatures() -> void;

//// PIPELINES //////////////////////////////////////////////////////////////////////////////////
// Entry point of every SPIR-V module: ShaderCompilation.cpp compiles with -fspv-entrypoint-name=main,
// because compiled shaders (content::compiled_shader) don't store the HLSL function name.
constexpr const char *spirv_entry_point{"main"};

// SPIR-V code of one shader stage (counterpart of D3D12_SHADER_BYTECODE, plus the entry point name).
struct ShaderBytecode
{
    const u32 *code{nullptr};
    u64 size{0}; // in bytes
    const char *entry_point{spirv_entry_point};

    [[nodiscard]] constexpr auto is_valid() const -> bool
    {
        return code && size;
    }
};

// Rasterizer, depth and blend presets with the same names and values as d3dx::rasterizer_state,
// depth_state and blend_state.
// NOTE: front faces are counter-clockwise like in the D3D12 presets (FrontCounterClockwise = 1).
//       That holds because every pass uses a negative viewport height (vkx::set_viewport()), which
//       makes clip space y point up and the framebuffer winding match D3D12's.
[[nodiscard]] constexpr auto rasterizer_desc(VkPolygonMode fill_mode, VkCullModeFlags cull_mode)
    -> VkPipelineRasterizationStateCreateInfo
{
    VkPipelineRasterizationStateCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    info.depthClampEnable = VK_FALSE; // DepthClipEnable = 1
    info.rasterizerDiscardEnable = VK_FALSE;
    info.polygonMode = fill_mode;
    info.cullMode = cull_mode;
    info.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    info.depthBiasEnable = VK_FALSE;
    info.lineWidth = 1.f;
    return info;
}

constexpr struct
{
    const VkPipelineRasterizationStateCreateInfo no_cull{rasterizer_desc(VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE)};
    const VkPipelineRasterizationStateCreateInfo backface_cull{
        rasterizer_desc(VK_POLYGON_MODE_FILL, VK_CULL_MODE_BACK_BIT)};
    const VkPipelineRasterizationStateCreateInfo frontface_cull{
        rasterizer_desc(VK_POLYGON_MODE_FILL, VK_CULL_MODE_FRONT_BIT)};
    // Needs the fillModeNonSolid device feature (not required yet).
    const VkPipelineRasterizationStateCreateInfo wireframe{rasterizer_desc(VK_POLYGON_MODE_LINE, VK_CULL_MODE_NONE)};
} rasterizer_state;

[[nodiscard]] constexpr auto depth_desc(bool enable, bool write, VkCompareOp compare)
    -> VkPipelineDepthStencilStateCreateInfo
{
    VkPipelineDepthStencilStateCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    info.depthTestEnable = enable ? VK_TRUE : VK_FALSE;
    info.depthWriteEnable = write ? VK_TRUE : VK_FALSE;
    info.depthCompareOp = compare;
    info.depthBoundsTestEnable = VK_FALSE;
    info.stencilTestEnable = VK_FALSE;
    info.minDepthBounds = 0.f;
    info.maxDepthBounds = 1.f;
    return info;
}

constexpr struct
{
    const VkPipelineDepthStencilStateCreateInfo disabled{depth_desc(false, false, VK_COMPARE_OP_LESS_OR_EQUAL)};
    const VkPipelineDepthStencilStateCreateInfo enabled{depth_desc(true, true, VK_COMPARE_OP_LESS_OR_EQUAL)};
    const VkPipelineDepthStencilStateCreateInfo enabled_readonly{depth_desc(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)};
    const VkPipelineDepthStencilStateCreateInfo reversed{depth_desc(true, true, VK_COMPARE_OP_GREATER_OR_EQUAL)};
    const VkPipelineDepthStencilStateCreateInfo reversed_readonly{
        depth_desc(true, false, VK_COMPARE_OP_GREATER_OR_EQUAL)};
} depth_state;

[[nodiscard]] constexpr auto blend_desc(bool enable, VkBlendFactor src, VkBlendFactor dst)
    -> VkPipelineColorBlendAttachmentState
{
    VkPipelineColorBlendAttachmentState state{};
    state.blendEnable = enable ? VK_TRUE : VK_FALSE;
    state.srcColorBlendFactor = src;
    state.dstColorBlendFactor = dst;
    state.colorBlendOp = VK_BLEND_OP_ADD;
    state.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    state.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    state.alphaBlendOp = VK_BLEND_OP_ADD;
    state.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    return state;
}

// One state for all color attachments (D3D12's IndependentBlendEnable = 0).
constexpr struct
{
    const VkPipelineColorBlendAttachmentState disabled{
        blend_desc(false, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA)};
    const VkPipelineColorBlendAttachmentState alpha_blend{
        blend_desc(true, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA)};
    const VkPipelineColorBlendAttachmentState additive{blend_desc(true, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE)};
    const VkPipelineColorBlendAttachmentState premultiplied{
        blend_desc(true, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA)};
} blend_state;

// Counterpart of the D3D12 pipeline state stream for graphics PSOs. Viewport and scissor are dynamic
// state (RSSetViewports / RSSetScissorRects); render target formats are given up front (dynamic rendering).
// A shader module from the SPIR-V byte code (the entry point is "main", see spirv_entry_point). The caller
// destroys it.
[[nodiscard]] auto create_shader_module(VkDevice device, const ShaderBytecode &shader) -> VkShaderModule;

struct GraphicsPipelineDesc
{
    constexpr static u32 max_render_targets{8};

    VkPipelineLayout layout{VK_NULL_HANDLE};
    ShaderBytecode vs{};
    ShaderBytecode ps{};
    VkPrimitiveTopology topology{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineRasterizationStateCreateInfo rasterizer{rasterizer_state.no_cull};
    VkPipelineDepthStencilStateCreateInfo depth_stencil{depth_state.disabled};
    VkPipelineColorBlendAttachmentState blend{blend_state.disabled};
    VkFormat render_target_formats[max_render_targets]{};
    u32 render_target_count{0};
    VkFormat depth_format{VK_FORMAT_UNDEFINED};
    VkSampleCountFlagBits samples{VK_SAMPLE_COUNT_1_BIT};
};

[[nodiscard]] auto create_graphics_pipeline(const GraphicsPipelineDesc &desc, const char *name) -> VkPipeline;

[[nodiscard]] auto create_compute_pipeline(VkPipelineLayout layout, const ShaderBytecode &cs, const char *name)
    -> VkPipeline;

// D3D12-style viewport: (0, 0) is the top-left corner and clip space y points up. Done with a
// negative viewport height (core since Vulkan 1.1), so the HLSL shaders and the D3D12 projection
// matrices work unchanged. Also sets the scissor to the same rectangle.
auto set_viewport(VkCommandBuffer cmd, u32 width, u32 height) -> void;

//// MISC ///////////////////////////////////////////////////////////////////////////////////////
// The Vulkan object type of a handle: the validation layer's names need it.
constexpr auto object_type(VkBuffer) -> VkObjectType
{
    return VK_OBJECT_TYPE_BUFFER;
}
constexpr auto object_type(VkImage) -> VkObjectType
{
    return VK_OBJECT_TYPE_IMAGE;
}
constexpr auto object_type(VkImageView) -> VkObjectType
{
    return VK_OBJECT_TYPE_IMAGE_VIEW;
}
constexpr auto object_type(VkSampler) -> VkObjectType
{
    return VK_OBJECT_TYPE_SAMPLER;
}
constexpr auto object_type(VkDescriptorSet) -> VkObjectType
{
    return VK_OBJECT_TYPE_DESCRIPTOR_SET;
}
constexpr auto object_type(VkDescriptorSetLayout) -> VkObjectType
{
    return VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT;
}
constexpr auto object_type(VkDescriptorPool) -> VkObjectType
{
    return VK_OBJECT_TYPE_DESCRIPTOR_POOL;
}
constexpr auto object_type(VkCommandPool) -> VkObjectType
{
    return VK_OBJECT_TYPE_COMMAND_POOL;
}
constexpr auto object_type(VkPipeline) -> VkObjectType
{
    return VK_OBJECT_TYPE_PIPELINE;
}
constexpr auto object_type(VkPipelineLayout) -> VkObjectType
{
    return VK_OBJECT_TYPE_PIPELINE_LAYOUT;
}
constexpr auto object_type(VkCommandBuffer) -> VkObjectType
{
    return VK_OBJECT_TYPE_COMMAND_BUFFER;
}
constexpr auto object_type(VkSemaphore) -> VkObjectType
{
    return VK_OBJECT_TYPE_SEMAPHORE;
}

// Names an object, so the validation layer's messages say what they are about. Nothing happens without the debug
// utils extension.
auto set_object_name(VkObjectType type, u64 object, const char *const name) -> void;

template <typename Handle>
auto set_name(const Handle handle, const char *const name) -> void
{
    set_object_name(object_type(handle), reinterpret_cast<u64>(handle), name);
}

// The same, with the object's size in the name.
template <typename Handle>
auto set_name(const Handle handle, const char *const prefix, const u64 size) -> void
{
    set_name(handle, std::format("{} - {}", prefix, size).c_str());
}

// A texture format: the Vulkan format for a DXGI_FORMAT value (texture assets store DXGI formats) and its
// texel block size, needed to describe buffer -> image copies.
struct FormatInfo
{
    VkFormat format{VK_FORMAT_UNDEFINED};
    u32 block_width{1}; // texels per block (4 for BC formats)
    u32 block_height{1};
    u32 block_size{0}; // bytes per block (per texel for uncompressed formats)

    [[nodiscard]] constexpr auto is_valid() const -> bool
    {
        return format != VK_FORMAT_UNDEFINED;
    }
};

// VK_FORMAT_UNDEFINED for DXGI formats that aren't in the table yet.
[[nodiscard]] auto dxgi_format_info(u32 dxgi_format) -> FormatInfo;

////////////////////////////////////////////////////////////////////////////////////
[[nodiscard]] constexpr auto aspect_flags(VkFormat format) -> VkImageAspectFlags
{
    switch (format)
    {
        case VK_FORMAT_D16_UNORM:
        case VK_FORMAT_X8_D24_UNORM_PACK32:
        case VK_FORMAT_D32_SFLOAT: return VK_IMAGE_ASPECT_DEPTH_BIT;
        case VK_FORMAT_D16_UNORM_S8_UINT:
        case VK_FORMAT_D24_UNORM_S8_UINT:
        case VK_FORMAT_D32_SFLOAT_S8_UINT: return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        case VK_FORMAT_S8_UINT: return VK_IMAGE_ASPECT_STENCIL_BIT;
        default: return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

}
