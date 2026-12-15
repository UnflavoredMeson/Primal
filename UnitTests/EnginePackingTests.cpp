// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EngineFormatReader.h"
#include "EnginePacking.h"
#include "FbxImporter.h"
#include "PrimitiveMesh.h"
#include "TextureImporter.h"

#include <DirectXTex.h>
#include <doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace primal;
using namespace primal::tools;

namespace
{

const std::filesystem::path test_file{std::filesystem::path{PRIMAL_TEST_DATA_DIR} / "ImportTest.fbx"};

auto import_settings() -> GeometryImportSettings
{
    return {
        .smoothing_angle = 178.f,
        .calculate_normals = 0,
        .calculate_tangents = 1,
        .reverse_handedness = 0,
        .import_embedded_textures = 0,
        .import_animations = 0,
        .coalesce_meshes = 0,
    };
}

auto make_boundary_mesh(const u32 vertex_count) -> Mesh
{
    Mesh mesh{};
    mesh.vertices.resize(vertex_count);
    mesh.position_buffer.resize(sizeof(math::v3) * vertex_count);
    mesh.elements_type = elements::ElementType::position_only;
    mesh.lod_id = 0;
    mesh.lod_threshold = -1.f;

    mesh.indices.reserve(vertex_count + 3);
    for (u32 i{}; i + 2 < vertex_count; i += 3)
    {
        mesh.indices.push_back(i);
        mesh.indices.push_back(i + 1);
        mesh.indices.push_back(i + 2);
    }
    if (vertex_count % 3 != 0)
    {
        mesh.indices.push_back(0);
        mesh.indices.push_back(vertex_count - 2);
        mesh.indices.push_back(vertex_count - 1);
    }
    return mesh;
}

auto is_aligned(const std::span<const u8> bytes) -> bool
{
    return reinterpret_cast<std::uintptr_t>(bytes.data()) % 4 == 0;
}

template <typename T>
[[nodiscard]] auto require_value(std::optional<T> value) -> T
{
    if (!value)
    {
        throw std::runtime_error{"Could not read the generated engine-format output."};
    }
    return *value;
}

}

TEST_SUITE("engine packing")
{

    TEST_CASE("a cube packs into one LOD and one submesh")
    {
        const PrimitiveInitInfo info{.type = PrimitiveMeshType::cube};
        std::expected<Scene, PrimitiveError> scene{create_primitive_mesh(info)};
        REQUIRE(scene);
        const GeometryImportSettings settings{.calculate_normals = 1, .calculate_tangents = 1};
        process_scene(*scene, settings, nullptr);
        const Mesh &mesh{scene->lod_groups[0].meshes[0]};

        const std::vector<u8> blob{pack_geometry_for_engine(scene->lod_groups[0])};
        const test::engine_format::Geometry geometry{require_value(test::engine_format::read_geometry(blob))};
        REQUIRE(geometry.thresholds == std::vector<f32>{-1.f});
        REQUIRE(geometry.lods.size() == 1);
        REQUIRE(geometry.lods[0].size() == 1);
        const test::engine_format::Submesh &submesh{geometry.lods[0][0]};
        CHECK(submesh.vertex_count == 24);
        CHECK(submesh.index_count == 36);
        CHECK(submesh.index_size == 2);
        CHECK(submesh.elements_type == 3);
        CHECK(submesh.elements_size == sizeof(elements::StaticNormalTexture));
        CHECK(submesh.primitive_topology == 4);
        REQUIRE(submesh.positions.size() == mesh.position_buffer.size());
        CHECK(std::memcmp(submesh.positions.data(), mesh.position_buffer.data(), mesh.position_buffer.size()) == 0);
    }

    TEST_CASE("three LODs keep their thresholds and order")
    {
        const GeometryImportSettings settings{import_settings()};
        std::expected<Scene, FbxImportError> scene{load_fbx(test_file, settings, nullptr)};
        REQUIRE(scene);
        process_scene(*scene, settings, nullptr);

        const std::vector<u8> blob{pack_geometry_for_engine(scene->lod_groups[0])};
        const test::engine_format::Geometry geometry{require_value(test::engine_format::read_geometry(blob))};
        REQUIRE(geometry.thresholds.size() == 3);
        CHECK(geometry.thresholds[0] == doctest::Approx(-1.f));
        CHECK(geometry.thresholds[1] == doctest::Approx(5.f));
        CHECK(geometry.thresholds[2] == doctest::Approx(20.f));
        REQUIRE(geometry.lods.size() == 3);

        const std::array<std::array<std::pair<u32, u32>, 2>, 2> expected_counts{{
            {{{16, 24}, {8, 12}}},
            {{{16, 24}, {8, 12}}},
        }};
        REQUIRE(geometry.lods[0].size() == 2);
        REQUIRE(geometry.lods[1].size() == 2);
        REQUIRE(geometry.lods[2].size() == 1);
        for (size_t lod_index{}; lod_index < 2; ++lod_index)
        {
            for (size_t mesh_index{}; mesh_index < 2; ++mesh_index)
            {
                CHECK(
                    geometry.lods[lod_index][mesh_index].vertex_count == expected_counts[lod_index][mesh_index].first);
                CHECK(
                    geometry.lods[lod_index][mesh_index].index_count == expected_counts[lod_index][mesh_index].second);
            }
        }
        CHECK(geometry.lods[2][0].vertex_count == 9);
        CHECK(geometry.lods[2][0].index_count == 15);
    }

    TEST_CASE("indices switch from 16 to 32 bits at 65,536 vertices")
    {
        LodGroup lod{};
        lod.name = "boundary";
        lod.meshes.push_back(make_boundary_mesh(65535));
        lod.meshes.push_back(make_boundary_mesh(65536));

        const std::vector<u8> blob{pack_geometry_for_engine(lod)};
        const test::engine_format::Geometry geometry{require_value(test::engine_format::read_geometry(blob))};
        REQUIRE(geometry.lods.size() == 1);
        REQUIRE(geometry.lods[0].size() == 2);
        const test::engine_format::Submesh &u16_mesh{geometry.lods[0][0]};
        const test::engine_format::Submesh &u32_mesh{geometry.lods[0][1]};
        CHECK(u16_mesh.vertex_count == 65535);
        CHECK(u16_mesh.index_size == 2);
        CHECK(u32_mesh.vertex_count == 65536);
        CHECK(u32_mesh.index_size == 4);
        for (const test::engine_format::Submesh *const mesh : {&u16_mesh, &u32_mesh})
        {
            CHECK(is_aligned(mesh->positions));
            CHECK(is_aligned(mesh->elements));
            CHECK(is_aligned(mesh->indices));
        }
        u16 last_u16{};
        std::memcpy(&last_u16, u16_mesh.indices.data() + u16_mesh.indices.size() - sizeof(u16), sizeof(u16));
        CHECK(last_u16 == 65534);
        u32 last_u32{};
        std::memcpy(&last_u32, u32_mesh.indices.data() + u32_mesh.indices.size() - sizeof(u32), sizeof(u32));
        CHECK(last_u32 == 65535);
    }

    TEST_CASE("a truncated blob is rejected by the reader")
    {
        const PrimitiveInitInfo info{.type = PrimitiveMeshType::cube};
        std::expected<Scene, PrimitiveError> scene{create_primitive_mesh(info)};
        REQUIRE(scene);
        const GeometryImportSettings settings{.calculate_normals = 1, .calculate_tangents = 1};
        process_scene(*scene, settings, nullptr);

        std::vector<u8> blob{pack_geometry_for_engine(scene->lod_groups[0])};
        REQUIRE_FALSE(blob.empty());
        blob.pop_back();
        CHECK_FALSE(test::engine_format::read_geometry(blob));
    }

    TEST_CASE("a texture packs its header and every mip")
    {
        TextureData data{};
        data.import_settings = {
            .sources = {std::filesystem::path{PRIMAL_TEST_DATA_DIR} / "Textures" / "pattern_srgb.png"},
            .dimension = TextureDimension::texture_2d,
            .mip_levels = 0,
            .prefer_bc7 = 1,
            .compress = 1,
        };
        import_texture(data);
        REQUIRE(data.info.import_error == ImportError::succeeded);

        const std::vector<u8> blob{pack_texture_for_engine(data)};
        const test::engine_format::Texture texture{require_value(test::engine_format::read_texture(blob))};
        CHECK(texture.width == 64);
        CHECK(texture.height == 64);
        CHECK(texture.mip_levels == 7);
        CHECK(texture.format == DXGI_FORMAT_BC7_UNORM_SRGB);
        CHECK((texture.flags & content::TextureFlags::is_srgb) != 0);
        REQUIRE(texture.slices.size() == 1);
        REQUIRE(texture.slices[0].size() == 7);
        for (u32 mip{}; mip < texture.mip_levels; ++mip)
        {
            size_t row_pitch{};
            size_t slice_pitch{};
            const u32 width{std::max(64u >> mip, 1u)};
            REQUIRE(SUCCEEDED(
                DirectX::ComputePitch(static_cast<DXGI_FORMAT>(texture.format), width, width, row_pitch, slice_pitch)));
            CHECK(texture.slices[0][mip].row_pitch == row_pitch);
            CHECK(texture.slices[0][mip].slice_pitch == slice_pitch);
        }
    }
}
