// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#include "FbxImporter.h"

#include <doctest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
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

class TemporaryDirectory
{
  public:
    TemporaryDirectory()
    {
        const auto ticks{std::chrono::steady_clock::now().time_since_epoch().count()};
        _path = std::filesystem::temp_directory_path() / ("primal-fbx-tests-" + std::to_string(ticks));
        if (!std::filesystem::create_directory(_path))
        {
            throw std::runtime_error{"Could not create temporary directory for FBX tests"};
        }
    }

    ~TemporaryDirectory()
    {
        std::error_code error{};
        std::filesystem::remove_all(_path, error);
    }

    TemporaryDirectory(const TemporaryDirectory &) = delete;
    auto operator=(const TemporaryDirectory &) -> TemporaryDirectory & = delete;
    TemporaryDirectory(TemporaryDirectory &&) = delete;
    auto operator=(TemporaryDirectory &&) -> TemporaryDirectory & = delete;

    [[nodiscard]] auto path() const -> const std::filesystem::path &
    {
        return _path;
    }

  private:
    std::filesystem::path _path;
};

struct Bounds
{
    math::v3 min{.x = 1e9f, .y = 1e9f, .z = 1e9f};
    math::v3 max{.x = -1e9f, .y = -1e9f, .z = -1e9f};
};

auto bounds_of(const Mesh &mesh) -> Bounds
{
    Bounds bounds{};
    for (const math::v3 &position : mesh.positions)
    {
        bounds.min = {
            .x = std::fmin(bounds.min.x, position.x),
            .y = std::fmin(bounds.min.y, position.y),
            .z = std::fmin(bounds.min.z, position.z),
        };
        bounds.max = {
            .x = std::fmax(bounds.max.x, position.x),
            .y = std::fmax(bounds.max.y, position.y),
            .z = std::fmax(bounds.max.z, position.z),
        };
    }
    return bounds;
}

auto check_near(const math::v3 &actual, const math::v3 &expected) -> void
{
    CHECK(actual.x == doctest::Approx(expected.x).epsilon(1e-3));
    CHECK(actual.y == doctest::Approx(expected.y).epsilon(1e-3));
    CHECK(actual.z == doctest::Approx(expected.z).epsilon(1e-3));
}

}

TEST_SUITE("FBX import")
{

    TEST_CASE("load_fbx reads meshes and LOD groups in meters and world space")
    {
        const GeometryImportSettings settings{import_settings()};
        const std::expected<Scene, FbxImportError> result{load_fbx(test_file, settings, nullptr)};
        REQUIRE(result);
        const Scene &scene{*result};

        REQUIRE(scene.lod_groups.size() == 2);
        const LodGroup &crate{scene.lod_groups[0]};
        const LodGroup &panel{scene.lod_groups[1]};
        CHECK(crate.name == "Crate");
        CHECK(panel.name == "Panel");

        REQUIRE(crate.meshes.size() == 3);
        const std::array<std::string_view, 3> lod_names{"Crate_LOD0", "Crate_LOD1", "Crate_LOD2"};
        const std::array<f32, 3> lod_thresholds{-1.f, 5.f, 20.f};
        for (u32 i{0}; i < 3; ++i)
        {
            CHECK(crate.meshes[i].name == lod_names[i]);
            CHECK(crate.meshes[i].lod_id == i);
            CHECK(crate.meshes[i].lod_threshold == doctest::Approx(lod_thresholds[i]));
        }

        for (const Mesh *const box : {&crate.meshes[0], &crate.meshes[1], &panel.meshes[0]})
        {
            CHECK(box->positions.size() == 8);
            CHECK(box->raw_indices.size() == 36);
            CHECK(box->normals.size() == 36);
            CHECK(box->tangents.empty());
            REQUIRE(box->uv_sets.size() == 2);
            CHECK(box->uv_sets[0].size() == 36);
            CHECK(box->uv_sets[1].size() == 36);
            CHECK(box->material_indices.size() == 12);
            CHECK(box->material_used.size() == 2);
        }

        REQUIRE(panel.meshes.size() == 2);
        const Mesh &fan{panel.meshes[1]};
        CHECK(fan.name == "Fan");
        CHECK(fan.positions.size() == 7);
        CHECK(fan.raw_indices.size() == 15);
        CHECK(fan.normals.size() == 15);
        CHECK(fan.uv_sets.size() == 1);
        CHECK(fan.material_indices.empty());
        CHECK(settings.calculate_normals == 0);

        const Bounds crate_bounds{bounds_of(crate.meshes[0])};
        check_near(crate_bounds.min, math::v3{.x = -0.5f, .y = 0.f, .z = -0.5f});
        check_near(crate_bounds.max, math::v3{.x = 0.5f, .y = 1.f, .z = 0.5f});
        const Bounds panel_bounds{bounds_of(panel.meshes[0])};
        check_near(panel_bounds.min, math::v3{.x = 2.6024f, .y = -0.3619f, .z = -1.7972f});
        check_near(panel_bounds.max, math::v3{.x = 3.6762f, .y = 1.4314f, .z = -0.4813f});

        for (const math::v3 &normal : crate.meshes[0].normals)
        {
            CHECK(std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z) == doctest::Approx(1.f));
            CHECK(std::fabs(normal.x) + std::fabs(normal.y) + std::fabs(normal.z) == doctest::Approx(1.f));
        }
        for (const math::v2 &uv : crate.meshes[0].uv_sets[0])
        {
            CHECK((uv.x == 0.f || uv.x == 1.f));
            CHECK((uv.y == 0.f || uv.y == 1.f));
        }
    }

    TEST_CASE("processed meshes are split by material")
    {
        const GeometryImportSettings settings{import_settings()};
        std::expected<Scene, FbxImportError> result{load_fbx(test_file, settings, nullptr)};
        REQUIRE(result);
        process_scene(*result, settings, nullptr);

        struct ExpectedMesh
        {
            std::string_view name;
            u32 lod_id;
            u32 vertices;
            u32 indices;
            f32 threshold;
        };
        const ExpectedMesh crate_expected[]{
            {.name = "Crate_LOD0", .lod_id = 0, .vertices = 16, .indices = 24, .threshold = -1.f},
            {.name = "Crate_LOD0", .lod_id = 0, .vertices = 8, .indices = 12, .threshold = -1.f},
            {.name = "Crate_LOD1", .lod_id = 1, .vertices = 16, .indices = 24, .threshold = 5.f},
            {.name = "Crate_LOD1", .lod_id = 1, .vertices = 8, .indices = 12, .threshold = 5.f},
            {.name = "Crate_LOD2", .lod_id = 2, .vertices = 9, .indices = 15, .threshold = 20.f}};
        const ExpectedMesh panel_expected[]{
            {.name = "Panel", .lod_id = 0, .vertices = 16, .indices = 24, .threshold = -1.f},
            {.name = "Panel", .lod_id = 0, .vertices = 8, .indices = 12, .threshold = -1.f},
            {.name = "Fan", .lod_id = 0, .vertices = 9, .indices = 15, .threshold = -1.f}};

        REQUIRE(result->lod_groups.size() == 2);
        const LodGroup &crate{result->lod_groups[0]};
        const LodGroup &panel{result->lod_groups[1]};
        REQUIRE(crate.meshes.size() == std::size(crate_expected));
        REQUIRE(panel.meshes.size() == std::size(panel_expected));

        const auto check_meshes = [](const LodGroup &lod, const ExpectedMesh *expected, const size_t count)
        {
            for (size_t i{0}; i < count; ++i)
            {
                const Mesh &mesh{lod.meshes[i]};
                CHECK(mesh.name == expected[i].name);
                CHECK(mesh.lod_id == expected[i].lod_id);
                CHECK(mesh.vertices.size() == expected[i].vertices);
                CHECK(mesh.indices.size() == expected[i].indices);
                CHECK(mesh.lod_threshold == doctest::Approx(expected[i].threshold));
                CHECK(mesh.elements_type == elements::ElementType::static_normal_texture);
            }
        };
        check_meshes(crate, crate_expected, std::size(crate_expected));
        check_meshes(panel, panel_expected, std::size(panel_expected));
    }

    TEST_CASE("reversing handedness mirrors z and reverses winding")
    {
        GeometryImportSettings settings{import_settings()};
        settings.reverse_handedness = 1;
        std::expected<Scene, FbxImportError> result{load_fbx(test_file, settings, nullptr)};
        REQUIRE(result);
        REQUIRE(result->lod_groups.size() == 2);
        const Bounds panel_bounds{bounds_of(result->lod_groups[1].meshes[0])};
        check_near(panel_bounds.min, math::v3{.x = 2.6024f, .y = -0.3619f, .z = 0.4813f});
        check_near(panel_bounds.max, math::v3{.x = 3.6762f, .y = 1.4314f, .z = 1.7972f});

        std::expected<Scene, FbxImportError> normal_result{load_fbx(test_file, import_settings(), nullptr)};
        REQUIRE(normal_result);
        process_scene(*result, settings, nullptr);
        process_scene(*normal_result, import_settings(), nullptr);
        const Mesh &reversed{result->lod_groups[1].meshes[0]};
        const Mesh &normal{normal_result->lod_groups[1].meshes[0]};
        REQUIRE(reversed.indices.size() == normal.indices.size());
        const math::v3 &a{reversed.vertices[reversed.indices[0]].position};
        const math::v3 &b{reversed.vertices[reversed.indices[1]].position};
        const math::v3 &c{reversed.vertices[reversed.indices[2]].position};
        const math::v3 &na{normal.vertices[normal.indices[0]].position};
        const math::v3 &nb{normal.vertices[normal.indices[1]].position};
        const math::v3 &nc{normal.vertices[normal.indices[2]].position};
        const math::v3 reversed_normal{
            .x = (b.y - a.y) * (c.z - a.z) - (b.z - a.z) * (c.y - a.y),
            .y = (b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z),
            .z = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x),
        };
        const math::v3 normal_value{
            .x = (nb.y - na.y) * (nc.z - na.z) - (nb.z - na.z) * (nc.y - na.y),
            .y = (nb.z - na.z) * (nc.x - na.x) - (nb.x - na.x) * (nc.z - na.z),
            .z = (nb.x - na.x) * (nc.y - na.y) - (nb.y - na.y) * (nc.x - na.x),
        };
        CHECK(reversed_normal.x == doctest::Approx(normal_value.x));
        CHECK(reversed_normal.y == doctest::Approx(normal_value.y));
        CHECK(reversed_normal.z == doctest::Approx(-normal_value.z));
    }

    TEST_CASE("coalescing keeps the root groups and their meshes")
    {
        GeometryImportSettings settings{import_settings()};
        settings.coalesce_meshes = 1;
        const std::expected<Scene, FbxImportError> result{load_fbx(test_file, settings, nullptr)};
        REQUIRE(result);
        REQUIRE(result->lod_groups.size() == 2);
        CHECK(result->lod_groups[0].name == "Crate");
        CHECK(result->lod_groups[0].meshes.size() == 3);
        CHECK(result->lod_groups[1].name == "Panel");
        CHECK(result->lod_groups[1].meshes.size() == 2);
    }

    TEST_CASE("a missing or malformed file returns a typed error")
    {
        const GeometryImportSettings settings{import_settings()};
        const std::filesystem::path missing{test_file.parent_path() / "NoSuchFile.fbx"};
        const std::expected<Scene, FbxImportError> not_found{load_fbx(missing, settings, nullptr)};
        REQUIRE_FALSE(not_found);
        CHECK(not_found.error() == FbxImportError::file_not_found);

        const TemporaryDirectory temp{};
        const std::filesystem::path malformed_file{temp.path() / "not-an-fbx.fbx"};
        std::ofstream malformed_stream{malformed_file};
        REQUIRE(malformed_stream.is_open());
        malformed_stream << "not an fbx";
        malformed_stream.close();
        REQUIRE(malformed_stream.good());
        const std::expected<Scene, FbxImportError> malformed{load_fbx(malformed_file, settings, nullptr)};
        REQUIRE_FALSE(malformed);
        CHECK(malformed.error() == FbxImportError::bad_file);
    }

    TEST_CASE("a path with spaces and non-ASCII characters imports")
    {
        const TemporaryDirectory temp{};
        const std::filesystem::path directory{temp.path() / std::u8string{u8"fbx test Zoë"}};
        const std::filesystem::path file{directory / std::u8string{u8"a b.fbx"}};
        std::filesystem::create_directories(directory);
        std::filesystem::copy_file(test_file, file);

        const GeometryImportSettings settings{import_settings()};
        const std::expected<Scene, FbxImportError> result{load_fbx(file, settings, nullptr)};
        REQUIRE(result);
        CHECK(result->lod_groups.size() == 2);
    }

    TEST_CASE("concurrent imports produce the same mesh data")
    {
        constexpr size_t num_threads{8};
        constexpr size_t imports_per_thread{4};
        const GeometryImportSettings settings{import_settings()};
        const std::expected<Scene, FbxImportError> reference{load_fbx(test_file, settings, nullptr)};
        REQUIRE(reference);

        std::array<bool, num_threads> matches{};
        {
            std::vector<std::jthread> threads;
            for (size_t thread_index{0}; thread_index < num_threads; ++thread_index)
            {
                threads.emplace_back(
                    [&reference, &settings, &matches, thread_index]
                    {
                        for (size_t import_index{0}; import_index < imports_per_thread; ++import_index)
                        {
                            const std::expected<Scene, FbxImportError> imported{load_fbx(test_file, settings, nullptr)};
                            if (!imported || imported->lod_groups.size() != reference->lod_groups.size())
                            {
                                return;
                            }
                            for (size_t lod_index{0}; lod_index < reference->lod_groups.size(); ++lod_index)
                            {
                                const LodGroup &expected_lod{reference->lod_groups[lod_index]};
                                const LodGroup &actual_lod{imported->lod_groups[lod_index]};
                                if (actual_lod.name != expected_lod.name ||
                                    actual_lod.meshes.size() != expected_lod.meshes.size())
                                {
                                    return;
                                }
                                for (size_t mesh_index{0}; mesh_index < expected_lod.meshes.size(); ++mesh_index)
                                {
                                    const Mesh &expected_mesh{expected_lod.meshes[mesh_index]};
                                    const Mesh &actual_mesh{actual_lod.meshes[mesh_index]};
                                    if (actual_mesh.positions.size() != expected_mesh.positions.size() ||
                                        actual_mesh.raw_indices.size() != expected_mesh.raw_indices.size())
                                    {
                                        return;
                                    }
                                }
                            }
                        }
                        matches[thread_index] = true;
                    });
            }
        }
        for (const bool matched : matches)
        {
            CHECK(matched);
        }
    }

    TEST_CASE("summarize counts each processed LOD group")
    {
        const GeometryImportSettings settings{import_settings()};
        std::expected<Scene, FbxImportError> result{load_fbx(test_file, settings, nullptr)};
        REQUIRE(result);
        process_scene(*result, settings, nullptr);

        const std::vector<LodGroupSummary> summaries{summarize(*result)};
        REQUIRE(summaries.size() == 2);
        CHECK(summaries[0].name == "Crate");
        CHECK(summaries[0].mesh_count == 3);
        CHECK(summaries[1].name == "Panel");
        CHECK(summaries[1].mesh_count == 2);

        for (size_t i{0}; i < summaries.size(); ++i)
        {
            u32 vertex_count{};
            u32 index_count{};
            for (const Mesh &mesh : result->lod_groups[i].meshes)
            {
                vertex_count += static_cast<u32>(mesh.vertices.size());
                index_count += static_cast<u32>(mesh.indices.size());
            }
            CHECK(summaries[i].vertex_count == vertex_count);
            CHECK(summaries[i].index_count == index_count);
        }
    }

    TEST_CASE("benchmark: FBX import of LabScene" * doctest::skip())
    {
        std::string source_directory;
#if PRIMAL_PLATFORM_WINDOWS
        char *source_directory_value{nullptr};
        size_t source_directory_size{};
        if (_dupenv_s(&source_directory_value, &source_directory_size, "PRIMAL_TEST_ASSET_SOURCES") == 0 &&
            source_directory_value != nullptr)
        {
            source_directory = source_directory_value;
        }
        std::free(source_directory_value);
#else
        if (const char *const value{std::getenv("PRIMAL_TEST_ASSET_SOURCES")})
        {
            source_directory = value;
        }
#endif
        if (source_directory.empty())
        {
            MESSAGE("Set PRIMAL_TEST_ASSET_SOURCES to the local test asset folder to benchmark LabScene.fbx");
            return;
        }

        const std::filesystem::path file{std::filesystem::path{source_directory} / "LabScene.fbx"};
        if (!std::filesystem::is_regular_file(file))
        {
            MESSAGE("LabScene benchmark asset is missing: " << file.string());
            return;
        }

        const GeometryImportSettings settings{import_settings()};
        const auto start{std::chrono::steady_clock::now()};
        auto scene{load_fbx(file, settings, nullptr)};
        REQUIRE(scene);
        process_scene(*scene, settings, nullptr);
        const auto elapsed{
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)};
        MESSAGE("LabScene import and processing: " << elapsed.count() << " ms");
        CHECK_FALSE(scene->lod_groups.empty());
    }
}
