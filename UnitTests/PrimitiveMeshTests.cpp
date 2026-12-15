// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Geometry.h"
#include "PrimitiveMesh.h"

#include <doctest.h>

#include <cmath>
#include <cstring>
#include <expected>

using namespace primal;

TEST_SUITE("primitive meshes")
{

    TEST_CASE("every implemented primitive makes one mesh with unit normals")
    {
        using namespace tools;

        const GeometryImportSettings settings{.calculate_normals = 1, .calculate_tangents = 1};
        const PrimitiveInitInfo infos[]{
            {.type = PrimitiveMeshType::plane},
            {.type = PrimitiveMeshType::cube},
            {.type = PrimitiveMeshType::uv_sphere, .segments = {16, 12, 1}},
        };

        for (const PrimitiveInitInfo &info : infos)
        {
            std::expected<Scene, PrimitiveError> scene{create_primitive_mesh(info)};
            REQUIRE(scene);
            REQUIRE(scene->lod_groups.size() == 1);
            REQUIRE(scene->lod_groups[0].meshes.size() == 1);

            process_scene(*scene, settings, nullptr);
            const Mesh &mesh{scene->lod_groups[0].meshes[0]};
            REQUIRE(mesh.indices.size() % 3 == 0);

            for (const Vertex &vertex : mesh.vertices)
            {
                const f32 normal_length{std::sqrt(
                    vertex.normal.x * vertex.normal.x + vertex.normal.y * vertex.normal.y +
                    vertex.normal.z * vertex.normal.z)};
                const f32 tangent_length{std::sqrt(
                    vertex.tangent.x * vertex.tangent.x + vertex.tangent.y * vertex.tangent.y +
                    vertex.tangent.z * vertex.tangent.z)};
                CHECK(normal_length == doctest::Approx(1.f));
                CHECK(tangent_length == doctest::Approx(1.f));
            }
        }
    }

    TEST_CASE("a cube has 24 vertices and 36 indices")
    {
        using namespace tools;

        const PrimitiveInitInfo info{.type = PrimitiveMeshType::cube};
        std::expected<Scene, PrimitiveError> scene{create_primitive_mesh(info)};
        REQUIRE(scene);
        const GeometryImportSettings settings{.calculate_normals = 1, .calculate_tangents = 1};
        process_scene(*scene, settings, nullptr);

        const Mesh &mesh{scene->lod_groups[0].meshes[0]};
        CHECK(mesh.vertices.size() == std::size_t{24});
        CHECK(mesh.indices.size() == std::size_t{36});
    }

    TEST_CASE("a plane with 2x3 segments has 12 vertices and 36 indices")
    {
        using namespace tools;

        const PrimitiveInitInfo info{.type = PrimitiveMeshType::plane, .segments = {2, 1, 3}};
        std::expected<Scene, PrimitiveError> scene{create_primitive_mesh(info)};
        REQUIRE(scene);
        const GeometryImportSettings settings{.calculate_normals = 1, .calculate_tangents = 1};
        process_scene(*scene, settings, nullptr);

        const Mesh &mesh{scene->lod_groups[0].meshes[0]};
        CHECK(mesh.vertices.size() == std::size_t{12});
        CHECK(mesh.indices.size() == std::size_t{36});
    }

    TEST_CASE("primitives without a generator say so")
    {
        using namespace tools;

        const PrimitiveMeshType unsupported[]{
            PrimitiveMeshType::ico_sphere, PrimitiveMeshType::cylinder, PrimitiveMeshType::capsule};
        for (const PrimitiveMeshType type : unsupported)
        {
            const PrimitiveInitInfo info{.type = type};
            std::expected<Scene, PrimitiveError> scene{create_primitive_mesh(info)};
            REQUIRE_FALSE(scene);
            CHECK(scene.error() == PrimitiveError::not_implemented);
        }
    }

    TEST_CASE("a zero or negative size is refused")
    {
        using namespace tools;

        const PrimitiveInitInfo zero_size{.type = PrimitiveMeshType::cube, .size = {.x = 0.f, .y = 1.f, .z = 1.f}};
        std::expected<Scene, PrimitiveError> zero_result{create_primitive_mesh(zero_size)};
        REQUIRE_FALSE(zero_result);
        CHECK(zero_result.error() == PrimitiveError::bad_size);

        const PrimitiveInitInfo negative_size{.type = PrimitiveMeshType::cube, .size = {.x = 1.f, .y = -1.f, .z = 1.f}};
        std::expected<Scene, PrimitiveError> negative_result{create_primitive_mesh(negative_size)};
        REQUIRE_FALSE(negative_result);
        CHECK(negative_result.error() == PrimitiveError::bad_size);
    }

    TEST_CASE("pack_data writes the editor format into the vector")
    {
        using namespace tools;

        const PrimitiveInitInfo info{.type = PrimitiveMeshType::cube};
        std::expected<Scene, PrimitiveError> scene{create_primitive_mesh(info)};
        REQUIRE(scene);
        scene->name = "cube scene";
        const GeometryImportSettings settings{.calculate_normals = 1, .calculate_tangents = 1};
        process_scene(*scene, settings, nullptr);

        SceneData data{};
        pack_data(*scene, data);
        REQUIRE_FALSE(data.buffer.empty());

        u32 name_size{};
        std::memcpy(&name_size, data.buffer.data(), sizeof(name_size));
        REQUIRE(static_cast<std::size_t>(name_size) == scene->name.size());
        CHECK(std::memcmp(data.buffer.data() + sizeof(name_size), scene->name.data(), name_size) == 0);
    }
}
