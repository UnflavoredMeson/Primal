// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"
#include "D3D12Resources.h"

namespace primal::graphics::d3d12
{
// A window's swap chain, or an offscreen surface: its own RGBA16F render texture instead of the back buffers, left
// in D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE between frames.
class D3D12Surface
{
  public:
    // NOTE:
    // https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range#option-1-use-fp16-pixel-format-and-scrgb-color-space
    constexpr static DXGI_FORMAT default_back_buffer_format{DXGI_FORMAT_R16G16B16A16_FLOAT};
    constexpr static u32 buffer_count{4};

    explicit D3D12Surface(platform::Window window)
        : _window{window}
    {
        assert(_window.handle());
    }
    // An offscreen surface of the given size (at least 1x1). create_offscreen() makes its texture.
    D3D12Surface(u32 width, u32 height);
#if USE_STL_VECTOR
    DISABLE_COPY(D3D12Surface);
    constexpr D3D12Surface(D3D12Surface &&o)
        : _swap_chain{o._swap_chain}
        , _window{o._window}
        , _current_bb_index{o._current_bb_index}
        , _viewport{o._viewport}
        , _scissor_rect{o._scissor_rect}
        , _light_culling_id{o._light_culling_id}
        , _offscreen{std::move(o._offscreen)}
        , _is_offscreen{o._is_offscreen}
    {
        for (u32 i{0}; i < buffer_count; ++i)
        {
            _render_target_data[i] = o._render_target_data[i];
        }

        o.reset();
    }

    constexpr D3D12Surface &operator=(D3D12Surface &&o)
    {
        assert(this != &o);
        if (this != &o)
        {
            release();
            move(o);
        }

        return *this;
    }
#else
    DISABLE_COPY_AND_MOVE(D3D12Surface);
#endif
    ~D3D12Surface()
    {
        release();
    }

    auto create_swap_chain(IDXGIFactory7 *factory, ID3D12CommandQueue *cmd_queue) -> bool;
    auto present() const -> void;
    auto resize() -> void;
    // The offscreen texture, cleared at creation; the core moves it to PIXEL_SHADER_RESOURCE before it is sampled.
    auto create_offscreen() -> bool;
    // A new offscreen texture of the new size (at least 1x1); the old one goes through the deferred release.
    // Returns false when the size did not change.
    auto resize_offscreen(u32 width, u32 height) -> bool;
    [[nodiscard]] constexpr auto is_offscreen() const -> bool
    {
        return _is_offscreen;
    }
    // The offscreen texture's SRV slot; invalid for a window's surface.
    [[nodiscard]] constexpr auto offscreen_srv() const -> DescriptorHandle
    {
        return _offscreen.srv();
    }

    [[nodiscard]] constexpr auto width() const -> u32
    {
        return static_cast<u32>(_viewport.Width);
    }
    [[nodiscard]] constexpr auto height() const -> u32
    {
        return static_cast<u32>(_viewport.Height);
    }
    [[nodiscard]] constexpr auto back_buffer() const -> ID3D12Resource *const
    {
        return _is_offscreen ? _offscreen.resource() : _render_target_data[_current_bb_index].resource;
    }
    [[nodiscard]] constexpr auto rtv() const -> D3D12_CPU_DESCRIPTOR_HANDLE
    {
        return _is_offscreen ? _offscreen.rtv(0) : _render_target_data[_current_bb_index].rtv.cpu;
    }
    [[nodiscard]] constexpr auto viewport() const -> const D3D12_VIEWPORT &
    {
        return _viewport;
    }
    [[nodiscard]] constexpr auto scissor_rect() const -> const D3D12_RECT &
    {
        return _scissor_rect;
    }
    [[nodiscard]] constexpr auto light_culling_id() const -> id::id_type
    {
        return _light_culling_id;
    }

  private:
    auto finalize() -> void;
    auto set_size(u32 width, u32 height) -> void;
    auto release() -> void;

#if USE_STL_VECTOR
    constexpr void move(D3D12Surface &o)
    {
        _swap_chain = o._swap_chain;
        for (u32 i{0}; i < buffer_count; ++i)
        {
            _render_target_data[i] = o._render_target_data[i];
        }
        _window = o._window;
        _current_bb_index = o._current_bb_index;
        _viewport = o._viewport;
        _scissor_rect = o._scissor_rect;
        _light_culling_id = o._light_culling_id;
        _offscreen = std::move(o._offscreen);
        _is_offscreen = o._is_offscreen;

        o.reset();
    }

    constexpr void reset()
    {
        _swap_chain = nullptr;
        for (u32 i{0}; i < buffer_count; ++i)
        {
            _render_target_data[i] = {};
        }
        _window = {};
        _current_bb_index = 0;
        _viewport = {};
        _scissor_rect = {};
        _light_culling_id = id::invalid_id;
        _offscreen = {};
        _is_offscreen = false;
    }
#endif

    struct RenderTargetData
    {
        ID3D12Resource *resource{nullptr};
        DescriptorHandle rtv{};
    };

    // NOTE: when adding new member data here, don't forget to update the move constructor
    //       as well as the move() and reset() functions. This is to have the correct behavior
    //       when using std::vector (from STL)
    IDXGISwapChain4 *_swap_chain{nullptr};
    RenderTargetData _render_target_data[buffer_count]{};
    platform::Window _window;
    mutable u32 _current_bb_index{0};
    D3D12_VIEWPORT _viewport{};
    D3D12_RECT _scissor_rect{};
    id::id_type _light_culling_id{id::invalid_id};
    D3D12RenderTexture _offscreen;
    bool _is_offscreen{false};
};
}
