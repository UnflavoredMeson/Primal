// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#if PRIMAL_PLATFORM_WINDOWS
#include "Core/Log.h"
#include "Dialogs.h"
#include "PlatformTypes.h"

#include <ShObjIdl.h>
#include <wrl/client.h>

#include <algorithm>
#include <string>
#include <utility>

#pragma comment(lib, "ole32.lib")

namespace primal::platform
{

namespace
{

auto to_wide(const char *const utf8) -> std::wstring
{
    return std::filesystem::path{reinterpret_cast<const char8_t *>(utf8)}.wstring();
}

// The file system path of a shell item, or nothing.
auto path_of(IShellItem *const item) -> std::optional<std::filesystem::path>
{
    std::optional<std::filesystem::path> result{};
    PWSTR path{nullptr};
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
    {
        result = std::filesystem::path{path};
    }
    ::CoTaskMemFree(path);
    return result;
}

enum class DialogKind : u8
{
    open_file,
    open_files,
    choose_folder,
};

// Runs a modal IFileOpenDialog and returns its choices (empty: cancelled). COM is started here when the thread hasn't
// started it.
auto run_file_dialog(
    const Window parent,
    const std::span<const FileFilter> filters,
    const std::filesystem::path &start,
    const DialogKind kind) -> std::vector<std::filesystem::path>
{
    const HRESULT com{::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)};
    std::vector<std::filesystem::path> result{};
    {
        Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
        if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        {
            log::warning(log::Category::core, "The file dialog couldn't be created.");
        }
        else
        {
            if (kind != DialogKind::open_file)
            {
                FILEOPENDIALOGOPTIONS options{};
                dialog->GetOptions(&options);
                dialog->SetOptions(
                    options |
                    (kind == DialogKind::choose_folder ? FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM : FOS_ALLOWMULTISELECT));
            }
            std::vector<std::wstring> names;
            std::vector<std::wstring> patterns;
            std::vector<COMDLG_FILTERSPEC> specs;
            for (const FileFilter &filter : filters)
            {
                names.push_back(to_wide(filter.name ? filter.name : ""));
                std::wstring pattern{};
                const std::wstring extensions{to_wide(filter.pattern ? filter.pattern : "*")};
                size_t begin{0};
                while (begin <= extensions.size())
                {
                    const size_t end{(std::min)(extensions.find(L';', begin), extensions.size())};
                    if (!pattern.empty())
                    {
                        pattern += L';';
                    }
                    pattern += L"*." + extensions.substr(begin, end - begin);
                    begin = end + 1;
                }
                patterns.push_back(std::move(pattern));
            }
            for (size_t i{0}; i < names.size(); ++i)
            {
                specs.push_back({.pszName = names[i].c_str(), .pszSpec = patterns[i].c_str()});
            }
            if (!specs.empty())
            {
                dialog->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
            }
            if (!start.empty())
            {
                Microsoft::WRL::ComPtr<IShellItem> folder;
                if (SUCCEEDED(::SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&folder))))
                {
                    dialog->SetFolder(folder.Get());
                }
            }
            const HWND owner{parent.is_valid() ? reinterpret_cast<HWND>(parent.handle()->window) : nullptr};
            if (SUCCEEDED(dialog->Show(owner)))
            {
                Microsoft::WRL::ComPtr<IShellItemArray> items;
                DWORD count{0};
                if (SUCCEEDED(dialog->GetResults(&items)) && SUCCEEDED(items->GetCount(&count)))
                {
                    for (DWORD i{0}; i < count; ++i)
                    {
                        Microsoft::WRL::ComPtr<IShellItem> item;
                        if (SUCCEEDED(items->GetItemAt(i, &item)))
                        {
                            if (std::optional<std::filesystem::path> path{path_of(item.Get())})
                            {
                                result.push_back(std::move(*path));
                            }
                        }
                    }
                }
            }
        }
    }
    if (SUCCEEDED(com))
    {
        ::CoUninitialize();
    }
    return result;
}

}

auto show_open_file_dialog(
    const Window parent,
    const std::span<const FileFilter> filters,
    const std::filesystem::path &start,
    file_dialog_callback callback) -> void
{
    std::vector<std::filesystem::path> result{run_file_dialog(parent, filters, start, DialogKind::open_file)};
    if (const file_dialog_callback run{std::move(callback)})
    {
        run(result.empty() ? std::nullopt : std::optional{std::move(result.front())});
    }
}

auto show_open_files_dialog(
    const Window parent,
    const std::span<const FileFilter> filters,
    const std::filesystem::path &start,
    files_dialog_callback callback) -> void
{
    std::vector<std::filesystem::path> result{run_file_dialog(parent, filters, start, DialogKind::open_files)};
    if (const files_dialog_callback run{std::move(callback)})
    {
        run(std::move(result));
    }
}

auto show_choose_folder_dialog(const Window parent, const std::filesystem::path &start, file_dialog_callback callback)
    -> void
{
    std::vector<std::filesystem::path> result{run_file_dialog(parent, {}, start, DialogKind::choose_folder)};
    if (const file_dialog_callback run{std::move(callback)})
    {
        run(result.empty() ? std::nullopt : std::optional{std::move(result.front())});
    }
}
}

#endif
