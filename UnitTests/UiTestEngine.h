// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include <functional>
#include <string_view>

struct ImGuiTestContext;
struct ImGuiTestEngine;

// Dear ImGui Test Engine over the editor's UI layer, headless: tests move the mouse, click, drag and type through
// ImGui's input queue, as a user would, and the frames are drawn without a window or a renderer.
namespace ui_test
{

// The ImGui context (the editor's ImGui backend, with the editor's theme and a fixed 1600x900 display) and the test
// engine bound to it, for the session's lifetime. One at a time: the backend has one context.
struct Session
{
    Session();
    ~Session();
    Session(const Session &) = delete;
    auto operator=(const Session &) -> Session & = delete;
    Session(Session &&) = delete;
    auto operator=(Session &&) -> Session & = delete;

    // Registers one test named `name`, then draws frames, calling `gui` in each, until it ends. True when it passed;
    // a failure is logged with the test engine's messages.
    [[nodiscard]] auto run(
        std::string_view name,
        std::function<void(ImGuiTestContext *)> test,
        const std::function<void()> &gui) -> bool;

  private:
    ImGuiTestEngine *_engine{nullptr};
};

}
