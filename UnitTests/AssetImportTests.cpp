// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "AssetImport.h"
#include "Common/PrimitiveTypes.h"
#include "Content/ContentToEngine.h"
#include "EngineFormatReader.h"
#include "TestFolder.h"
#include "TestPictures.h"
#include "ToolsCommon.h"

#include <DirectXTex.h>
#include <doctest.h>

#include <array>
#include <expected>
#include <filesystem>
#include <ostream> // doctest prints strings with it (MSVC)
#include <string>
#include <utility>
#include <vector>

using namespace primal;
using namespace primal::tools;

namespace
{

auto read(const std::expected<std::vector<u8>, AssetImportError> &bytes) -> test::engine_format::Texture
{
    REQUIRE(bytes);
    const auto texture{test::engine_format::read_texture(*bytes)};
    REQUIRE(texture);
    return texture.value_or(test::engine_format::Texture{});
}

}

TEST_SUITE_BEGIN("asset import");

TEST_CASE("Several images make an array, a volume or a cube")
{
    const TestFolder folder;
    for (const TextureFormat format : {TextureFormat::automatic, TextureFormat::rgba8, TextureFormat::rgba16f})
    {
        CAPTURE(std::to_underlying(format));
        ImageSettings settings{.sources = write_pictures(folder.path(), 6), .format = format};
        const auto array{read(import_image(settings))};
        CHECK(array.array_size == 6);
        CHECK(array.mip_levels == 5);
        CHECK(array.slices.size() == 6);
        CHECK((array.flags & (content::TextureFlags::is_cube_map | content::TextureFlags::is_volume_map)) == 0);

        settings.shape = TextureShape::volume;
        const auto volume{read(import_image(settings))};
        CHECK(volume.array_size == 6); // its depth
        CHECK(volume.mip_levels == 5);
        CHECK((volume.flags & content::TextureFlags::is_volume_map) != 0);

        settings.shape = TextureShape::cube;
        const auto cube{read(import_image(settings))};
        CHECK(cube.array_size == 6);
        CHECK((cube.flags & content::TextureFlags::is_cube_map) != 0);

        const bool is_float{format == TextureFormat::rgba16f};
        for (const auto &texture : {array, volume, cube})
        {
            CHECK(texture.width == 16);
            CHECK(((texture.flags & content::TextureFlags::is_hdr) != 0) == is_float);
            CHECK(
                DirectX::IsCompressed(static_cast<DXGI_FORMAT>(texture.format)) ==
                (format == TextureFormat::automatic));
        }
    }
}

TEST_CASE("The slices of an uncompressed volume keep their order")
{
    const TestFolder folder;
    const ImageSettings settings{
        .sources = write_pictures(folder.path(), 4),
        .shape = TextureShape::volume,
        .format = TextureFormat::rgba16f,
        .mip_levels = 1};
    const auto bytes{import_image(settings)};
    const auto texture{read(bytes)};
    REQUIRE(texture.array_size == 4);
    // After the six numbers of the texture and the two pitches: 16 pixels of 8 bytes in a row, 16 rows in a slice.
    constexpr size_t start{8 * sizeof(u32)};
    constexpr size_t slice{16 * 16 * 8};
    REQUIRE(bytes->size() == start + 4 * slice);
    for (u32 z{1}; z < 4; ++z)
    {
        // The high byte of the first pixel's red: a brighter picture never has a smaller one.
        CHECK((*bytes)[start + z * slice + 1] >= (*bytes)[start + (z - 1) * slice + 1]);
    }
    CHECK((*bytes)[start + 3 * slice + 1] > (*bytes)[start + 1]);
}

TEST_CASE("An image import says what is wrong with its sources")
{
    const TestFolder folder;
    std::vector<std::filesystem::path> files{write_pictures(folder.path(), 2)};
    const auto error_of{[](const ImageSettings &settings)
                        {
                            const auto result{import_image(settings)};
                            REQUIRE(!result);
                            return result.error();
                        }};
    CHECK(error_of({}) == AssetImportError::missing_source);
    CHECK(error_of({.sources = {files[0], folder.path() / "none.png"}}) == AssetImportError::missing_source);
    write_text(folder.path() / "broken.png", "nothing");
    CHECK(error_of({.sources = {folder.path() / "broken.png"}}) == AssetImportError::bad_source);
    CHECK(error_of({.sources = files, .shape = TextureShape::cube}) == AssetImportError::needs_six_images);
    files.push_back(folder.path() / "small.bmp");
    write_picture(files.back(), 8, 20);
    CHECK(error_of({.sources = files}) == AssetImportError::different_sizes);
    CHECK(
        error_of(
            {.sources =
                 {std::filesystem::path{PRIMAL_TEST_DATA_DIR} / "Textures/pattern_srgb.png",
                  std::filesystem::path{PRIMAL_TEST_DATA_DIR} / "Textures/pattern_16bit.png"}}) ==
        AssetImportError::different_formats);
}

TEST_CASE("An FBX import says what is wrong with its file, and how far it is")
{
    const TestFolder folder;
    const GeometryImportSettings settings{
        .smoothing_angle = 178.f,
        .calculate_normals = 0,
        .calculate_tangents = 1,
        .reverse_handedness = 0,
        .import_embedded_textures = 0,
        .import_animations = 0,
        .coalesce_meshes = 0};
    CHECK(import_fbx(folder.path() / "none.fbx", settings, nullptr).error() == AssetImportError::missing_source);
    CHECK(list_lod_groups(folder.path() / "none.fbx", settings).error() == AssetImportError::missing_source);
    write_text(folder.path() / "broken.fbx", "nothing");
    CHECK(import_fbx(folder.path() / "broken.fbx", settings, nullptr).error() == AssetImportError::bad_source);
    CHECK(list_lod_groups(folder.path() / "broken.fbx", settings).error() == AssetImportError::bad_source);

    const std::filesystem::path file{std::filesystem::path{PRIMAL_TEST_DATA_DIR} / "ImportTest.fbx"};
    const auto groups{list_lod_groups(file, settings)};
    REQUIRE(groups);
    CHECK(*groups == std::vector<std::string>{"Crate", "Panel"});

    u32 calls{0};
    f32 last{0.f};
    Progression progress{[&](const u32 value, const u32 max_value)
                         {
                             ++calls;
                             last = max_value == 0 ? 0.f : static_cast<f32>(value) / static_cast<f32>(max_value);
                         }};
    const auto scene{import_fbx(file, settings, &progress)};
    REQUIRE(scene);
    CHECK(calls > 2);
    CHECK(last == 1.f);
    REQUIRE(scene->lod_groups.size() == 2);
    const auto bytes{pack_mesh(scene->lod_groups[0])};
    REQUIRE(bytes);
    CHECK(test::engine_format::read_geometry(*bytes));
}

TEST_SUITE_END();
