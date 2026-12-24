// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "UiTestEngine.h"

#include "Common/PrimitiveTypes.h"
#include "Core/Log.h"
#include "ImGuiBackend.h"
#include "Theme.h"

#include <doctest.h>
#include <imgui.h>
#include <imgui_te_context.h>
#include <imgui_te_engine.h>

#include <string>
#include <utility>

namespace ui_test
{
namespace
{

namespace backend = primal::editor::ui::imgui_backend;
namespace log = primal::log;

// A test that runs longer is stopped: far more frames than any drag or click needs at the fast run speed.
constexpr u32 max_frames{10'000};

// What run() hands to the test engine's coroutine: the test's function.
struct TestData
{
    std::function<void(ImGuiTestContext *)> function;
};

auto is_running(const ImGuiTest &test) -> bool
{
    return test.Output.Status == ImGuiTestStatus_Queued || test.Output.Status == ImGuiTestStatus_Running;
}

auto frame(ImGuiTestEngine *const engine, const std::function<void()> &gui) -> void
{
    backend::new_frame(1.f / 60.f);
    if (gui)
    {
        gui();
    }
    static_cast<void>(backend::render());
    ImGuiTestEngine_PostSwap(engine);
}

}

Session::Session()
{
    REQUIRE(backend::initialize({.window = {}, .create_textures = false}));
    backend::set_display_size_for_tests(1600.f, 900.f, 1.f);
    primal::editor::ui::apply_theme(1.f);

    _engine = ImGuiTestEngine_CreateContext();
    ImGuiTestEngineIO &io{ImGuiTestEngine_GetIO(_engine)};
    io.ConfigRunSpeed = ImGuiTestRunSpeed_Fast;
    io.ConfigNoThrottle = true;
    io.ConfigSavedSettings = false;
    io.ConfigCaptureEnabled = false;
    io.ConfigMouseDrawCursor = false;
    io.ConfigVerboseLevel = ImGuiTestVerboseLevel_Silent;
    io.ConfigVerboseLevelOnError = ImGuiTestVerboseLevel_Info;
    ImGuiTestEngine_Start(_engine, ImGui::GetCurrentContext());
}

Session::~Session()
{
    // The test engine stops first, and goes after the ImGui context, as it asks.
    ImGuiTestEngine_Stop(_engine);
    backend::shutdown();
    ImGuiTestEngine_DestroyContext(_engine);
}

auto Session::run(
    const std::string_view name,
    std::function<void(ImGuiTestContext *)> test,
    const std::function<void()> &gui) -> bool
{
    TestData data{.function = std::move(test)};
    ImGuiTest *const imgui_test{ImGuiTestEngine_RegisterTest(_engine, "editor", "test")};
    imgui_test->SetOwnedName(std::string{name}.c_str());
    imgui_test->UserData = &data;
    imgui_test->TestFunc = [](ImGuiTestContext *const ctx)
    {
        const TestData &test_data{*static_cast<const TestData *>(ctx->Test->UserData)};
        test_data.function(ctx);
    };
    ImGuiTestEngine_QueueTest(_engine, imgui_test);

    u32 frames{0};
    while (is_running(*imgui_test) || !ImGuiTestEngine_IsTestQueueEmpty(_engine))
    {
        if (frames == max_frames)
        {
            log::error(log::Category::test, "UI test '{}': stopped after {} frames", name, max_frames);
            ImGuiTestEngine_AbortCurrentTest(_engine);
        }
        else if (frames == 2 * max_frames)
        {
            break;
        }
        ++frames;
        frame(_engine, gui);
    }

    const bool passed{imgui_test->Output.Status == ImGuiTestStatus_Success};
    if (!passed)
    {
        log::error(
            log::Category::test,
            "UI test '{}' failed:\n{}",
            name,
            std::string_view{imgui_test->Output.Log.Buffer.c_str()});
    }
    ImGuiTestEngine_UnregisterTest(_engine, imgui_test);
    return passed;
}

}
