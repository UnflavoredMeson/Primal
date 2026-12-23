// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#if PRIMAL_PLATFORM_LINUX
#include "FileActions.h"

#include <SDL3/SDL.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <format>
#include <string>
#include <string_view>

namespace primal::platform
{

auto documents_folder() -> std::filesystem::path
{
    if (const char *const folder{::SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS)})
    {
        std::filesystem::path path{reinterpret_cast<const char8_t *>(folder)};
        if (path.is_absolute())
        {
            return path;
        }
    }
    const char *const home{std::getenv("HOME")};
    return home ? std::filesystem::path{home} : std::filesystem::path{"/"};
}

auto user_config_folder() -> std::filesystem::path
{
    if (const char *const xdg{std::getenv("XDG_CONFIG_HOME")})
    {
        std::filesystem::path path{xdg};
        if (path.is_absolute())
        {
            return path;
        }
    }
    const char *const home{std::getenv("HOME")};
    return (home ? std::filesystem::path{home} : std::filesystem::path{"/"}) / ".config";
}

auto set_hidden(const std::filesystem::path &) -> void
{
    // A name that starts with a dot is all there is.
}

namespace
{

// The freedesktop.org trash specification, 1.0: a trash folder holds files/ (the items) and info/ (a .trashinfo per
// item, written first, with the item's original path and the deletion date).

auto percent_encode(const std::string_view text) -> std::string
{
    constexpr std::string_view digits{"0123456789ABCDEF"};
    std::string encoded;
    for (const char c : text)
    {
        const auto byte{static_cast<unsigned char>(c)};
        if ((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') || c == '-' ||
            c == '.' || c == '_' || c == '~' || c == '/')
        {
            encoded += c;
        }
        else
        {
            encoded += '%';
            encoded += digits[byte >> 4U];
            encoded += digits[byte & 15U];
        }
    }
    return encoded;
}

auto deletion_date() -> std::string
{
    const std::time_t now{std::time(nullptr)};
    std::tm local{};
    ::localtime_r(&now, &local);
    std::array<char, 32> text{};
    const size_t length{std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%S", &local)};
    return {text.data(), length};
}

// The n-th name for an item in the trash: "a.asset", "a.2.asset", "a.3.asset", ...
auto trash_name(const std::filesystem::path &name, const u32 number) -> std::string
{
    if (number < 2)
    {
        return name.string();
    }
    return std::format("{}.{}{}", name.stem().string(), number, name.extension().string());
}

enum class TrashAttempt : u8
{
    done,
    other_device, // rename() said EXDEV: try the trash of the item's own file system
    failed,
};

// Moves `item` into the trash folder `trash`; `info_path` is what the .trashinfo's Path= says (absolute, or relative
// to the top of the file system for its own trash).
auto trash_into(const std::filesystem::path &trash, const std::filesystem::path &item, const std::string &info_path)
    -> TrashAttempt
{
    std::error_code error;
    std::filesystem::create_directories(trash / "files", error);
    std::filesystem::create_directories(trash / "info", error);
    const std::string info_text{
        std::format("[Trash Info]\nPath={}\nDeletionDate={}\n", percent_encode(info_path), deletion_date())};
    for (u32 number{1}; number < 10000; ++number)
    {
        const std::string name{trash_name(item.filename(), number)};
        const std::filesystem::path info{trash / "info" / (name + ".trashinfo")};
        const std::filesystem::path target{trash / "files" / name};
        // O_EXCL claims the name: another program trashing at the same time takes the next one.
        const s32 file{::open(info.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600)};
        if (file < 0)
        {
            if (errno == EEXIST)
            {
                continue;
            }
            return TrashAttempt::failed;
        }
        const bool written{::write(file, info_text.data(), info_text.size()) == static_cast<ssize_t>(info_text.size())};
        const bool closed{::close(file) == 0};
        if (!written || !closed)
        {
            ::unlink(info.c_str());
            return TrashAttempt::failed;
        }
        struct stat existing{};
        if (::lstat(target.c_str(), &existing) == 0)
        {
            ::unlink(info.c_str());
            continue;
        }
        if (::rename(item.c_str(), target.c_str()) != 0)
        {
            const s32 reason{errno};
            ::unlink(info.c_str());
            return reason == EXDEV ? TrashAttempt::other_device : TrashAttempt::failed;
        }
        return TrashAttempt::done;
    }
    return TrashAttempt::failed;
}

auto home_trash() -> std::filesystem::path
{
    if (const char *const xdg{std::getenv("XDG_DATA_HOME")})
    {
        const std::filesystem::path path{xdg};
        if (path.is_absolute())
        {
            return path / "Trash";
        }
    }
    const char *const home{std::getenv("HOME")};
    return (home ? std::filesystem::path{home} : std::filesystem::path{"/"}) / ".local" / "share" / "Trash";
}

// The top folder of the file system holding `path`: the last parent on the same device.
auto top_folder_of(const std::filesystem::path &path, const dev_t device) -> std::filesystem::path
{
    std::filesystem::path top{path};
    for (std::filesystem::path parent{path.parent_path()};; parent = parent.parent_path())
    {
        struct stat info{};
        if (::stat(parent.c_str(), &info) != 0 || info.st_dev != device)
        {
            return top;
        }
        top = parent;
        if (parent == parent.root_path())
        {
            return top;
        }
    }
}

// Whether `path` is a folder of this user and not a link to one. Anybody can make a .Trash-<uid> on a shared drive: the
// user's files don't go into somebody else's folder.
auto is_own_folder(const std::filesystem::path &path) -> bool
{
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == ::getuid();
}

// The item's absolute path with the links in the folders before it followed, and without a '/' at the end: a folder
// written "Meshes/" has an empty file name, and "link/" would be the folder the link points to. Empty when the folder
// isn't there.
auto item_path(const std::filesystem::path &path) -> std::filesystem::path
{
    std::error_code error;
    std::filesystem::path item{std::filesystem::absolute(path, error)};
    while (!item.has_filename() && item.has_relative_path())
    {
        item = item.parent_path();
    }
    if (item.filename() == "." || item.filename() == "..")
    {
        item = std::filesystem::canonical(item, error);
        return error ? std::filesystem::path{} : item;
    }
    const std::filesystem::path folder{std::filesystem::canonical(item.parent_path(), error)};
    return error ? std::filesystem::path{} : folder / item.filename();
}

}

auto move_to_trash(const std::filesystem::path &path) -> std::expected<void, TrashError>
{
    const std::filesystem::path item{item_path(path)};
    struct stat info{};
    if (!item.has_filename() || ::lstat(item.c_str(), &info) != 0)
    {
        return std::unexpected{TrashError::not_found};
    }
    switch (trash_into(home_trash(), item, item.string()))
    {
        case TrashAttempt::done: return {};
        case TrashAttempt::failed: return std::unexpected{TrashError::failed};
        case TrashAttempt::other_device: break;
    }
    const std::filesystem::path top{top_folder_of(item, info.st_dev)};
    if (top == item)
    {
        return std::unexpected{TrashError::failed}; // a mount point
    }
    const std::filesystem::path trash{top / std::format(".Trash-{}", ::getuid())};
    if ((::mkdir(trash.c_str(), 0700) != 0 && errno != EEXIST) || !is_own_folder(trash))
    {
        return std::unexpected{TrashError::failed};
    }
    if (trash_into(trash, item, item.lexically_relative(top).string()) != TrashAttempt::done)
    {
        return std::unexpected{TrashError::failed};
    }
    return {};
}

auto show_in_file_manager(const std::filesystem::path &path) -> std::expected<void, ProcessError>
{
    std::error_code error;
    const std::filesystem::path item{std::filesystem::absolute(path, error)};
    if (error || !std::filesystem::exists(item, error))
    {
        return std::unexpected{ProcessError::not_found};
    }
    const std::filesystem::path folder{std::filesystem::is_directory(item, error) ? item : item.parent_path()};
    return start_detached({.program = "xdg-open", .arguments = {folder.string()}});
}
}

#endif
