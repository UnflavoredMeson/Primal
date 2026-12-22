// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12Surface.h"

#include "D3D12Core.h"
#include "D3D12LightCulling.h"
#include "Platform/PlatformTypes.h"

#include <algorithm>

namespace primal::graphics::d3d12
{
namespace
{

constexpr auto to_non_srgb(const DXGI_FORMAT format) -> DXGI_FORMAT
{
    if (format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)
    {
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    }

    return format;
}

auto get_flags() -> u32
{
    return (core::allow_tearing() ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0) |
           DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
}

}

auto D3D12Surface::create_swap_chain(IDXGIFactory7 *const factory, ID3D12CommandQueue *const cmd_queue) -> bool
{
    assert(factory && cmd_queue);
    release();

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    desc.BufferCount = buffer_count;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.Flags = get_flags();
    desc.Format = to_non_srgb(default_back_buffer_format);
    desc.Height = _window.height();
    desc.Width = _window.width();
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.Stereo = false;

    IDXGISwapChain1 *swap_chain{nullptr};
    const platform::NativeWindowHandle *const native_handle{_window.handle()};
    assert(native_handle->kind == platform::NativeWindowHandle::Kind::win32);
    const HWND hwnd{reinterpret_cast<HWND>(native_handle->window)};
    // A window without a swapchain (a non-interactive session, for example) is not a fatal error: the caller gets
    // an invalid surface.
    HRESULT hr{factory->CreateSwapChainForHwnd(cmd_queue, hwnd, &desc, nullptr, nullptr, &swap_chain)};
    if (FAILED(hr))
    {
        log::error(
            log::Category::d3d12,
            "CreateSwapChainForHwnd failed for window {}: 0x{:08x}",
            static_cast<id::id_type>(_window.get_id()),
            static_cast<u32>(hr));
        return false;
    }
    hr = factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    if (FAILED(hr))
    {
        log::error(
            log::Category::d3d12,
            "MakeWindowAssociation failed for window {}: 0x{:08x}",
            static_cast<id::id_type>(_window.get_id()),
            static_cast<u32>(hr));
        core::release(swap_chain);
        return false;
    }
    hr = swap_chain->QueryInterface(IID_PPV_ARGS(&_swap_chain));
    core::release(swap_chain);
    if (FAILED(hr))
    {
        log::error(
            log::Category::d3d12,
            "Querying the swapchain of window {} failed: 0x{:08x}",
            static_cast<id::id_type>(_window.get_id()),
            static_cast<u32>(hr));
        return false;
    }

    _current_bb_index = _swap_chain->GetCurrentBackBufferIndex();

    for (u32 i{0}; i < buffer_count; ++i)
    {
        _render_target_data[i].rtv = core::rtv_heap().allocate();
    }

    log::info(
        log::Category::d3d12,
        "Swapchain created for window {}: {}x{}, {} buffers",
        static_cast<id::id_type>(_window.get_id()),
        desc.Width,
        desc.Height,
        buffer_count);

    finalize();

    assert(!id::is_valid(_light_culling_id));
    _light_culling_id = delight::add_culler();
    return true;
}

D3D12Surface::D3D12Surface(const u32 width, const u32 height)
    : _is_offscreen{true}
{
    set_size(std::max(width, 1u), std::max(height, 1u));
}

auto D3D12Surface::create_offscreen() -> bool
{
    assert(_is_offscreen);
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width();
    desc.Height = height();
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = default_back_buffer_format;
    desc.SampleDesc = {.Count = 1, .Quality = 0};
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    D3D12TextureInitInfo info{};
    info.desc = &desc;
    // A render-target initial state with a clear value is cleared at creation.
    info.initial_state = D3D12_RESOURCE_STATE_RENDER_TARGET;
    info.clear_value.Format = desc.Format;
    _offscreen = D3D12RenderTexture{info};
    if (!_offscreen.resource())
    {
        return false;
    }
    d3dx::set_name(_offscreen.resource(), L"Offscreen Surface");

    if (!id::is_valid(_light_culling_id))
    {
        _light_culling_id = delight::add_culler();
    }
    return true;
}

auto D3D12Surface::resize_offscreen(const u32 width, const u32 height) -> bool
{
    assert(_is_offscreen);
    const u32 new_width{std::max(width, 1u)};
    const u32 new_height{std::max(height, 1u)};
    if (new_width == this->width() && new_height == this->height())
    {
        return false;
    }
    set_size(new_width, new_height);
    _offscreen.release();
    return create_offscreen();
}

auto D3D12Surface::set_size(const u32 width, const u32 height) -> void
{
    _viewport.TopLeftX = 0.f;
    _viewport.TopLeftY = 0.f;
    _viewport.Width = static_cast<f32>(width);
    _viewport.Height = static_cast<f32>(height);
    _viewport.MinDepth = 0.f;
    _viewport.MaxDepth = 1.f;
    _scissor_rect = {.left = 0, .top = 0, .right = static_cast<s32>(width), .bottom = static_cast<s32>(height)};
}

auto D3D12Surface::present() const -> void
{
    const u32 sync_interval{core::vsync_enabled() ? u32{1} : u32{0}};
    assert(_swap_chain);
    DXCall(_swap_chain->Present(sync_interval, sync_interval ? 0 : DXGI_PRESENT_ALLOW_TEARING));
    _current_bb_index = _swap_chain->GetCurrentBackBufferIndex();
}

auto D3D12Surface::resize() -> void
{
    assert(_swap_chain);
    for (u32 i{0}; i < buffer_count; ++i)
    {
        core::release(_render_target_data[i].resource);
    }

    const u32 flags{get_flags()};
    DXCall(_swap_chain->ResizeBuffers(buffer_count, 0, 0, DXGI_FORMAT_UNKNOWN, flags));
    _current_bb_index = _swap_chain->GetCurrentBackBufferIndex();

    finalize();

    log::debug(log::Category::d3d12, "Surface resized.");
}

auto D3D12Surface::finalize() -> void
{
    // create RTVs for back-buffers
    for (u32 i{0}; i < buffer_count; ++i)
    {
        RenderTargetData &data{_render_target_data[i]};
        assert(!data.resource);
        DXCall(_swap_chain->GetBuffer(i, IID_PPV_ARGS(&data.resource)));
        D3D12_RENDER_TARGET_VIEW_DESC desc{};
        desc.Format = default_back_buffer_format;
        desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        core::device()->CreateRenderTargetView(data.resource, &desc, data.rtv.cpu);
    }

    DXGI_SWAP_CHAIN_DESC desc{};
    DXCall(_swap_chain->GetDesc(&desc));
    const u32 width{desc.BufferDesc.Width};
    const u32 height{desc.BufferDesc.Height};
    assert(_window.width() == width && _window.height() == height);

    // set viewport and scissor rect
    _viewport.TopLeftX = 0.f;
    _viewport.TopLeftY = 0.f;
    _viewport.Width = static_cast<f32>(width);
    _viewport.Height = static_cast<f32>(height);
    _viewport.MinDepth = 0.f;
    _viewport.MaxDepth = 1.f;

    _scissor_rect = {.left = 0, .top = 0, .right = static_cast<s32>(width), .bottom = static_cast<s32>(height)};

    DXCall(_swap_chain->SetMaximumFrameLatency(buffer_count));
}

auto D3D12Surface::release() -> void
{
    if (id::is_valid(_light_culling_id))
    {
        delight::remove_culler(_light_culling_id);
        _light_culling_id = id::invalid_id;
    }
    _offscreen.release();

    for (u32 i{0}; i < buffer_count; ++i)
    {
        RenderTargetData &data{_render_target_data[i]};
        core::release(data.resource);
        core::rtv_heap().free(data.rtv);
    }

    core::release(_swap_chain);
}

}
