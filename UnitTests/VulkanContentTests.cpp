// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "Content/ContentToEngine.h"
#include "ECS/Ecs.h"
#include "EngineAPI/RenderComponents.h"
#include "GpuTestHelpers.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "Graphics/Shaders/ShaderBindings.h"
#include "Graphics/Vulkan/VulkanContent.h"
#include "Graphics/Vulkan/VulkanMemoryAllocator.h"
#include "ShaderCompilerTestHelpers.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using namespace primal;

namespace
{

// The shader the tests sample with: it reads the texture's descriptor index and the uv, samples the texture
// through the bindless heap and writes the texel.
constexpr std::string_view sampling_shader{R"(
StructuredBuffer<uint> TextureIndex : register(t0, space0);
StructuredBuffer<float2> TextureUv : register(t1, space0);
RWStructuredBuffer<float4> Result : register(u0, space0);
SamplerState PointSampler : register(s0, space0);

[numthreads(1, 1, 1)]
void main()
{
    const uint index = TextureIndex[0];
    const float2 uv = TextureUv[0];
    Result[0] = Texture2D<float4>(ResourceDescriptorHeap[index]).SampleLevel(PointSampler, uv, 0.0f);
}
)"};

// The shaders the render items' pipelines are made from: a vertex shader and a pixel shader. They use no
// resources, so the pipeline's set-0 layout (which has more) is compatible with them.
constexpr std::string_view vertex_shader{R"(
struct VertexOut
{
    float4 Position : SV_POSITION;
};

VertexOut main(uint vertex_id : SV_VertexID)
{
    VertexOut result;
    result.Position = float4(vertex_id, 0.f, 0.f, 1.f);
    return result;
}
)"};

constexpr std::string_view pixel_shader{R"(
float4 main() : SV_TARGET0
{
    return float4(1.f, 0.f, 0.f, 1.f);
}
)"};

// A shader that uses the contract's registers, for the decoration check.
constexpr std::string_view contract_shader{R"(
StructuredBuffer<float3> Positions : register(t0, space0);
StructuredBuffer<uint> Indices : register(t6, space0);
RWStructuredBuffer<float4> Result : register(u0, space0);
SamplerState PointSampler : register(s0, space0);

[numthreads(1, 1, 1)]
void main()
{
    const float3 position = Positions[Indices[0]];
    const float4 sampled =
        Texture2D<float4>(ResourceDescriptorHeap[0]).SampleLevel(PointSampler, position.xy, 0.0f);
    Result[0] = float4(position, 1.0f) + sampled;
}
)"};

// The texture the tests sample: a 2x2 R8G8B8A8 image with a known pattern.
constexpr u32 texture_width{2};
constexpr u32 texture_height{2};
constexpr u32 texture_format{28}; // R8G8B8A8_UNORM
constexpr u32 texture_row_pitch{texture_width * 4};
constexpr u32 texture_slice_pitch{texture_row_pitch * texture_height};

auto texture_blob() -> std::vector<u8>
{
    std::vector<u8> blob{};
    const auto append = [&blob](const u32 value)
    {
        for (const u8 byte :
             {static_cast<u8>(value & 0xFF),
              static_cast<u8>((value >> 8) & 0xFF),
              static_cast<u8>((value >> 16) & 0xFF),
              static_cast<u8>((value >> 24) & 0xFF)})
        {
            blob.push_back(byte);
        }
    };

    append(texture_width);
    append(texture_height);
    append(1); // the array size
    append(0); // the flags
    append(1); // the mip levels
    append(texture_format);
    append(texture_row_pitch);
    append(texture_slice_pitch);
    // The pixels: red, green, blue, white.
    for (const u32 pixel : {0xFF0000FFu, 0x00FF00FFu, 0x0000FFFFu, 0xFFFFFFFFu})
    {
        append(pixel);
    }
    return blob;
}

// The mesh hierarchy blob the content pipeline takes: the header, the mesh data and the submesh info.
auto mesh_blob() -> std::vector<u8>
{
    constexpr u32 vertex_count{3};
    constexpr u32 elements_size{8};
    constexpr u32 index_count{3};

    std::vector<u8> blob{};
    const auto append = [&blob](const u32 value)
    {
        for (const u8 byte :
             {static_cast<u8>(value & 0xFF),
              static_cast<u8>((value >> 8) & 0xFF),
              static_cast<u8>((value >> 16) & 0xFF),
              static_cast<u8>((value >> 24) & 0xFF)})
        {
            blob.push_back(byte);
        }
    };

    // The header: one level of detail, one submesh.
    append(1);
    append(0);
    append(1);
    // The size of the mesh data: the positions, the elements and the indices, each at a multiple of 4 bytes.
    const u32 position_bytes{12 * vertex_count};
    const u32 element_bytes{elements_size * vertex_count};
    append(position_bytes + element_bytes + 8);
    // The positions.
    for (u32 i{0}; i < vertex_count; ++i)
    {
        append(i);
        append(0);
        append(0);
    }
    // The elements.
    for (u32 i{0}; i < vertex_count * 2; ++i)
    {
        append(i);
    }
    // The indices: three u16, padded to 4 bytes.
    for (const u16 index : {u16{0}, u16{1}, u16{2}})
    {
        blob.push_back(static_cast<u8>(index & 0xFF));
        blob.push_back(static_cast<u8>((index >> 8) & 0xFF));
    }
    blob.push_back(0);
    blob.push_back(0);
    // The submesh info.
    append(elements_size);
    append(vertex_count);
    append(index_count);
    append(0); // the elements type
    append(graphics::PrimitiveTopology::triangle_list);
    return blob;
}

// The shader record the content pipeline's shader groups hold: the size, the hash and the byte code.
auto shader_record(const std::vector<u32> &words) -> std::vector<u8>
{
    std::vector<u8> record(sizeof(u64) + content::CompiledShader::hash_length + words.size() * sizeof(u32));
    const u64 size{words.size() * sizeof(u32)};
    std::memcpy(record.data(), &size, sizeof(size));
    std::memcpy(record.data() + sizeof(u64), "0123456789abcdef", content::CompiledShader::hash_length);
    std::memcpy(
        record.data() + sizeof(u64) + content::CompiledShader::hash_length, words.data(), words.size() * sizeof(u32));
    return record;
}

} // namespace

TEST_SUITE_BEGIN("vulkan content");

TEST_CASE("the content layer makes a mesh and a texture [gpu]")
{
    if (!graphics::initialize(graphics::GraphicsPlatform::vulkan) &&
        gpu_unavailable("The Vulkan backend could not start"))
    {
        return;
    }

    // The mesh's parts and the texture's bytes come back unchanged, and the texture takes a heap slot.
    CHECK(graphics::vulkan::content::content_self_test());

    graphics::shutdown();

    // The counters are read after the shutdown: the deferred destroys are covered too.
    const auto stats{graphics::validation_stats()};
    CHECK(stats.error_count == 0);
    CHECK(stats.warning_count == 0);

    // Nothing is left allocated.
    CHECK(graphics::vulkan::memory::allocation_count() == 0);
}

TEST_CASE("a material and a texture share a heap slot [gpu]")
{
    if (!graphics::initialize(graphics::GraphicsPlatform::vulkan) &&
        gpu_unavailable("The Vulkan backend could not start"))
    {
        return;
    }

    // The shader the material uses.
    const auto words{test::shader::compile_spirv_words(
        sampling_shader, graphics::ShaderType::compute, "main", utl::vector<std::wstring>{})};
    if (!words)
    {
        FAIL("The SPIR-V compilation should succeed");
        return;
    }
    const std::vector<u8> record{shader_record(words.value())};
    const u8 *const records[]{record.data()};

    constexpr u32 vertex_key{0};
    constexpr u32 pixel_key{u32_invalid_id};
    const id::id_type vertex_group{content::add_shader_group(records, 1, &vertex_key)};
    const id::id_type pixel_group{content::add_shader_group(records, 1, &pixel_key)};
    REQUIRE(id::is_valid(vertex_group));
    REQUIRE(id::is_valid(pixel_group));

    // The texture.
    const std::vector<u8> blob{texture_blob()};
    id::id_type texture_id{content::create_resource(blob.data(), content::AssetType::texture)};
    REQUIRE(id::is_valid(texture_id));

    // The material with the texture and the two shaders.
    graphics::MaterialInitInfo info{};
    info.type = graphics::MaterialType::opaque;
    info.texture_count = 1;
    info.texture_ids = &texture_id;
    info.shader_ids[graphics::ShaderType::vertex] = vertex_group;
    info.shader_ids[graphics::ShaderType::pixel] = pixel_group;

    const id::id_type material_id{content::create_resource(&info, content::AssetType::material)};
    REQUIRE(id::is_valid(material_id));

    // The material's descriptor index is the texture's slot in the bindless heap.
    const auto index{graphics::vulkan::content::material_descriptor_index(material_id, 0)};
    if (!index)
    {
        FAIL("The material's descriptor index should be there");
        return;
    }
    CHECK(index.value() != u32_invalid_id);

    // A material without a shader is refused with a reason in the log, not a crash.
    graphics::MaterialInitInfo empty_info{};
    empty_info.type = graphics::MaterialType::opaque;
    CHECK(graphics::vulkan::content::add_material(empty_info) == id::invalid_id);

    // A material whose shader group does not have the variant is refused too.
    graphics::MaterialInitInfo missing_info{};
    missing_info.type = graphics::MaterialType::opaque;
    missing_info.shader_ids[graphics::ShaderType::pixel] = vertex_group;
    CHECK(graphics::vulkan::content::add_material(missing_info) == id::invalid_id);

    content::destroy_resource(material_id, content::AssetType::material);
    content::destroy_resource(texture_id, content::AssetType::texture);
    content::remove_shader_group(vertex_group);
    content::remove_shader_group(pixel_group);

    graphics::shutdown();

    const auto stats{graphics::validation_stats()};
    CHECK(stats.error_count == 0);
    CHECK(stats.warning_count == 0);
    CHECK(graphics::vulkan::memory::allocation_count() == 0);
}

TEST_CASE("a texture is sampled through the bindless heap [gpu]")
{
    if (!graphics::initialize(graphics::GraphicsPlatform::vulkan) &&
        gpu_unavailable("The Vulkan backend could not start"))
    {
        return;
    }

    // The texture.
    const std::vector<u8> blob{texture_blob()};
    const id::id_type texture_id{content::create_resource(blob.data(), content::AssetType::texture)};
    REQUIRE(id::is_valid(texture_id));

    // The sampling shader.
    const auto words{test::shader::compile_spirv_words(
        sampling_shader, graphics::ShaderType::compute, "main", utl::vector<std::wstring>{})};
    if (!words)
    {
        FAIL("The SPIR-V compilation should succeed");
        return;
    }
    const std::span<const u8> spirv{
        reinterpret_cast<const u8 *>(words.value().data()), words.value().size() * sizeof(u32)};

    // The pixel in the middle of the first texel: the red one.
    const math::v2 uv{.x = 0.25f, .y = 0.25f};
    const auto sampled{graphics::vulkan::content::sample_texture(texture_id, spirv, uv)};
    if (!sampled)
    {
        FAIL("The texture should be sampled");
        return;
    }
    CHECK(sampled.value().x == doctest::Approx(1.0f));
    CHECK(sampled.value().y == doctest::Approx(0.0f));
    CHECK(sampled.value().z == doctest::Approx(0.0f));
    CHECK(sampled.value().w == doctest::Approx(1.0f));

    content::destroy_resource(texture_id, content::AssetType::texture);

    graphics::shutdown();

    const auto stats{graphics::validation_stats()};
    CHECK(stats.error_count == 0);
    CHECK(stats.warning_count == 0);
    CHECK(graphics::vulkan::memory::allocation_count() == 0);
}

TEST_CASE("the scene's render items are made and reconciled [gpu]")
{
    if (!graphics::initialize(graphics::GraphicsPlatform::vulkan) &&
        gpu_unavailable("The Vulkan backend could not start"))
    {
        return;
    }

    // The shaders the material uses: the vertex shader of the vertex group and the pixel shader of the pixel group.
    const auto vertex_words{test::shader::compile_spirv_words(
        vertex_shader, graphics::ShaderType::vertex, "main", utl::vector<std::wstring>{})};
    const auto pixel_words{test::shader::compile_spirv_words(
        pixel_shader, graphics::ShaderType::pixel, "main", utl::vector<std::wstring>{})};
    if (!vertex_words || !pixel_words)
    {
        FAIL("The SPIR-V compilation should succeed");
        return;
    }
    const std::vector<u8> vertex_record{shader_record(vertex_words.value())};
    const std::vector<u8> pixel_record{shader_record(pixel_words.value())};
    const u8 *const vertex_records[]{vertex_record.data()};
    const u8 *const pixel_records[]{pixel_record.data()};

    constexpr u32 vertex_key{0};
    constexpr u32 pixel_key{u32_invalid_id};
    const id::id_type vertex_group{content::add_shader_group(vertex_records, 1, &vertex_key)};
    const id::id_type pixel_group{content::add_shader_group(pixel_records, 1, &pixel_key)};
    REQUIRE(id::is_valid(vertex_group));
    REQUIRE(id::is_valid(pixel_group));

    // The geometry and the material.
    const std::vector<u8> geometry_blob{mesh_blob()};
    const id::id_type geometry_id{content::create_resource(geometry_blob.data(), content::AssetType::mesh)};
    REQUIRE(id::is_valid(geometry_id));

    graphics::MaterialInitInfo info{};
    info.type = graphics::MaterialType::opaque;
    info.shader_ids[graphics::ShaderType::vertex] = vertex_group;
    info.shader_ids[graphics::ShaderType::pixel] = pixel_group;
    const id::id_type material_id{content::create_resource(&info, content::AssetType::material)};
    REQUIRE(id::is_valid(material_id));

    // The entity with the mesh.
    transform::InitInfo transform{};
    const game_entity::Entity entity{game_entity::create(game_entity::EntityInfo{.transform = &transform})};
    REQUIRE(entity.is_valid());
    const id::id_type entity_id{static_cast<id::id_type>(entity.get_id())};

    render::MeshRenderer mesh{};
    mesh.geometry = geometry_id;
    mesh.material_count = 1;
    mesh.materials[0] = material_id;
    game_entity::world().add(entity_id, mesh);

    // The scene makes the render item through the Vulkan backend.
    graphics::scene::prepare();
    const id::id_type render_item{graphics::scene::render_item_of(entity_id)};
    REQUIRE(id::is_valid(render_item));
    CHECK(graphics::scene::stats().render_items == 1);

    // The entity goes away: the render item goes with it.
    game_entity::world().remove<render::MeshRenderer>(entity_id);
    graphics::scene::prepare();
    CHECK(graphics::scene::stats().render_items == 0);

    game_entity::remove(entity.get_id());
    graphics::scene::release();
    content::destroy_resource(material_id, content::AssetType::material);
    content::destroy_resource(geometry_id, content::AssetType::mesh);
    content::remove_shader_group(vertex_group);
    content::remove_shader_group(pixel_group);

    graphics::shutdown();

    const auto stats{graphics::validation_stats()};
    CHECK(stats.error_count == 0);
    CHECK(stats.warning_count == 0);
    CHECK(graphics::vulkan::memory::allocation_count() == 0);
}

TEST_CASE("the SPIR-V's decorations match the binding contract")
{
    using namespace graphics::shader_bindings;

    const auto module{test::shader::compile_spirv(
        contract_shader, graphics::ShaderType::compute, "main", utl::vector<std::wstring>{})};
    if (!module)
    {
        FAIL("The SPIR-V compilation should succeed");
        return;
    }
    const shader_compiler::SpirvModule &spirv_module{module.value()};

    // The variables the shader declares and the bindings the contract gives them.
    const std::array<std::pair<const char *, u32>, 3> expected{
        {{"Positions", srv_binding_shift + 0},
         {"Indices", srv_binding_shift + 6},
         {"PointSampler", sampler_binding_shift + 0}}};

    u32 found{0};
    for (const auto &[name, binding] : expected)
    {
        const auto variable{std::find_if(
            spirv_module.names.begin(),
            spirv_module.names.end(),
            [&name](const auto &entry) { return entry.second == name; })};
        if (variable == spirv_module.names.end())
        {
            FAIL("The shader should declare the variable");
            return;
        }

        const auto decoration{spirv_module.decorations.find(variable->first)};
        if (decoration == spirv_module.decorations.end())
        {
            FAIL("The shader's variable should have a binding");
            return;
        }
        const shader_compiler::SpirvDecoration &spirv_decoration{decoration->second};
        if (!spirv_decoration.binding || !spirv_decoration.descriptor_set)
        {
            FAIL("The shader's variable should have a binding");
            return;
        }
        CHECK(spirv_decoration.binding.value() == binding);
        CHECK(spirv_decoration.descriptor_set.value() == root_descriptor_set);
        ++found;
    }
    CHECK(found == expected.size());
}

TEST_SUITE_END();
