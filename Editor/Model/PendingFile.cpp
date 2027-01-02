// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "PendingFile.h"

#include "Common/PlatformDetection.h"
#include "Common/PrimitiveTypes.h"
#include "Core/Log.h"
#include "PathText.h"

#include <fstream>
#include <system_error>
#include <utility>

#if PRIMAL_PLATFORM_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace primal::editor::model
{

namespace
{

// Windows refuses it while another thread or program reads the file, which takes a moment.
auto move_over(const std::filesystem::path &from, const std::filesystem::path &to) -> std::error_code
{
    std::error_code error{};
    std::filesystem::rename(from, to, error);
#if PRIMAL_PLATFORM_WINDOWS
    for (u32 attempts{0}; error == std::errc::permission_denied && attempts < 10; ++attempts)
    {
        ::Sleep(20);
        std::filesystem::rename(from, to, error);
    }
#endif
    return error;
}

auto old_file(std::filesystem::path file) -> std::filesystem::path
{
    file += ".old";
    return file;
}

auto put_back(const std::filesystem::path &file) -> void
{
    if (move_over(old_file(file), file))
    {
        log::error(log::Category::editor, "{} can't be put back.", to_utf8(old_file(file)));
    }
}

}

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
    if (const std::error_code error{move_over(_temporary, _file)})
    {
        log::error(log::Category::editor, "{} can't be replaced (error {}).", to_utf8(_file), error.value());
        return false;
    }
    _temporary.clear();
    return true;
}

auto PendingFile::commit_all(const std::span<PendingFile> files) -> bool
{
    size_t replaced{0};
    std::error_code error{};
    for (; replaced < files.size(); ++replaced)
    {
        PendingFile &pending{files[replaced]};
        const bool is_there{std::filesystem::exists(pending._file, error)};
        const bool is_file{std::filesystem::is_regular_file(pending._file, error)};
        if (is_there && (!is_file || move_over(pending._file, old_file(pending._file))))
        {
            log::error(log::Category::editor, "{} can't be replaced.", to_utf8(pending._file));
            break;
        }
        if (!pending.commit())
        {
            if (is_there)
            {
                put_back(pending._file);
            }
            break;
        }
    }
    const bool are_all_replaced{replaced == files.size()};
    for (const PendingFile &pending : files.first(replaced))
    {
        const std::filesystem::path old{old_file(pending._file)};
        if (are_all_replaced)
        {
            std::filesystem::remove(old, error);
        }
        else if (std::filesystem::exists(old, error))
        {
            put_back(pending._file);
        }
        else
        {
            std::filesystem::remove(pending._file, error);
        }
    }
    return are_all_replaced;
}

}
