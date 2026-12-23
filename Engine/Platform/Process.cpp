// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Process.h"

#include "Common/PlatformDetection.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>

#if PRIMAL_PLATFORM_LINUX
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>

#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace primal::platform
{

namespace
{

// Splits what the reader reads into lines; a line ends at '\n', and a '\r' before it is dropped.
class LineQueue
{
  public:
    auto add(const std::string_view bytes) -> void
    {
        const std::scoped_lock lock{_mutex};
        _partial.append(bytes);
        size_t start{0};
        for (size_t end{_partial.find('\n')}; end != std::string::npos; end = _partial.find('\n', start))
        {
            push(std::string_view{_partial}.substr(start, end - start));
            start = end + 1;
        }
        _partial.erase(0, start);
    }

    // The end of the output: a last line without a line end is a line too.
    auto finish() -> void
    {
        const std::scoped_lock lock{_mutex};
        if (!_partial.empty())
        {
            push(_partial);
            _partial.clear();
        }
    }

    auto take() -> std::vector<std::string>
    {
        const std::scoped_lock lock{_mutex};
        return std::exchange(_lines, {});
    }

  private:
    auto push(std::string_view line) -> void
    {
        if (line.ends_with('\r'))
        {
            line.remove_suffix(1);
        }
        _lines.emplace_back(line);
    }

    std::mutex _mutex;
    std::string _partial;
    std::vector<std::string> _lines;
};

// How long the reader keeps reading after the process ended, while children it left behind still hold the pipe.
constexpr std::chrono::milliseconds drain_time{2000};

}

#if PRIMAL_PLATFORM_LINUX

namespace
{

// The caller's environment, with the given variables replaced or added, as "name=value" entries.
auto environment_entries(const std::vector<std::pair<std::string, std::string>> &changes) -> std::vector<std::string>
{
    std::vector<std::string> environment;
    for (char **variable{environ}; variable != nullptr && *variable != nullptr; ++variable)
    {
        const std::string_view entry{*variable};
        const std::string_view name{entry.substr(0, entry.find('='))};
        if (std::ranges::none_of(changes, [name](const auto &pair) { return pair.first == name; }))
        {
            environment.emplace_back(entry);
        }
    }
    for (const auto &[name, value] : changes)
    {
        environment.push_back(std::string{name}.append("=").append(value));
    }
    return environment;
}

// The strings' characters for exec(), ending with a null pointer.
auto pointers_to(std::vector<std::string> &strings) -> std::vector<char *>
{
    std::vector<char *> pointers;
    pointers.reserve(strings.size() + 1);
    for (std::string &text : strings)
    {
        pointers.push_back(text.data());
    }
    pointers.push_back(nullptr);
    return pointers;
}

// The detached program's side of fork(): only async-signal-safe calls, since the caller may have other threads. A
// failed exec writes its errno to the report pipe.
[[noreturn]] auto exec_detached(
    const s32 report,
    const char *const folder,
    char *const *const arguments,
    char *const *const environment) -> void
{
    const s32 null{::open("/dev/null", O_RDWR)};
    if (null >= 0)
    {
        ::dup2(null, 0);
        ::dup2(null, 1);
        ::dup2(null, 2);
        if (null > 2)
        {
            ::close(null);
        }
    }
    // The caller's other files don't go with it (the report pipe closes on exec anyway).
    ::close_range(3, ~0U, CLOSE_RANGE_CLOEXEC);
    sigset_t signals{};
    sigemptyset(&signals);
    ::sigprocmask(SIG_SETMASK, &signals, nullptr);
    for (const s32 number : {SIGPIPE, SIGINT, SIGTERM})
    {
        ::signal(number, SIG_DFL);
    }
    s32 error{0};
    if (*folder != '\0' && ::chdir(folder) != 0)
    {
        error = errno;
    }
    else
    {
        ::execvpe(arguments[0], arguments, environment);
        error = errno;
    }
    while (::write(report, &error, sizeof(error)) < 0 && errno == EINTR)
    {
    }
    ::_exit(127);
}

}

struct Process::State
{
    pid_t pid{-1};
    s32 output{-1};
    bool is_group_ours{true};
    std::optional<s32> exit_code;
    LineQueue lines;
    std::atomic<bool> ended{false};
    std::thread reader;

    ~State()
    {
        if (reader.joinable())
        {
            reader.join();
        }
        if (output >= 0)
        {
            ::close(output);
        }
        if (is_group_ours)
        {
            while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR)
            {
            }
        }
    }

    auto read() -> void
    {
        std::array<char, 4096> buffer{};
        std::chrono::steady_clock::time_point drain_end{};
        while (true)
        {
            // Checked on every turn: a child that keeps writing must not keep the reader here.
            if (ended.load())
            {
                const auto now{std::chrono::steady_clock::now()};
                if (drain_end == std::chrono::steady_clock::time_point{})
                {
                    drain_end = now + drain_time;
                }
                else if (now >= drain_end)
                {
                    break;
                }
            }
            pollfd ready{.fd = output, .events = POLLIN, .revents = 0};
            const s32 count{::poll(&ready, 1, 50)};
            if (count < 0 && errno == EINTR)
            {
                continue;
            }
            if (count > 0)
            {
                const ssize_t size{::read(output, buffer.data(), buffer.size())};
                if (size < 0 && errno == EINTR)
                {
                    continue;
                }
                if (size <= 0)
                {
                    break;
                }
                lines.add(std::string_view{buffer.data(), static_cast<size_t>(size)});
                continue;
            }
            if (count < 0)
            {
                break;
            }
        }
        lines.finish();
    }

    // Whether the process has ended; keeps its exit code. It stays a zombie until the destructor: that keeps its id,
    // and so its process group's, from going to another program while kill() may still signal the group.
    auto has_ended(const bool block) -> bool
    {
        if (exit_code)
        {
            return true;
        }
        siginfo_t info{};
        s32 result{0};
        do
        {
            result = ::waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT | (block ? 0 : WNOHANG));
        } while (result < 0 && errno == EINTR);
        if (result == 0 && info.si_pid == 0)
        {
            return false;
        }
        if (result < 0)
        {
            // Somebody else reaped it (or the caller ignores SIGCHLD): the id isn't ours anymore.
            is_group_ours = false;
            exit_code = -1;
        }
        else
        {
            exit_code = info.si_code == CLD_EXITED ? info.si_status : 128 + info.si_status;
        }
        ended.store(true);
        return true;
    }

    auto signal_group(const s32 number) const -> void
    {
        if (is_group_ours)
        {
            ::kill(-pid, number);
        }
    }

    auto finish_reading() -> void
    {
        if (reader.joinable())
        {
            reader.join();
        }
    }
};

auto Process::start(const ProcessInfo &info) -> std::expected<Process, ProcessError>
{
    std::array<s32, 2> pipe{-1, -1};
    if (::pipe2(pipe.data(), O_CLOEXEC) != 0)
    {
        return std::unexpected{ProcessError::failed_to_start};
    }

    std::vector<std::string> environment{environment_entries(info.environment)};
    std::vector<char *> environment_pointers{pointers_to(environment)};

    std::string program{info.program.string()};
    std::vector<std::string> arguments{info.arguments};
    std::vector<char *> argument_pointers{program.data()};
    for (std::string &argument : arguments)
    {
        argument_pointers.push_back(argument.data());
    }
    argument_pointers.push_back(nullptr);

    posix_spawn_file_actions_t actions{};
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    ::posix_spawn_file_actions_adddup2(&actions, pipe[1], 1);
    ::posix_spawn_file_actions_adddup2(&actions, pipe[1], 2);
    const std::string folder{info.working_directory.string()};
    if (!folder.empty())
    {
        ::posix_spawn_file_actions_addchdir_np(&actions, folder.c_str());
    }

    posix_spawnattr_t attributes{};
    ::posix_spawnattr_init(&attributes);
    // A process group of its own, so kill() reaches its children; default signals and no blocked ones.
    ::posix_spawnattr_setpgroup(&attributes, 0);
    sigset_t signals{};
    sigemptyset(&signals);
    ::posix_spawnattr_setsigmask(&attributes, &signals);
    sigset_t defaults{};
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGPIPE);
    sigaddset(&defaults, SIGINT);
    sigaddset(&defaults, SIGTERM);
    ::posix_spawnattr_setsigdefault(&attributes, &defaults);
    ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);

    pid_t pid{-1};
    const s32 result{::posix_spawnp(
        &pid, program.c_str(), &actions, &attributes, argument_pointers.data(), environment_pointers.data())};
    ::posix_spawnattr_destroy(&attributes);
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(pipe[1]);
    if (result != 0)
    {
        ::close(pipe[0]);
        return std::unexpected{result == ENOENT ? ProcessError::not_found : ProcessError::failed_to_start};
    }

    auto state{std::make_unique<State>()};
    state->pid = pid;
    state->output = pipe[0];
    state->reader = std::thread{[raw = state.get()] { raw->read(); }};
    return Process{std::move(state)};
}

auto start_detached(const ProcessInfo &info) -> std::expected<void, ProcessError>
{
    // Everything exec needs is made before fork().
    std::vector<std::string> environment{environment_entries(info.environment)};
    const std::vector<char *> environment_pointers{pointers_to(environment)};
    std::vector<std::string> arguments{info.program.string()};
    arguments.insert(arguments.end(), info.arguments.begin(), info.arguments.end());
    const std::vector<char *> argument_pointers{pointers_to(arguments)};
    const std::string folder{info.working_directory.string()};

    std::array<s32, 2> report{-1, -1};
    if (::pipe2(report.data(), O_CLOEXEC) != 0)
    {
        return std::unexpected{ProcessError::failed_to_start};
    }
    // The child starts a session and forks the program, then ends at once: the program is nobody's child, so it
    // never becomes a zombie of the caller and lives on when the caller ends.
    const pid_t child{::fork()};
    if (child < 0)
    {
        ::close(report[0]);
        ::close(report[1]);
        return std::unexpected{ProcessError::failed_to_start};
    }
    if (child == 0)
    {
        ::close(report[0]);
        ::setsid();
        const pid_t program{::fork()};
        if (program != 0)
        {
            ::_exit(program < 0 ? 1 : 0);
        }
        exec_detached(report[1], folder.c_str(), argument_pointers.data(), environment_pointers.data());
    }
    ::close(report[1]);
    s32 status{0};
    while (::waitpid(child, &status, 0) < 0 && errno == EINTR)
    {
    }
    // Ends when the program's exec closes the pipe, or with the errno of a failed one.
    s32 error{0};
    ssize_t size{0};
    do
    {
        size = ::read(report[0], &error, sizeof(error));
    } while (size < 0 && errno == EINTR);
    ::close(report[0]);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    {
        return std::unexpected{ProcessError::failed_to_start};
    }
    if (size == sizeof(error))
    {
        return std::unexpected{error == ENOENT ? ProcessError::not_found : ProcessError::failed_to_start};
    }
    return {};
}

auto Process::is_running() -> bool
{
    return !_state->has_ended(false);
}

auto Process::wait() -> s32
{
    _state->has_ended(true);
    _state->finish_reading();
    return _state->exit_code.value_or(-1);
}

auto Process::kill() -> void
{
    if (!_state->has_ended(false))
    {
        _state->signal_group(SIGTERM);
        const auto deadline{std::chrono::steady_clock::now() + std::chrono::seconds{2}};
        while (!_state->has_ended(false) && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
    }
    // Children that outlived the group's leader, or a leader that ignored SIGTERM.
    _state->signal_group(SIGKILL);
    wait();
}

auto Process::request_close() -> bool
{
    return !_state->has_ended(false) && ::kill(_state->pid, SIGTERM) == 0;
}

auto Process::id() const -> u32
{
    return static_cast<u32>(_state->pid);
}

#else

namespace
{

auto to_wide(const std::string_view utf8) -> std::wstring
{
    if (utf8.empty())
    {
        return {};
    }
    const s32 length{::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<s32>(utf8.size()), nullptr, 0)};
    std::wstring wide(static_cast<size_t>(length), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<s32>(utf8.size()), wide.data(), length);
    return wide;
}

// One argument quoted so CommandLineToArgvW (and the C runtime) gives it back as it is.
auto quote_argument(const std::wstring &argument) -> std::wstring
{
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
    {
        return argument;
    }
    std::wstring quoted{L"\""};
    size_t backslashes{0};
    for (const wchar_t character : argument)
    {
        if (character == L'\\')
        {
            ++backslashes;
            continue;
        }
        if (character == L'"')
        {
            quoted.append(backslashes * 2 + 1, L'\\');
        }
        else
        {
            quoted.append(backslashes, L'\\');
        }
        backslashes = 0;
        quoted.push_back(character);
    }
    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

// The program and its arguments as CreateProcessW's command line.
auto command_line(const std::filesystem::path &program, const ProcessInfo &info) -> std::wstring
{
    std::wstring line{quote_argument(program.wstring())};
    for (const std::string &argument : info.arguments)
    {
        line.push_back(L' ');
        line.append(info.verbatim_arguments ? to_wide(argument) : quote_argument(to_wide(argument)));
    }
    return line;
}

// The program's full path: as given when it has a folder, else found on PATH; empty when it isn't there.
auto find_program(const std::filesystem::path &program) -> std::filesystem::path
{
    std::error_code error;
    if (program.has_parent_path())
    {
        return std::filesystem::is_regular_file(program, error) ? program : std::filesystem::path{};
    }
    const std::wstring name{program.wstring()};
    std::wstring found(MAX_PATH, L'\0');
    while (true)
    {
        const DWORD length{
            ::SearchPathW(nullptr, name.c_str(), L".exe", static_cast<DWORD>(found.size()), found.data(), nullptr)};
        if (length == 0)
        {
            return {};
        }
        if (length < found.size())
        {
            found.resize(length);
            return std::filesystem::path{found};
        }
        found.resize(length);
    }
}

auto same_name(const std::wstring_view a, const std::wstring_view b) -> bool
{
    return ::CompareStringOrdinal(a.data(), static_cast<s32>(a.size()), b.data(), static_cast<s32>(b.size()), TRUE) ==
           CSTR_EQUAL;
}

// The caller's environment block with the given variables replaced or added.
auto environment_block(const std::vector<std::pair<std::string, std::string>> &changes) -> std::wstring
{
    std::vector<std::pair<std::wstring, std::wstring>> added;
    added.reserve(changes.size());
    for (const auto &[name, value] : changes)
    {
        added.emplace_back(to_wide(name), to_wide(value));
    }
    std::wstring block;
    wchar_t *const strings{::GetEnvironmentStringsW()};
    for (const wchar_t *entry{strings}; entry != nullptr && *entry != L'\0'; entry += std::wcslen(entry) + 1)
    {
        const std::wstring_view text{entry};
        // Entries such as "=C:=C:\folder" start with '='.
        const size_t equals{text.find(L'=', 1)};
        const std::wstring_view name{text.substr(0, equals)};
        if (std::ranges::none_of(added, [name](const auto &pair) { return same_name(pair.first, name); }))
        {
            block.append(text);
            block.push_back(L'\0');
        }
    }
    ::FreeEnvironmentStringsW(strings);
    for (const auto &[name, value] : added)
    {
        block.append(name).append(L"=").append(value);
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

}

struct Process::State
{
    HANDLE process{nullptr};
    HANDLE job{nullptr};
    HANDLE output{nullptr};
    DWORD pid{0};
    std::optional<s32> exit_code;
    LineQueue lines;
    std::thread reader;
    std::mutex reader_mutex;
    std::condition_variable reader_done_signal;
    std::atomic<bool> stop_reading{false}; // for a child that keeps writing: no read of its output ever waits
    bool reader_done{false};

    ~State()
    {
        finish_reading();
        for (const HANDLE handle : {process, job, output})
        {
            if (handle != nullptr)
            {
                ::CloseHandle(handle);
            }
        }
    }

    auto read() -> void
    {
        std::array<char, 4096> buffer{};
        DWORD size{0};
        while (!stop_reading.load() &&
               ::ReadFile(output, buffer.data(), static_cast<DWORD>(buffer.size()), &size, nullptr) && size > 0)
        {
            lines.add(std::string_view{buffer.data(), size});
        }
        lines.finish();
        const std::scoped_lock lock{reader_mutex};
        reader_done = true;
        reader_done_signal.notify_all();
    }

    auto has_ended(const bool block) -> bool
    {
        if (exit_code)
        {
            return true;
        }
        if (::WaitForSingleObject(process, block ? INFINITE : 0) != WAIT_OBJECT_0)
        {
            return false;
        }
        DWORD code{0};
        exit_code = ::GetExitCodeProcess(process, &code) ? static_cast<s32>(code) : -1;
        return true;
    }

    // Waits for the reader; children the process left behind may still hold the pipe, so it is cancelled after a
    // while.
    auto finish_reading() -> void
    {
        if (!reader.joinable())
        {
            return;
        }
        {
            std::unique_lock lock{reader_mutex};
            if (!reader_done_signal.wait_for(lock, drain_time, [this] { return reader_done; }))
            {
                stop_reading.store(true);
                // Again and again: the reader may be between its check and its read.
                do
                {
                    ::CancelSynchronousIo(reader.native_handle());
                } while (
                    !reader_done_signal.wait_for(lock, std::chrono::milliseconds{20}, [this] { return reader_done; }));
            }
        }
        reader.join();
    }
};

auto Process::start(const ProcessInfo &info) -> std::expected<Process, ProcessError>
{
    const std::filesystem::path program{find_program(info.program)};
    if (program.empty())
    {
        return std::unexpected{ProcessError::not_found};
    }
    std::wstring command{command_line(program, info)};
    std::wstring environment{environment_block(info.environment)};
    const std::wstring folder{info.working_directory.wstring()};

    SECURITY_ATTRIBUTES inheritable{
        .nLength = sizeof(SECURITY_ATTRIBUTES), .lpSecurityDescriptor = nullptr, .bInheritHandle = TRUE};
    HANDLE read_end{nullptr};
    HANDLE write_end{nullptr};
    if (!::CreatePipe(&read_end, &write_end, &inheritable, 0))
    {
        return std::unexpected{ProcessError::failed_to_start};
    }
    ::SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    const HANDLE input{::CreateFileW(
        L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING, 0, nullptr)};

    // Only the pipe and NUL are inherited, also when another thread starts a process at the same time.
    std::array<HANDLE, 2> inherited{write_end, input};
    SIZE_T list_size{0};
    ::InitializeProcThreadAttributeList(nullptr, 1, 0, &list_size);
    std::vector<std::byte> list_memory(list_size);
    auto *const attributes{reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(list_memory.data())};
    ::InitializeProcThreadAttributeList(attributes, 1, 0, &list_size);
    ::UpdateProcThreadAttribute(
        attributes,
        0,
        PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        inherited.data(),
        sizeof(HANDLE) * inherited.size(),
        nullptr,
        nullptr);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input;
    startup.StartupInfo.hStdOutput = write_end;
    startup.StartupInfo.hStdError = write_end;
    startup.lpAttributeList = attributes;

    PROCESS_INFORMATION created{};
    const BOOL started{::CreateProcessW(
        program.wstring().c_str(),
        command.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
        environment.data(),
        folder.empty() ? nullptr : folder.c_str(),
        &startup.StartupInfo,
        &created)};
    const DWORD start_error{::GetLastError()};
    ::DeleteProcThreadAttributeList(attributes);
    ::CloseHandle(write_end);
    if (input != INVALID_HANDLE_VALUE)
    {
        ::CloseHandle(input);
    }
    if (!started)
    {
        ::CloseHandle(read_end);
        return std::unexpected{
            start_error == ERROR_FILE_NOT_FOUND || start_error == ERROR_PATH_NOT_FOUND ? ProcessError::not_found
                                                                                       : ProcessError::failed_to_start};
    }

    // The job takes the process's children with it: kill() ends the job, and closing it ends what is left.
    HANDLE job{::CreateJobObjectW(nullptr, nullptr)};
    if (job != nullptr)
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        ::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        if (!::AssignProcessToJobObject(job, created.hProcess))
        {
            // Without it kill() ends the process alone, instead of an empty job.
            ::CloseHandle(job);
            job = nullptr;
        }
    }
    ::ResumeThread(created.hThread);
    ::CloseHandle(created.hThread);

    auto state{std::make_unique<State>()};
    state->process = created.hProcess;
    state->job = job;
    state->output = read_end;
    state->pid = created.dwProcessId;
    state->reader = std::thread{[raw = state.get()] { raw->read(); }};
    return Process{std::move(state)};
}

auto start_detached(const ProcessInfo &info) -> std::expected<void, ProcessError>
{
    const std::filesystem::path program{find_program(info.program)};
    if (program.empty())
    {
        return std::unexpected{ProcessError::not_found};
    }
    const std::wstring command{command_line(program, info)};
    std::wstring environment{environment_block(info.environment)};
    const std::wstring folder{info.working_directory.wstring()};

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION created{};
    // A console program gets a hidden console of its own: with none at all (DETACHED_PROCESS), PowerShell never runs
    // its script. It leaves the caller's job, so a job that kills its processes when it closes (a debugger's, a test
    // runner's) doesn't end it with the caller; a job that forbids leaving refuses with ERROR_ACCESS_DENIED, and then
    // it starts inside the job.
    const std::wstring program_text{program.wstring()};
    const auto create{[&](const DWORD extra_flags)
                      {
                          // CreateProcessW may write into the command line: each attempt gets its own copy.
                          std::wstring line{command};
                          return ::CreateProcessW(
                              program_text.c_str(),
                              line.data(),
                              nullptr,
                              nullptr,
                              FALSE,
                              CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT | extra_flags,
                              environment.data(),
                              folder.empty() ? nullptr : folder.c_str(),
                              &startup,
                              &created);
                      }};
    BOOL started{create(CREATE_BREAKAWAY_FROM_JOB)};
    if (!started && ::GetLastError() == ERROR_ACCESS_DENIED)
    {
        started = create(0);
    }
    if (!started)
    {
        const DWORD start_error{::GetLastError()};
        return std::unexpected{
            start_error == ERROR_FILE_NOT_FOUND || start_error == ERROR_PATH_NOT_FOUND ? ProcessError::not_found
                                                                                       : ProcessError::failed_to_start};
    }
    ::CloseHandle(created.hThread);
    ::CloseHandle(created.hProcess);
    return {};
}

auto Process::is_running() -> bool
{
    return !_state->has_ended(false);
}

auto Process::wait() -> s32
{
    _state->has_ended(true);
    _state->finish_reading();
    return _state->exit_code.value_or(-1);
}

auto Process::kill() -> void
{
    if (_state->job != nullptr)
    {
        // Also when the process has ended: its children are still in the job.
        ::TerminateJobObject(_state->job, 1);
    }
    else if (!_state->has_ended(false))
    {
        ::TerminateProcess(_state->process, 1);
    }
    wait();
}

namespace
{

struct CloseRequest
{
    DWORD pid{0};
    bool sent{false};
};

// NOLINTNEXTLINE(modernize-use-trailing-return-type): calling convention
BOOL CALLBACK post_close(const HWND window, const LPARAM parameter)
{
    auto *const request{reinterpret_cast<CloseRequest *>(parameter)};
    DWORD pid{0};
    ::GetWindowThreadProcessId(window, &pid);
    if (pid == request->pid && ::IsWindowVisible(window) && ::PostMessageW(window, WM_CLOSE, 0, 0))
    {
        request->sent = true;
    }
    return TRUE;
}

}

auto Process::request_close() -> bool
{
    if (_state->has_ended(false))
    {
        return false;
    }
    CloseRequest request{.pid = _state->pid};
    ::EnumWindows(&post_close, reinterpret_cast<LPARAM>(&request));
    return request.sent;
}

auto Process::id() const -> u32
{
    return static_cast<u32>(_state->pid);
}

#endif

Process::Process(std::unique_ptr<State> state)
    : _state{std::move(state)}
{
}

Process::Process(Process &&other) noexcept = default;

auto Process::operator=(Process &&other) noexcept -> Process &
{
    if (this != &other)
    {
        if (_state)
        {
            kill();
        }
        _state = std::move(other._state);
    }
    return *this;
}

Process::~Process()
{
    if (_state)
    {
        kill();
    }
}

auto Process::read_lines() -> std::vector<std::string>
{
    return _state->lines.take();
}

}
