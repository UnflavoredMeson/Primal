// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#if PRIMAL_PLATFORM_LINUX
#include "Core/Log.h"
#include "Dialogs.h"
#include "PlatformLinux.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace primal::platform
{

namespace
{

// An open or choose-folder dialog in flight: SDL keeps pointers to the filters until it calls back, possibly on
// another thread; the result waits in finished_dialogs until pump_events() runs the callback on the main thread.
struct DialogRequest
{
    std::vector<std::string> names;
    std::vector<std::string> patterns;
    std::vector<SDL_DialogFileFilter> filters;
    std::string start;
    file_dialog_callback callback;
    files_dialog_callback files_callback; // set instead of callback: several files may be chosen
    std::vector<std::filesystem::path> results;
};

std::mutex dialog_mutex;
std::vector<std::unique_ptr<DialogRequest>> pending_dialogs;  // owned until SDL calls back
std::vector<std::unique_ptr<DialogRequest>> finished_dialogs; // waiting for pump_events()

// SDL's dialog callback: any thread. 'files' is null on an error, empty when cancelled.
auto SDLCALL on_dialog_done(void *const user_data, const char *const *const files, const s32) -> void
{
    const std::scoped_lock lock{dialog_mutex};
    const auto it{std::ranges::find_if(pending_dialogs, [user_data](const auto &r) { return r.get() == user_data; })};
    if (it == pending_dialogs.end())
    {
        return;
    }
    for (const char *const *file{files}; file && *file; ++file)
    {
        // Some SDL versions answer a cancelled dialog with one empty path.
        if (**file != '\0')
        {
            (*it)->results.emplace_back(reinterpret_cast<const char8_t *>(*file));
        }
    }
    if (!files)
    {
        log::warning(log::Category::core, "A file dialog failed: {}", ::SDL_GetError());
    }
    finished_dialogs.push_back(std::move(*it));
    pending_dialogs.erase(it);
}

auto start_dialog(std::unique_ptr<DialogRequest> request, const Window parent, const bool choose_folder) -> void
{
    DialogRequest *const raw{request.get()};
    {
        const std::scoped_lock lock{dialog_mutex};
        pending_dialogs.push_back(std::move(request));
    }
    const char *const start{raw->start.empty() ? nullptr : raw->start.c_str()};
    if (choose_folder)
    {
        ::SDL_ShowOpenFolderDialog(&on_dialog_done, raw, sdl_window_of(parent), start, false);
    }
    else
    {
        ::SDL_ShowOpenFileDialog(
            &on_dialog_done,
            raw,
            sdl_window_of(parent),
            raw->filters.data(),
            static_cast<s32>(raw->filters.size()),
            start,
            static_cast<bool>(raw->files_callback));
    }
}

auto open_request(const std::span<const FileFilter> filters, const std::filesystem::path &start)
    -> std::unique_ptr<DialogRequest>
{
    auto request{std::make_unique<DialogRequest>()};
    request->names.reserve(filters.size());
    request->patterns.reserve(filters.size());
    for (const FileFilter &filter : filters)
    {
        request->names.emplace_back(filter.name ? filter.name : "");
        request->patterns.emplace_back(filter.pattern ? filter.pattern : "*");
    }
    for (size_t i{0}; i < filters.size(); ++i)
    {
        request->filters.push_back({.name = request->names[i].c_str(), .pattern = request->patterns[i].c_str()});
    }
    request->start = start.string();
    return request;
}

}

auto run_finished_dialogs() -> void
{
    std::vector<std::unique_ptr<DialogRequest>> finished;
    {
        const std::scoped_lock lock{dialog_mutex};
        finished.swap(finished_dialogs);
    }
    for (const auto &request : finished)
    {
        if (request->files_callback)
        {
            request->files_callback(std::move(request->results));
        }
        else if (request->callback)
        {
            request->callback(
                request->results.empty() ? std::nullopt : std::optional{std::move(request->results.front())});
        }
    }
}

auto show_open_file_dialog(
    const Window parent,
    const std::span<const FileFilter> filters,
    const std::filesystem::path &start,
    file_dialog_callback callback) -> void
{
    auto request{open_request(filters, start)};
    request->callback = std::move(callback);
    start_dialog(std::move(request), parent, false);
}

auto show_open_files_dialog(
    const Window parent,
    const std::span<const FileFilter> filters,
    const std::filesystem::path &start,
    files_dialog_callback callback) -> void
{
    auto request{open_request(filters, start)};
    // An empty callback still gets the request a files dialog: nothing runs when it's done.
    request->files_callback = callback ? std::move(callback) : [](const std::vector<std::filesystem::path> &) {};
    start_dialog(std::move(request), parent, false);
}

auto show_choose_folder_dialog(const Window parent, const std::filesystem::path &start, file_dialog_callback callback)
    -> void
{
    auto request{std::make_unique<DialogRequest>()};
    request->start = start.string();
    request->callback = std::move(callback);
    start_dialog(std::move(request), parent, true);
}
}

#endif
