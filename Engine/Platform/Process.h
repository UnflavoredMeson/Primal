// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/CommonDefinitions.h"
#include "Common/PrimitiveTypes.h"

#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace primal::platform
{

// What to run. Strings are UTF-8.
struct ProcessInfo
{
    // Looked up on PATH when it has no folder (Windows: with .exe when it has no extension).
    std::filesystem::path program;
    // Passed as separate arguments (on Windows quoted so the program's CommandLineToArgvW sees them as they are).
    std::vector<std::string> arguments;
    // Empty: the caller's.
    std::filesystem::path working_directory;
    // Added to the caller's environment, or replacing a variable of the same name.
    std::vector<std::pair<std::string, std::string>> environment;
    // Windows: the arguments are joined with spaces as they are, for cmd.exe's own quoting rules. Ignored on Linux.
    bool verbatim_arguments{false};
};

enum class ProcessError : u8
{
    not_found,
    failed_to_start,
};

// Starts a program that outlives the caller and is never waited for or killed. No pipes: on Linux its input and output
// are the null device and it runs in a session of its own; on Windows it runs in a process group of its own, outside
// the caller's job when the job allows that, and a console program gets a hidden console of its own (a GUI program has
// none).
[[nodiscard]] PRIMAL_API auto start_detached(const ProcessInfo &info) -> std::expected<void, ProcessError>;

// A child process whose stdout and stderr go into one pipe that a thread reads into lines. Move-only; the destructor
// does what kill() does.
class Process
{
  public:
    [[nodiscard]] PRIMAL_API static auto start(const ProcessInfo &info) -> std::expected<Process, ProcessError>;

    PRIMAL_API Process(Process &&other) noexcept;
    PRIMAL_API auto operator=(Process &&other) noexcept -> Process &;
    Process(const Process &) = delete;
    auto operator=(const Process &) -> Process & = delete;
    PRIMAL_API ~Process();

    // The complete lines written so far to stdout and stderr (merged, in order), without line ends. Never blocks.
    [[nodiscard]] PRIMAL_API auto read_lines() -> std::vector<std::string>;
    [[nodiscard]] PRIMAL_API auto is_running() -> bool;
    // Waits for the end and returns the exit code (on Linux, a signal is 128 + its number). The output that is left
    // stays readable. Children the process left behind keep running, but what they still write is read for two more
    // seconds at most.
    PRIMAL_API auto wait() -> s32;
    // Ends the process and its children (Linux: its process group; Windows: its job object), then waits for it. Also
    // ends the children of a process that has ended already.
    PRIMAL_API auto kill() -> void;
    // Asks the process to quit: SIGTERM on Linux, WM_CLOSE to each of its top-level windows on Windows. Doesn't wait.
    // False when nothing could be sent (it has ended; on Windows, it has no window yet).
    PRIMAL_API auto request_close() -> bool;
    // The operating system's id of the process.
    [[nodiscard]] PRIMAL_API auto id() const -> u32;

    struct State;

  private:
    explicit Process(std::unique_ptr<State> state);
    std::unique_ptr<State> _state;
};

}
