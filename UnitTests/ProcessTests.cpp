// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#include "Platform/Process.h"

#include <doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if PRIMAL_PLATFORM_LINUX
#include <sys/types.h>

#include <cerrno>
#include <csignal>
#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

using namespace primal;

namespace
{

// A shell running one script: sh on Linux, cmd.exe on Windows.
auto shell(const std::string_view script) -> platform::ProcessInfo
{
#if PRIMAL_PLATFORM_LINUX
    return {.program = "sh", .arguments = {"-c", std::string{script}}};
#else
    return {.program = "cmd.exe", .arguments = {"/d", "/s", "/c", std::string{script}}};
#endif
}

auto read_text(const std::filesystem::path &file) -> std::string
{
    std::ifstream stream{file, std::ios::binary};
    return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

// A new empty folder under the temporary folder, removed with the object.
struct TempFolder
{
    explicit TempFolder(const std::string_view name)
        : path{
              std::filesystem::temp_directory_path() /
              std::filesystem::path{std::u8string{u8"primal process "} + std::u8string{name.begin(), name.end()}}}
    {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~TempFolder()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    TempFolder(const TempFolder &) = delete;
    auto operator=(const TempFolder &) -> TempFolder & = delete;
    TempFolder(TempFolder &&) = delete;
    auto operator=(TempFolder &&) -> TempFolder & = delete;

    std::filesystem::path path;
};

// Whether the process with this id has ended (a zombie nobody reaped counts as ended).
auto has_ended(const u32 pid) -> bool
{
#if PRIMAL_PLATFORM_LINUX
    if (::kill(static_cast<pid_t>(pid), 0) != 0)
    {
        return errno == ESRCH;
    }
    const std::string stat{read_text(std::filesystem::path{"/proc"} / std::to_string(pid) / "stat")};
    const size_t close{stat.rfind(')')};
    return close != std::string::npos && close + 2 < stat.size() && stat[close + 2] == 'Z';
#else
    const HANDLE process{::OpenProcess(SYNCHRONIZE, FALSE, pid)};
    if (process == nullptr)
    {
        return true;
    }
    const bool ended{::WaitForSingleObject(process, 0) == WAIT_OBJECT_0};
    ::CloseHandle(process);
    return ended;
#endif
}

}

TEST_SUITE("platform process")
{
    TEST_CASE("a process's output lines and exit code are read")
    {
#if PRIMAL_PLATFORM_LINUX
        auto process{platform::Process::start(shell("echo one; echo two >&2; exit 3"))};
#else
        auto process{platform::Process::start(shell("echo one&echo two>&2&exit /b 3"))};
#endif
        REQUIRE(process.has_value());
        CHECK(process->wait() == 3);
        CHECK_FALSE(process->is_running());
        CHECK(process->read_lines() == std::vector<std::string>{"one", "two"});
    }

    TEST_CASE("a program that isn't there is an error")
    {
        const auto process{platform::Process::start({.program = "primal-no-such-program"})};
        REQUIRE_FALSE(process.has_value());
        CHECK(process.error() == platform::ProcessError::not_found);
    }

    TEST_CASE("arguments with spaces and non-ASCII characters reach the process as they are")
    {
        const TempFolder folder{"arguments"};
        const std::filesystem::path output{folder.path / "out.txt"};
        const std::string argument{reinterpret_cast<const char *>(u8"My Game ü \"quoted\" back\\slash\\")};
        const std::u8string output_text{output.u8string()};
        const std::string output_argument{output_text.begin(), output_text.end()};
#if PRIMAL_PLATFORM_LINUX
        auto process{platform::Process::start(
            {.program = "sh", .arguments = {"-c", R"(printf %s "$1" > "$2")", "sh", argument, output_argument}})};
#else
        const std::filesystem::path script{folder.path / "write.ps1"};
        std::ofstream{script} << "[IO.File]::WriteAllText($args[1], $args[0])\n";
        const std::u8string script_text{script.u8string()};
        auto process{platform::Process::start(
            {.program = "powershell.exe",
             .arguments = {
                 "-NoProfile",
                 "-NonInteractive",
                 "-ExecutionPolicy",
                 "Bypass",
                 "-File",
                 std::string{script_text.begin(), script_text.end()},
                 argument,
                 output_argument}})};
#endif
        REQUIRE(process.has_value());
        CHECK(process->wait() == 0);
        CHECK(read_text(output) == argument);
    }

    TEST_CASE("a detached process gets its arguments and runs on alone")
    {
        const TempFolder folder{"detached"};
        const std::filesystem::path output{folder.path / "out.txt"};
        const std::string argument{reinterpret_cast<const char *>(u8"a b ü")};
        const std::u8string output_text{output.u8string()};
        const std::string output_argument{output_text.begin(), output_text.end()};
#if PRIMAL_PLATFORM_LINUX
        const auto started{platform::start_detached(
            {.program = "sh", .arguments = {"-c", R"(printf %s "$1" > "$2")", "sh", argument, output_argument}})};
#else
        const std::filesystem::path script{folder.path / "write.ps1"};
        std::ofstream{script} << "[IO.File]::WriteAllText($args[1], $args[0])\n";
        const std::u8string script_text{script.u8string()};
        const auto started{platform::start_detached(
            {.program = "powershell.exe",
             .arguments = {
                 "-NoProfile",
                 "-NonInteractive",
                 "-ExecutionPolicy",
                 "Bypass",
                 "-File",
                 std::string{script_text.begin(), script_text.end()},
                 argument,
                 output_argument}})};
#endif
        REQUIRE(started.has_value());
        // Nothing waits for it: the file appears when the program has run.
        const auto deadline{std::chrono::steady_clock::now() + std::chrono::seconds{5}};
        while (read_text(output) != argument && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
        }
        CHECK(read_text(output) == argument);
        const auto missing{platform::start_detached({.program = "primal-no-such-program"})};
        REQUIRE_FALSE(missing.has_value());
        CHECK(missing.error() == platform::ProcessError::not_found);
    }

    TEST_CASE("a killed process and its children end")
    {
#if PRIMAL_PLATFORM_LINUX
        auto process{platform::Process::start(shell("sleep 60 & echo $!; sleep 60"))};
#else
        auto process{platform::Process::start(
            {.program = "powershell.exe",
             .arguments = {
                 "-NoProfile",
                 "-NonInteractive",
                 "-Command",
                 "$p = Start-Process ping -ArgumentList '-n','60','127.0.0.1' -PassThru -NoNewWindow "
                 "-RedirectStandardOutput NUL; Write-Output $p.Id; Start-Sleep 60"}})};
#endif
        REQUIRE(process.has_value());
        std::vector<std::string> lines;
        for (s32 i{0}; i < 500 && lines.empty(); ++i)
        {
            lines = process->read_lines();
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
        }
        REQUIRE(lines.size() == 1);
        const u32 child{static_cast<u32>(std::stoul(lines[0]))};
        CHECK_FALSE(has_ended(child));

        process->kill();
        bool ended{false};
        for (s32 i{0}; i < 250 && !ended; ++i)
        {
            ended = !process->is_running() && has_ended(child);
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
        }
        CHECK(ended);
    }

    TEST_CASE("kill ends the children of a process that has ended")
    {
#if PRIMAL_PLATFORM_LINUX
        auto process{platform::Process::start(shell("sleep 60 >/dev/null 2>&1 & echo $!"))};
#else
        auto process{platform::Process::start(
            {.program = "powershell.exe",
             .arguments = {
                 "-NoProfile",
                 "-NonInteractive",
                 "-Command",
                 "$p = Start-Process ping -ArgumentList '-n','60','127.0.0.1' -PassThru -WindowStyle Hidden; "
                 "Write-Output $p.Id"}})};
#endif
        REQUIRE(process.has_value());
        CHECK(process->wait() == 0);
        const std::vector<std::string> lines{process->read_lines()};
        REQUIRE(lines.size() == 1);
        const u32 child{static_cast<u32>(std::stoul(lines[0]))};
        CHECK_FALSE(has_ended(child));

        process->kill();
        bool ended{false};
        for (s32 i{0}; i < 250 && !ended; ++i)
        {
            ended = has_ended(child);
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
        }
        CHECK(ended);
    }

    TEST_CASE("wait returns although a child that was left behind keeps writing")
    {
#if PRIMAL_PLATFORM_LINUX
        auto process{platform::Process::start(shell("(while :; do echo x; sleep 0.01; done) & exit 5"))};
#else
        auto process{platform::Process::start(
            {.program = "powershell.exe",
             .arguments = {
                 "-NoProfile",
                 "-NonInteractive",
                 "-Command",
                 "Start-Process cmd.exe -ArgumentList '/d /c for /L %i in (0,0,1) do @echo x' -NoNewWindow; exit 5"}})};
#endif
        REQUIRE(process.has_value());
        const auto start{std::chrono::steady_clock::now()};
        CHECK(process->wait() == 5);
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds{20});
        CHECK_FALSE(process->read_lines().empty());
    }

    TEST_CASE("the environment and the working directory are passed")
    {
        const TempFolder folder{"working folder"};
        platform::ProcessInfo info{
#if PRIMAL_PLATFORM_LINUX
            shell(R"(printf '%s\n' "$PRIMAL_TEST_VALUE"; pwd -P)")
#else
            shell("echo %PRIMAL_TEST_VALUE%& cd")
#endif
        };
        info.working_directory = folder.path;
        info.environment = {{"PRIMAL_TEST_VALUE", "42"}};
        auto process{platform::Process::start(info)};
        REQUIRE(process.has_value());
        CHECK(process->wait() == 0);
        const std::vector<std::string> lines{process->read_lines()};
        REQUIRE(lines.size() == 2);
        CHECK(lines[0] == "42");
        CHECK(std::filesystem::equivalent(std::filesystem::path{lines[1]}, folder.path));
    }

#if PRIMAL_PLATFORM_LINUX
    TEST_CASE("request_close ends a process that handles it")
    {
        auto process{platform::Process::start(shell("trap 'exit 7' TERM; echo ready; while :; do sleep 0.05; done"))};
        REQUIRE(process.has_value());
        std::vector<std::string> lines;
        for (s32 i{0}; i < 500 && lines.empty(); ++i)
        {
            lines = process->read_lines();
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        REQUIRE(lines.size() == 1);
        CHECK(process->request_close());
        CHECK(process->wait() == 7);
    }

    TEST_CASE("request_close is ignored by a process that ignores it")
    {
        auto process{platform::Process::start(shell("trap '' TERM; echo ready; sleep 5"))};
        REQUIRE(process.has_value());
        std::vector<std::string> lines;
        for (s32 i{0}; i < 500 && lines.empty(); ++i)
        {
            lines = process->read_lines();
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        REQUIRE(lines.size() == 1);
        CHECK(process->request_close());
        std::this_thread::sleep_for(std::chrono::milliseconds{300});
        CHECK(process->is_running());
        process->kill();
        CHECK_FALSE(process->is_running());
    }
#endif

    TEST_CASE("request_close on a finished process does nothing")
    {
        auto process{platform::Process::start(shell("exit 0"))};
        REQUIRE(process.has_value());
        process->wait();
        CHECK_FALSE(process->request_close());
    }
}
