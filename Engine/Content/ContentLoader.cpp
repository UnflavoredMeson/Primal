// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Moved from ContentLoaderWin32.cpp: the engine shaders are loaded on every platform.
#include "ContentLoader.h"

#include <fstream>
#include <system_error>
#include <utility>

namespace primal::content
{

auto read_file(const std::filesystem::path &path) -> std::expected<ContentBlob, LoadError>
{
    std::error_code file_error{};
    const bool file_exists{std::filesystem::exists(path, file_error)};
    if (file_error)
    {
        return std::unexpected{LoadError::file_access_failed};
    }
    if (!file_exists)
    {
        return std::unexpected{LoadError::file_not_found};
    }

    const u64 size{static_cast<u64>(std::filesystem::file_size(path, file_error))};
    if (file_error)
    {
        return std::unexpected{LoadError::file_access_failed};
    }
    if (!size)
    {
        return std::unexpected{LoadError::empty_file};
    }

    std::unique_ptr<u8[]> data{std::make_unique<u8[]>(size)};
    std::ifstream file{path, std::ios::in | std::ios::binary};
    if (!file || !file.read(reinterpret_cast<char *>(data.get()), static_cast<std::streamsize>(size)))
    {
        return std::unexpected{LoadError::file_read_failed};
    }

    return ContentBlob{.data = std::move(data), .size = size};
}

auto load_engine_shaders(const char *const path) -> std::expected<ContentBlob, LoadError>
{
    if (!path)
    {
        return std::unexpected{LoadError::invalid_data};
    }
    return read_file(std::filesystem::path{path});
}

}
