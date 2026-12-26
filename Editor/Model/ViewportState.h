// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "EditorCamera.h"
#include "Graphics/Renderer.h"
#include "Utilities/MathTypes.h"
#include "ViewLayout.h"

#include <array>
#include <optional>

// The viewport panel's views: a camera and a picture each.
namespace primal::editor::model
{

struct EditorState;

// A click that selects what is under the mouse.
struct ViewPick
{
    u32 view{0};
    math::v2 position{};   // in pixels, from the view's top-left corner
    bool is_toggle{false}; // adds the actor to the selection, or takes it out
    bool is_part{false};   // the part and not its actor
};

struct ViewState
{
    EditorCamera camera{};
    graphics::Surface surface; // made and resized by the app
    math::u32v2 wanted_size{}; // in pixels; (0, 0) until it was drawn once
    bool is_visible{false};    // drawn in this frame: nothing is rendered for the others
    bool was_picked_in{false}; // the last click selected something, so a second one there is a double click
};

using view_cameras = std::array<EditorCamera, view_count>;

struct ViewportState
{
    ViewportState() noexcept;

    std::array<ViewState, view_count> views;
    ViewLayout layout{}; // its kinds are the ones that were chosen: a view that was turned to User keeps its old one
    u32 last_active{3};  // the view that had the mouse last
    std::optional<ViewPick> pick; // for the app, which asks the renderer, see click_view()
};

// The view that keys and new actors go to: the one that had the mouse last, or the maximized one.
[[nodiscard]] auto active_view(const ViewportState &viewport) -> u32;
[[nodiscard]] auto active_camera(ViewportState &viewport) -> EditorCamera &;
[[nodiscard]] auto active_camera(const ViewportState &viewport) -> const EditorCamera &;
[[nodiscard]] auto is_any_view_visible(const ViewportState &viewport) -> bool;
// Width by height; 1 for a view that was never drawn.
[[nodiscard]] auto aspect_ratio_of(const ViewState &view) -> f32;

auto set_view_kind(ViewportState &viewport, u32 view, ViewKind kind) -> void;
// The view cube's answer, see set_view_rotation(). An axis that it turned to counts as chosen.
auto turn_view(ViewportState &viewport, u32 view, const math::m4x4 &view_matrix) -> void;
// What the settings remember, with new cameras of its kinds.
auto restore_layout(ViewportState &viewport, const ViewLayout &layout) -> void;
// A setting of the user: the same in every view, and it outlives the cameras.
auto set_fly_speed(ViewportState &viewport, f32 speed) -> void;
// Cameras as at the start, of the kinds that were chosen.
auto reset_cameras(ViewportState &viewport) -> void;
[[nodiscard]] auto cameras_of(const ViewportState &viewport) -> view_cameras;
auto set_cameras(ViewportState &viewport, const view_cameras &cameras) -> void;

// The active view shows all of the selected actor, or the selected part. Nothing happens without one.
auto frame_selected(EditorState &state) -> void;

}
