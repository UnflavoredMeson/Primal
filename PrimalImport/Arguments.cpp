// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Arguments.h"

#include "TextureImporter.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <system_error>

namespace primal::import
{
namespace
{

[[nodiscard]] auto to_path(const std::string_view value) -> std::filesystem::path
{
    return std::filesystem::path{std::u8string{value.begin(), value.end()}};
}

[[nodiscard]] auto ascii_lower(std::string value) -> std::string
{
    std::ranges::transform(
        value, value.begin(), [](const unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return value;
}

[[nodiscard]] auto extension(const std::string_view input) -> std::string
{
    return ascii_lower(to_path(input).extension().string());
}

[[nodiscard]] auto parse_float(const std::string_view text, f32 &value) -> bool
{
    const auto [end, error]{std::from_chars(text.data(), text.data() + text.size(), value)};
    return error == std::errc{} && end == text.data() + text.size() && std::isfinite(value);
}

template <typename T>
[[nodiscard]] auto parse_integer(const std::string_view text, T &value) -> bool
{
    const auto [end, error]{std::from_chars(text.data(), text.data() + text.size(), value)};
    return error == std::errc{} && end == text.data() + text.size();
}

[[nodiscard]] auto parse_float_triple(const std::string_view text, std::array<f32, 3> &values) -> bool
{
    size_t start{};
    for (size_t index{}; index < values.size(); ++index)
    {
        const size_t comma{text.find(',', start)};
        const size_t end{comma == std::string_view::npos ? text.size() : comma};
        if (!parse_float(text.substr(start, end - start), values[index]) || values[index] <= 0.f ||
            (index != values.size() - 1 && comma == std::string_view::npos) ||
            (index == values.size() - 1 && comma != std::string_view::npos))
        {
            return false;
        }
        start = end + 1;
    }
    return true;
}

[[nodiscard]] auto parse_integer_triple(const std::string_view text, std::array<u32, 3> &values) -> bool
{
    size_t start{};
    for (size_t index{}; index < values.size(); ++index)
    {
        const size_t comma{text.find(',', start)};
        const size_t end{comma == std::string_view::npos ? text.size() : comma};
        if (!parse_integer(text.substr(start, end - start), values[index]) || values[index] == 0 ||
            (index != values.size() - 1 && comma == std::string_view::npos) ||
            (index == values.size() - 1 && comma != std::string_view::npos))
        {
            return false;
        }
        start = end + 1;
    }
    return true;
}

[[nodiscard]] auto parse_format(const std::string_view text, TextureFormat &format) -> bool
{
    if (text == "auto")
    {
        format = TextureFormat::automatic;
    }
    else if (text == "bc1")
    {
        format = TextureFormat::bc1;
    }
    else if (text == "bc3")
    {
        format = TextureFormat::bc3;
    }
    else if (text == "bc4")
    {
        format = TextureFormat::bc4;
    }
    else if (text == "bc5")
    {
        format = TextureFormat::bc5;
    }
    else if (text == "bc6h")
    {
        format = TextureFormat::bc6h;
    }
    else if (text == "bc7")
    {
        format = TextureFormat::bc7;
    }
    else if (text == "rgba8")
    {
        format = TextureFormat::rgba8;
    }
    else if (text == "rgba16f")
    {
        format = TextureFormat::rgba16f;
    }
    else if (text == "rgba32f")
    {
        format = TextureFormat::rgba32f;
    }
    else
    {
        return false;
    }
    return true;
}

[[nodiscard]] auto classify_input(const std::string_view input, Command &command) -> bool
{
    if (input == "brdf-lut")
    {
        command.kind = InputKind::brdf_lut;
        return true;
    }
    if (input.starts_with("primitive:"))
    {
        const std::string_view type{input.substr(std::string_view{"primitive:"}.size())};
        if (type == "plane")
        {
            command.primitive = tools::PrimitiveMeshType::plane;
        }
        else if (type == "cube")
        {
            command.primitive = tools::PrimitiveMeshType::cube;
        }
        else if (type == "uv_sphere")
        {
            command.primitive = tools::PrimitiveMeshType::uv_sphere;
        }
        else
        {
            return false;
        }
        command.kind = InputKind::primitive;
        return true;
    }

    const std::string suffix{extension(input)};
    if (suffix == ".fbx")
    {
        command.kind = InputKind::fbx;
        return true;
    }
    if (suffix == ".png" || suffix == ".jpg" || suffix == ".jpeg" || suffix == ".bmp" || suffix == ".tga" ||
        suffix == ".hdr" || suffix == ".dds")
    {
        command.kind = InputKind::image;
        return true;
    }
    return false;
}

[[nodiscard]] auto option_value(const std::span<const std::string_view> args, size_t &index)
    -> std::expected<std::string_view, ArgumentError>
{
    if (index + 1 >= args.size() || args[index + 1].starts_with("--"))
    {
        return std::unexpected{ArgumentError::usage};
    }
    return args[++index];
}

}

auto parse_arguments(const std::span<const std::string_view> args) -> std::expected<Command, ArgumentError>
{
    if (args.empty())
    {
        return std::unexpected{ArgumentError::usage};
    }

    Command command{};
    size_t index{};
    bool used_fbx_option{};
    bool used_primitive_option{};
    bool used_image_option{};
    bool used_ibl_option{};
    // The smoothing angle applies to every geometry input: the FBX and the primitive paths both read it.
    bool used_geometry_option{};
    const bool list_mode{args[0] == "--list"};
    if (list_mode)
    {
        if (args.size() != 2 || !classify_input(args[1], command) || command.kind != InputKind::fbx)
        {
            return std::unexpected{args.size() == 2 ? ArgumentError::unknown_input : ArgumentError::usage};
        }
        command.input = to_path(args[1]);
        command.kind = InputKind::list;
        return command;
    }
    if (args[0].starts_with('-'))
    {
        return std::unexpected{ArgumentError::unknown_option};
    }
    if (args.size() < 2)
    {
        return std::unexpected{ArgumentError::usage};
    }
    if (args[1].starts_with("--"))
    {
        return std::unexpected{ArgumentError::unknown_option};
    }
    if (!classify_input(args[0], command))
    {
        return std::unexpected{ArgumentError::unknown_input};
    }
    command.input = to_path(args[0]);
    command.output = to_path(args[1]);

    std::optional<InputKind> ibl_kind;
    for (index = 2; index < args.size(); ++index)
    {
        const std::string_view option{args[index]};
        if (option == "--coalesce")
        {
            used_fbx_option = true;
            command.options.coalesce = true;
        }
        else if (option == "--no-normals")
        {
            used_fbx_option = true;
            command.options.calculate_normals = false;
        }
        else if (option == "--no-tangents")
        {
            used_fbx_option = true;
            command.options.calculate_tangents = false;
        }
        else if (option == "--reverse-handedness")
        {
            used_fbx_option = true;
            command.options.reverse_handedness = true;
        }
        else if (option == "--normal-map")
        {
            used_image_option = true;
            command.options.normal_map = true;
        }
        else if (option == "--mirror")
        {
            used_ibl_option = true;
            command.options.mirror = true;
        }
        else if (option == "--srgb")
        {
            used_image_option = true;
            if (command.options.color_space == ColorSpace::linear)
            {
                return std::unexpected{ArgumentError::bad_value};
            }
            command.options.color_space = ColorSpace::srgb;
        }
        else if (option == "--linear")
        {
            used_image_option = true;
            if (command.options.color_space == ColorSpace::srgb)
            {
                return std::unexpected{ArgumentError::bad_value};
            }
            command.options.color_space = ColorSpace::linear;
        }
        else if (option == "--lod-group")
        {
            used_fbx_option = true;
            const auto value{option_value(args, index)};
            if (!value)
            {
                return std::unexpected{value.error()};
            }
            command.options.lod_group = *value;
        }
        else if (option == "--smoothing-angle")
        {
            used_geometry_option = true;
            const auto value{option_value(args, index)};
            if (!value)
            {
                return std::unexpected{value.error()};
            }
            if (!parse_float(*value, command.options.smoothing_angle) || command.options.smoothing_angle < 0.f ||
                command.options.smoothing_angle > 180.f)
            {
                return std::unexpected{ArgumentError::bad_value};
            }
        }
        else if (option == "--segments")
        {
            used_primitive_option = true;
            const auto value{option_value(args, index)};
            if (!value)
            {
                return std::unexpected{value.error()};
            }
            if (!parse_integer_triple(*value, command.options.segments))
            {
                return std::unexpected{ArgumentError::bad_value};
            }
        }
        else if (option == "--size")
        {
            used_primitive_option = true;
            const auto value{option_value(args, index)};
            if (!value)
            {
                return std::unexpected{value.error()};
            }
            if (!parse_float_triple(*value, command.options.size))
            {
                return std::unexpected{ArgumentError::bad_value};
            }
        }
        else if (option == "--format")
        {
            used_image_option = true;
            const auto value{option_value(args, index)};
            if (!value)
            {
                return std::unexpected{value.error()};
            }
            if (!parse_format(*value, command.options.format))
            {
                return std::unexpected{ArgumentError::bad_value};
            }
        }
        else if (option == "--mips")
        {
            used_image_option = true;
            const auto value{option_value(args, index)};
            if (!value)
            {
                return std::unexpected{value.error()};
            }
            if (*value == "full")
            {
                command.options.mip_levels = 0;
            }
            else if (
                !parse_integer(*value, command.options.mip_levels) || command.options.mip_levels == 0 ||
                command.options.mip_levels > tools::TextureData::max_mips)
            {
                return std::unexpected{ArgumentError::bad_value};
            }
        }
        else if (option == "--alpha-threshold")
        {
            used_image_option = true;
            const auto value{option_value(args, index)};
            if (!value)
            {
                return std::unexpected{value.error()};
            }
            if (!parse_float(*value, command.options.alpha_threshold) || command.options.alpha_threshold < 0.f ||
                command.options.alpha_threshold > 1.f)
            {
                return std::unexpected{ArgumentError::bad_value};
            }
        }
        else if (option == "--ibl")
        {
            used_ibl_option = true;
            const auto value{option_value(args, index)};
            if (!value)
            {
                return std::unexpected{value.error()};
            }
            if (*value == "diffuse")
            {
                ibl_kind = InputKind::ibl_diffuse;
            }
            else if (*value == "specular")
            {
                ibl_kind = InputKind::ibl_specular;
            }
            else
            {
                return std::unexpected{ArgumentError::bad_value};
            }
        }
        else
        {
            return std::unexpected{ArgumentError::unknown_option};
        }
    }

    const bool is_fbx{command.kind == InputKind::fbx};
    const bool is_primitive{command.kind == InputKind::primitive};
    const bool is_image{command.kind == InputKind::image};
    if (ibl_kind)
    {
        if (!is_image || extension(args[0]) != ".hdr")
        {
            return std::unexpected{ArgumentError::bad_value};
        }
        command.kind = *ibl_kind;
    }

    const bool is_ibl{command.kind == InputKind::ibl_diffuse || command.kind == InputKind::ibl_specular};
    if ((used_fbx_option && !is_fbx) || (used_primitive_option && !is_primitive) || (used_image_option && !is_image) ||
        (used_ibl_option && !is_ibl) ||
        (used_geometry_option && !is_fbx && !is_primitive) ||
        (command.options.normal_map && command.options.format != TextureFormat::automatic &&
         command.options.format != TextureFormat::bc5))
    {
        return std::unexpected{ArgumentError::bad_value};
    }
    if (command.options.color_space == ColorSpace::srgb &&
        (command.options.normal_map || command.options.format == TextureFormat::bc4 ||
         command.options.format == TextureFormat::bc5 || command.options.format == TextureFormat::bc6h ||
         command.options.format == TextureFormat::rgba16f || command.options.format == TextureFormat::rgba32f))
    {
        return std::unexpected{ArgumentError::bad_value};
    }
    return command;
}

auto parse_batch_arguments(const std::span<const std::string_view> args) -> std::expected<BatchArguments, ArgumentError>
{
    if (args.size() != 4 || args[0] != "--batch")
    {
        return std::unexpected{ArgumentError::usage};
    }
    return BatchArguments{.manifest = to_path(args[1]), .source_dir = to_path(args[2]), .output_dir = to_path(args[3])};
}

}
