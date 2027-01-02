// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Details.h"

#include "EngineAPI/Reflection.h"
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
#include "Model/Scene.h"
#include "Model/Selection.h"
#include "Model/SharedValues.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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

// For lists that are computed: GCC Release takes the owner's text for uninitialized when that is done inside of the
// object's initializer, where it may throw.
auto make_source(model::FieldOwner owner, std::vector<model::Field> stored, std::vector<model::Field> defaults)
    -> FieldSource
{
    return {.owner = std::move(owner), .stored = std::move(stored), .defaults = std::move(defaults)};
}

auto draw_fields(
    model::EditorState &state,
    const std::string_view class_name,
    const std::span<const FieldSource> sources,
    const std::string &id) -> void
{
    if (ui::begin_property_grid(id.c_str()))
    {
        draw_field_rows(state, class_name, sources);
        ui::end_property_grid();
    }
}

struct TransformRow
{
    const char *label;
    math::v3 model::Transform::*member;
    f32 speed;
};
constexpr TransformRow position_row{.label = "Position", .member = &model::Transform::position, .speed = 0.02f};
constexpr TransformRow rotation_row{.label = "Rotation", .member = &model::Transform::rotation_degrees, .speed = 0.5f};
constexpr TransformRow scale_row{.label = "Scale", .member = &model::Transform::scale, .speed = 0.01f};

// Of one part or of several: an axis that differs is mixed, and an edit starts from the last one's.
auto draw_transform_row(
    model::EditorState &state,
    const std::span<const model::PartTransform> parts,
    const TransformRow &row,
    bool *const must_reset = nullptr) -> void
{
    ui::property_label(row.label, nullptr, must_reset);
    constexpr std::array axes{&math::v3::x, &math::v3::y, &math::v3::z};
    const math::v3 &start{parts.back().transform.*row.member};
    std::array values{start.x, start.y, start.z};
    u32 mixed{0};
    for (u32 i{0}; i < axes.size(); ++i)
    {
        const bool is_same{std::ranges::all_of(
            parts,
            [&](const model::PartTransform &part) { return part.transform.*row.member.*axes.at(i) == values.at(i); })};
        mixed |= is_same ? 0u : 1u << i;
    }
    const ui::EditResult result{ui::axis_fields(std::format("##{}", row.label).c_str(), values, row.speed, mixed)};
    if (result.changed)
    {
        std::vector<model::PartTransform> changed{parts.begin(), parts.end()};
        for (model::PartTransform &part : changed)
        {
            for (u32 i{0}; i < axes.size(); ++i)
            {
                if ((result.axes & (1u << i)) != 0)
                {
                    part.transform.*row.member.*axes.at(i) = values.at(i);
                }
            }
        }
        report(state, model::set_transforms(state, changed));
    }
    if (result.ended)
    {
        model::end_merge(state);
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
        const std::array parts{model::PartTransform{.part = part.guid, .transform = part.transform}};
        const bool is_rotation_marked{instance != nullptr && instance->has_own_rotation};
        const bool is_scale_marked{instance != nullptr && instance->has_own_scale};
        bool must_reset_rotation{false};
        bool must_reset_scale{false};
        draw_transform_row(state, parts, position_row);
        draw_transform_row(state, parts, rotation_row, is_rotation_marked ? &must_reset_rotation : nullptr);
        draw_transform_row(state, parts, scale_row, is_scale_marked ? &must_reset_scale : nullptr);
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
        FieldSource source{make_source(
            {.object = part.guid, .behavior = {}, .component = type},
            is_read_only ? std::vector<model::Field>{} : stored,
            is_read_only ? with_fields(defaults, stored) : defaults)};
        source.assets = found != part.components.end() ? found->assets : std::vector<model::AssetField>{};
        source.is_from_prefab = is_read_only;
        draw_fields(state, type, std::span{&source, 1}, grid_id(part.guid, type));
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
        const std::vector<model::Field> none{};
        const FieldSource source{make_source(
            {.object = part.guid},
            is_instance ? none : part.fields,
            defaults_of(part.class_name, is_instance ? part.fields : none))};
        ui::begin_disabled(is_instance);
        draw_field_rows(state, part.class_name, std::span{&source, 1});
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

auto source_of(const model::EditorState &state, const model::Actor &actor) -> FieldSource
{
    const model::Prefab *const prefab{prefab_of(state, actor)};
    return {
        .owner = {.object = actor.guid},
        .stored = actor.fields,
        .defaults = defaults_of(
            actor.class_name,
            prefab != nullptr ? model::inherited_fields(*prefab, actor) : std::vector<model::Field>{})};
}

auto source_of(const model::EditorState &state, const model::Actor &actor, const u32 behavior) -> FieldSource
{
    const model::Prefab *const prefab{prefab_of(state, actor)};
    return {
        .owner = {.object = actor.guid, .behavior = behavior},
        .stored = actor.behaviors[behavior].fields,
        .defaults = defaults_of(
            actor.behaviors[behavior].class_name,
            prefab != nullptr ? model::inherited_fields(*prefab, actor, behavior) : std::vector<model::Field>{})};
}

auto draw_behavior(model::EditorState &state, const model::Actor &actor, const u32 index) -> void
{
    const model::Behavior &behavior{actor.behaviors[index]};
    bool must_remove{false};
    if (ui::begin_section(
            std::format("{}##behavior {}", behavior.class_name, index).c_str(),
            actor.prefab.is_valid() ? nullptr : &must_remove))
    {
        const FieldSource source{source_of(state, actor, index)};
        draw_fields(
            state, behavior.class_name, std::span{&source, 1}, grid_id(actor.guid, std::format("behavior {}", index)));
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
        const FieldSource source{source_of(state, actor)};
        draw_field_rows(state, actor.class_name, std::span{&source, 1});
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

// One of the components that every actor's root has.
auto draw_shared_component(
    model::EditorState &state,
    const std::span<const model::Actor> actors,
    const std::string &type,
    const std::string &id) -> void
{
    if (!ui::begin_section(std::format("{}##{}", model::display_name(type), type).c_str()))
    {
        return;
    }
    std::vector<FieldSource> sources;
    sources.reserve(actors.size());
    for (const model::Actor &actor : actors)
    {
        const model::Part &root{actor.parts.front()};
        const auto found{std::ranges::find(root.components, type, &model::Component::type)};
        const std::vector<model::Field> *made{model::made_component(actor, root, type)};
        made = made != nullptr ? made : model::component_defaults(type);
        FieldSource source{make_source(
            {.object = root.guid, .behavior = {}, .component = type},
            found != root.components.end() ? found->fields : std::vector<model::Field>{},
            made != nullptr ? *made : std::vector<model::Field>{})};
        source.assets = found != root.components.end() ? found->assets : std::vector<model::AssetField>{};
        source.is_from_prefab = actor.prefab.is_valid();
        if (source.is_from_prefab)
        {
            source.defaults = with_fields(std::move(source.defaults), std::exchange(source.stored, {}));
        }
        sources.push_back(std::move(source));
    }
    const bool has_instance{
        std::ranges::any_of(actors, [](const model::Actor &actor) { return actor.prefab.is_valid(); })};
    if (has_instance)
    {
        ui::wrapped_text(ui::Color::disabled, "The components of an instance belong to its prefab.");
    }
    ui::begin_disabled(has_instance);
    draw_fields(state, type, sources, std::format("{} {}", id, type));
    ui::end_disabled();
    ui::end_section();
}

// What all of the actors have. An edit goes to every one of them. The last one is the main one.
auto draw_several(model::EditorState &state, const std::span<const model::Actor> actors) -> void
{
    ui::text(ui::Color::disabled, std::format("{} actors are selected.", actors.size()));
    std::string guids;
    std::vector<model::Guid> all;
    std::vector<model::PartTransform> roots;
    for (const model::Actor &actor : actors)
    {
        guids += to_text(actor.guid);
        all.push_back(actor.guid);
        roots.push_back({.part = actor.parts.front().guid, .transform = actor.parts.front().transform});
    }
    // As in grid_id(): another selection has other widgets.
    const std::string id{std::format("##{:x}", reflect::name_hash(guids))};
    const model::Actor &main{actors.back()};
    const auto all_have{[&](const auto member)
                        {
                            return std::ranges::all_of(
                                actors, [&](const model::Actor &actor) { return actor.*member == main.*member; });
                        }};
    const bool is_one_class{all_have(&model::Actor::class_name)};
    if (ui::begin_property_grid((id + " actors").c_str()))
    {
        draw_value("Class", is_one_class ? std::string_view{main.class_name} : "-");
        ui::begin_mixed(!all_have(&model::Actor::is_enabled));
        draw_enabled(
            state,
            main.is_enabled,
            true,
            [&](const bool value) { return model::set_actors_enabled(state, all, value); });
        ui::end_mixed();
        if (is_one_class)
        {
            std::vector<FieldSource> sources;
            std::ranges::transform(
                actors,
                std::back_inserter(sources),
                [&](const model::Actor &actor) { return source_of(state, actor); });
            draw_field_rows(state, main.class_name, sources);
        }
        ui::end_property_grid();
    }
    if (ui::begin_section("Transform"))
    {
        if (ui::begin_property_grid((id + " transform").c_str()))
        {
            draw_transform_row(state, roots, position_row);
            draw_transform_row(state, roots, rotation_row);
            draw_transform_row(state, roots, scale_row);
            ui::end_property_grid();
        }
        ui::end_section();
    }
    const std::vector<std::string> components{model::shared_components(actors)};
    for (const std::string &type : components)
    {
        draw_shared_component(state, actors, type, id);
    }
    const std::vector<model::SharedBehavior> behaviors{model::shared_behaviors(actors)};
    for (size_t i{0}; i < behaviors.size(); ++i)
    {
        const auto &[class_name, indices]{behaviors[i]};
        if (ui::begin_section(std::format("{}##behavior {}", class_name, i).c_str()))
        {
            std::vector<FieldSource> sources;
            sources.reserve(actors.size());
            for (size_t actor{0}; actor < actors.size(); ++actor)
            {
                sources.push_back(source_of(state, actors[actor], indices[actor]));
            }
            draw_fields(state, class_name, sources, std::format("{} behavior {}", id, i));
            ui::end_section();
        }
    }
    const bool is_all{std::ranges::all_of(
        actors,
        [&](const model::Actor &actor)
        {
            return actor.behaviors.size() == behaviors.size() &&
                   model::component_types_of(actor, actor.parts.front()).size() == components.size();
        })};
    if (!is_all)
    {
        ui::wrapped_text(ui::Color::disabled, "Components and behaviors that only some of them have aren't shown.");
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
    // Drawn from copies: the edits change the scene while the rest of the panel is drawn.
    if (!state.selection.others.empty())
    {
        std::vector<model::Actor> actors;
        for (const model::Guid &guid : model::selected_actors(state.selection))
        {
            if (const model::Actor *const actor{model::find_actor(selected.scene->scene, guid)})
            {
                actors.push_back(*actor);
            }
        }
        draw_several(state, actors);
        return;
    }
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
