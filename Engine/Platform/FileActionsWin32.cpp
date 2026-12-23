// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#if PRIMAL_PLATFORM_WINDOWS
#include "FileActions.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <ShObjIdl.h>
#include <ShlObj.h>
#include <Windows.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <string>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace primal::platform
{

namespace
{

auto known_folder(const KNOWNFOLDERID &id) -> std::filesystem::path
{
    PWSTR path{nullptr};
    std::filesystem::path result{};
    if (SUCCEEDED(::SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &path)))
    {
        result = path;
    }
    ::CoTaskMemFree(path);
    return result;
}

}

auto documents_folder() -> std::filesystem::path
{
    return known_folder(FOLDERID_Documents);
}

auto user_config_folder() -> std::filesystem::path
{
    return known_folder(FOLDERID_RoamingAppData);
}

auto set_hidden(const std::filesystem::path &path) -> void
{
    const DWORD attributes{::GetFileAttributesW(path.c_str())};
    if (attributes != INVALID_FILE_ATTRIBUTES)
    {
        ::SetFileAttributesW(path.c_str(), attributes | FILE_ATTRIBUTE_HIDDEN);
    }
}

namespace
{

// Watches a Recycle Bin delete: an item the Recycle Bin can't take (too large, or a drive without one) would be
// deleted for good, so the operation is stopped before it.
class RecycleOnlySink final : public IFileOperationProgressSink
{
  public:
    auto STDMETHODCALLTYPE QueryInterface(REFIID id, void **object) -> HRESULT override
    {
        if (object == nullptr)
        {
            return E_POINTER;
        }
        if (id == __uuidof(IUnknown) || id == __uuidof(IFileOperationProgressSink))
        {
            *object = static_cast<IFileOperationProgressSink *>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    auto STDMETHODCALLTYPE AddRef() -> ULONG override
    {
        return ++_references;
    }
    auto STDMETHODCALLTYPE Release() -> ULONG override
    {
        // Lives on the caller's stack, which outlives the operation.
        return --_references;
    }
    auto STDMETHODCALLTYPE PreDeleteItem(const DWORD flags, IShellItem *) -> HRESULT override
    {
        if ((flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) == 0)
        {
            _refused = true;
            return E_ABORT;
        }
        return S_OK;
    }
    auto STDMETHODCALLTYPE StartOperations() -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE FinishOperations(HRESULT) -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem *, LPCWSTR) -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem *, LPCWSTR, HRESULT, IShellItem *) -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem *, IShellItem *, LPCWSTR) -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem *, IShellItem *, LPCWSTR, HRESULT, IShellItem *)
        -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem *, IShellItem *, LPCWSTR) -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem *, IShellItem *, LPCWSTR, HRESULT, IShellItem *)
        -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem *, HRESULT, IShellItem *) -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem *, LPCWSTR) -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem *, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem *)
        -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE UpdateProgress(UINT, UINT) -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE ResetTimer() -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE PauseTimer() -> HRESULT override
    {
        return S_OK;
    }
    auto STDMETHODCALLTYPE ResumeTimer() -> HRESULT override
    {
        return S_OK;
    }

    [[nodiscard]] auto refused() const -> bool
    {
        return _refused;
    }

  private:
    ULONG _references{1};
    bool _refused{false};
};

auto recycle(const std::filesystem::path &item) -> std::expected<void, TrashError>
{
    Microsoft::WRL::ComPtr<IFileOperation> operation;
    if (FAILED(::CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&operation))))
    {
        return std::unexpected{TrashError::failed};
    }
    // No shell UI at all: no confirmation, no error dialog, no "delete permanently?" question.
    if (FAILED(operation->SetOperationFlags(
            FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT | FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE)))
    {
        return std::unexpected{TrashError::failed};
    }
    Microsoft::WRL::ComPtr<IShellItem> shell_item;
    if (FAILED(::SHCreateItemFromParsingName(item.c_str(), nullptr, IID_PPV_ARGS(&shell_item))))
    {
        return std::unexpected{TrashError::failed};
    }
    RecycleOnlySink sink;
    if (FAILED(operation->DeleteItem(shell_item.Get(), &sink)))
    {
        return std::unexpected{TrashError::failed};
    }
    const HRESULT performed{operation->PerformOperations()};
    BOOL aborted{FALSE};
    operation->GetAnyOperationsAborted(&aborted);
    if (sink.refused())
    {
        return std::unexpected{TrashError::too_large};
    }
    if (FAILED(performed) || aborted)
    {
        return std::unexpected{TrashError::failed};
    }
    return {};
}

}

auto move_to_trash(const std::filesystem::path &path) -> std::expected<void, TrashError>
{
    std::error_code error;
    std::filesystem::path item{std::filesystem::absolute(path, error).lexically_normal()};
    if (!item.has_filename())
    {
        item = item.parent_path(); // a folder written with a '\\' at the end
    }
    if (error || !item.has_filename() || ::GetFileAttributesW(item.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        return std::unexpected{TrashError::not_found};
    }
    const HRESULT com{::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)};
    const std::expected<void, TrashError> result{recycle(item)};
    if (SUCCEEDED(com))
    {
        ::CoUninitialize();
    }
    return result;
}

auto show_in_file_manager(const std::filesystem::path &path) -> std::expected<void, ProcessError>
{
    std::error_code error;
    const std::filesystem::path item{std::filesystem::absolute(path, error).lexically_normal()};
    if (error || !std::filesystem::exists(item, error))
    {
        return std::unexpected{ProcessError::not_found};
    }
    // Explorer has quoting rules of its own: only the path is quoted, not the whole argument.
    const std::u8string text{item.u8string()};
    return start_detached(
        {.program = "explorer.exe",
         .arguments = {"/select,\"" + std::string{text.begin(), text.end()} + "\""},
         .verbatim_arguments = true});
}
}

#endif
