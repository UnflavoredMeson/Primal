// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Platform/Dialogs.h"
#include "Platform/PlatformTypes.h"

#include <SDL3/SDL.h>
#include <doctest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace primal;

// The file dialogs on Linux, answered by a script: SDL can show them with the zenity program, and calls back from a
// thread of its own. A "zenity" in front on PATH gives the answer, so nothing appears on the screen.

namespace
{

class FakeZenity
{
  public:
    // `answer` is what the script prints: the chosen paths, one per line. An empty one is a cancelled dialog.
    explicit FakeZenity(const std::string_view answer)
    {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        std::ofstream{folder / "answer"} << answer;
        const std::filesystem::path script{folder / "zenity"};
        std::ofstream{script} << "#!/bin/sh\n"
                                 "case \"$1\" in --version) echo 4.0.0; exit 0;; esac\n"
                                 "printf '%s\\n' \"$@\" > '"
                              << (folder / "arguments").string() << "'\ncat '" << (folder / "answer").string()
                              << "'\ntest -s '" << (folder / "answer").string() << "'\n";
        std::filesystem::permissions(script, std::filesystem::perms::owner_all);
        if (const char *const path{std::getenv("PATH")})
        {
            old_path = path;
        }
        ::setenv("PATH", (folder.string() + ":" + old_path).c_str(), 1);
        ::SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "zenity");
    }
    ~FakeZenity()
    {
        ::SDL_ResetHint(SDL_HINT_FILE_DIALOG_DRIVER);
        ::setenv("PATH", old_path.c_str(), 1);
        std::error_code error;
        std::filesystem::remove_all(folder, error);
    }
    FakeZenity(const FakeZenity &) = delete;
    auto operator=(const FakeZenity &) -> FakeZenity & = delete;
    FakeZenity(FakeZenity &&) = delete;
    auto operator=(FakeZenity &&) -> FakeZenity & = delete;

    [[nodiscard]] auto arguments() const -> std::string
    {
        std::ifstream stream{folder / "arguments"};
        return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    }

  private:
    std::filesystem::path folder{std::filesystem::temp_directory_path() / "primal_fake_zenity"};
    std::string old_path;
};

// Pumps events until the dialog has answered, for ten seconds at most.
auto wait_for(const bool &is_done) -> bool
{
    const auto deadline{std::chrono::steady_clock::now() + std::chrono::seconds{10}};
    while (!is_done && std::chrono::steady_clock::now() < deadline)
    {
        platform::pump_events();
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return is_done;
}

}

TEST_SUITE_BEGIN("platform dialogs");

TEST_CASE("the chosen file arrives in pump_events() on the main thread")
{
    const FakeZenity zenity{"/tmp/My Game ü/game.primal\n"};
    bool is_done{false};
    std::optional<std::filesystem::path> chosen;
    std::thread::id thread;
    const std::vector<platform::FileFilter> filters{
        {.name = "Projects", .pattern = "primal"}, {.name = "Images", .pattern = "png;jpg"}};
    platform::show_open_file_dialog(
        {},
        filters,
        "/tmp",
        [&](std::optional<std::filesystem::path> path)
        {
            chosen = std::move(path);
            thread = std::this_thread::get_id();
            is_done = true;
        });
    std::this_thread::sleep_for(std::chrono::milliseconds{200});
    CHECK_FALSE(is_done);
    REQUIRE(wait_for(is_done));
    CHECK(thread == std::this_thread::get_id());
    REQUIRE(chosen.has_value());
    CHECK(*chosen == std::filesystem::path{u8"/tmp/My Game ü/game.primal"});
    const std::string arguments{zenity.arguments()};
    CHECK(arguments.contains("*.[pP][rR][iI][mM][aA][lL]"));
    CHECK(arguments.contains("Images"));
}

TEST_CASE("several files can be chosen")
{
    const FakeZenity zenity{"/tmp/a.png\n/tmp/b.png\n"};
    bool is_done{false};
    std::vector<std::filesystem::path> chosen;
    platform::show_open_files_dialog(
        {},
        {},
        {},
        [&](std::vector<std::filesystem::path> paths)
        {
            chosen = std::move(paths);
            is_done = true;
        });
    REQUIRE(wait_for(is_done));
    CHECK(chosen == std::vector<std::filesystem::path>{"/tmp/a.png", "/tmp/b.png"});
}

TEST_CASE("a folder can be chosen")
{
    const FakeZenity zenity{"/tmp/Projects\n"};
    bool is_done{false};
    std::optional<std::filesystem::path> chosen;
    platform::show_choose_folder_dialog(
        {},
        {},
        [&](std::optional<std::filesystem::path> path)
        {
            chosen = std::move(path);
            is_done = true;
        });
    REQUIRE(wait_for(is_done));
    CHECK(chosen == std::filesystem::path{"/tmp/Projects"});
    CHECK(zenity.arguments().contains("--directory"));
}

TEST_CASE("a cancelled dialog answers with nothing")
{
    const FakeZenity zenity{""};
    bool is_done{false};
    std::optional<std::filesystem::path> chosen{"before"};
    platform::show_open_file_dialog(
        {},
        {},
        {},
        [&](std::optional<std::filesystem::path> path)
        {
            chosen = std::move(path);
            is_done = true;
        });
    REQUIRE(wait_for(is_done));
    CHECK_FALSE(chosen.has_value());
}

TEST_SUITE_END();
