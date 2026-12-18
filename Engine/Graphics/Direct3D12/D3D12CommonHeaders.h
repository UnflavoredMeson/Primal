// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "Core/Log.h"
#include "Graphics/FramesInFlight.h"
#include "Graphics/Renderer.h"
#include "Platform/Window.h"
#include "Utilities/FreeList.h"
#include "Utilities/Math.h"
#include "Utilities/Utilities.h"

// Skip definition of min/max macros in windows.h
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl.h>

#include <array>
#include <cwchar>

#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3d12.lib")

namespace primal::graphics::d3d12
{
using id3d12_device = ID3D12Device8;
using id3d12_graphics_command_list = ID3D12GraphicsCommandList6;
}

// Assert that COM call to D3D API succeeded
#ifdef _DEBUG
#ifndef DXCall
#define DXCall(x)                                                                                                      \
    if (FAILED(x))                                                                                                     \
    {                                                                                                                  \
        primal::log::error(primal::log::Category::d3d12, "D3D12 call failed: {}", #x);                                 \
        __debugbreak();                                                                                                \
    }
#endif
#else
#ifndef DXCall
#define DXCall(x) x
#endif
#endif

#ifdef _DEBUG
namespace primal::graphics::d3d12::detail
{
// Logs the name of a new object.
inline auto log_object_created(const wchar_t *const name) -> void
{
    std::array<char, 256> utf8{};
    ::WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8.data(), static_cast<int>(utf8.size() - 1), nullptr, nullptr);
    log::debug(log::Category::d3d12, "Object created: {}", utf8.data());
}
}
#endif

namespace primal::graphics::d3d12::d3dx
{
// Names a D3D12 object for the debug layer, PIX and RenderDoc; a Debug build logs it too.
inline auto set_name(ID3D12Object *const object, const wchar_t *const name) -> void
{
    if (!object)
    {
        return;
    }
    object->SetName(name);
#ifdef _DEBUG
    detail::log_object_created(name);
#endif
}

// The same with the index in the name: "name[index]".
inline auto set_name(ID3D12Object *const object, const wchar_t *const name, const u64 index) -> void
{
    if (!object)
    {
        return;
    }
    wchar_t full_name[128];
    if (::swprintf_s(full_name, L"%s[%llu]", name, index) > 0)
    {
        set_name(object, full_name);
    }
}

// Labels the commands recorded while it lives (a pass, for PIX and RenderDoc).
class ScopedMarker
{
  public:
    ScopedMarker(ID3D12GraphicsCommandList *const cmd_list, const wchar_t *const name)
        : _cmd_list{cmd_list}
    {
        // Metadata 0: a UTF-16 string with its terminator (PIX's WINPIX_EVENT_UNICODE_VERSION).
        _cmd_list->BeginEvent(0, name, static_cast<UINT>((std::wcslen(name) + 1) * sizeof(wchar_t)));
    }
    ~ScopedMarker()
    {
        _cmd_list->EndEvent();
    }
    DISABLE_COPY_AND_MOVE(ScopedMarker);

  private:
    ID3D12GraphicsCommandList *_cmd_list;
};
}
