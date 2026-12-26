// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Arguments.h"
#include "AssetImport.h"
#include "Batch.h"
#include "Common/PlatformDetection.h"
#include "ContentTools.h"
#include "EngineFormatReader.h"
#include "EnvMapProcessing.h"
#include "GpuTestHelpers.h"

#include <DirectXTex.h>
#include <doctest.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if PRIMAL_PLATFORM_WINDOWS
#include <Windows.h>
#else
#include <sys/wait.h>
#endif

import primal.jobs;

using namespace primal;
using namespace primal::import;

namespace
{

class TempFolder
{
  public:
    TempFolder()
        : _path{
              std::filesystem::temp_directory_path() /
              ("primal_import_tests_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))}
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

  private:
    std::filesystem::path _path;
};

class BatchRuntime
{
  public:
    BatchRuntime()
    {
        if (!jobs::initialize(2))
        {
            throw std::runtime_error{"Could not initialize the job system."};
        }
    }

    ~BatchRuntime()
    {
        tools::shutdown_content_tools();
        jobs::shutdown();
    }

    BatchRuntime(const BatchRuntime &) = delete;
    auto operator=(const BatchRuntime &) -> BatchRuntime & = delete;
};

[[nodiscard]] auto gpu_ready() -> bool
{
    const auto probe{tools::ibl::brdf_integration_lut(16)};
    if (!probe && probe.error() == tools::ibl::IblError::no_device)
    {
        (void)gpu_unavailable("No compatible Vulkan compute device is available");
        return false;
    }
    if (!probe)
    {
        CHECK_MESSAGE(false, "The Vulkan device probe failed with error " << std::to_underlying(probe.error()));
        return false;
    }
    return true;
}

[[nodiscard]] auto parse(const std::initializer_list<std::string_view> args) -> std::expected<Command, ArgumentError>
{
    return parse_arguments(std::span<const std::string_view>{args.begin(), args.size()});
}

[[nodiscard]] auto path_utf8(const std::filesystem::path &path) -> std::string
{
    const std::u8string value{path.u8string()};
    return {reinterpret_cast<const char *>(value.data()), value.size()};
}

[[nodiscard]] auto quote(const std::string &value) -> std::string
{
#if PRIMAL_PLATFORM_WINDOWS
    std::string result{"\""};
    for (const char character : value)
    {
        if (character == '"')
        {
            result += '\\';
        }
        result += character;
    }
    result += '"';
    return result;
#else
    std::string result{"'"};
    for (const char character : value)
    {
        if (character == '\'')
        {
            result += "'\\''";
        }
        else
        {
            result += character;
        }
    }
    result += '\'';
    return result;
#endif
}

[[nodiscard]] auto exit_code(const std::string &command) -> int
{
    const int result{std::system(command.c_str())}; // NOLINT(bugprone-command-processor)
#if PRIMAL_PLATFORM_WINDOWS
    return result;
#else
    return WIFEXITED(result) ? WEXITSTATUS(result) : 128;
#endif
}

#if PRIMAL_PLATFORM_WINDOWS
[[nodiscard]] auto utf8_to_wide(const std::string_view value) -> std::optional<std::wstring>
{
    if (value.empty())
    {
        return std::wstring{};
    }
    const int size{
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0)};
    if (size == 0)
    {
        return std::nullopt;
    }
    std::wstring result(static_cast<size_t>(size), L'\0');
    if (MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(), size) != size)
    {
        return std::nullopt;
    }
    return result;
}

[[nodiscard]] auto quote_windows_argument(const std::wstring_view value) -> std::wstring
{
    std::wstring result{L"\""};
    size_t backslash_count{};
    for (const wchar_t character : value)
    {
        if (character == L'\\')
        {
            ++backslash_count;
        }
        else if (character == L'\"')
        {
            result.append(backslash_count * 2 + 1, L'\\');
            result.push_back(character);
            backslash_count = 0;
        }
        else
        {
            result.append(backslash_count, L'\\');
            result.push_back(character);
            backslash_count = 0;
        }
    }
    result.append(backslash_count * 2, L'\\');
    result.push_back(L'\"');
    return result;
}

[[nodiscard]] auto exit_code_utf8(const std::span<const std::string_view> arguments) -> int
{
    const auto executable{utf8_to_wide(PRIMAL_IMPORT_PATH)};
    if (!executable)
    {
        return -1;
    }
    std::vector<std::wstring> wide_arguments;
    wide_arguments.reserve(arguments.size() + 1);
    wide_arguments.emplace_back(*executable);
    for (const std::string_view argument : arguments)
    {
        const auto wide_argument{utf8_to_wide(argument)};
        if (!wide_argument)
        {
            return -1;
        }
        wide_arguments.emplace_back(*wide_argument);
    }
    std::wstring command_line;
    for (const std::wstring &argument : wide_arguments)
    {
        if (!command_line.empty())
        {
            command_line.push_back(L' ');
        }
        command_line += quote_windows_argument(argument);
    }

    STARTUPINFOW startup_info{};
    startup_info.cb = static_cast<DWORD>(sizeof(startup_info));
    PROCESS_INFORMATION process_info{};
    if (!CreateProcessW(
            executable->c_str(),
            command_line.data(),
            nullptr,
            nullptr,
            TRUE,
            0,
            nullptr,
            nullptr,
            &startup_info,
            &process_info))
    {
        return -1;
    }

    CloseHandle(process_info.hThread);
    const DWORD wait_result{WaitForSingleObject(process_info.hProcess, INFINITE)};
    DWORD exit_status{};
    const bool exit_status_available{
        wait_result == WAIT_OBJECT_0 && GetExitCodeProcess(process_info.hProcess, &exit_status) != 0};
    CloseHandle(process_info.hProcess);
    return exit_status_available ? static_cast<int>(exit_status) : -1;
}
#endif

[[nodiscard]] auto read_file(const std::filesystem::path &path) -> std::vector<u8>
{
    std::ifstream file{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{file}, {}};
}

[[nodiscard]] auto tool_command() -> std::string
{
#if PRIMAL_PLATFORM_WINDOWS
    return "call " + quote(PRIMAL_IMPORT_PATH);
#else
    return quote(PRIMAL_IMPORT_PATH);
#endif
}

[[nodiscard]] auto test_data(const std::string_view name) -> std::filesystem::path
{
    return std::filesystem::path{PRIMAL_TEST_DATA_DIR} / name;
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

TEST_SUITE("PrimalImport")
{

    TEST_CASE("arguments pick the input kind")
    {
        auto fbx{parse({"a.fbx", "out.model"})};
        REQUIRE(fbx);
        CHECK(fbx->kind == InputKind::fbx);
        CHECK(fbx->options.calculate_normals);
        CHECK(fbx->options.calculate_tangents);

        auto no_normals{parse({"a.fbx", "out.model", "--no-normals"})};
        REQUIRE(no_normals);
        CHECK_FALSE(no_normals->options.calculate_normals);

        auto primitive{parse({"primitive:uv_sphere", "out.model"})};
        REQUIRE(primitive);
        CHECK(primitive->kind == InputKind::primitive);
        CHECK(primitive->primitive == tools::PrimitiveMeshType::uv_sphere);

        auto image{parse({"a.png", "out.texture"})};
        REQUIRE(image);
        CHECK(image->kind == InputKind::image);

        auto texture_options{parse({"a.png", "out.texture", "--format", "rgba16f", "--mips", "4", "--linear"})};
        REQUIRE(texture_options);
        CHECK(texture_options->options.format == TextureFormat::rgba16f);
        CHECK(texture_options->options.mip_levels == 4);
        CHECK(texture_options->options.color_space == ColorSpace::linear);

        auto diffuse{parse({"a.hdr", "out.texture", "--ibl", "diffuse"})};
        REQUIRE(diffuse);
        CHECK(diffuse->kind == InputKind::ibl_diffuse);

        auto lut{parse({"brdf-lut", "out.texture"})};
        REQUIRE(lut);
        CHECK(lut->kind == InputKind::brdf_lut);

        auto list{parse({"--list", "a.fbx"})};
        REQUIRE(list);
        CHECK(list->kind == InputKind::list);
    }

    TEST_CASE("bad arguments are usage errors")
    {
        CHECK(parse({}).error() == ArgumentError::usage);
        CHECK(parse({"--frobnicate"}).error() == ArgumentError::unknown_option);
        CHECK(parse({"a.fbx", "--frobnicate"}).error() == ArgumentError::unknown_option);
        CHECK(parse({"primitive:plane", "out.model", "--segments", "1,x"}).error() == ArgumentError::bad_value);
        CHECK(parse({"primitive:teapot", "out.model"}).error() == ArgumentError::unknown_input);
        CHECK(parse({"a.png", "out.texture", "--ibl", "diffuse"}).error() == ArgumentError::bad_value);
        CHECK(parse({"a.png", "out.texture", "--normal-map", "--srgb"}).error() == ArgumentError::bad_value);
    }

    TEST_CASE("the tool imports each kind and the output reads back")
    {
        const TempFolder folder;
        const auto primitive_output{folder.path() / "primitive.model"};
        REQUIRE(exit_code(tool_command() + " primitive:cube " + quote(path_utf8(primitive_output))) == 0);
        const auto primitive_bytes{read_file(primitive_output)};
        const auto primitive_geometry{require_value(test::engine_format::read_geometry(primitive_bytes))};
        REQUIRE(primitive_geometry.lods.size() == 1);
        REQUIRE(primitive_geometry.lods.at(0).size() == 1);
        CHECK(primitive_geometry.lods.at(0).at(0).vertex_count == 24);

        const auto fbx_output{folder.path() / "fbx.model"};
        const auto fbx{test_data("ImportTest.fbx")};
        REQUIRE(
            exit_code(
                tool_command() + " " + quote(path_utf8(fbx)) + " " + quote(path_utf8(fbx_output)) +
                " --lod-group Crate") == 0);
        const auto fbx_bytes{read_file(fbx_output)};
        const auto fbx_geometry{require_value(test::engine_format::read_geometry(fbx_bytes))};
        CHECK(fbx_geometry.lods.size() == 3);

        const auto texture_output{folder.path() / "texture.texture"};
        const auto texture{test_data("Textures/pattern_srgb.png")};
        REQUIRE(
            exit_code(tool_command() + " " + quote(path_utf8(texture)) + " " + quote(path_utf8(texture_output))) == 0);
        const auto texture_bytes{read_file(texture_output)};
        const auto texture_data{require_value(test::engine_format::read_texture(texture_bytes))};
        CHECK(texture_data.mip_levels == 7);
        CHECK(texture_data.format == DXGI_FORMAT_BC7_UNORM_SRGB);

        const auto converted_output{folder.path() / "converted.texture"};
        REQUIRE(
            exit_code(
                tool_command() + " " + quote(path_utf8(texture)) + " " + quote(path_utf8(converted_output)) +
                " --format rgba16f --mips 1") == 0);
        const auto converted_bytes{read_file(converted_output)};
        const auto converted{require_value(test::engine_format::read_texture(converted_bytes))};
        CHECK(converted.mip_levels == 1);
        CHECK(converted.format == DXGI_FORMAT_R16G16B16A16_FLOAT);
        CHECK((converted.flags & content::TextureFlags::is_hdr) != 0);

        const auto normal_output{folder.path() / "normal.texture"};
        REQUIRE(
            exit_code(
                tool_command() + " " + quote(path_utf8(texture)) + " " + quote(path_utf8(normal_output)) +
                " --normal-map") == 0);
        const auto normal_bytes{read_file(normal_output)};
        const auto normal{require_value(test::engine_format::read_texture(normal_bytes))};
        CHECK(normal.format == DXGI_FORMAT_BC5_UNORM);
        CHECK((normal.flags & content::TextureFlags::is_imported_as_normal_map) != 0);
        CHECK((normal.flags & content::TextureFlags::is_srgb) == 0);

        const auto bc5_output{folder.path() / "bc5.texture"};
        REQUIRE(
            exit_code(
                tool_command() + " " + quote(path_utf8(texture)) + " " + quote(path_utf8(bc5_output)) +
                " --format bc5 --linear") == 0);
        const auto bc5_bytes{read_file(bc5_output)};
        const auto bc5{require_value(test::engine_format::read_texture(bc5_bytes))};
        CHECK(bc5.format == DXGI_FORMAT_BC5_UNORM);
        CHECK((bc5.flags & content::TextureFlags::is_imported_as_normal_map) == 0);

        if (gpu_ready())
        {
            const auto lut_output{folder.path() / "brdf.texture"};
            REQUIRE(exit_code(tool_command() + " brdf-lut " + quote(path_utf8(lut_output))) == 0);
            const auto lut_bytes{read_file(lut_output)};
            const auto lut{require_value(test::engine_format::read_texture(lut_bytes))};
            CHECK(lut.width == 256);
            CHECK(lut.height == 256);
            CHECK(lut.format == DXGI_FORMAT_R16G16_FLOAT);
        }
    }

    TEST_CASE("usage errors exit with 2")
    {
        CHECK(exit_code(tool_command() + " --frobnicate") == 2);
    }

    TEST_CASE("an output that cannot be written exits with 1 and leaves no file")
    {
        const TempFolder folder;
        const auto parent_file{folder.path() / "not_a_directory"};
        {
            std::ofstream file{parent_file};
            file << "file";
        }
        const std::filesystem::path output{parent_file / "output.model"};
        CHECK(exit_code(tool_command() + " primitive:cube " + quote(path_utf8(output))) == 1);
        CHECK(!std::filesystem::exists(output));
        std::filesystem::path temporary{output};
        temporary += ".tmp";
        CHECK(!std::filesystem::exists(temporary));
    }

    TEST_CASE("paths with spaces and non-ASCII characters work")
    {
        const TempFolder folder;
        const std::filesystem::path output{folder.path() / std::filesystem::path{u8"out Zoë"} / "cube.model"};
#if PRIMAL_PLATFORM_WINDOWS
        const std::string output_utf8{path_utf8(output)};
        const std::array<std::string_view, 2> arguments{"primitive:cube", output_utf8};
        CHECK(exit_code_utf8(arguments) == 0);
#else
        CHECK(exit_code(tool_command() + " primitive:cube " + quote(path_utf8(output))) == 0);
#endif
        const auto bytes{read_file(output)};
        const auto geometry{require_value(test::engine_format::read_geometry(bytes))};
        REQUIRE(geometry.lods.size() == 1);
        CHECK(geometry.lods.at(0).at(0).vertex_count == 24);
    }

    TEST_CASE("--list prints the LOD groups")
    {
        const TempFolder folder;
        const auto output{folder.path() / "groups.txt"};
        const auto fbx{test_data("ImportTest.fbx")};
        CHECK(exit_code(tool_command() + " --list " + quote(path_utf8(fbx)) + " > " + quote(path_utf8(output))) == 0);
        const auto listing{read_file(output)};
        const std::string text{listing.begin(), listing.end()};
        CHECK(text.find("Crate") != std::string::npos);
        CHECK(text.find("Panel") != std::string::npos);
    }

    TEST_CASE("manifests skip comments and blank lines")
    {
        const auto lines{read_manifest("# c\nprimitive:cube cube.model\n\nbrdf-lut ibl/brdf_lut.texture\n")};
        REQUIRE(lines);
        REQUIRE(lines->size() == 2);
        CHECK(lines->at(0).line_number == 2);
        CHECK(lines->at(1).line_number == 4);
        REQUIRE(lines->at(0).arguments.size() == 2);
        CHECK(lines->at(0).arguments[0] == "primitive:cube");
        CHECK(lines->at(0).arguments[1] == "cube.model");
        REQUIRE(lines->at(1).arguments.size() == 2);
        CHECK(lines->at(1).arguments[0] == "brdf-lut");
        CHECK(lines->at(1).arguments[1] == "ibl/brdf_lut.texture");
    }

    TEST_CASE("a manifest line needs an input and an output")
    {
        const auto lines{read_manifest("primitive:cube\n")};
        REQUIRE_FALSE(lines);
        CHECK(lines.error() == 1);
    }

    TEST_CASE("a batch imports every line, then skips them all")
    {
        const BatchRuntime runtime;
        const TempFolder folder;
        const auto source_dir{folder.path() / "sources"};
        const auto output_dir{folder.path() / "output"};
        std::filesystem::create_directories(source_dir);
        const auto manifest{folder.path() / "assets.import"};
        const bool gpu{gpu_ready()};
        const u32 expected{gpu ? 2u : 1u};
        {
            std::ofstream file{manifest};
            file << "primitive:cube cube.model\n";
            if (gpu)
            {
                file << "brdf-lut ibl/brdf_lut.texture\n";
            }
        }

        const auto first{run_batch(manifest, source_dir, output_dir)};
        REQUIRE(first);
        CHECK(*first == expected);

        const auto second{run_batch(manifest, source_dir, output_dir)};
        REQUIRE(second);
        CHECK(*second == 0);

        const auto output_time{std::filesystem::last_write_time(output_dir / "cube.model")};
        std::filesystem::last_write_time(manifest, output_time + std::chrono::seconds{2});
        const auto after_manifest_change{run_batch(manifest, source_dir, output_dir)};
        REQUIRE(after_manifest_change);
        CHECK(*after_manifest_change == expected);
    }

    TEST_CASE("the two maps of an environment have their own size, and mirroring changes them")
    {
        const TempFolder folder;
        const BatchRuntime runtime;
        if (!gpu_ready())
        {
            return;
        }
        // 32 by 16 pixels, uncompressed, with a bright column on one side.
        const std::filesystem::path source{folder.path() / "sky.hdr"};
        {
            std::ofstream file{source, std::ios::binary};
            file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 16 +X 32\n";
            for (u32 pixel{}; pixel < 32 * 16; ++pixel)
            {
                const u32 x{pixel % 32};
                file.put(static_cast<char>(x == 5 ? 255 : 8)).put(static_cast<char>(4 * x)).put(100).put('\x81');
            }
        }
        for (const auto &[map, size] :
             {std::pair{tools::IblMap::diffuse, 32u}, std::pair{tools::IblMap::specular, 256u}})
        {
            CAPTURE(size);
            const auto plain{tools::import_ibl_map(source, map, false)};
            const auto mirrored{tools::import_ibl_map(source, map, true)};
            REQUIRE(plain);
            REQUIRE(mirrored);
            const auto texture{require_value(test::engine_format::read_texture(*plain))};
            CHECK(texture.width == size);
            CHECK(texture.array_size == 6);
            CHECK(texture.mip_levels == (map == tools::IblMap::diffuse ? 1 : tools::ibl::roughness_mip_levels));
            CHECK(*plain != *mirrored);
        }
    }

    TEST_CASE("an invalid batch line is reported even when its output is up to date")
    {
        const TempFolder folder;
        const auto source_dir{folder.path() / "sources"};
        const auto output_dir{folder.path() / "output"};
        std::filesystem::create_directories(source_dir);
        std::filesystem::create_directories(output_dir);
        const auto manifest{folder.path() / "assets.import"};
        {
            std::ofstream file{manifest};
            file << "primitive:cube cube.model --frobnicate\n";
        }
        const auto output{output_dir / "cube.model"};
        {
            std::ofstream file{output};
            file << "existing";
        }
        const auto output_time{std::filesystem::last_write_time(output)};
        std::filesystem::last_write_time(manifest, output_time - std::chrono::seconds{2});
        const auto result{run_batch(manifest, source_dir, output_dir)};
        REQUIRE_FALSE(result);
        CHECK(result.error() == 1);
    }

    TEST_CASE("the first failing batch line stops with its number")
    {
        const TempFolder folder;
        const auto source_dir{folder.path() / "sources"};
        const auto output_dir{folder.path() / "output"};
        std::filesystem::create_directories(source_dir);
        const auto manifest{folder.path() / "assets.import"};
        {
            std::ofstream file{manifest};
            file << "primitive:cube cube.model\n";
            file << "missing.fbx missing.model\n";
        }
        const auto error_output{folder.path() / "stderr.txt"};
        const std::string command{
            tool_command() + " --batch " + quote(path_utf8(manifest)) + " " + quote(path_utf8(source_dir)) + " " +
            quote(path_utf8(output_dir)) + " 2> " + quote(path_utf8(error_output))};

        CHECK(exit_code(command) == 1);
        CHECK(std::filesystem::exists(output_dir / "cube.model"));
        const auto error_bytes{read_file(error_output)};
        const std::string error_text{error_bytes.begin(), error_bytes.end()};
        CHECK(error_text.find("line 2") != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(output_dir / "missing.model"));
    }
}
