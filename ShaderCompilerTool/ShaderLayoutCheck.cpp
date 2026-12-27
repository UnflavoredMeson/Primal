// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ShaderLayoutCheck.h"

#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "Graphics/Shaders/SharedTypes.h"
#include "ShaderCompilation.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <string>
#include <utility>

namespace primal::shader_compiler
{
namespace
{

#define PRIMAL_MEMBER(type, member)                                                                                    \
    MemberLayout                                                                                                       \
    {                                                                                                                  \
        #member, static_cast<u32>(offsetof(graphics::hlsl::type, member)),                                             \
            static_cast<u32>(sizeof(decltype(((graphics::hlsl::type *)nullptr)->member)))                              \
    }

constexpr MemberLayout global_shader_data_members[]{
    PRIMAL_MEMBER(GlobalShaderData, View),
    PRIMAL_MEMBER(GlobalShaderData, Projection),
    PRIMAL_MEMBER(GlobalShaderData, InvProjection),
    PRIMAL_MEMBER(GlobalShaderData, ViewProjection),
    PRIMAL_MEMBER(GlobalShaderData, InvViewProjection),
    PRIMAL_MEMBER(GlobalShaderData, CameraPosition),
    PRIMAL_MEMBER(GlobalShaderData, ViewWidth),
    PRIMAL_MEMBER(GlobalShaderData, CameraDirection),
    PRIMAL_MEMBER(GlobalShaderData, ViewHeight),
    PRIMAL_MEMBER(GlobalShaderData, AmbientLight),
    PRIMAL_MEMBER(GlobalShaderData, NumDirectionalLights),
    PRIMAL_MEMBER(GlobalShaderData, DeltaTime),
};
constexpr MemberLayout light_culling_dispatch_parameters_members[]{
    PRIMAL_MEMBER(LightCullingDispatchParameters, NumThreadGroups),
    PRIMAL_MEMBER(LightCullingDispatchParameters, NumThreads),
    PRIMAL_MEMBER(LightCullingDispatchParameters, NumLights),
    PRIMAL_MEMBER(LightCullingDispatchParameters, DepthBufferSrvIndex),
};
constexpr MemberLayout frustum_members[]{
    PRIMAL_MEMBER(Frustum, ConeDirection),
    PRIMAL_MEMBER(Frustum, UnitRadius),
};
constexpr MemberLayout sphere_members[]{
    PRIMAL_MEMBER(Sphere, Center),
    PRIMAL_MEMBER(Sphere, Radius),
};
constexpr MemberLayout light_culling_light_info_members[]{
    PRIMAL_MEMBER(LightCullingLightInfo, Position),
    PRIMAL_MEMBER(LightCullingLightInfo, Range),
    PRIMAL_MEMBER(LightCullingLightInfo, Direction),
    PRIMAL_MEMBER(LightCullingLightInfo, CosPenumbra),
};
constexpr MemberLayout light_parameters_members[]{
    PRIMAL_MEMBER(LightParameters, Position),
    PRIMAL_MEMBER(LightParameters, Intensity),
    PRIMAL_MEMBER(LightParameters, Direction),
    PRIMAL_MEMBER(LightParameters, Range),
    PRIMAL_MEMBER(LightParameters, Color),
    PRIMAL_MEMBER(LightParameters, CosUmbra),
    PRIMAL_MEMBER(LightParameters, Attenuation),
    PRIMAL_MEMBER(LightParameters, CosPenumbra),
};
constexpr MemberLayout directional_light_parameters_members[]{
    PRIMAL_MEMBER(DirectionalLightParameters, Direction),
    PRIMAL_MEMBER(DirectionalLightParameters, Intensity),
    PRIMAL_MEMBER(DirectionalLightParameters, Color),
    PRIMAL_MEMBER(DirectionalLightParameters, _pad),
};
constexpr MemberLayout ambient_light_parameters_members[]{
    PRIMAL_MEMBER(AmbientLightParameters, Intensity),
    PRIMAL_MEMBER(AmbientLightParameters, DiffuseSrvIndex),
    PRIMAL_MEMBER(AmbientLightParameters, SpecularSrvIndex),
    PRIMAL_MEMBER(AmbientLightParameters, BrdfLutSrvIndex),
};
constexpr MemberLayout per_object_data_members[]{
    PRIMAL_MEMBER(PerObjectData, World),
    PRIMAL_MEMBER(PerObjectData, InvWorld),
    PRIMAL_MEMBER(PerObjectData, WorldViewProjection),
    PRIMAL_MEMBER(PerObjectData, EntityId),
    PRIMAL_MEMBER(PerObjectData, Padding),
};
constexpr MemberLayout ui_vertex_members[]{
    PRIMAL_MEMBER(UiVertex, Position),
    PRIMAL_MEMBER(UiVertex, UV),
    PRIMAL_MEMBER(UiVertex, Color),
};
constexpr MemberLayout ui_pass_constants_members[]{
    PRIMAL_MEMBER(UiPassConstants, Scale),
    PRIMAL_MEMBER(UiPassConstants, Translate),
    PRIMAL_MEMBER(UiPassConstants, TextureIndex),
    PRIMAL_MEMBER(UiPassConstants, VertexOffset),
    PRIMAL_MEMBER(UiPassConstants, IndexOffset),
    PRIMAL_MEMBER(UiPassConstants, Padding),
};
constexpr MemberLayout outline_constants_members[]{
    PRIMAL_MEMBER(OutlineConstants, Color),
    PRIMAL_MEMBER(OutlineConstants, SurfaceSize),
    PRIMAL_MEMBER(OutlineConstants, IdTextureIndex),
    PRIMAL_MEMBER(OutlineConstants, Padding),
};

// Plane, Cone, and ComputeShaderInput are shader-only types with no C++ storage contract.
constexpr StructLayout shared_layouts[]{
    {.name = "GlobalShaderData",
     .usage = Usage::constant_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::GlobalShaderData)),
     .members = global_shader_data_members},
    {.name = "LightCullingDispatchParameters",
     .usage = Usage::constant_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::LightCullingDispatchParameters)),
     .members = light_culling_dispatch_parameters_members},
    {.name = "Frustum",
     .usage = Usage::structured_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::Frustum)),
     .members = frustum_members},
    {.name = "Sphere",
     .usage = Usage::structured_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::Sphere)),
     .members = sphere_members},
    {.name = "LightCullingLightInfo",
     .usage = Usage::structured_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::LightCullingLightInfo)),
     .members = light_culling_light_info_members},
    {.name = "LightParameters",
     .usage = Usage::structured_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::LightParameters)),
     .members = light_parameters_members},
    {.name = "DirectionalLightParameters",
     .usage = Usage::structured_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::DirectionalLightParameters)),
     .members = directional_light_parameters_members},
    {.name = "AmbientLightParameters",
     .usage = Usage::nested,
     .size = static_cast<u32>(sizeof(graphics::hlsl::AmbientLightParameters)),
     .members = ambient_light_parameters_members},
    {.name = "PerObjectData",
     .usage = Usage::constant_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::PerObjectData)),
     .members = per_object_data_members},
    {.name = "UiVertex",
     .usage = Usage::structured_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::UiVertex)),
     .members = ui_vertex_members},
    {.name = "UiPassConstants",
     .usage = Usage::constant_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::UiPassConstants)),
     .members = ui_pass_constants_members},
    {.name = "OutlineConstants",
     .usage = Usage::constant_buffer,
     .size = static_cast<u32>(sizeof(graphics::hlsl::OutlineConstants)),
     .members = outline_constants_members},
};

#undef PRIMAL_MEMBER

auto checked_size(const u64 size) -> std::optional<u32>
{
    if (size > std::numeric_limits<u32>::max())
    {
        return std::nullopt;
    }
    return static_cast<u32>(size);
}

auto type_size(
    const SpirvModule &module,
    const u32 type_id,
    const u32 matrix_stride = 0,
    const u32 depth = 0,
    const bool row_major = false) -> std::optional<u32>
{
    if (depth > 64)
    {
        return std::nullopt;
    }
    const auto type_it{module.types.find(type_id)};
    if (type_it == module.types.end())
    {
        return std::nullopt;
    }

    const SpirvType &type{type_it->second};
    switch (type.kind)
    {
        case SpirvType::Kind::integer:
        case SpirvType::Kind::floating_point:
            if (!type.width || type.width % 8)
            {
                return std::nullopt;
            }
            return type.width / 8;
        case SpirvType::Kind::vector:
        {
            const auto element_size{type_size(module, type.element_type, 0, depth + 1)};
            if (!element_size)
            {
                return std::nullopt;
            }
            return checked_size(static_cast<u64>(*element_size) * type.element_count);
        }
        case SpirvType::Kind::matrix:
        {
            const auto column_type{module.types.find(type.element_type)};
            if (column_type == module.types.end() || column_type->second.kind != SpirvType::Kind::vector)
            {
                return std::nullopt;
            }
            const auto scalar_size{type_size(module, column_type->second.element_type, 0, depth + 1)};
            if (!scalar_size)
            {
                return std::nullopt;
            }
            const u32 vector_count{row_major ? column_type->second.element_count : type.element_count};
            const u32 vector_element_count{row_major ? type.element_count : column_type->second.element_count};
            const auto vector_size{checked_size(static_cast<u64>(*scalar_size) * vector_element_count)};
            if (!vector_size || !vector_count)
            {
                return std::nullopt;
            }
            const u32 stride{matrix_stride ? matrix_stride : *vector_size};
            if (stride < *vector_size)
            {
                return std::nullopt;
            }
            return checked_size(static_cast<u64>(stride) * (vector_count - 1) + *vector_size);
        }
        case SpirvType::Kind::array:
        case SpirvType::Kind::runtime_array:
        {
            const auto decoration_it{module.decorations.find(type_id)};
            if (decoration_it == module.decorations.end() || !decoration_it->second.array_stride)
            {
                return std::nullopt;
            }
            if (type.kind == SpirvType::Kind::runtime_array)
            {
                return decoration_it->second.array_stride;
            }
            const auto length_it{module.constants.find(type.length_id)};
            if (length_it == module.constants.end())
            {
                return std::nullopt;
            }
            return checked_size(static_cast<u64>(decoration_it->second.array_stride.value_or(0)) * length_it->second);
        }
        case SpirvType::Kind::structure:
        {
            u64 size{0};
            for (u32 member_index{0}; member_index < type.members.size(); ++member_index)
            {
                const auto decoration_it{module.member_decorations.find(member_key(type_id, member_index))};
                if (decoration_it == module.member_decorations.end() || !decoration_it->second.offset)
                {
                    return std::nullopt;
                }
                const u32 stride{decoration_it->second.matrix_stride.value_or(0)};
                const auto member_size{
                    type_size(module, type.members[member_index], stride, depth + 1, decoration_it->second.row_major)};
                if (!member_size)
                {
                    return std::nullopt;
                }
                size = std::max(size, static_cast<u64>(decoration_it->second.offset.value_or(0)) + *member_size);
            }
            return checked_size(size);
        }
        case SpirvType::Kind::pointer: return type_size(module, type.pointee_type, matrix_stride, depth + 1, row_major);
    }
    return std::nullopt;
}

auto struct_id(const SpirvModule &module, const StructLayout &layout) -> std::optional<u32>
{
    for (const auto &[id, type] : module.types)
    {
        const auto name_it{module.names.find(id)};
        if (type.kind == SpirvType::Kind::structure && name_it != module.names.end() && name_it->second == layout.name)
        {
            return id;
        }
    }

    const std::string resource_name{
        (layout.usage == Usage::constant_buffer ? "cb_" : "sb_") + std::string{layout.name}};
    for (const auto &[id, name] : module.names)
    {
        if (name != resource_name || !module.variables.contains(id))
        {
            continue;
        }
        const auto variable_type{module.types.find(module.variables.at(id).type_id)};
        if (variable_type == module.types.end() || variable_type->second.kind != SpirvType::Kind::pointer)
        {
            continue;
        }
        const u32 pointee_id{variable_type->second.pointee_type};
        const auto pointee{module.types.find(pointee_id)};
        if (pointee == module.types.end() || pointee->second.kind != SpirvType::Kind::structure)
        {
            continue;
        }
        if (layout.usage == Usage::structured_buffer)
        {
            for (const u32 member_type_id : pointee->second.members)
            {
                const auto member_type{module.types.find(member_type_id)};
                if (member_type != module.types.end() && member_type->second.kind == SpirvType::Kind::runtime_array)
                {
                    return member_type->second.element_type;
                }
            }
        }
        return pointee_id;
    }

    for (const auto &[id, type] : module.types)
    {
        if (type.kind != SpirvType::Kind::structure || type.members.size() != layout.members.size())
        {
            continue;
        }
        bool names_match{true};
        for (u32 member_index{0}; member_index < layout.members.size(); ++member_index)
        {
            const auto member_name{module.member_names.find(member_key(id, member_index))};
            if (member_name == module.member_names.end() || member_name->second != layout.members[member_index].name)
            {
                names_match = false;
                break;
            }
        }
        if (names_match)
        {
            return id;
        }
    }
    return std::nullopt;
}

auto structured_buffer_stride(const SpirvModule &module, const u32 structure_id) -> std::optional<u32>
{
    for (const auto &[type_id, type] : module.types)
    {
        if (type.kind == SpirvType::Kind::runtime_array && type.element_type == structure_id)
        {
            const auto decoration_it{module.decorations.find(type_id)};
            if (decoration_it != module.decorations.end() && decoration_it->second.array_stride)
            {
                return decoration_it->second.array_stride;
            }
        }
    }
    return std::nullopt;
}

auto compile_layout_module(const std::string_view source) -> std::expected<SpirvModule, LayoutCheckError>
{
    utl::vector<std::wstring> extra_args{};
    extra_args.emplace_back(L"-fspv-preserve-bindings");
    const std::unique_ptr<u8[]> packed_shader{compile_shader(
        {.file_name = nullptr, .function = "LayoutCheckCS", .type = graphics::ShaderType::compute},
        const_cast<u8 *>(reinterpret_cast<const u8 *>(source.data())),
        static_cast<u32>(source.size()),
        extra_args,
        false,
        graphics::GraphicsPlatform::vulkan)};
    if (!packed_shader)
    {
        return std::unexpected{LayoutCheckError::compile_failed};
    }

    u64 byte_code_size{0};
    std::memcpy(&byte_code_size, packed_shader.get(), sizeof(byte_code_size));
    if (!byte_code_size || byte_code_size % sizeof(u32) || byte_code_size > std::numeric_limits<std::size_t>::max())
    {
        return std::unexpected{LayoutCheckError::compile_failed};
    }
    const u8 *const byte_code{packed_shader.get() + sizeof(u64) + content::CompiledShader::hash_length};
    std::vector<u32> words(static_cast<std::size_t>(byte_code_size / sizeof(u32)));
    std::memcpy(words.data(), byte_code, static_cast<std::size_t>(byte_code_size));
    auto module{read_spirv(words)};
    if (!module)
    {
        return std::unexpected{LayoutCheckError::compile_failed};
    }
    return std::move(*module);
}

auto shared_layout_source() -> std::string
{
    std::string source{"#include \"Common.hlsli\"\n"};
    u32 constant_buffer_index{0};
    u32 structured_buffer_index{0};
    for (const StructLayout &layout : shared_layouts)
    {
        if (layout.usage == Usage::constant_buffer)
        {
            source += "ConstantBuffer<";
            source += layout.name;
            source += "> cb_";
            source += layout.name;
            source += " : register(b";
            source += std::to_string(constant_buffer_index++);
            source += ");\n";
        }
        else if (layout.usage == Usage::structured_buffer)
        {
            source += "StructuredBuffer<";
            source += layout.name;
            source += "> sb_";
            source += layout.name;
            source += " : register(t";
            source += std::to_string(structured_buffer_index++);
            source += ");\n";
        }
    }
    source += "[numthreads(1, 1, 1)] void LayoutCheckCS() {}\n";
    return source;
}

}

auto compare_layouts(const SpirvModule &module, const std::span<const StructLayout> expected)
    -> std::vector<std::string>
{
    std::vector<std::string> errors;
    for (const StructLayout &layout : expected)
    {
        const auto id{struct_id(module, layout)};
        if (!id)
        {
            errors.emplace_back(std::string{layout.name} + ": SPIR-V struct not found");
            continue;
        }
        const SpirvType &type{module.types.at(*id)};
        if (type.members.size() != layout.members.size())
        {
            errors.emplace_back(
                std::string{layout.name} + ": HLSL member count " + std::to_string(type.members.size()) +
                ", C++ member count " + std::to_string(layout.members.size()));
        }

        bool has_member_names{false};
        for (u32 index{0}; index < type.members.size(); ++index)
        {
            has_member_names |= module.member_names.contains(member_key(*id, index));
        }

        for (u32 index{0}; index < layout.members.size(); ++index)
        {
            const MemberLayout &member{layout.members[index]};
            u32 hlsl_member_index{index};
            bool member_found{false};
            if (has_member_names)
            {
                for (u32 candidate{0}; candidate < type.members.size(); ++candidate)
                {
                    const auto name_it{module.member_names.find(member_key(*id, candidate))};
                    if (name_it != module.member_names.end() && name_it->second == member.name)
                    {
                        hlsl_member_index = candidate;
                        member_found = true;
                        break;
                    }
                }
                if (!member_found)
                {
                    errors.emplace_back(
                        std::string{layout.name} + "::" + std::string{member.name} + ": HLSL member not found");
                    continue;
                }
            }
            else if (index < type.members.size())
            {
                member_found = true;
            }
            if (!member_found)
            {
                errors.emplace_back(
                    std::string{layout.name} + "::" + std::string{member.name} + ": HLSL member not found");
                continue;
            }

            const auto decoration_it{module.member_decorations.find(member_key(*id, hlsl_member_index))};
            if (decoration_it == module.member_decorations.end() || !decoration_it->second.offset)
            {
                errors.emplace_back(
                    std::string{layout.name} + "::" + std::string{member.name} + ": HLSL offset missing");
                continue;
            }
            const u32 hlsl_offset{*decoration_it->second.offset};
            if (hlsl_offset != member.offset)
            {
                errors.emplace_back(
                    std::string{layout.name} + "::" + std::string{member.name} + ": HLSL offset " +
                    std::to_string(hlsl_offset) + ", C++ offset " + std::to_string(member.offset));
            }

            const u32 matrix_stride{decoration_it->second.matrix_stride.value_or(0)};
            const auto hlsl_size{
                type_size(module, type.members[hlsl_member_index], matrix_stride, 0, decoration_it->second.row_major)};
            if (hlsl_size && *hlsl_size != member.size)
            {
                errors.emplace_back(
                    std::string{layout.name} + "::" + std::string{member.name} + ": HLSL size " +
                    std::to_string(*hlsl_size) + ", C++ size " + std::to_string(member.size));
            }
        }

        if (layout.usage == Usage::constant_buffer)
        {
            const auto hlsl_size{type_size(module, *id)};
            if (!hlsl_size)
            {
                errors.emplace_back(std::string{layout.name} + ": HLSL constant-buffer size unavailable");
            }
            else if (((*hlsl_size + 15) / 16) != ((layout.size + 15) / 16))
            {
                errors.emplace_back(
                    std::string{layout.name} + ": HLSL constant-buffer size " + std::to_string(*hlsl_size) +
                    ", C++ size " + std::to_string(layout.size) + " (rounded to 16 bytes)");
            }
        }
        else if (layout.usage == Usage::structured_buffer)
        {
            const auto stride{structured_buffer_stride(module, *id)};
            if (!stride)
            {
                errors.emplace_back(std::string{layout.name} + ": HLSL structured-buffer array stride unavailable");
            }
            else if (*stride != layout.size)
            {
                errors.emplace_back(
                    std::string{layout.name} + ": HLSL array stride " + std::to_string(*stride) + ", C++ size " +
                    std::to_string(layout.size));
            }
        }
        else if (const auto hlsl_size{type_size(module, *id)}; hlsl_size && *hlsl_size != layout.size)
        {
            errors.emplace_back(
                std::string{layout.name} + ": HLSL size " + std::to_string(*hlsl_size) + ", C++ size " +
                std::to_string(layout.size));
        }
    }
    return errors;
}

auto check_shared_type_layouts() -> std::expected<void, LayoutCheckError>
{
    const std::string source{shared_layout_source()};
    auto module{compile_layout_module(source)};
    if (!module)
    {
        return std::unexpected{LayoutCheckError::compile_failed};
    }

    const std::vector<std::string> errors{compare_layouts(*module, shared_layouts)};
    if (!errors.empty())
    {
        for (const std::string &error : errors)
        {
            log::error(log::Category::tools, "Shader layout mismatch: {}", error);
        }
        return std::unexpected{LayoutCheckError::mismatch};
    }
    return {};
}

}
