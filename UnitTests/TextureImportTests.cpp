// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EngineFormatReader.h"
#include "EnvMapProcessing.h"
#include "ImageLoading.h"
#include "TextureImporter.h"

#include <DirectXTex.h>
#include <doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace primal;
using namespace primal::tools;
using DirectX::Compress;
using DirectX::Convert;
using DirectX::DDS_FLAGS_NONE;
using DirectX::Image;
using DirectX::SaveToDDSFile;
using DirectX::SaveToHDRFile;
using DirectX::SaveToTGAFile;
using DirectX::ScratchImage;
using DirectX::TEX_COMPRESS_BC7_QUICK;
using DirectX::TEX_COMPRESS_DEFAULT;
using DirectX::TEX_COMPRESS_FLAGS;
using DirectX::TEX_FILTER_DEFAULT;
using DirectX::TEX_THRESHOLD_DEFAULT;

namespace
{

constexpr u32 texture_size{64};

struct Subresource
{
    u32 width;
    u32 height;
    u32 row_pitch;
    u32 slice_pitch;
    std::span<const u8> bytes;
};

class TempFolder
{
  public:
    TempFolder()
        : _path{
              std::filesystem::temp_directory_path() /
              ("primal_texture_tests_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))}
    {
        std::filesystem::create_directories(_path);
    }

    TempFolder(const TempFolder &) = delete;

    auto operator=(const TempFolder &) -> TempFolder & = delete;

    ~TempFolder()
    {
        std::error_code error{};
        std::filesystem::remove_all(_path, error);
    }

    [[nodiscard]] auto path() const -> const std::filesystem::path &
    {
        return _path;
    }

    [[nodiscard]] auto file(const std::string &name) const -> std::filesystem::path
    {
        return _path / name;
    }

  private:
    std::filesystem::path _path;
};

[[nodiscard]] auto data_file(const char *const name) -> std::filesystem::path
{
    return std::filesystem::path{PRIMAL_TEST_DATA_DIR} / "Textures" / name;
}

[[nodiscard]] auto pattern(const u32 x, const u32 y) -> std::array<u8, 4>
{
    return {
        static_cast<u8>((x * 4) % 256),
        static_cast<u8>((y * 4) % 256),
        static_cast<u8>(((x + y) * 2) % 256),
        static_cast<u8>(255 - x)};
}

[[nodiscard]] auto read_file(const std::filesystem::path &path) -> std::vector<u8>
{
    std::ifstream file{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{file}, {}};
}

[[nodiscard]] auto to_wide(const std::filesystem::path &path) -> std::wstring
{
    const std::string value{path.string()};
    return {value.begin(), value.end()};
}

[[nodiscard]] auto subresources(const TextureData &data) -> std::vector<Subresource>
{
    std::vector<Subresource> result;
    size_t offset{};
    while (offset < data.subresource_data.size())
    {
        if (data.subresource_data.size() - offset < sizeof(u32) * 4)
        {
            return {};
        }
        std::array<u32, 4> header{};
        std::memcpy(header.data(), data.subresource_data.data() + offset, sizeof(header));
        offset += sizeof(header);
        if (header[3] > data.subresource_data.size() - offset)
        {
            return {};
        }
        result.push_back(
            {.width = header[0],
             .height = header[1],
             .row_pitch = header[2],
             .slice_pitch = header[3],
             .bytes = std::span<const u8>{data.subresource_data}.subspan(offset, header[3])});
        offset += header[3];
    }
    return result;
}

[[nodiscard]] auto import_file(
    const std::filesystem::path &path,
    const u32 mip_levels = 1,
    const bool compress = false,
    const DXGI_FORMAT output_format = DXGI_FORMAT_UNKNOWN,
    const bool prefer_bc7 = false) -> TextureData
{
    TextureData data{};
    data.import_settings = {
        .sources = {path},
        .dimension = TextureDimension::texture_2d,
        .mip_levels = mip_levels,
        .alpha_threshold = 0.5f,
        .prefer_bc7 = prefer_bc7,
        .output_format = static_cast<u32>(output_format),
        .compress = compress,
        .cubemap_size = 16,
        .mirror_cubemap = 0,
        .prefilter_cubemap = 0,
    };
    import_texture(data);
    return data;
}

[[nodiscard]] auto noise_image(const u32 width, const u32 height) -> ScratchImage
{
    ScratchImage scratch;
    REQUIRE(SUCCEEDED(scratch.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1)));
    const Image &image{*scratch.GetImage(0, 0, 0)};
    u32 state{12345};
    for (u32 y{}; y < height; ++y)
    {
        for (u32 x{}; x < width; ++x)
        {
            state = state * 1664525u + 1013904223u;
            u8 *const pixel{image.pixels + y * image.rowPitch + x * 4};
            pixel[0] = static_cast<u8>(state >> 24);
            pixel[1] = static_cast<u8>((x * 255) / width);
            pixel[2] = static_cast<u8>((y * 255) / height);
            pixel[3] = 255;
        }
    }
    return scratch;
}

}

TEST_SUITE("texture import")
{

    TEST_CASE("colour space chunks decide sRGB")
    {
        CHECK(is_srgb_file(read_file(data_file("pattern_srgb.png"))));
        CHECK(is_srgb_file(read_file(data_file("pattern_gamma.png"))));
        CHECK(is_srgb_file(read_file(data_file("gradient_exif_srgb.jpg"))));
        CHECK_FALSE(is_srgb_file(read_file(data_file("pattern_linear.png"))));
        CHECK_FALSE(is_srgb_file(read_file(data_file("gradient.jpg"))));
    }

    TEST_CASE("PNG files import as RGBA with their pixels")
    {
        struct Case
        {
            const char *file;
            DXGI_FORMAT format;
        };
        constexpr std::array cases{
            Case{.file = "pattern_srgb.png", .format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB},
            Case{.file = "pattern_gamma.png", .format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB},
            Case{.file = "pattern_linear.png", .format = DXGI_FORMAT_R8G8B8A8_UNORM},
        };
        for (const Case &test_case : cases)
        {
            CAPTURE(test_case.file);
            const TextureData data{import_file(data_file(test_case.file))};
            REQUIRE(data.info.import_error == ImportError::succeeded);
            CHECK(data.info.width == texture_size);
            CHECK(data.info.height == texture_size);
            CHECK(data.info.format == test_case.format);
            const std::vector<Subresource> images{subresources(data)};
            REQUIRE(images.size() == 1);
            for (u32 y{}; y < texture_size; ++y)
            {
                for (u32 x{}; x < texture_size; ++x)
                {
                    CHECK(
                        std::memcmp(
                            images[0].bytes.data() + y * images[0].row_pitch + x * 4, pattern(x, y).data(), 4) == 0);
                }
            }
        }
    }

    TEST_CASE("16-bit PNG files import as 16-bit RGBA")
    {
        const TextureData data{import_file(data_file("pattern_16bit.png"))};
        REQUIRE(data.info.import_error == ImportError::succeeded);
        CHECK(data.info.format == DXGI_FORMAT_R16G16B16A16_UNORM);
        const std::vector<Subresource> images{subresources(data)};
        REQUIRE(images.size() == 1);
        std::array<u16, 4> pixel{};
        std::memcpy(pixel.data(), images[0].bytes.data() + 5 * images[0].row_pitch + 7 * 8, sizeof(pixel));
        const std::array<u8, 4> expected{pattern(7, 5)};
        for (size_t channel{}; channel < pixel.size(); ++channel)
        {
            CHECK(pixel[channel] == expected[channel] * 257);
        }
    }

    TEST_CASE("JPEG and BMP files import as RGBA")
    {
        const TextureData jpeg{import_file(data_file("gradient_exif_srgb.jpg"))};
        const TextureData bmp{import_file(data_file("pattern.bmp"))};
        REQUIRE(jpeg.info.import_error == ImportError::succeeded);
        REQUIRE(bmp.info.import_error == ImportError::succeeded);
        CHECK(jpeg.info.format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        CHECK(bmp.info.format == DXGI_FORMAT_R8G8B8A8_UNORM);
        CHECK(subresources(jpeg)[0].bytes.size() > 0);
        CHECK(subresources(bmp)[0].bytes.size() > 0);
    }

    TEST_CASE("TGA, HDR and DDS files import")
    {
        const TempFolder folder;
        const ScratchImage source{noise_image(48, 40)};
        const Image &image{*source.GetImage(0, 0, 0)};
        const std::filesystem::path tga{folder.file("noise.tga")};
        const std::filesystem::path dds{folder.file("noise.dds")};
        REQUIRE(SUCCEEDED(SaveToTGAFile(image, to_wide(tga).c_str())));
        REQUIRE(SUCCEEDED(SaveToDDSFile(image, DDS_FLAGS_NONE, to_wide(dds).c_str())));
        for (const std::filesystem::path &path : {tga, dds})
        {
            const TextureData data{import_file(path)};
            REQUIRE(data.info.import_error == ImportError::succeeded);
            CHECK(data.info.format == DXGI_FORMAT_R8G8B8A8_UNORM);
            CHECK(std::memcmp(subresources(data)[0].bytes.data(), image.pixels, image.slicePitch) == 0);
        }

        ScratchImage hdr_source;
        REQUIRE(SUCCEEDED(Convert(image, DXGI_FORMAT_R32G32B32A32_FLOAT, TEX_FILTER_DEFAULT, 0.5f, hdr_source)));
        const std::filesystem::path hdr{folder.file("noise.hdr")};
        REQUIRE(SUCCEEDED(SaveToHDRFile(*hdr_source.GetImage(0, 0, 0), to_wide(hdr).c_str())));
        const TextureData hdr_data{import_file(hdr)};
        REQUIRE(hdr_data.info.import_error == ImportError::succeeded);
        CHECK(hdr_data.info.format == DXGI_FORMAT_R32G32B32A32_FLOAT);
        CHECK((hdr_data.info.flags & content::TextureFlags::is_hdr) != 0);
    }

    TEST_CASE("a missing file is reported")
    {
        const TextureData data{import_file(data_file("missing.png"))};
        CHECK(data.info.import_error == ImportError::file_not_found);
    }

    TEST_CASE("the alpha threshold reaches block compression")
    {
        ScratchImage source;
        REQUIRE(SUCCEEDED(source.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, 8, 8, 1, 1)));
        const Image &image{*source.GetImage(0, 0, 0)};
        for (size_t offset{}; offset < image.slicePitch; offset += 4)
        {
            image.pixels[offset] = 100;
            image.pixels[offset + 1] = 100;
            image.pixels[offset + 2] = 100;
            image.pixels[offset + 3] = 128;
        }
        ScratchImage opaque;
        ScratchImage transparent;
        REQUIRE(SUCCEEDED(compress_strips(image, DXGI_FORMAT_BC1_UNORM, opaque, 0.f)));
        REQUIRE(SUCCEEDED(compress_strips(image, DXGI_FORMAT_BC1_UNORM, transparent, 0.6f)));
        const Image &opaque_image{*opaque.GetImage(0, 0, 0)};
        const Image &transparent_image{*transparent.GetImage(0, 0, 0)};
        REQUIRE(opaque_image.slicePitch == transparent_image.slicePitch);
        CHECK(std::memcmp(opaque_image.pixels, transparent_image.pixels, opaque_image.slicePitch) != 0);
    }

    TEST_CASE("a full mip chain")
    {
        const TextureData data{import_file(data_file("pattern_linear.png"), 0)};
        REQUIRE(data.info.import_error == ImportError::succeeded);
        CHECK(data.info.mip_levels == 7);
        const std::vector<Subresource> images{subresources(data)};
        REQUIRE(images.size() == 7);
        CHECK(images.back().width == 1);
        CHECK(images.back().height == 1);
    }

    TEST_CASE("block compression in strips is identical to one-go compression")
    {
        for (const std::pair<u32, u32> &size : {std::pair{64u, 136u}, std::pair{102u, 70u}})
        {
            const ScratchImage source{noise_image(size.first, size.second)};
            const Image &image{*source.GetImage(0, 0, 0)};
            for (const DXGI_FORMAT format : {DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC3_UNORM, DXGI_FORMAT_BC7_UNORM})
            {
                ScratchImage actual;
                REQUIRE(SUCCEEDED(compress_strips(image, format, actual)));
                ScratchImage expected;
                REQUIRE(SUCCEEDED(Compress(image, format, TEX_COMPRESS_BC7_QUICK, 0.5f, expected)));
                const Image &actual_image{*actual.GetImage(0, 0, 0)};
                const Image &expected_image{*expected.GetImage(0, 0, 0)};
                REQUIRE(actual_image.slicePitch == expected_image.slicePitch);
                CHECK(std::memcmp(actual_image.pixels, expected_image.pixels, actual_image.slicePitch) == 0);
            }
        }
    }

    TEST_CASE("the output format follows image content and explicit requests")
    {
        const TextureData bc1{import_file(data_file("pattern.bmp"), 1, true)};
        const TextureData bc7{import_file(data_file("pattern.bmp"), 1, true, DXGI_FORMAT_UNKNOWN, true)};
        REQUIRE(bc1.info.import_error == ImportError::succeeded);
        REQUIRE(bc7.info.import_error == ImportError::succeeded);
        CHECK(bc1.info.format == DXGI_FORMAT_BC1_UNORM);
        CHECK(bc7.info.format == DXGI_FORMAT_BC7_UNORM);

        const TempFolder folder;
        ScratchImage srgb_source;
        REQUIRE(SUCCEEDED(srgb_source.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, 32, 32, 1, 1)));
        const Image &srgb_image{*srgb_source.GetImage(0, 0, 0)};
        for (size_t offset{}; offset < srgb_image.slicePitch; offset += 4)
        {
            srgb_image.pixels[offset] = 128;
            srgb_image.pixels[offset + 1] = 128;
            srgb_image.pixels[offset + 2] = 128;
            srgb_image.pixels[offset + 3] = 255;
        }
        const std::filesystem::path srgb_file{folder.file("opaque-srgb.dds")};
        REQUIRE(SUCCEEDED(SaveToDDSFile(srgb_image, DDS_FLAGS_NONE, to_wide(srgb_file).c_str())));
        ScratchImage hdr_source;
        REQUIRE(SUCCEEDED(Convert(srgb_image, DXGI_FORMAT_R32G32B32A32_FLOAT, TEX_FILTER_DEFAULT, 0.5f, hdr_source)));
        const std::filesystem::path hdr_file{folder.file("opaque.hdr")};
        REQUIRE(SUCCEEDED(SaveToHDRFile(*hdr_source.GetImage(0, 0, 0), to_wide(hdr_file).c_str())));
        const TextureData srgb_bc1{import_file(srgb_file, 1, true)};
        const TextureData srgb_bc7{import_file(srgb_file, 1, true, DXGI_FORMAT_UNKNOWN, true)};
        REQUIRE(srgb_bc1.info.import_error == ImportError::succeeded);
        REQUIRE(srgb_bc7.info.import_error == ImportError::succeeded);
        CHECK(srgb_bc1.info.format == DXGI_FORMAT_BC1_UNORM_SRGB);
        CHECK(srgb_bc7.info.format == DXGI_FORMAT_BC7_UNORM_SRGB);

        ScratchImage gray_source;
        REQUIRE(SUCCEEDED(gray_source.Initialize2D(DXGI_FORMAT_R8_UNORM, 32, 32, 1, 1)));
        const std::filesystem::path gray{folder.file("gray.dds")};
        REQUIRE(SUCCEEDED(SaveToDDSFile(*gray_source.GetImage(0, 0, 0), DDS_FLAGS_NONE, to_wide(gray).c_str())));
        const TextureData bc4{import_file(gray, 1, true)};
        REQUIRE(bc4.info.import_error == ImportError::succeeded);
        CHECK(bc4.info.format == DXGI_FORMAT_BC4_UNORM);

        ScratchImage normals_source;
        REQUIRE(SUCCEEDED(normals_source.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, 32, 32, 1, 1)));
        const Image &normals{*normals_source.GetImage(0, 0, 0)};
        for (size_t offset{}; offset < normals.slicePitch; offset += 4)
        {
            normals.pixels[offset] = 128;
            normals.pixels[offset + 1] = 128;
            normals.pixels[offset + 2] = 255;
            normals.pixels[offset + 3] = 255;
        }
        const std::filesystem::path normal_file{folder.file("normals.tga")};
        REQUIRE(SUCCEEDED(SaveToTGAFile(normals, to_wide(normal_file).c_str())));
        TextureData bc5{import_file(normal_file, 1, true)};
        REQUIRE(bc5.info.import_error == ImportError::succeeded);
        CHECK(bc5.info.format == DXGI_FORMAT_BC5_UNORM);
        CHECK((bc5.info.flags & content::TextureFlags::is_imported_as_normal_map) != 0);
        CHECK((bc5.info.flags & content::TextureFlags::is_srgb) == 0);
        decompress(bc5);
        REQUIRE(bc5.info.import_error == ImportError::succeeded);
        CHECK((bc5.info.flags & content::TextureFlags::is_imported_as_normal_map) != 0);

        const TextureData explicit_bc5{import_file(data_file("pattern_linear.png"), 1, true, DXGI_FORMAT_BC5_UNORM)};
        REQUIRE(explicit_bc5.info.import_error == ImportError::succeeded);
        CHECK(explicit_bc5.info.format == DXGI_FORMAT_BC5_UNORM);
        CHECK((explicit_bc5.info.flags & content::TextureFlags::is_imported_as_normal_map) == 0);

        const TextureData requested{import_file(data_file("pattern.bmp"), 1, true, DXGI_FORMAT_BC3_UNORM)};
        REQUIRE(requested.info.import_error == ImportError::succeeded);
        CHECK(requested.info.format == DXGI_FORMAT_BC3_UNORM);

        const TextureData hdr{import_file(hdr_file, 1, true)};
        REQUIRE(hdr.info.import_error == ImportError::succeeded);
        CHECK(hdr.info.format == DXGI_FORMAT_BC6H_UF16);
        CHECK((hdr.info.flags & content::TextureFlags::is_hdr) != 0);
    }

    TEST_CASE("compressed textures decompress")
    {
        TextureData data{import_file(data_file("pattern_linear.png"), 1, true, DXGI_FORMAT_BC3_UNORM)};
        REQUIRE(data.info.import_error == ImportError::succeeded);
        decompress(data);
        REQUIRE(data.info.import_error == ImportError::succeeded);
        CHECK(data.info.format == DXGI_FORMAT_R8G8B8A8_UNORM);
        CHECK(subresources(data)[0].bytes.size() > 0);
    }

    TEST_CASE("a cube map requires six square images")
    {
        TextureData data{};
        data.import_settings = {
            .sources = std::vector<std::filesystem::path>(6, data_file("pattern_linear.png")),
            .dimension = TextureDimension::texture_cube,
            .mip_levels = 1,
            .alpha_threshold = 0.5f,
        };
        import_texture(data);
        REQUIRE(data.info.import_error == ImportError::succeeded);
        CHECK(data.info.array_size == 6);
        CHECK((data.info.flags & content::TextureFlags::is_cube_map) != 0);

        data.import_settings.sources.pop_back();
        import_texture(data);
        CHECK(data.info.import_error == ImportError::need_six_images);
    }

    TEST_CASE("equirectangular images convert to cube maps on the CPU")
    {
        ScratchImage env_map;
        REQUIRE(SUCCEEDED(env_map.Initialize2D(DXGI_FORMAT_R32G32B32A32_FLOAT, 64, 32, 1, 1)));
        const Image &image{*env_map.GetImage(0, 0, 0)};
        for (u32 y{}; y < 32; ++y)
        {
            for (u32 x{}; x < 64; ++x)
            {
                const std::array<f32, 4> pixel{static_cast<f32>(y), 1.f, 2.f, 1.f};
                std::memcpy(image.pixels + y * image.rowPitch + x * 16, pixel.data(), sizeof(pixel));
            }
        }
        const auto cubemaps{ibl::equirectangular_to_cubemap_cpu({&image, 1}, 16, false, false)};
        REQUIRE(cubemaps);
        CHECK(cubemaps->GetMetadata().IsCubemap());
        CHECK(cubemaps->GetMetadata().arraySize == 6);
        CHECK(cubemaps->GetMetadata().format == DXGI_FORMAT_R32G32B32A32_FLOAT);
        for (u32 face{}; face < 6; ++face)
        {
            std::array<f32, 4> pixel{};
            const Image &face_image{*cubemaps->GetImage(0, face, 0)};
            std::memcpy(pixel.data(), face_image.pixels + 8 * face_image.rowPitch + 8 * 16, sizeof(pixel));
            CHECK(pixel[1] == doctest::Approx(1.f));
            CHECK(pixel[2] == doctest::Approx(2.f));
        }
    }

    TEST_CASE("a path with spaces and non-ASCII characters imports")
    {
        const TempFolder folder;
        const std::filesystem::path source{data_file("pattern_linear.png")};
        const std::filesystem::path destination{
            folder.path() / std::filesystem::path{u8"Zoë's assets"} / "image 1.png"};
        std::filesystem::create_directories(destination.parent_path());
        std::filesystem::copy_file(source, destination);
        const TextureData data{import_file(destination)};
        CHECK(data.info.import_error == ImportError::succeeded);
        CHECK(data.info.width == texture_size);
    }

    TEST_CASE("TGA, HDR and DDS import from a non-ASCII path")
    {
        const TempFolder folder;
        const ScratchImage source{noise_image(8, 8)};
        const Image &image{*source.GetImage(0, 0, 0)};
        const std::filesystem::path tga_ascii{folder.file("tga.tga")};
        const std::filesystem::path dds_ascii{folder.file("dds.dds")};
        REQUIRE(SUCCEEDED(SaveToTGAFile(image, to_wide(tga_ascii).c_str())));
        REQUIRE(SUCCEEDED(SaveToDDSFile(image, DDS_FLAGS_NONE, to_wide(dds_ascii).c_str())));
        ScratchImage hdr_source;
        REQUIRE(SUCCEEDED(Convert(image, DXGI_FORMAT_R32G32B32A32_FLOAT, TEX_FILTER_DEFAULT, 0.5f, hdr_source)));
        const std::filesystem::path hdr_ascii{folder.file("hdr.hdr")};
        REQUIRE(SUCCEEDED(SaveToHDRFile(*hdr_source.GetImage(0, 0, 0), to_wide(hdr_ascii).c_str())));

        const std::filesystem::path unicode_dir{folder.path() / std::filesystem::path{u8"Zoë's assets"}};
        std::filesystem::create_directories(unicode_dir);
        const std::array<std::pair<std::filesystem::path, std::filesystem::path>, 3> files{{
            {tga_ascii, unicode_dir / "noise.tga"},
            {dds_ascii, unicode_dir / "noise.dds"},
            {hdr_ascii, unicode_dir / "noise.hdr"},
        }};
        for (const auto &[source_path, destination] : files)
        {
            CAPTURE(destination.string());
            std::filesystem::copy_file(source_path, destination);
            const TextureData data{import_file(destination)};
            CHECK(data.info.import_error == ImportError::succeeded);
            CHECK(data.info.width == 8);
            CHECK(data.info.height == 8);
        }
    }

    TEST_CASE("benchmark: block compression of 2048x2048 textures" * doctest::skip())
    {
        const ScratchImage ldr_source{noise_image(2048, 2048)};
        ScratchImage hdr_source;
        REQUIRE(SUCCEEDED(Convert(
            *ldr_source.GetImage(0, 0, 0),
            DXGI_FORMAT_R32G32B32A32_FLOAT,
            TEX_FILTER_DEFAULT,
            TEX_THRESHOLD_DEFAULT,
            hdr_source)));

        const auto benchmark =
            [](const char *const name, const Image &image, const DXGI_FORMAT format, const TEX_COMPRESS_FLAGS flags)
        {
            ScratchImage compressed;
            const auto start{std::chrono::steady_clock::now()};
            const HRESULT result{Compress(image, format, flags, TEX_THRESHOLD_DEFAULT, compressed)};
            const auto elapsed{
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)};
            REQUIRE(SUCCEEDED(result));
            MESSAGE(std::string{name} << ": " << elapsed.count() << " ms");
            CHECK(compressed.GetImageCount() == 1);
        };

        benchmark("BC1", *ldr_source.GetImage(0, 0, 0), DXGI_FORMAT_BC1_UNORM, TEX_COMPRESS_DEFAULT);
        benchmark("BC7 quick", *ldr_source.GetImage(0, 0, 0), DXGI_FORMAT_BC7_UNORM, TEX_COMPRESS_BC7_QUICK);
        benchmark("BC6H", *hdr_source.GetImage(0, 0, 0), DXGI_FORMAT_BC6H_UF16, TEX_COMPRESS_DEFAULT);
    }
}
