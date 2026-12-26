// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "PendingFile.h"

#include "Core/Log.h"
#include "PathText.h"

#include <fstream>
#include <system_error>
#include <utility>

namespace primal::editor::model
{

PendingFile::PendingFile(std::filesystem::path file, std::filesystem::path temporary)
    : _file{std::move(file)}
    , _temporary{std::move(temporary)}
{
}

PendingFile::PendingFile(PendingFile &&other) noexcept
    : _file{std::move(other._file)}
    , _temporary{std::exchange(other._temporary, {})}
{
}

PendingFile::~PendingFile()
{
    if (!_temporary.empty())
    {
        std::error_code error{};
        std::filesystem::remove(_temporary, error);
    }
}

auto PendingFile::write(std::filesystem::path file, const std::initializer_list<std::span<const std::byte>> parts)
    -> std::optional<PendingFile>
{
    std::error_code error{};
    std::filesystem::create_directories(file.parent_path(), error);
    std::filesystem::path temporary{file};
    temporary += ".tmp";
    std::ofstream stream{temporary, std::ios::binary | std::ios::trunc};
    for (const std::span<const std::byte> part : parts)
    {
        stream.write(reinterpret_cast<const char *>(part.data()), static_cast<std::streamsize>(part.size()));
    }
    stream.close();
    if (!stream)
    {
        log::error(log::Category::editor, "{} can't be written.", to_utf8(temporary));
        std::filesystem::remove(temporary, error);
        return std::nullopt;
    }
    return PendingFile{std::move(file), std::move(temporary)};
}

auto PendingFile::commit() -> bool
{
    std::error_code error{};
    std::filesystem::rename(_temporary, _file, error);
    if (error)
    {
        log::error(log::Category::editor, "{} can't be replaced (error {}).", to_utf8(_file), error.value());
        return false;
    }
    _temporary.clear();
    return true;
}

}
