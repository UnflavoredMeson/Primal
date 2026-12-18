// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/CommonDefinitions.h"
#include "Common/PrimitiveTypes.h"
#include "Components/Entity.h"
#include "Graphics/Renderer.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"
#include "Utilities/MathTypes.h"

#include <chrono>
#include <functional>

// What the graphics tests share: the renderer session (start, stop, and the check that the backend's validation
// reported nothing), the windows with their surfaces and cameras, and the event loop.
namespace graphics_test
{

constexpr u32 max_views{4};

// A window with a graphics surface and, for the scene tests, a camera on its own entity.
struct View
{
    primal::platform::Window window{};
    primal::graphics::Surface surface{};
    primal::game_entity::Entity camera_entity{}; // has a render::Camera
    u32 resize_count{0};                         // 'resized' events seen
    bool is_closed{false};                       // a 'closed' event was seen

    [[nodiscard]] auto is_valid() const -> bool
    {
        return surface.is_valid();
    }
};

// The backend the tests run on: PRIMAL_GRAPHICS (vulkan or d3d12), else the platform's default (D3D12 on Windows,
// Vulkan on Linux). Returns GraphicsPlatform::count for an unknown PRIMAL_GRAPHICS value; the caller reports it.
[[nodiscard]] auto platform() -> primal::graphics::GraphicsPlatform;

// Processes the pending window events once. The tests never ask to quit, so this fails the test if the platform
// layer says the application should.
auto pump_events() -> void;
// Pumps events until done() is true. Returns false when it still isn't after the timeout.
[[nodiscard]] auto pump_events_until(
    const std::function<bool()> &done,
    std::chrono::milliseconds timeout = std::chrono::milliseconds{3000}) -> bool;

// An entity with a transform (rotation: pitch, yaw, roll in radians).
[[nodiscard]] auto create_entity(primal::math::v3 position, primal::math::v3 rotation = {})
    -> primal::game_entity::Entity;

// The renderer, from graphics::initialize() to graphics::shutdown(). One at a time.
// A test ends with shutdown_and_check(); the destructor only cleans up after a failed REQUIRE. A session that cannot
// start (no display, no device, no shaders) reports the test as skipped; is_running() is false then.
class Session
{
  public:
    // Compiles the engine shaders if they changed and starts the renderer on platform(). Vsync is turned off so the
    // tests don't wait for a display.
    Session();
    DISABLE_COPY_AND_MOVE(Session);
    ~Session();

    // True when the renderer started and nothing marked the test as skipped.
    [[nodiscard]] auto is_running() const -> bool;

    // A window of the given size with a surface; with_camera adds a camera entity that looks at the origin from
    // (0, 3, -10).
    auto add_view(const char *caption, s32 width, s32 height, bool with_camera) -> View &;
    auto remove_view(View &view) -> void;
    [[nodiscard]] auto view(u32 index) -> View &;

    // Pumps events and renders a frame without a camera or render items on every view, 'count' times.
    auto render_empty_frames(u32 count) const -> void;

    // Removes the views, shuts the renderer down, and checks that validation (Vulkan's layer, D3D12's debug layer)
    // reported no error or warning.
    auto shutdown_and_check() -> void;

  private:
    auto shutdown() -> void;

    bool _renderer_started{false};
    bool _skipped{false};
};

}
