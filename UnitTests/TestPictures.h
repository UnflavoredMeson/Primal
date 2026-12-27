// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

#include <doctest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// A BMP file of a square, whose left half has the shade and whose right half is black. The size is a multiple of 4.
inline auto write_picture(const std::filesystem::path &file, const u32 size, const u8 shade) -> void
{
    constexpr u32 header_size{54};
    std::string bytes(header_size, '\0');
    const auto put{[&bytes](const size_t at, const u32 value)
                   { std::memcpy(bytes.data() + at, &value, sizeof(value)); }};
    bytes[0] = 'B';
    bytes[1] = 'M';
    put(2, header_size + size * size * 3);
    put(10, header_size);
    put(14, 40); // the size of the rest of the header
    put(18, size);
    put(22, size);
    bytes[26] = 1;  // planes
    bytes[28] = 24; // bits of a pixel
    for (u32 pixel{0}; pixel < size * size; ++pixel)
    {
        bytes.append(3, pixel % size < size / 2 ? static_cast<char>(shade) : '\0');
    }
    std::ofstream{file, std::ios::binary} << bytes;
}

// So many of them in a folder, each brighter than the one before: "<name>0.bmp", "<name>1.bmp", ...
inline auto write_pictures(
    const std::filesystem::path &folder,
    const u32 count,
    const u32 size = 16,
    const std::string &name = {}) -> std::vector<std::filesystem::path>
{
    REQUIRE(count <= 12);
    std::filesystem::create_directories(folder);
    std::vector<std::filesystem::path> files;
    for (u32 i{0}; i < count; ++i)
    {
        files.push_back(folder / (name + std::to_string(i) + ".bmp"));
        write_picture(files.back(), size, static_cast<u8>(20 * (i + 1)));
    }
    return files;
}
