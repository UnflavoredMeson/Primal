// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Details.h"

#include "FieldEditor.h"
#include "Layout.h"
#include "Model/ClassProbe.h"
#include "Model/Edits.h"
#include "Model/Guid.h"
#include "Model/NewActor.h"
#include "Model/PartComponents.h"
#include "Model/Selection.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace primal::editor::panels
{
namespace
{

// An id of its own for each object: a text that is still typed when the selection changes stays with its object.
auto grid_id(const model::Guid &guid, const std::string_view what) -> std::string
{
    return std::format("##{} {}", to_text(guid), what);
}

auto draw_name(model::EditorState &state, const std::string &name, const bool can_change, const auto &rename) -> void
{
    ui::property_label("Name");
    std::string value{name};
    ui::begin_disabled(!can_change);
    const bool is_changed{ui::text_field("##name", value).changed};
    ui::end_disabled();
    if (is_changed)
    {
        report(state, rename(value));
    }
}

auto draw_value(const std::string_view label, const std::string_view value) -> void
{
    ui::property_label(label);
    ui::text(ui::Color::disabled, value);
}

auto draw_enabled(model::EditorState &state, const bool is_enabled, const auto &set) -> void
{
    ui::property_label("Enabled");
    bool value{is_enabled};
    if (ui::checkbox("##enabled", value).changed)
    {
        report(state, set(value));
    }
}

auto draw_fields(
    model::EditorState &state,
    const model::FieldOwner &owner,
    const std::string_view class_name,
    const std::vector<model::Field> &stored,
    const std::vector<model::Field> *const defaults,
    const std::string_view what) -> void
{
    if (ui::begin_property_grid(grid_id(owner.object, what).c_str()))
    {
        draw_field_rows(state, owner, class_name, stored, defaults);
        ui::end_property_grid();
    }
}

auto defaults_of(const std::string_view class_name) -> const std::vector<model::Field> *
{
    const model::ProbedClass *const probed{model::probe_class(class_name)};
    return probed != nullptr ? &probed->defaults : nullptr;
}

auto draw_transform(model::EditorState &state, const model::Part &part) -> void
{
    if (!ui::begin_section("Transform"))
    {
        return;
    }
    if (ui::begin_property_grid(grid_id(part.guid, "transform").c_str()))
    {
        const auto draw_row{
            [&](const char *const label, math::v3 model::Transform::*const member, const f32 speed)
            {
                ui::property_label(label);
                model::Transform transform{part.transform};
                math::v3 &value{transform.*member};
                std::array values{value.x, value.y, value.z};
                const ui::EditResult result{ui::axis_fields(std::format("##{}", label).c_str(), values, speed)};
                if (result.changed)
                {
                    value = {.x = values[0], .y = values[1], .z = values[2]};
                    report(state, model::set_transform(state, part.guid, transform));
                }
                if (result.ended)
                {
                    model::end_merge(state);
                }
            }};
        draw_row("Position", &model::Transform::position, 0.02f);
        draw_row("Rotation", &model::Transform::rotation_degrees, 0.5f);
        draw_row("Scale", &model::Transform::scale, 0.01f);
        ui::end_property_grid();
    }
    ui::end_section();
}

auto draw_component(
    model::EditorState &state,
    const model::Part &part,
    const std::string &type,
    const std::vector<model::Field> *const defaults,
    const bool can_remove) -> void
{
    const auto stored{std::ranges::find(part.components, type, &model::Component::type)};
    bool must_remove{false};
    if (ui::begin_section(
            std::format("{}##{}", model::display_name(type), type).c_str(), can_remove ? &must_remove : nullptr))
    {
        draw_fields(
            state,
            {.object = part.guid, .behavior = {}, .component = type},
            type,
            stored != part.components.end() ? stored->fields : std::vector<model::Field>{},
            defaults,
            type);
        ui::end_section();
    }
    if (must_remove)
    {
        report(state, model::remove_component(state, part.guid, type));
    }
}

auto draw_components(model::EditorState &state, const model::Actor &actor, const model::Part &part) -> void
{
    if (const model::ProbedPart *const made{model::made_part(actor, part)})
    {
        for (const model::ProbedComponent &component : made->components)
        {
            draw_component(state, part, component.type, &component.defaults, false);
        }
    }
    for (const model::Component &component : part.components)
    {
        if (!model::is_made_by_class(part, component.type))
        {
            draw_component(state, part, component.type, model::component_defaults(component.type), true);
        }
    }
}

// The chosen name, in the frame it is chosen.
auto draw_add_button(const char *const label, const std::vector<std::string> &names) -> std::optional<std::string>
{
    std::optional<std::string> chosen;
    if (!ui::begin_menu_button(label))
    {
        return chosen;
    }
    for (const std::string &name : names)
    {
        if (ui::menu_item(name.c_str()))
        {
            chosen = name;
        }
    }
    if (names.empty())
    {
        ui::text(ui::Color::disabled, "There are no classes to add.");
    }
    ui::end_context_menu();
    return chosen;
}

auto draw_add_component(model::EditorState &state, const model::Part &part) -> void
{
    std::vector<std::string> types{model::component_types()};
    std::erase_if(
        types,
        [&](const std::string &type)
        {
            return model::is_made_by_class(part, type) ||
                   std::ranges::contains(part.components, type, &model::Component::type);
        });
    if (const auto type{draw_add_button(ICON_LC_PLUS " Component", types)})
    {
        report(state, model::add_component(state, part.guid, *type));
    }
}

auto draw_part(model::EditorState &state, const model::Actor &actor, const model::Part &part) -> void
{
    if (ui::begin_property_grid(grid_id(part.guid, "part").c_str()))
    {
        draw_name(
            state,
            part.name,
            !model::is_made_by_class(actor, part),
            [&](const std::string &name) { return model::rename_part(state, part.guid, name); });
        draw_value("Class", part.class_name);
        draw_enabled(
            state, part.is_enabled, [&](const bool value) { return model::set_part_enabled(state, part.guid, value); });
        draw_field_rows(state, {.object = part.guid}, part.class_name, part.fields, defaults_of(part.class_name));
        ui::end_property_grid();
    }
    draw_transform(state, part);
    draw_components(state, actor, part);
    ui::separator();
    draw_add_component(state, part);
}

auto draw_behavior(model::EditorState &state, const model::Actor &actor, const u32 index) -> void
{
    const model::Behavior &behavior{actor.behaviors[index]};
    bool must_remove{false};
    if (ui::begin_section(std::format("{}##behavior {}", behavior.class_name, index).c_str(), &must_remove))
    {
        draw_fields(
            state,
            {.object = actor.guid, .behavior = index},
            behavior.class_name,
            behavior.fields,
            defaults_of(behavior.class_name),
            std::format("behavior {}", index));
        ui::end_section();
    }
    if (must_remove)
    {
        // After the panels: the other behaviors get new places.
        state.after_panels.emplace_back([guid = actor.guid, index](model::EditorState &s)
                                        { report(s, model::remove_behavior(s, guid, index)); });
    }
}

// The actor with its root: the root's transform is the actor's, and a light or a mesh is a plain actor with such a
// root.
auto draw_actor(model::EditorState &state, const model::Actor &actor) -> void
{
    if (ui::begin_property_grid(grid_id(actor.guid, "actor").c_str()))
    {
        draw_name(
            state,
            actor.name,
            true,
            [&](const std::string &name) { return model::rename_actor(state, actor.guid, name); });
        draw_value("Class", actor.class_name);
        draw_enabled(
            state,
            actor.is_enabled,
            [&](const bool value) { return model::set_actor_enabled(state, actor.guid, value); });
        draw_field_rows(state, {.object = actor.guid}, actor.class_name, actor.fields, defaults_of(actor.class_name));
        ui::end_property_grid();
    }
    const model::Part &root{actor.parts.front()};
    draw_transform(state, root);
    draw_components(state, actor, root);
    for (u32 i{0}; i < actor.behaviors.size(); ++i)
    {
        draw_behavior(state, actor, i);
    }
    ui::separator();
    draw_add_component(state, root);
    ui::same_line();
    if (const auto name{draw_add_button(ICON_LC_PLUS " Behavior", model::behavior_classes())})
    {
        report(state, model::add_behavior(state, actor.guid, *name));
    }
}

auto draw_scene(model::EditorState &state, const model::ProjectScene &scene, const u32 index) -> void
{
    if (ui::begin_property_grid(("##" + scene.path).c_str()))
    {
        draw_name(
            state,
            scene.scene.name,
            !scene.problem,
            [&](const std::string &name) { return model::rename_scene(state, index, name); });
        draw_value("File", scene.path);
        draw_value("Actors", std::to_string(scene.scene.actors.size()));
        ui::end_property_grid();
    }
    if (scene.problem)
    {
        ui::wrapped_text(ui::Color::warning, model::to_message(*scene.problem));
    }
}

}

auto draw_details(model::EditorState &state) -> void
{
    const model::Selected selected{state.project ? model::resolve(*state.project, state.selection) : model::Selected{}};
    if (selected.scene == nullptr || !state.project)
    {
        ui::text(ui::Color::disabled, "Nothing is selected.");
        return;
    }
    if (selected.actor == nullptr)
    {
        const model::ProjectScene scene{*selected.scene};
        draw_scene(state, scene, static_cast<u32>(selected.scene - state.project->scenes.data()));
        return;
    }
    // Drawn from a copy: the edits change the scene while the rest of the panel is drawn.
    const model::Actor actor{*selected.actor};
    if (selected.part != nullptr)
    {
        draw_part(state, actor, actor.parts[static_cast<size_t>(selected.part - selected.actor->parts.data())]);
    }
    else if (selected.behavior != nullptr)
    {
        draw_behavior(state, actor, state.selection.behavior);
    }
    else
    {
        draw_actor(state, actor);
    }
}

}
