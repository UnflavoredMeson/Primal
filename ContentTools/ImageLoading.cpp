// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ImageLoading.h"

#include <DirectXTex.h>

#include <array>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <vector>

#if !PRIMAL_PLATFORM_WINDOWS
#include <stb_image.h>
#endif

namespace primal::tools
{
namespace
{

[[nodiscard]] auto read_u16(const u8 *const bytes, const bool big_endian) -> u32
{
    return big_endian ? (u32{bytes[0]} << 8) | bytes[1] : (u32{bytes[1]} << 8) | bytes[0];
}

[[nodiscard]] auto read_u32(const u8 *const bytes, const bool big_endian) -> u32
{
    return big_endian ? (u32{bytes[0]} << 24) | (u32{bytes[1]} << 16) | (u32{bytes[2]} << 8) | bytes[3]
                      : (u32{bytes[3]} << 24) | (u32{bytes[2]} << 16) | (u32{bytes[1]} << 8) | bytes[0];
}

[[nodiscard]] auto is_srgb_png(const std::span<const u8> bytes) -> bool
{
    size_t offset{8};
    while (offset <= bytes.size() && bytes.size() - offset >= 12)
    {
        const u32 length{read_u32(bytes.data() + offset, true)};
        if (length > bytes.size() - offset - 12)
        {
            return false;
        }
        const u8 *const type{bytes.data() + offset + 4};
        if (std::memcmp(type, "sRGB", 4) == 0)
        {
            return true;
        }
        if (std::memcmp(type, "gAMA", 4) == 0 && length == 4)
        {
            return read_u32(bytes.data() + offset + 8, true) == 45455;
        }
        if (std::memcmp(type, "IDAT", 4) == 0 || std::memcmp(type, "IEND", 4) == 0)
        {
            break;
        }
        offset += 12 + length;
    }
    return false;
}

[[nodiscard]] auto is_srgb_jpeg(const std::span<const u8> bytes) -> bool
{
    size_t offset{2};
    while (offset <= bytes.size() && bytes.size() - offset >= 4 && bytes[offset] == 0xff)
    {
        while (offset < bytes.size() && bytes[offset] == 0xff)
        {
            ++offset;
        }
        if (offset >= bytes.size())
        {
            break;
        }
        const u8 marker{bytes[offset++]};
        if (marker == 0xda || marker == 0xd9 || bytes.size() - offset < 2)
        {
            break;
        }
        const u32 length{read_u16(bytes.data() + offset, true)};
        if (length < 2 || length > bytes.size() - offset)
        {
            break;
        }
        const std::span<const u8> segment{bytes.subspan(offset + 2, length - 2)};
        if (marker == 0xe1 && segment.size() >= 14 && std::memcmp(segment.data(), "Exif\0\0", 6) == 0)
        {
            const std::span<const u8> tiff{segment.subspan(6)};
            if (tiff.size() < 8 || !((tiff[0] == 'I' && tiff[1] == 'I') || (tiff[0] == 'M' && tiff[1] == 'M')))
            {
                return false;
            }
            const bool big_endian{tiff[0] == 'M'};
            const auto find_tag = [&](const u32 ifd_offset, const u32 tag) -> std::optional<u32>
            {
                if (ifd_offset > tiff.size() || tiff.size() - ifd_offset < 2)
                {
                    return std::nullopt;
                }
                const u32 count{read_u16(tiff.data() + ifd_offset, big_endian)};
                size_t entry{static_cast<size_t>(ifd_offset) + 2};
                for (u32 index{}; index < count; ++index, entry += 12)
                {
                    if (entry > tiff.size() || tiff.size() - entry < 12)
                    {
                        return std::nullopt;
                    }
                    if (read_u16(tiff.data() + entry, big_endian) == tag)
                    {
                        const u32 type{read_u16(tiff.data() + entry + 2, big_endian)};
                        if (type == 3)
                        {
                            return read_u16(tiff.data() + entry + 8, big_endian);
                        }
                        return read_u32(tiff.data() + entry + 8, big_endian);
                    }
                }
                return std::nullopt;
            };
            const std::optional<u32> exif_ifd{find_tag(read_u32(tiff.data() + 4, big_endian), 0x8769)};
            if (!exif_ifd)
            {
                return false;
            }
            const std::optional<u32> color_space{find_tag(*exif_ifd, 0xa001)};
            return color_space && *color_space == 1;
        }
        offset += length;
    }
    return false;
}

}

auto is_srgb_file(const std::span<const u8> bytes) -> bool
{
    constexpr std::array<u8, 8> png_signature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    if (bytes.size() >= png_signature.size() &&
        std::memcmp(bytes.data(), png_signature.data(), png_signature.size()) == 0)
    {
        return is_srgb_png(bytes);
    }
    if (bytes.size() >= 4 && bytes[0] == 0xff && bytes[1] == 0xd8)
    {
        return is_srgb_jpeg(bytes);
    }
    return false;
}

#if !PRIMAL_PLATFORM_WINDOWS
auto load_from_stb_file(const std::filesystem::path &file, const bool ignore_srgb, DirectX::ScratchImage &image)
    -> HRESULT
{
    image.Release();
    std::ifstream stream{file, std::ios::binary | std::ios::ate};
    if (!stream)
    {
        return E_FAIL;
    }
    const std::streamoff file_size{stream.tellg()};
    if (file_size <= 0 || static_cast<u64>(file_size) > static_cast<u64>(std::numeric_limits<int>::max()))
    {
        return E_FAIL;
    }
    std::vector<u8> bytes(static_cast<size_t>(file_size));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char *>(bytes.data()), file_size))
    {
        return E_FAIL;
    }

    const int size{static_cast<int>(bytes.size())};
    const bool is_16_bit{::stbi_is_16_bit_from_memory(bytes.data(), size) != 0};
    int width{};
    int height{};
    int channels{};
    void *const pixels{
        is_16_bit ? static_cast<void *>(::stbi_load_16_from_memory(bytes.data(), size, &width, &height, &channels, 4))
                  : static_cast<void *>(::stbi_load_from_memory(bytes.data(), size, &width, &height, &channels, 4))};
    if (!pixels || width <= 0 || height <= 0)
    {
        ::stbi_image_free(pixels);
        return E_FAIL;
    }

    DXGI_FORMAT format{is_16_bit ? DXGI_FORMAT_R16G16B16A16_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM};
    if (!ignore_srgb && is_srgb_file(bytes))
    {
        format = DirectX::MakeSRGB(format);
    }
    const HRESULT result{image.Initialize2D(format, static_cast<size_t>(width), static_cast<size_t>(height), 1, 1)};
    if (SUCCEEDED(result))
    {
        const DirectX::Image &destination{*image.GetImage(0, 0, 0)};
        const size_t row_size{static_cast<size_t>(width) * 4 * (is_16_bit ? sizeof(u16) : sizeof(u8))};
        for (size_t row{}; row < destination.height; ++row)
        {
            std::memcpy(
                destination.pixels + row * destination.rowPitch,
                static_cast<const u8 *>(pixels) + row * row_size,
                row_size);
        }
    }
    ::stbi_image_free(pixels);
    return result;
}
#endif

}
