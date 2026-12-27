// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PrimitiveTypes.h"
#include "Graphics/UiDrawData.h"
#include "ImGuiBackend.h"
#include "Theme.h"
#include "UiTestEngine.h"
#include "Widgets.h"

#include <IconsLucide.h>
#include <doctest.h>
#include <imgui.h>
#include <imgui_te_context.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <functional>
#include <string>
#include <vector>

using namespace primal;

// The editor's widgets without a window or a renderer: Dear ImGui Test Engine moves the mouse and types as a user
// would.

namespace
{

namespace ui = editor::ui;
namespace backend = editor::ui::imgui_backend;

// What the widgets reported over a whole interaction.
struct Edits
{
    u32 changed{0};
    u32 ended{0};

    auto add(const ui::EditResult result) -> void
    {
        changed += result.changed ? 1U : 0U;
        ended += result.ended ? 1U : 0U;
    }
};

auto in_window(const std::function<void()> &draw) -> std::function<void()>
{
    return [draw]
    {
        ImGui::SetNextWindowSize({500.f, 500.f}, ImGuiCond_Always);
        if (ImGui::Begin("Widgets"))
        {
            draw();
        }
        ImGui::End();
    };
}

// The right edge of the red mark on the first axis field minus its left edge, at a display scale.
auto axis_mark_width(const f32 scale) -> f32
{
    REQUIRE(backend::initialize({.window = {}, .create_textures = false}));
    backend::set_display_size_for_tests(800.f, 600.f, scale);
    ui::apply_theme(scale);
    std::array values{1.f, 2.f, 3.f};
    f32 left{FLT_MAX};
    f32 right{-FLT_MAX};
    for (u32 i{0}; i < 3; ++i)
    {
        backend::new_frame(1.f / 60.f);
        in_window([&] { static_cast<void>(ui::axis_fields("##position", values, 0.1f)); })();
        ImGui::Render();
        left = FLT_MAX;
        right = -FLT_MAX;
        for (const ImDrawList *const list : ImGui::GetDrawData()->CmdLists)
        {
            for (const ImDrawVert &vertex : list->VtxBuffer)
            {
                if (vertex.col == ui::color(ui::Color::axis_x))
                {
                    left = (std::min)(left, vertex.pos.x);
                    right = (std::max)(right, vertex.pos.x);
                }
            }
        }
    }
    backend::shutdown();
    return right - left;
}

}

TEST_SUITE_BEGIN("editor_ui");

TEST_CASE("widgets: each one draws in a frame and changes nothing by itself")
{
    ui_test::Session session{};
    bool flag{true};
    f32 number{1.5f};
    s64 integer{7};
    std::array vector{1.f, 2.f, 3.f, 4.f};
    std::string name{"Ship"};
    const std::vector<std::string> items{"perspective", "orthographic", "orthographic"};
    u32 selected{1};
    bool remove{false};
    bool is_pressed{false};
    Edits edits{};
    CHECK(session.run(
        "smoke",
        [](ImGuiTestContext *const context) { context->Yield(3); },
        in_window(
            [&]
            {
                is_pressed |= ui::button("Button");
                is_pressed |= ui::icon_button("X", "a tooltip", false);
                if (ui::begin_section("Transform", &remove))
                {
                    if (ui::begin_property_grid("grid"))
                    {
                        ui::property_label("Visible", "a tooltip");
                        edits.add(ui::checkbox("##visible", flag));
                        ui::property_label("Number");
                        edits.add(ui::drag_number("##number", number, 0.1f, 0.f, 10.f));
                        ui::property_label("Integer");
                        edits.add(ui::drag_integer("##integer", integer, 0, 100));
                        for (u32 count{0}; count <= vector.size(); ++count)
                        {
                            ui::property_label("Vector");
                            const std::string id{"##vector" + std::to_string(count)};
                            edits.add(ui::axis_fields(id.c_str(), {vector.data(), count}, 0.1f));
                        }
                        ui::property_label("Name");
                        edits.add(ui::text_field("##name", name));
                        ui::property_label("Projection");
                        edits.add(ui::combo("##projection", items, selected));
                        ui::end_property_grid();
                    }
                    ui::end_section();
                }
            })));
    CHECK(edits.changed == 0);
    CHECK(edits.ended == 0);
    CHECK_FALSE(is_pressed);
    CHECK_FALSE(remove);
    CHECK(vector == std::array{1.f, 2.f, 3.f, 4.f});
}

TEST_CASE("widgets: dragging an axis field changes that axis and ends once")
{
    ui_test::Session session{};
    std::array position{1.f, 2.f, 3.f};
    Edits edits{};
    CHECK(session.run(
        "drag",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemDragWithDelta("##position/$$1/##axis", {60.f, 0.f});
        },
        in_window([&] { edits.add(ui::axis_fields("##position", position, 0.1f)); })));
    CHECK(position[0] == 1.f);
    CHECK(position[1] > 2.f);
    CHECK(position[2] == 3.f);
    CHECK(edits.changed > 0);
    CHECK(edits.ended == 1);
}

TEST_CASE("widgets: typed numbers keep their digits, with and without limits")
{
    ui_test::Session session{};
    f32 free{5.f};
    f32 limited{5.f};
    s64 integer{5};
    CHECK(session.run(
        "type",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemInputValue("##free", "-12345.6");
            context->ItemInputValue("##limited", "50");
            context->ItemInputValue("##integer", "-9000000000");
        },
        in_window(
            [&]
            {
                static_cast<void>(ui::drag_number("##free", free, 0.1f));
                static_cast<void>(ui::drag_number("##limited", limited, 0.1f, 0.f, 10.f));
                static_cast<void>(ui::drag_integer("##integer", integer));
            })));
    CHECK(free == doctest::Approx(-12345.6f));
    CHECK(limited == 10.f);
    CHECK(integer == -9'000'000'000);
}

TEST_CASE("widgets: a small drag moves a large number a little")
{
    ui_test::Session session{};
    f32 value{12345.f};
    CHECK(session.run(
        "large",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemDragWithDelta("##value", {20.f, 0.f});
        },
        in_window([&] { static_cast<void>(ui::drag_number("##value", value, 0.1f)); })));
    CHECK(value > 12345.f);
    CHECK(value < 12348.f);
}

TEST_CASE("widgets: a text field commits with Enter or a lost focus, and reverts with Escape")
{
    ui_test::Session session{};
    std::string name{"Ship"};
    std::string value_while_typing;
    Edits edits{};
    const std::function<void()> gui{in_window(
        [&]
        {
            edits.add(ui::text_field("##name", name));
            static_cast<void>(ui::button("Other"));
        })};
    CHECK(session.run(
        "enter",
        [&](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemInput("##name");
            context->KeyCharsReplace("A longer name than the string had room for");
            value_while_typing = name;
            context->KeyPress(ImGuiKey_Enter);
        },
        gui));
    CHECK(value_while_typing == "Ship");
    CHECK(name == "A longer name than the string had room for");
    CHECK(edits.changed == 1);
    CHECK(edits.ended == 1);

    CHECK(session.run(
        "focus",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemInput("##name");
            context->KeyCharsReplace("Boat");
            context->ItemClick("Other");
        },
        gui));
    CHECK(name == "Boat");
    CHECK(edits.changed == 2);

    CHECK(session.run(
        "escape",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemInput("##name");
            context->KeyCharsReplace("Nothing");
            context->KeyPress(ImGuiKey_Escape);
        },
        gui));
    CHECK(name == "Boat");
    CHECK(edits.changed == 2);
    CHECK(edits.ended == 3);
}

TEST_CASE("widgets: a text field that went away while typing comes back with the stored text")
{
    ui_test::Session session{};
    std::string name{"Ship"};
    bool is_shown{true};
    CHECK(session.run(
        "away",
        [&](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemInput("##name");
            context->KeyCharsReplace("Unfinished");
            is_shown = false;
            context->Yield(3);
            name = "Tank";
            is_shown = true;
            context->Yield(3);
            // What the field shows now is what typing at its end continues.
            context->ItemInput("##name");
            context->KeyCharsAppendEnter("er");
        },
        in_window(
            [&]
            {
                if (is_shown)
                {
                    static_cast<void>(ui::text_field("##name", name));
                }
            })));
    CHECK(name == "Tanker");
}

TEST_CASE("widgets: a mixed value is a dash, and Enter sets it also when it is the same")
{
    ui_test::Session session{};
    std::string name{"Ship"};
    f32 number{5.f};
    s64 integer{5};
    std::array vector{1.f, 2.f, 3.f};
    Edits edits{};
    u32 axes{0};
    const std::function<void()> gui{in_window(
        [&]
        {
            ui::begin_mixed();
            edits.add(ui::text_field("##name", name));
            edits.add(ui::drag_number("##number", number, 0.1f));
            edits.add(ui::drag_integer("##integer", integer));
            ui::end_mixed();
            const ui::EditResult result{ui::axis_fields("##vector", vector, 0.1f, 0b010)};
            axes |= result.axes;
            edits.add(result);
            static_cast<void>(ui::button("Other"));
        })};
    const auto type{[&](const char *const item, const char *const text, const ImGuiKey key)
                    {
                        CAPTURE(item);
                        edits = {};
                        axes = 0;
                        CHECK(session.run(
                            "type",
                            [&](ImGuiTestContext *const context)
                            {
                                context->SetRef("Widgets");
                                context->ItemInput(item);
                                if (text != nullptr)
                                {
                                    context->KeyCharsReplace(text);
                                }
                                if (key != ImGuiKey_None)
                                {
                                    context->KeyPress(key);
                                }
                                else
                                {
                                    context->ItemClick("Other");
                                }
                                context->Yield(2);
                            },
                            gui));
                    }};
    for (const char *const item : {"##name", "##number", "##integer", "##vector/$$1/##axis"})
    {
        CAPTURE(item);
        type(item, nullptr, ImGuiKey_Enter);
        CHECK(edits.changed == 1);
        CHECK(edits.ended == 1);
        // Neither looking at it nor taking it back is an edit.
        type(item, nullptr, ImGuiKey_None);
        CHECK(edits.changed == 0);
        type(item, "7", ImGuiKey_Escape);
        CHECK(edits.changed == 0);
        type(item, "7", ImGuiKey_None);
        CHECK(edits.changed == 1);
    }
    CHECK(axes == 0b010);
    CHECK(name == "7");
    CHECK(number == 7.f);
    CHECK(integer == 7);
    CHECK(vector == std::array{1.f, 7.f, 3.f});
    // One that isn't mixed is set only to another value.
    type("##vector/$$0/##axis", nullptr, ImGuiKey_Enter);
    CHECK(edits.changed == 0);
    type("##vector/$$2/##axis", "4", ImGuiKey_Enter);
    CHECK(axes == 0b100);
}

TEST_CASE("widgets: a mixed checkbox turns on, and a mixed combo takes any item")
{
    ui_test::Session session{};
    const std::vector<std::string> items{"one", "two"};
    for (const bool was_on : {false, true})
    {
        bool flag{was_on};
        u32 selected{1};
        Edits edits{};
        const std::function<void()> gui{in_window(
            [&]
            {
                ui::begin_mixed();
                edits.add(ui::checkbox("##flag", flag));
                edits.add(ui::combo("##combo", items, selected));
                ui::end_mixed();
            })};
        CHECK(session.run("look", [](ImGuiTestContext *const context) { context->Yield(2); }, gui));
        CHECK(flag == was_on);
        CHECK(selected == 1);
        CHECK(edits.changed == 0);
        CHECK(session.run(
            "click",
            [](ImGuiTestContext *const context)
            {
                context->SetRef("Widgets");
                context->ItemClick("##flag");
                context->ItemClick("##combo");
                context->Yield(2);
                context->ItemClick("//$FOCUSED/$$1/two");
            },
            gui));
        CHECK(flag);
        CHECK(selected == 1);
        CHECK(edits.changed == 2);
        CHECK(edits.ended == 2);
    }
}

TEST_CASE("widgets: a combo picks an item, also one of two with the same name")
{
    ui_test::Session session{};
    const std::vector<std::string> items{"Box", "Sphere", "Sphere"};
    u32 selected{0};
    Edits edits{};
    CHECK(session.run(
        "combo",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemClick("##shape");
            context->ItemClick("//$FOCUSED/$$2/Sphere");
        },
        in_window([&] { edits.add(ui::combo("##shape", items, selected)); })));
    CHECK(selected == 2);
    CHECK(edits.changed == 1);
    CHECK(edits.ended == 1);
}

TEST_CASE("widgets: a section collapses, and its remove button doesn't collapse it")
{
    ui_test::Session session{};
    bool remove{false};
    bool is_open{false};
    const std::function<void()> gui{in_window(
        [&]
        {
            is_open = ui::begin_section("Mesh", &remove);
            if (is_open)
            {
                ui::end_section();
            }
        })};
    CHECK(session.run(
        "remove",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemClick("Mesh/" ICON_LC_X "##remove");
        },
        [&] { gui(); }));
    CHECK(is_open);
    CHECK(session.run(
        "collapse",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemClick("Mesh/Mesh");
        },
        gui));
    CHECK_FALSE(is_open);
}

TEST_CASE("widgets: a disabled button isn't pressed")
{
    ui_test::Session session{};
    u32 enabled_presses{0};
    u32 disabled_presses{0};
    CHECK(session.run(
        "buttons",
        [](ImGuiTestContext *const context)
        {
            context->SetRef("Widgets");
            context->ItemClick("Run");
            context->MouseMove("Stop", ImGuiTestOpFlags_NoError);
            context->MouseClick();
        },
        in_window(
            [&]
            {
                enabled_presses += ui::button("Run") ? 1U : 0U;
                disabled_presses += ui::icon_button("Stop", "Nothing runs", false) ? 1U : 0U;
            })));
    CHECK(enabled_presses == 1);
    CHECK(disabled_presses == 0);
}

TEST_CASE("widgets: the axis mark grows with the display scale")
{
    const f32 normal{axis_mark_width(1.f)};
    CHECK(normal >= 2.f);
    CHECK(axis_mark_width(2.f) >= 1.7f * normal);
}

TEST_SUITE_END();
