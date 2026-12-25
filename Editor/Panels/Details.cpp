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
#include "Model/PrefabEditing.h"
#include "Model/PrefabEdits.h"
#include "Model/PrefabInstances.h"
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

auto draw_enabled(model::EditorState &state, const bool is_enabled, const bool can_change, const auto &set) -> void
{
    ui::property_label("Enabled");
    bool value{is_enabled};
    ui::begin_disabled(!can_change);
    const bool is_changed{ui::checkbox("##enabled", value).changed};
    ui::end_disabled();
    if (is_changed)
    {
        report(state, set(value));
    }
}

// The fields of `over` in place of those in `values`.
auto with_fields(std::vector<model::Field> values, const std::vector<model::Field> &over) -> std::vector<model::Field>
{
    for (const model::Field &field : over)
    {
        if (const auto found{std::ranges::find(values, field.name, &model::Field::name)}; found != values.end())
        {
            found->value = field.value;
        }
        else
        {
            values.push_back(field);
        }
    }
    return values;
}

// What a field has that isn't set: the prefab's value, or else the class's.
auto defaults_of(const std::string_view class_name, const std::vector<model::Field> &inherited = {})
    -> std::vector<model::Field>
{
    const model::ProbedClass *const probed{model::probe_class(class_name)};
    return with_fields(probed != nullptr ? probed->defaults : std::vector<model::Field>{}, inherited);
}

auto prefab_of(const model::EditorState &state, const model::Actor &actor) -> const model::Prefab *
{
    return state.project ? model::find_prefab(state.project->prefabs, actor.prefab) : nullptr;
}

auto draw_fields(
    model::EditorState &state,
    const model::FieldOwner &owner,
    const std::string_view class_name,
    const std::vector<model::Field> &stored,
    const std::vector<model::Field> &defaults,
    const std::string_view what) -> void
{
    if (ui::begin_property_grid(grid_id(owner.object, what).c_str()))
    {
        draw_field_rows(state, owner, class_name, stored, &defaults);
        ui::end_property_grid();
    }
}

// `instance`: the part is its root, and what was set there can go back to the prefab's. Else null.
auto draw_transform(
    model::EditorState &state,
    const model::Part &part,
    const bool can_change,
    const model::Actor *const instance) -> void
{
    if (!ui::begin_section("Transform"))
    {
        return;
    }
    ui::begin_disabled(!can_change);
    if (ui::begin_property_grid(grid_id(part.guid, "transform").c_str()))
    {
        const auto draw_row{
            [&](const char *const label,
                math::v3 model::Transform::*const member,
                const f32 speed,
                bool *const must_reset)
            {
                ui::property_label(label, nullptr, must_reset);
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
        const bool is_rotation_marked{instance != nullptr && instance->has_own_rotation};
        const bool is_scale_marked{instance != nullptr && instance->has_own_scale};
        bool must_reset_rotation{false};
        bool must_reset_scale{false};
        draw_row("Position", &model::Transform::position, 0.02f, nullptr);
        draw_row(
            "Rotation", &model::Transform::rotation_degrees, 0.5f, is_rotation_marked ? &must_reset_rotation : nullptr);
        draw_row("Scale", &model::Transform::scale, 0.01f, is_scale_marked ? &must_reset_scale : nullptr);
        if (must_reset_rotation)
        {
            report(state, model::revert_rotation(state, instance->guid));
        }
        if (must_reset_scale)
        {
            report(state, model::revert_scale(state, instance->guid));
        }
        ui::end_property_grid();
    }
    ui::end_disabled();
    ui::end_section();
}

enum class ComponentRow : u8
{
    made_by_class,
    added,
    from_prefab, // read-only
};

auto draw_component(
    model::EditorState &state,
    const model::Part &part,
    const std::string &type,
    const std::vector<model::Field> &defaults,
    const ComponentRow row) -> void
{
    const auto found{std::ranges::find(part.components, type, &model::Component::type)};
    const std::vector<model::Field> stored{
        found != part.components.end() ? found->fields : std::vector<model::Field>{}};
    const bool is_read_only{row == ComponentRow::from_prefab};
    bool must_remove{false};
    if (ui::begin_section(
            std::format("{}##{}", model::display_name(type), type).c_str(),
            row == ComponentRow::added ? &must_remove : nullptr))
    {
        ui::begin_disabled(is_read_only);
        // Nothing of the prefab's is marked as set on this actor.
        draw_fields(
            state,
            {.object = part.guid, .behavior = {}, .component = type},
            type,
            is_read_only ? std::vector<model::Field>{} : stored,
            is_read_only ? with_fields(defaults, stored) : defaults,
            type);
        ui::end_disabled();
        ui::end_section();
    }
    if (must_remove)
    {
        report(state, model::remove_component(state, part.guid, type));
    }
}

auto draw_components(model::EditorState &state, const model::Actor &actor, const model::Part &part) -> void
{
    const bool is_instance{actor.prefab.is_valid()};
    if (const model::ProbedPart *const made{model::made_part(actor, part)})
    {
        for (const model::ProbedComponent &component : made->components)
        {
            draw_component(
                state,
                part,
                component.type,
                component.defaults,
                is_instance ? ComponentRow::from_prefab : ComponentRow::made_by_class);
        }
    }
    for (const model::Component &component : part.components)
    {
        if (!model::is_made_by_class(part, component.type))
        {
            const std::vector<model::Field> *const defaults{model::component_defaults(component.type)};
            draw_component(
                state,
                part,
                component.type,
                defaults != nullptr ? *defaults : std::vector<model::Field>{},
                is_instance ? ComponentRow::from_prefab : ComponentRow::added);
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
    const bool is_instance{actor.prefab.is_valid()};
    if (is_instance)
    {
        ui::wrapped_text(ui::Color::disabled, "The parts belong to the prefab.");
    }
    if (ui::begin_property_grid(grid_id(part.guid, "part").c_str()))
    {
        draw_name(
            state,
            part.name,
            !is_instance && !model::is_made_by_class(actor, part),
            [&](const std::string &name) { return model::rename_part(state, part.guid, name); });
        draw_value("Class", part.class_name);
        draw_enabled(
            state,
            part.is_enabled,
            !is_instance,
            [&](const bool value) { return model::set_part_enabled(state, part.guid, value); });
        const std::vector<model::Field> defaults{
            defaults_of(part.class_name, is_instance ? part.fields : std::vector<model::Field>{})};
        ui::begin_disabled(is_instance);
        draw_field_rows(
            state,
            {.object = part.guid},
            part.class_name,
            is_instance ? std::vector<model::Field>{} : part.fields,
            &defaults);
        ui::end_disabled();
        ui::end_property_grid();
    }
    const bool is_root{part.guid == actor.parts.front().guid};
    draw_transform(
        state,
        part,
        !is_instance || is_root,
        is_instance && is_root && prefab_of(state, actor) != nullptr ? &actor : nullptr);
    draw_components(state, actor, part);
    if (!is_instance)
    {
        ui::separator();
        draw_add_component(state, part);
    }
}

auto draw_behavior(model::EditorState &state, const model::Actor &actor, const u32 index) -> void
{
    const model::Behavior &behavior{actor.behaviors[index]};
    const model::Prefab *const prefab{prefab_of(state, actor)};
    bool must_remove{false};
    if (ui::begin_section(
            std::format("{}##behavior {}", behavior.class_name, index).c_str(),
            actor.prefab.is_valid() ? nullptr : &must_remove))
    {
        draw_fields(
            state,
            {.object = actor.guid, .behavior = index},
            behavior.class_name,
            behavior.fields,
            defaults_of(
                behavior.class_name,
                prefab != nullptr ? model::inherited_fields(*prefab, actor, index) : std::vector<model::Field>{}),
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

// What can be done with an instance. After the panels: they change the actor that is drawn.
auto draw_instance_buttons(model::EditorState &state, const model::Actor &actor) -> void
{
    if (prefab_of(state, actor) == nullptr)
    {
        ui::wrapped_text(
            ui::Color::warning,
            "The prefab's file is missing or can't be opened. The actor is kept, and is whole again when the file is "
            "back.");
        return;
    }
    if (ui::button(ICON_LC_PACKAGE_OPEN " Edit Prefab"))
    {
        state.after_panels.emplace_back([prefab = actor.prefab](model::EditorState &s)
                                        { report(s, model::open_prefab(s, prefab)); });
    }
    ui::same_line();
    const bool has_overrides{
        actor.has_own_rotation || actor.has_own_scale || !actor.fields.empty() ||
        std::ranges::any_of(actor.behaviors, [](const model::Behavior &behavior) { return !behavior.fields.empty(); })};
    if (ui::button("Revert", has_overrides))
    {
        state.after_panels.emplace_back([guid = actor.guid](model::EditorState &s)
                                        { report(s, model::revert_instance(s, guid)); });
    }
    ui::same_line();
    if (ui::button("Unpack"))
    {
        state.after_panels.emplace_back([guid = actor.guid](model::EditorState &s)
                                        { report(s, model::unpack_instance(s, guid)); });
    }
}

auto draw_add_buttons(model::EditorState &state, const model::Actor &actor) -> void
{
    ui::separator();
    draw_add_component(state, actor.parts.front());
    ui::same_line();
    if (const auto name{draw_add_button(ICON_LC_PLUS " Behavior", model::behavior_classes())})
    {
        report(state, model::add_behavior(state, actor.guid, *name));
    }
    if (!state.prefab_session && ui::button(ICON_LC_PACKAGE " Save as Prefab"))
    {
        state.after_panels.emplace_back(
            [guid = actor.guid](model::EditorState &s)
            { report(s, model::save_as_prefab(s, guid).transform([](const model::Guid &) {})); });
    }
}

// The actor with its root: the root's transform is the actor's, and a light or a mesh is a plain actor with such a
// root.
auto draw_actor(model::EditorState &state, const model::Actor &actor) -> void
{
    const bool is_instance{actor.prefab.is_valid()};
    const bool is_opened_prefab{state.prefab_session.has_value()}; // it has its file's name, and is always enabled
    const model::Prefab *const prefab{prefab_of(state, actor)};
    if (is_instance)
    {
        draw_instance_buttons(state, actor);
    }
    if (ui::begin_property_grid(grid_id(actor.guid, "actor").c_str()))
    {
        draw_name(
            state,
            actor.name,
            !is_opened_prefab,
            [&](const std::string &name) { return model::rename_actor(state, actor.guid, name); });
        if (is_instance)
        {
            draw_value("Prefab", prefab != nullptr ? prefab->name : "missing");
        }
        draw_value("Class", actor.class_name);
        draw_enabled(
            state,
            actor.is_enabled,
            !is_opened_prefab,
            [&](const bool value) { return model::set_actor_enabled(state, actor.guid, value); });
        const std::vector<model::Field> defaults{defaults_of(
            actor.class_name,
            prefab != nullptr ? model::inherited_fields(*prefab, actor) : std::vector<model::Field>{})};
        draw_field_rows(state, {.object = actor.guid}, actor.class_name, actor.fields, &defaults);
        ui::end_property_grid();
    }
    const model::Part &root{actor.parts.front()};
    draw_transform(state, root, true, prefab != nullptr ? &actor : nullptr);
    draw_components(state, actor, root);
    for (u32 i{0}; i < actor.behaviors.size(); ++i)
    {
        draw_behavior(state, actor, i);
    }
    if (!is_instance)
    {
        draw_add_buttons(state, actor);
    }
}

auto draw_scene(model::EditorState &state, const model::ProjectScene &scene, const u32 index) -> void
{
    if (ui::begin_property_grid(("##" + scene.path).c_str()))
    {
        draw_name(
            state,
            scene.scene.name,
            !scene.problem && !state.prefab_session,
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
    if (const size_t others{state.selection.others.size()}; others != 0)
    {
        ui::text(ui::Color::disabled, std::format("{} actors are selected.", others + 1));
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
