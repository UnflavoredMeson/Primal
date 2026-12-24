// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "PngFile.h"

#include "Core/Log.h"

#include <fstream>
#include <iterator>
#include <memory>
#include <string>

// A private copy of the decoder: ContentTools has one of its own on Linux.
#ifdef _MSC_VER
#pragma warning(push, 0)
#pragma warning(disable : 4505) // its functions nothing calls
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include <stb_image.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace primal::editor::ui
{

auto load_png(const std::filesystem::path &file) -> std::optional<Pixels>
{
    constexpr int largest_side{4096};
    std::ifstream stream{file, std::ios::binary};
    const std::vector<char> data{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    const auto *const bytes{reinterpret_cast<const stbi_uc *>(data.data())};
    const auto size{static_cast<int>(data.size())};
    int width{0};
    int height{0};
    int channels{0};
    std::unique_ptr<stbi_uc, decltype([](stbi_uc *const pixels) { ::stbi_image_free(pixels); })> pixels{};
    if (::stbi_info_from_memory(bytes, size, &width, &height, &channels) != 0 && width <= largest_side &&
        height <= largest_side)
    {
        pixels.reset(::stbi_load_from_memory(bytes, size, &width, &height, &channels, STBI_rgb_alpha));
    }
    if (!pixels)
    {
        const std::u8string name{file.u8string()};
        log::warning(log::Category::editor, "The picture {} can't be shown.", std::string{name.begin(), name.end()});
        return std::nullopt;
    }
    const size_t byte_count{static_cast<size_t>(width) * static_cast<size_t>(height) * 4};
    return Pixels{
        .width = static_cast<u32>(width),
        .height = static_cast<u32>(height),
        .rgba = {pixels.get(), pixels.get() + byte_count}};
}

}
