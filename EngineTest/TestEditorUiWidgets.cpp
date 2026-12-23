// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "TestEditorUiWidgets.h"

#include "Common/PrimitiveTypes.h"
#include "Widgets.h"

#include <IconsLucide.h>
#include <imgui.h>

#include <array>
#include <string>

namespace ui = primal::editor::ui;

namespace
{

struct PanelState
{
    std::string name{"Spaceship"};
    bool is_visible{true};
    std::array<f32, 3> position{12.5f, 0.f, -340.25f};
    std::array<f32, 3> rotation{0.f, 90.f, 0.f};
    std::array<f32, 3> scale{1.f, 1.f, 1.f};
    std::array<f32, 4> tint{1.f, 0.8f, 0.6f, 1.f};
    f32 intensity{2.5f};
    s64 layer{3};
    std::array<std::string, 3> kinds{"Directional", "Point", "Spot"};
    u32 kind{1};
    bool has_light{true};
    // An undo step is one drag or one typed value, however many changes it made.
    u32 changes{0};
    u32 undo_steps{0};
};

PanelState panel{};

auto count(const ui::EditResult result) -> void
{
    panel.changes += result.changed ? 1U : 0U;
    panel.undo_steps += result.ended ? 1U : 0U;
}

auto draw_transform() -> void
{
    if (!ui::begin_section("Transform"))
    {
        return;
    }
    if (ui::begin_property_grid("transform"))
    {
        ui::property_label("Position", "In meters");
        count(ui::axis_fields("##position", panel.position, 0.1f));
        ui::property_label("Rotation", "In degrees");
        count(ui::axis_fields("##rotation", panel.rotation, 0.5f));
        ui::property_label("Scale");
        count(ui::axis_fields("##scale", panel.scale, 0.01f));
        ui::end_property_grid();
    }
    ui::end_section();
}

auto draw_light() -> void
{
    bool remove{false};
    if (ui::begin_section(ICON_LC_LIGHTBULB " Light", &remove))
    {
        if (ui::begin_property_grid("light"))
        {
            ui::property_label("Kind");
            count(ui::combo("##kind", panel.kinds, panel.kind));
            ui::property_label("Intensity", "0 to 10");
            count(ui::drag_number("##intensity", panel.intensity, 0.05f, 0.f, 10.f));
            ui::property_label("Tint");
            count(ui::axis_fields("##tint", panel.tint, 0.01f));
            ui::property_label("Layer");
            count(ui::drag_integer("##layer", panel.layer, 0, 31));
            ui::end_property_grid();
        }
        ui::end_section();
    }
    panel.has_light = !remove;
}

}

auto widgets_panel::draw() -> void
{
    ImGui::SetNextWindowPos({640.f, 60.f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({420.f, 560.f}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin(ICON_LC_SLIDERS_HORIZONTAL " Widgets"))
    {
        static_cast<void>(ui::icon_button(ICON_LC_PLAY, "Run"));
        ImGui::SameLine();
        static_cast<void>(ui::icon_button(ICON_LC_SQUARE, "Nothing runs", false));
        ImGui::SameLine();
        if (ui::button(ICON_LC_PLUS " Add light", !panel.has_light))
        {
            panel.has_light = true;
        }
        if (ui::begin_property_grid("actor"))
        {
            ui::property_label("Name");
            count(ui::text_field("##name", panel.name));
            ui::property_label("Visible");
            count(ui::checkbox("##visible", panel.is_visible));
            ui::end_property_grid();
        }
        draw_transform();
        if (panel.has_light)
        {
            draw_light();
        }
        ImGui::TextDisabled("%u changes, %u undo steps", panel.changes, panel.undo_steps);
    }
    ImGui::End();
}
