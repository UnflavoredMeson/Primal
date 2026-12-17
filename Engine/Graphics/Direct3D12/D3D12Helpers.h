// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"

namespace primal::graphics::d3d12::d3dx
{

constexpr struct
{
    const D3D12_HEAP_PROPERTIES default_heap{
        .Type = D3D12_HEAP_TYPE_DEFAULT,
        .CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
        .MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN,
        .CreationNodeMask = 0,
        .VisibleNodeMask = 0};

    const D3D12_HEAP_PROPERTIES upload_heap{
        .Type = D3D12_HEAP_TYPE_UPLOAD,
        .CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
        .MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN,
        .CreationNodeMask = 0,
        .VisibleNodeMask = 0};
} heap_properties;

constexpr struct
{
    const D3D12_RASTERIZER_DESC no_cull{
        .FillMode = D3D12_FILL_MODE_SOLID,
        .CullMode = D3D12_CULL_MODE_NONE,
        .FrontCounterClockwise = 1,
        .DepthBias = 0,
        .DepthBiasClamp = 0,
        .SlopeScaledDepthBias = 0,
        .DepthClipEnable = 1,
        .MultisampleEnable = 0,
        .AntialiasedLineEnable = 0,
        .ForcedSampleCount = 0,
        .ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF,
    };

    const D3D12_RASTERIZER_DESC backface_cull{
        .FillMode = D3D12_FILL_MODE_SOLID,
        .CullMode = D3D12_CULL_MODE_BACK,
        .FrontCounterClockwise = 1,
        .DepthBias = 0,
        .DepthBiasClamp = 0,
        .SlopeScaledDepthBias = 0,
        .DepthClipEnable = 1,
        .MultisampleEnable = 0,
        .AntialiasedLineEnable = 0,
        .ForcedSampleCount = 0,
        .ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF,
    };

    const D3D12_RASTERIZER_DESC frontface_cull{
        .FillMode = D3D12_FILL_MODE_SOLID,
        .CullMode = D3D12_CULL_MODE_FRONT,
        .FrontCounterClockwise = 1,
        .DepthBias = 0,
        .DepthBiasClamp = 0,
        .SlopeScaledDepthBias = 0,
        .DepthClipEnable = 1,
        .MultisampleEnable = 0,
        .AntialiasedLineEnable = 0,
        .ForcedSampleCount = 0,
        .ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF,
    };

    const D3D12_RASTERIZER_DESC wireframe{
        .FillMode = D3D12_FILL_MODE_WIREFRAME,
        .CullMode = D3D12_CULL_MODE_NONE,
        .FrontCounterClockwise = 1,
        .DepthBias = 0,
        .DepthBiasClamp = 0,
        .SlopeScaledDepthBias = 0,
        .DepthClipEnable = 1,
        .MultisampleEnable = 0,
        .AntialiasedLineEnable = 0,
        .ForcedSampleCount = 0,
        .ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF,
    };
} rasterizer_state;

constexpr struct
{
    const D3D12_DEPTH_STENCIL_DESC1 disabled{
        .DepthEnable = 0,
        .DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO,
        .DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL,
        .StencilEnable = 0,
        .StencilReadMask = 0,
        .StencilWriteMask = 0,
        .FrontFace = {},
        .BackFace = {},
        .DepthBoundsTestEnable = 0};

    const D3D12_DEPTH_STENCIL_DESC1 enabled{
        .DepthEnable = 1,
        .DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL,
        .DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL,
        .StencilEnable = 0,
        .StencilReadMask = 0,
        .StencilWriteMask = 0,
        .FrontFace = {},
        .BackFace = {},
        .DepthBoundsTestEnable = 0};

    const D3D12_DEPTH_STENCIL_DESC1 enabled_readonly{
        .DepthEnable = 1,
        .DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO,
        .DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL,
        .StencilEnable = 0,
        .StencilReadMask = 0,
        .StencilWriteMask = 0,
        .FrontFace = {},
        .BackFace = {},
        .DepthBoundsTestEnable = 0};

    const D3D12_DEPTH_STENCIL_DESC1 reversed{
        .DepthEnable = 1,
        .DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL,
        .DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL,
        .StencilEnable = 0,
        .StencilReadMask = 0,
        .StencilWriteMask = 0,
        .FrontFace = {},
        .BackFace = {},
        .DepthBoundsTestEnable = 0};

    const D3D12_DEPTH_STENCIL_DESC1 reversed_readonly{
        .DepthEnable = 1,
        .DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO,
        .DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL,
        .StencilEnable = 0,
        .StencilReadMask = 0,
        .StencilWriteMask = 0,
        .FrontFace = {},
        .BackFace = {},
        .DepthBoundsTestEnable = 0};
} depth_state;

constexpr struct
{
    const D3D12_BLEND_DESC disabled{
        .AlphaToCoverageEnable = 0,
        .IndependentBlendEnable = 0,
        .RenderTarget = {
            {.BlendEnable = 0,
             .LogicOpEnable = 0,
             .SrcBlend = D3D12_BLEND_SRC_ALPHA,
             .DestBlend = D3D12_BLEND_INV_SRC_ALPHA,
             .BlendOp = D3D12_BLEND_OP_ADD,
             .SrcBlendAlpha = D3D12_BLEND_ONE,
             .DestBlendAlpha = D3D12_BLEND_ONE,
             .BlendOpAlpha = D3D12_BLEND_OP_ADD,
             .LogicOp = D3D12_LOGIC_OP_NOOP,
             .RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL}}};

    const D3D12_BLEND_DESC alpha_blend{
        .AlphaToCoverageEnable = 0,
        .IndependentBlendEnable = 0,
        .RenderTarget = {
            {.BlendEnable = 1,
             .LogicOpEnable = 0,
             .SrcBlend = D3D12_BLEND_SRC_ALPHA,
             .DestBlend = D3D12_BLEND_INV_SRC_ALPHA,
             .BlendOp = D3D12_BLEND_OP_ADD,
             .SrcBlendAlpha = D3D12_BLEND_ONE,
             .DestBlendAlpha = D3D12_BLEND_ONE,
             .BlendOpAlpha = D3D12_BLEND_OP_ADD,
             .LogicOp = D3D12_LOGIC_OP_NOOP,
             .RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL}}};

    const D3D12_BLEND_DESC additive{
        .AlphaToCoverageEnable = 0,
        .IndependentBlendEnable = 0,
        .RenderTarget = {
            {.BlendEnable = 1,
             .LogicOpEnable = 0,
             .SrcBlend = D3D12_BLEND_ONE,
             .DestBlend = D3D12_BLEND_ONE,
             .BlendOp = D3D12_BLEND_OP_ADD,
             .SrcBlendAlpha = D3D12_BLEND_ONE,
             .DestBlendAlpha = D3D12_BLEND_ONE,
             .BlendOpAlpha = D3D12_BLEND_OP_ADD,
             .LogicOp = D3D12_LOGIC_OP_NOOP,
             .RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL}}};

    const D3D12_BLEND_DESC premultiplied{
        .AlphaToCoverageEnable = 0,
        .IndependentBlendEnable = 0,
        .RenderTarget = {
            {.BlendEnable = 0,
             .LogicOpEnable = 0,
             .SrcBlend = D3D12_BLEND_ONE,
             .DestBlend = D3D12_BLEND_INV_SRC_ALPHA,
             .BlendOp = D3D12_BLEND_OP_ADD,
             .SrcBlendAlpha = D3D12_BLEND_ONE,
             .DestBlendAlpha = D3D12_BLEND_ONE,
             .BlendOpAlpha = D3D12_BLEND_OP_ADD,
             .LogicOp = D3D12_LOGIC_OP_NOOP,
             .RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL}}};
} blend_state;

constexpr struct
{
    const D3D12_STATIC_SAMPLER_DESC static_point{
        .Filter = D3D12_FILTER_MIN_MAG_MIP_POINT,
        .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
        .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
        .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
        .MipLODBias = 0.f,
        .MaxAnisotropy = 1,
        .ComparisonFunc = D3D12_COMPARISON_FUNC_NONE,
        .BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK,
        .MinLOD = 0.f,
        .MaxLOD = D3D12_FLOAT32_MAX,
        .ShaderRegister = 0,
        .RegisterSpace = 0,
        .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL};

    const D3D12_STATIC_SAMPLER_DESC static_linear{
        .Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR,
        .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
        .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
        .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
        .MipLODBias = 0.f,
        .MaxAnisotropy = 1,
        .ComparisonFunc = D3D12_COMPARISON_FUNC_NONE,
        .BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK,
        .MinLOD = 0.f,
        .MaxLOD = D3D12_FLOAT32_MAX,
        .ShaderRegister = 0,
        .RegisterSpace = 0,
        .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL};

    const D3D12_STATIC_SAMPLER_DESC static_anisotropic{
        .Filter = D3D12_FILTER_ANISOTROPIC,
        .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
        .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
        .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
        .MipLODBias = 0.f,
        .MaxAnisotropy = 16,
        .ComparisonFunc = D3D12_COMPARISON_FUNC_NONE,
        .BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK,
        .MinLOD = 0.f,
        .MaxLOD = D3D12_FLOAT32_MAX,
        .ShaderRegister = 0,
        .RegisterSpace = 0,
        .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL};

} sampler_state;

constexpr auto static_sampler(
    const D3D12_STATIC_SAMPLER_DESC static_sampler,
    const u32 shader_register,
    const u32 register_space,
    const D3D12_SHADER_VISIBILITY visibility) -> D3D12_STATIC_SAMPLER_DESC
{
    D3D12_STATIC_SAMPLER_DESC sampler{static_sampler};
    sampler.ShaderRegister = shader_register;
    sampler.RegisterSpace = register_space;
    sampler.ShaderVisibility = visibility;

    return sampler;
}

constexpr auto align_size_for_constant_buffer(const u64 size) -> u64
{
    return math::align_size_up<D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT>(size);
}

constexpr auto align_size_for_texture(const u64 size) -> u64
{
    return math::align_size_up<D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT>(size);
}

class D3D12ResourceBarrier
{
public:
    constexpr static u32 max_resource_barriers{64};
    // Add a transition barrier to the list of barriers.
    constexpr auto add(
        ID3D12Resource *resource,
        const D3D12_RESOURCE_STATES before,
        const D3D12_RESOURCE_STATES after,
        const D3D12_RESOURCE_BARRIER_FLAGS flags = D3D12_RESOURCE_BARRIER_FLAG_NONE,
        const u32 subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) -> void
    {
        assert(resource);
        assert(_offset < max_resource_barriers);
        D3D12_RESOURCE_BARRIER &barrier{_barriers[_offset]};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Flags = flags;
        barrier.Transition.pResource = resource;
        barrier.Transition.Subresource = subresource;
        barrier.Transition.StateBefore = before;
        barrier.Transition.StateAfter = after;

        ++_offset;
    }

    // Add a UAV barrier to the list of barriers.
    constexpr auto add(
        ID3D12Resource *resource,
        const D3D12_RESOURCE_BARRIER_FLAGS flags = D3D12_RESOURCE_BARRIER_FLAG_NONE)
    {
        assert(resource);
        assert(_offset < max_resource_barriers);
        D3D12_RESOURCE_BARRIER &barrier{_barriers[_offset]};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.Flags = flags;
        barrier.UAV.pResource = resource;

        ++_offset;
    }

    // Add an aliasing barrier to the list of barriers.
    constexpr auto add(
        ID3D12Resource *resource_before,
        ID3D12Resource *resource_after,
        const D3D12_RESOURCE_BARRIER_FLAGS flags = D3D12_RESOURCE_BARRIER_FLAG_NONE) -> void
    {
        assert(resource_before && resource_after);
        assert(_offset < max_resource_barriers);
        D3D12_RESOURCE_BARRIER &barrier{_barriers[_offset]};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
        barrier.Flags = flags;
        barrier.Aliasing.pResourceBefore = resource_before;
        barrier.Aliasing.pResourceAfter = resource_after;

        ++_offset;
    }

    auto apply(id3d12_graphics_command_list *cmd_list) -> void
    {
        assert(_offset);
        cmd_list->ResourceBarrier(_offset, _barriers);
        _offset = 0;
    }

private:
    D3D12_RESOURCE_BARRIER _barriers[max_resource_barriers]{};
    u32 _offset{0};
};

auto transition_resource(
    id3d12_graphics_command_list *cmd_list,
    ID3D12Resource *resource,
    D3D12_RESOURCE_STATES before,
    D3D12_RESOURCE_STATES after,
    D3D12_RESOURCE_BARRIER_FLAGS flags = D3D12_RESOURCE_BARRIER_FLAG_NONE,
    u32 subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) -> void;

auto create_root_signature(const D3D12_ROOT_SIGNATURE_DESC1 &desc) -> ID3D12RootSignature *;

auto create_command_signature(
    const D3D12_COMMAND_SIGNATURE_DESC &desc,
    ID3D12RootSignature *root_signature)
    -> ID3D12CommandSignature *;

struct D3D12DescriptorRange : public D3D12_DESCRIPTOR_RANGE1
{
    constexpr explicit D3D12DescriptorRange(
        const D3D12_DESCRIPTOR_RANGE_TYPE range_type,
        const u32 descriptor_count,
        const u32 shader_register,
        const u32 space = 0,
        const D3D12_DESCRIPTOR_RANGE_FLAGS flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE,
        const u32 offset_from_table_start = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND)
        : D3D12_DESCRIPTOR_RANGE1{}
    {
        RangeType = range_type;
        NumDescriptors = descriptor_count;
        BaseShaderRegister = shader_register;
        RegisterSpace = space;
        Flags = flags;
        OffsetInDescriptorsFromTableStart = offset_from_table_start;
    }
};

struct D3D12RootParameter : public D3D12_ROOT_PARAMETER1
{
    constexpr auto as_constants(
        const u32 num_constants,
        const D3D12_SHADER_VISIBILITY visibility,
        const u32 shader_register,
        const u32 space = 0) -> void
    {
        ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        ShaderVisibility = visibility;
        Constants.Num32BitValues = num_constants;
        Constants.ShaderRegister = shader_register;
        Constants.RegisterSpace = space;
    }

    constexpr auto as_cbv(
        const D3D12_SHADER_VISIBILITY visibility,
        const u32 shader_register,
        const u32 space = 0,
        const D3D12_ROOT_DESCRIPTOR_FLAGS flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE) -> void
    {
        as_descriptor(D3D12_ROOT_PARAMETER_TYPE_CBV, visibility, shader_register, space, flags);
    }

    constexpr auto as_srv(
        const D3D12_SHADER_VISIBILITY visibility,
        const u32 shader_register,
        const u32 space = 0,
        const D3D12_ROOT_DESCRIPTOR_FLAGS flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE) -> void
    {
        as_descriptor(D3D12_ROOT_PARAMETER_TYPE_SRV, visibility, shader_register, space, flags);
    }

    constexpr auto as_uav(
        const D3D12_SHADER_VISIBILITY visibility,
        const u32 shader_register,
        const u32 space = 0,
        const D3D12_ROOT_DESCRIPTOR_FLAGS flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE) -> void
    {
        as_descriptor(D3D12_ROOT_PARAMETER_TYPE_UAV, visibility, shader_register, space, flags);
    }

    constexpr auto as_descriptor_table(
        const D3D12_SHADER_VISIBILITY visibility,
        const D3D12_DESCRIPTOR_RANGE1 *ranges,
        const u32 range_count) -> void
    {
        ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        ShaderVisibility = visibility;
        DescriptorTable.NumDescriptorRanges = range_count;
        DescriptorTable.pDescriptorRanges = ranges;
    }

private:
    constexpr auto as_descriptor(
        const D3D12_ROOT_PARAMETER_TYPE type,
        const D3D12_SHADER_VISIBILITY visibility,
        const u32 shader_register,
        const u32 space,
        const D3D12_ROOT_DESCRIPTOR_FLAGS flags) -> void
    {
        ParameterType = type;
        ShaderVisibility = visibility;
        Descriptor.ShaderRegister = shader_register;
        Descriptor.RegisterSpace = space;
        Descriptor.Flags = flags;
    }
};

// Maximum 64 DWORDs (u32's) divided up amongst all root parameters.
// Root constants = 1 DWORD per 32-bit constant
// Root descriptor  (CBV, SRV or UAV) = 2 DWORDs each
// Descriptor table pointer = 1 DWORD
// Static samplers = 0 DWORDs (compiled into shader)
struct D3D12RootSignatureDesc : public D3D12_ROOT_SIGNATURE_DESC1
{
    constexpr static D3D12_ROOT_SIGNATURE_FLAGS default_flags{
        D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_AMPLIFICATION_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_MESH_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED
        // | D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED
    };

    constexpr explicit D3D12RootSignatureDesc(
        const D3D12_ROOT_PARAMETER1 *parameters,
        const u32 parameter_count,
        const D3D12_ROOT_SIGNATURE_FLAGS flags = default_flags,
        const D3D12_STATIC_SAMPLER_DESC *static_samplers = nullptr,
        const u32 sampler_count = 0)
        : D3D12_ROOT_SIGNATURE_DESC1{}
    {
        NumParameters = parameter_count;
        pParameters = parameters;
        NumStaticSamplers = sampler_count;
        pStaticSamplers = static_samplers;
        Flags = flags;
    }

    auto create() const -> ID3D12RootSignature *
    {
        return create_root_signature(*this);
    }
};

struct D3D12IndirectArgumentDesc : public D3D12_INDIRECT_ARGUMENT_DESC
{
    constexpr auto as_constant(const u32 root_param_index, const u32 offset, const u32 count) -> void
    {
        Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
        Constant.RootParameterIndex = root_param_index;
        Constant.DestOffsetIn32BitValues = offset;
        Constant.Num32BitValuesToSet = count;
    }

    constexpr auto as_cbv(const u32 root_param_index) -> void
    {
        Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT_BUFFER_VIEW;
        ConstantBufferView.RootParameterIndex = root_param_index;
    }

    constexpr auto as_srv(const u32 root_param_index) -> void
    {
        Type = D3D12_INDIRECT_ARGUMENT_TYPE_SHADER_RESOURCE_VIEW;
        ShaderResourceView.RootParameterIndex = root_param_index;
    }

    constexpr auto as_uav(const u32 root_param_index) -> void
    {
        Type = D3D12_INDIRECT_ARGUMENT_TYPE_UNORDERED_ACCESS_VIEW;
        UnorderedAccessView.RootParameterIndex = root_param_index;
    }

    constexpr auto as_inc_const(const u32 root_param_index, const u32 offset) -> void
    {
        Type = D3D12_INDIRECT_ARGUMENT_TYPE_INCREMENTING_CONSTANT;
        IncrementingConstant.RootParameterIndex = root_param_index;
        IncrementingConstant.DestOffsetIn32BitValues = offset;
    }

    constexpr auto as_index_buffer_view() -> void
    {
        Type = D3D12_INDIRECT_ARGUMENT_TYPE_INDEX_BUFFER_VIEW;
    }

    constexpr auto as_draw_indexed() -> void
    {
        Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
    }

    constexpr auto as_dispatch() -> void
    {
        Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
    }
};

struct D3D12CommandSignatureDesc : public D3D12_COMMAND_SIGNATURE_DESC
{
    constexpr explicit D3D12CommandSignatureDesc(
        const u32 byte_stride,
        const u32 args_count,
        const D3D12_INDIRECT_ARGUMENT_DESC *args)
        : D3D12_COMMAND_SIGNATURE_DESC{}
    {
        ByteStride = byte_stride;
        NumArgumentDescs = args_count;
        pArgumentDescs = args;
        NodeMask = 0;
    }

    auto create(ID3D12RootSignature *root_signature) const -> ID3D12CommandSignature *
    {
        return create_command_signature(*this, root_signature);
    }
};

#pragma warning(push)
#pragma warning(disable : 4324) // disable padding warning
template <D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type, typename T>
class alignas(void *) D3D12PipelineStateSubobject
{
public:
    D3D12PipelineStateSubobject() = default;

    constexpr explicit D3D12PipelineStateSubobject(T subobject)
        : _type{type}
          , _subobject{subobject}
    {
    }

    auto operator=(const T &subobject) -> D3D12PipelineStateSubobject &
    {
        _subobject = subobject;
        return *this;
    }

private:
    const D3D12_PIPELINE_STATE_SUBOBJECT_TYPE _type{type};
    T _subobject{};
};
#pragma warning(pop)

// Pipeline State Subobject (PSS) macro
#define PSS(name, ...) using d3d12_pipeline_state_subobject_##name = D3D12PipelineStateSubobject<__VA_ARGS__>;

PSS(root_signature, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, ID3D12RootSignature *);
PSS(vs, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS, D3D12_SHADER_BYTECODE);
PSS(ps, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, D3D12_SHADER_BYTECODE);
PSS(ds, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS, D3D12_SHADER_BYTECODE);
PSS(hs, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS, D3D12_SHADER_BYTECODE);
PSS(gs, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS, D3D12_SHADER_BYTECODE);
PSS(cs, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS, D3D12_SHADER_BYTECODE);
PSS(stream_output, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_STREAM_OUTPUT, D3D12_STREAM_OUTPUT_DESC);
PSS(blend, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND, D3D12_BLEND_DESC);
PSS(sample_mask, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK, u32);
PSS(rasterizer, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER, D3D12_RASTERIZER_DESC);
PSS(depth_stencil, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL, D3D12_DEPTH_STENCIL_DESC);
PSS(input_layout, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT, D3D12_INPUT_LAYOUT_DESC);
PSS(ib_strip_cut_value, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_IB_STRIP_CUT_VALUE, D3D12_INDEX_BUFFER_STRIP_CUT_VALUE);
PSS(primitive_topology, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, D3D12_PRIMITIVE_TOPOLOGY_TYPE);
PSS(render_target_formats, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS, D3D12_RT_FORMAT_ARRAY);
PSS(depth_stencil_format, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT, DXGI_FORMAT);
PSS(sample_desc, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC, DXGI_SAMPLE_DESC);
PSS(node_mask, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK, u32);
PSS(cached_pso, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO, D3D12_CACHED_PIPELINE_STATE);
PSS(flags, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS, D3D12_PIPELINE_STATE_FLAGS);
PSS(depth_stencil1, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1, D3D12_DEPTH_STENCIL_DESC1);
PSS(view_instancing, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VIEW_INSTANCING, D3D12_VIEW_INSTANCING_DESC);
PSS(as, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS, D3D12_SHADER_BYTECODE);
PSS(ms, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS, D3D12_SHADER_BYTECODE);

#undef PSS

struct D3D12PipelineStateSubobjectStream
{
    d3d12_pipeline_state_subobject_root_signature root_signature{nullptr};
    d3d12_pipeline_state_subobject_vs vs;
    d3d12_pipeline_state_subobject_ps ps;
    d3d12_pipeline_state_subobject_ds ds;
    d3d12_pipeline_state_subobject_hs hs;
    d3d12_pipeline_state_subobject_gs gs;
    d3d12_pipeline_state_subobject_cs cs;
    d3d12_pipeline_state_subobject_stream_output stream_output;
    d3d12_pipeline_state_subobject_blend blend{blend_state.disabled};
    d3d12_pipeline_state_subobject_sample_mask sample_mask{UINT_MAX};
    d3d12_pipeline_state_subobject_rasterizer rasterizer{rasterizer_state.no_cull};
    d3d12_pipeline_state_subobject_input_layout input_layout;
    d3d12_pipeline_state_subobject_ib_strip_cut_value ib_strip_cut_value;
    d3d12_pipeline_state_subobject_primitive_topology primitive_topology;
    d3d12_pipeline_state_subobject_render_target_formats render_target_formats;
    d3d12_pipeline_state_subobject_depth_stencil_format depth_stencil_format;
    d3d12_pipeline_state_subobject_sample_desc sample_desc{{.Count = 1, .Quality = 0}};
    d3d12_pipeline_state_subobject_node_mask node_mask;
    d3d12_pipeline_state_subobject_cached_pso cached_pso;
    d3d12_pipeline_state_subobject_flags flags;
    d3d12_pipeline_state_subobject_depth_stencil1 depth_stencil1{depth_state.disabled};
    d3d12_pipeline_state_subobject_view_instancing view_instancing;
    d3d12_pipeline_state_subobject_as as;
    d3d12_pipeline_state_subobject_ms ms;
};

auto create_pipeline_state(D3D12_PIPELINE_STATE_STREAM_DESC desc) -> ID3D12PipelineState *;

auto create_pipeline_state(void *stream, u64 stream_size) -> ID3D12PipelineState *;

auto create_buffer(
    const void *data,
    u32 buffer_size,
    bool is_cpu_accessible = false,
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON,
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE,
    ID3D12Heap *heap = nullptr,
    u64 heap_offset = 0) -> ID3D12Resource *;
}
