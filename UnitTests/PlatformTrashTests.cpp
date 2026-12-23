// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#include "Platform/FileActions.h"

#include <doctest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

#if PRIMAL_PLATFORM_LINUX
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace primal;

namespace
{

auto read_text(const std::filesystem::path &file) -> std::string
{
    std::ifstream stream{file, std::ios::binary};
    return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

auto write_text(const std::filesystem::path &file, const std::string_view text) -> void
{
    std::ofstream{file, std::ios::binary} << text;
}

auto utf8_path(const char8_t *text) -> std::filesystem::path
{
    return std::filesystem::path{text};
}

#if PRIMAL_PLATFORM_LINUX
// A folder of files to trash and a home trash of its own: $XDG_DATA_HOME points at it while the case runs.
struct TempTrash
{
    TempTrash()
    {
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(files());
        std::filesystem::create_directories(data());
        if (const char *const value{std::getenv("XDG_DATA_HOME")})
        {
            previous = value;
        }
        ::setenv("XDG_DATA_HOME", data().c_str(), 1);
    }
    ~TempTrash()
    {
        if (previous)
        {
            ::setenv("XDG_DATA_HOME", previous->c_str(), 1);
        }
        else
        {
            ::unsetenv("XDG_DATA_HOME");
        }
        std::error_code error;
        std::filesystem::permissions(trash() / "files", std::filesystem::perms::owner_all, error);
        std::filesystem::remove_all(root, error);
    }
    TempTrash(const TempTrash &) = delete;
    auto operator=(const TempTrash &) -> TempTrash & = delete;
    TempTrash(TempTrash &&) = delete;
    auto operator=(TempTrash &&) -> TempTrash & = delete;

    [[nodiscard]] auto files() const -> std::filesystem::path
    {
        return root / "files";
    }
    [[nodiscard]] auto data() const -> std::filesystem::path
    {
        return root / "data";
    }
    [[nodiscard]] auto trash() const -> std::filesystem::path
    {
        return data() / "Trash";
    }

    std::filesystem::path root{std::filesystem::temp_directory_path() / "primal_platform_trash"};
    std::optional<std::string> previous;
};
#endif

}

TEST_SUITE_BEGIN("platform trash");

#if PRIMAL_PLATFORM_LINUX

TEST_CASE("a file goes to the home trash with its info")
{
    const TempTrash temp;
    const std::filesystem::path file{temp.files() / "Cube.asset"};
    write_text(file, "cube bytes");
    REQUIRE(platform::move_to_trash(file).has_value());
    CHECK_FALSE(std::filesystem::exists(file));
    CHECK(read_text(temp.trash() / "files" / "Cube.asset") == "cube bytes");
    const std::string info{read_text(temp.trash() / "info" / "Cube.asset.trashinfo")};
    CHECK(info.starts_with("[Trash Info]\n"));
    CHECK(info.contains("\nPath=" + file.string() + "\n"));
    CHECK(info.contains("\nDeletionDate="));
}

TEST_CASE("a taken trash name gets a number")
{
    const TempTrash temp;
    std::filesystem::create_directories(temp.files() / "a");
    std::filesystem::create_directories(temp.files() / "b");
    write_text(temp.files() / "a" / "a.asset", "first");
    write_text(temp.files() / "b" / "a.asset", "second");
    REQUIRE(platform::move_to_trash(temp.files() / "a" / "a.asset").has_value());
    REQUIRE(platform::move_to_trash(temp.files() / "b" / "a.asset").has_value());
    CHECK(read_text(temp.trash() / "files" / "a.asset") == "first");
    CHECK(read_text(temp.trash() / "files" / "a.2.asset") == "second");
    CHECK(std::filesystem::exists(temp.trash() / "info" / "a.2.asset.trashinfo"));
}

TEST_CASE("a folder goes to the trash whole")
{
    const TempTrash temp;
    const std::filesystem::path folder{temp.files() / "Meshes"};
    std::filesystem::create_directories(folder);
    write_text(folder / "Cube.asset", "cube");
    write_text(folder / "cube.fbx", "fbx");
    REQUIRE(platform::move_to_trash(folder).has_value());
    CHECK_FALSE(std::filesystem::exists(folder));
    CHECK(read_text(temp.trash() / "files" / "Meshes" / "Cube.asset") == "cube");
    CHECK(read_text(temp.trash() / "files" / "Meshes" / "cube.fbx") == "fbx");
}

TEST_CASE("a UTF-8 name goes to the trash")
{
    const TempTrash temp;
    const std::filesystem::path file{temp.files() / utf8_path(u8"Würfel.asset")};
    write_text(file, "x");
    REQUIRE(platform::move_to_trash(file).has_value());
    CHECK(std::filesystem::exists(temp.trash() / "files" / utf8_path(u8"Würfel.asset")));
    const std::string info{read_text(temp.trash() / "info" / utf8_path(u8"Würfel.asset.trashinfo"))};
    CHECK(info.contains("W%C3%BCrfel.asset\n"));
}

TEST_CASE("a folder written with a slash at the end goes to the trash")
{
    const TempTrash temp;
    const std::filesystem::path folder{temp.files() / "Meshes"};
    std::filesystem::create_directories(folder);
    write_text(folder / "Cube.asset", "cube");
    REQUIRE(platform::move_to_trash(folder / "").has_value());
    CHECK_FALSE(std::filesystem::exists(folder));
    CHECK(read_text(temp.trash() / "files" / "Meshes" / "Cube.asset") == "cube");
    const std::string info{read_text(temp.trash() / "info" / "Meshes.trashinfo")};
    CHECK(info.contains("\nPath=" + folder.string() + "\n"));
}

TEST_CASE("a link goes to the trash, not what it points to")
{
    const TempTrash temp;
    const std::filesystem::path folder{temp.files() / "Meshes"};
    std::filesystem::create_directories(folder);
    write_text(folder / "Cube.asset", "cube");
    std::filesystem::create_directory_symlink(folder, temp.files() / "link");
    REQUIRE(platform::move_to_trash(temp.files() / "link" / "").has_value());
    CHECK(read_text(folder / "Cube.asset") == "cube");
    CHECK(std::filesystem::is_symlink(temp.trash() / "files" / "link"));
}

TEST_CASE("the item's own file system has a trash when the home trash is on another")
{
    // /dev/shm is a file system of its own nearly everywhere. Its .Trash-<uid> is made and removed here; one that is
    // already there isn't touched.
    const std::filesystem::path shared{"/dev/shm"};
    const std::filesystem::path trash{shared / (".Trash-" + std::to_string(::getuid()))};
    const TempTrash temp;
    struct stat shared_info{};
    struct stat temp_info{};
    std::error_code error;
    if (::stat(shared.c_str(), &shared_info) != 0 || ::stat(temp.root.c_str(), &temp_info) != 0 ||
        shared_info.st_dev == temp_info.st_dev || ::access(shared.c_str(), W_OK) != 0 ||
        std::filesystem::exists(std::filesystem::symlink_status(trash, error)))
    {
        MESSAGE("not run: /dev/shm isn't a writable file system of its own, or has a trash already");
        return;
    }
    const std::filesystem::path folder{shared / "primal platform trash"};
    std::filesystem::create_directories(folder);
    const std::filesystem::path file{folder / "Cube.asset"};
    write_text(file, "cube");

    // Somebody else could have made the trash folder a link to a folder of theirs.
    std::filesystem::create_directory_symlink(temp.files(), trash);
    const auto refused{platform::move_to_trash(file)};
    CHECK_FALSE(refused.has_value());
    CHECK(read_text(file) == "cube");
    CHECK(std::filesystem::is_empty(temp.files()));
    std::filesystem::remove(trash);

    CHECK(platform::move_to_trash(file).has_value());
    CHECK_FALSE(std::filesystem::exists(file));
    CHECK(read_text(trash / "files" / "Cube.asset") == "cube");
    // Relative to the top of the file system, percent-encoded.
    CHECK(read_text(trash / "info" / "Cube.asset.trashinfo").contains("\nPath=primal%20platform%20trash/Cube.asset\n"));
    std::filesystem::remove_all(trash);
    std::filesystem::remove_all(folder);
}

TEST_CASE("a missing file is refused")
{
    const TempTrash temp;
    const auto result{platform::move_to_trash(temp.files() / "missing.asset")};
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error() == platform::TrashError::not_found);
    CHECK_FALSE(std::filesystem::exists(temp.trash() / "info" / "missing.asset.trashinfo"));
    CHECK_FALSE(platform::move_to_trash({}).has_value());
    CHECK_FALSE(platform::move_to_trash("/").has_value());
}

TEST_CASE("a trash that can't be written leaves the file")
{
    const TempTrash temp;
    const std::filesystem::path file{temp.files() / "Cube.asset"};
    write_text(file, "x");
    std::filesystem::create_directories(temp.trash() / "files");
    std::filesystem::create_directories(temp.trash() / "info");
    std::filesystem::permissions(
        temp.trash() / "files", std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
    const auto result{platform::move_to_trash(file)};
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error() == platform::TrashError::failed);
    CHECK(std::filesystem::exists(file));
    CHECK_FALSE(std::filesystem::exists(temp.trash() / "info" / "Cube.asset.trashinfo"));
}

#endif

#if PRIMAL_PLATFORM_WINDOWS
// Skipped by default: it leaves files in the user's Recycle Bin. Run it with --no-skip in a virtual machine.
TEST_CASE("files and folders go to the Recycle Bin" * doctest::skip())
{
    const std::filesystem::path folder{std::filesystem::temp_directory_path() / "primal_platform_trash"};
    std::filesystem::create_directories(folder);
    const std::filesystem::path file{folder / utf8_path(u8"Würfel.asset")};
    write_text(file, "x");
    REQUIRE(platform::move_to_trash(file).has_value());
    CHECK_FALSE(std::filesystem::exists(file));
    CHECK(platform::move_to_trash(folder / "missing.asset").error() == platform::TrashError::not_found);
    std::filesystem::create_directories(folder / "Meshes");
    write_text(folder / "Meshes" / "Cube.asset", "x");
    CHECK(platform::move_to_trash(folder / "Meshes" / "").has_value());
    CHECK_FALSE(std::filesystem::exists(folder / "Meshes"));
    std::filesystem::remove_all(folder);
}
#endif

#if PRIMAL_PLATFORM_WINDOWS
TEST_CASE("a missing file or a drive is refused")
{
    const auto missing{platform::move_to_trash(std::filesystem::temp_directory_path() / "primal-missing.asset")};
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error() == platform::TrashError::not_found);
    CHECK_FALSE(platform::move_to_trash("Q:\\").has_value());
}
#endif

TEST_SUITE_END();
