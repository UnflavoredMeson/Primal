// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Outliner.h"

#include "Layout.h"
#include "Model/ClassProbe.h"
#include "Model/Edits.h"
#include "Model/Guid.h"
#include "Model/NewActor.h"
#include "Model/PrefabEditing.h"
#include "Model/PrefabEdits.h"
#include "Model/PrefabInstances.h"
#include "Model/Selection.h"
#include "Theme.h"
#include "Widgets.h"

#include <IconsLucide.h>

#include <algorithm>
#include <format>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace primal::editor::panels
{
namespace
{

constexpr const char *actor_payload{"actor"};
constexpr const char *part_payload{"part"};

// The tree is drawn from the project. What the user does in it waits until it is drawn.
using actions = std::vector<std::function<void(model::EditorState &)>>;

struct Drawing
{
    const model::EditorState &state;
    const model::Scene &scene;     // the active one
    std::set<model::Guid> to_open; // actors and parts with the selection in them, when it is a new one
    std::vector<model::Guid> actor_rows;
    actions todo;
};

auto icon_of(const std::string_view class_name) -> const char *
{
    if (class_name.ends_with("LightPart"))
    {
        return ICON_LC_LIGHTBULB;
    }
    if (class_name.ends_with("MeshPart"))
    {
        return ICON_LC_BOX;
    }
    return class_name.ends_with("CameraPart") ? ICON_LC_VIDEO : ICON_LC_COMPONENT;
}

auto is_renaming(const model::EditorState &state, const model::Selection &target) -> bool
{
    return state.outliner.rename && state.outliner.rename->target == target;
}

// Selects the actors from the one where the range begins to this one.
auto select_range(model::EditorState &state, const model::Guid &to) -> void
{
    const std::vector<model::Guid> &rows{state.outliner.actor_rows};
    // Another panel may have selected something else since the last click.
    const model::Guid from{
        contains(state.selection, model::select_actor(state.outliner.range_start)) ? state.outliner.range_start
                                                                                   : state.selection.actor};
    const auto first{std::ranges::find(rows, from)};
    const auto last{std::ranges::find(rows, to)};
    if (state.selection.kind != model::SelectionKind::actor || first == rows.end() || last == rows.end())
    {
        state.selection = model::select_actor(to);
        state.outliner.range_start = to;
        return;
    }
    std::vector<model::Guid> range{std::min(first, last), std::max(first, last) + 1};
    if (last < first)
    {
        std::ranges::reverse(range);
    }
    state.selection = model::select_actors(range);
    state.outliner.range_start = from;
}

auto click_actor(model::EditorState &state, const model::Guid &actor, const ui::TreeRowResult &row) -> void
{
    if (row.is_shift_down)
    {
        select_range(state, actor);
        return;
    }
    state.selection = row.is_ctrl_down ? model::toggled(state.selection, actor) : model::select_actor(actor);
    state.outliner.range_start = actor;
}

// The selected actors when the actor is one of them, else only that one.
auto with_selected(const model::EditorState &state, const model::Guid &actor) -> std::vector<model::Guid>
{
    return contains(state.selection, model::select_actor(actor)) ? model::selected_actors(state.selection)
                                                                 : std::vector{actor};
}

// A row that can be selected and renamed.
auto draw_row(const model::EditorState &state, actions &todo, const model::Selection &self, ui::TreeRow row)
    -> ui::TreeRowResult
{
    row.is_selected = contains(state.selection, self);
    if (is_renaming(state, self))
    {
        // The field takes the place of the name: only the icon stays.
        row.label.resize(row.label.find(' '));
        row.detail.clear();
    }
    const ui::TreeRowResult result{ui::tree_row(row)};
    // One of several may be the start of a drag of them all: it is selected alone once the button is up.
    const bool is_one_of_several{
        !state.selection.others.empty() && row.is_selected && !result.is_ctrl_down && !result.is_shift_down};
    if (is_one_of_several ? result.is_released : result.is_clicked)
    {
        todo.emplace_back(
            [self, result](model::EditorState &s)
            {
                if (self.kind == model::SelectionKind::actor)
                {
                    click_actor(s, self.actor, result);
                }
                else
                {
                    s.selection = self;
                }
            });
    }
    return result;
}

auto apply_rename(model::EditorState &state, const model::Selection &target, const std::string &name) -> void
{
    if (target.kind == model::SelectionKind::actor)
    {
        report(state, model::rename_actor(state, target.actor, name));
    }
    else if (target.kind == model::SelectionKind::part)
    {
        report(state, model::rename_part(state, target.part, name));
    }
    else if (state.project)
    {
        const auto scene{std::ranges::find(state.project->scenes, target.scene, &model::ProjectScene::path)};
        report(state, model::rename_scene(state, static_cast<u32>(scene - state.project->scenes.begin()), name));
    }
}

// The name's text field. After the row's menu and drags: those belong to the last widget.
auto draw_rename(
    const model::EditorState &state,
    actions &todo,
    const model::Selection &self,
    const std::string_view name) -> void
{
    const std::optional<model::OutlinerState::Rename> &rename{state.outliner.rename};
    if (!rename || rename->target != self)
    {
        return;
    }
    ui::same_line();
    std::string text{name};
    const ui::EditResult result{ui::rename_field("##rename", text, rename->is_new)};
    todo.emplace_back(
        [self, result, text](model::EditorState &s)
        {
            if (result.changed)
            {
                apply_rename(s, self, text);
            }
            if (result.ended)
            {
                s.outliner.rename.reset();
            }
            else if (s.outliner.rename)
            {
                s.outliner.rename->is_new = false;
            }
        });
}

auto rename_item(actions &todo, const model::Selection &self, const bool is_enabled = true) -> void
{
    if (ui::menu_item("Rename", "F2", is_enabled))
    {
        todo.emplace_back(
            [self](model::EditorState &s)
            {
                s.selection = self;
                start_rename(s);
            });
    }
}

// Runs the action on what is selected, when the row is a part of that, and else on the row, which is selected first.
auto selection_item(
    actions &todo,
    const model::Selection &self,
    const char *const label,
    const char *const shortcut,
    const bool is_enabled,
    void (*const run)(model::EditorState &)) -> void
{
    if (ui::menu_item(label, shortcut, is_enabled))
    {
        todo.emplace_back(
            [self, run](model::EditorState &s)
            {
                if (!contains(s.selection, self))
                {
                    s.selection = self;
                }
                run(s);
            });
    }
}

auto delete_item(actions &todo, const model::Selection &self, const bool is_enabled = true) -> void
{
    selection_item(
        todo, self, "Delete", "Del", is_enabled, [](model::EditorState &s) { report(s, model::remove_selected(s)); });
}

auto paste_item(const model::EditorState &state, actions &todo) -> void
{
    if (ui::menu_item("Paste", "Ctrl+V", can_paste(state)))
    {
        todo.emplace_back(&paste);
    }
}

auto add_at_focus(model::EditorState &state, model::Actor actor) -> void
{
    actor.parts.front().transform.position = model::active_camera(state.viewport).focus;
    report(state, model::add_actor(state, std::move(actor)).transform([](const model::Guid &) {}));
}

auto draw_prefab_menu(const model::Project &project, actions &todo) -> void
{
    if (project.prefabs.empty() || !ui::begin_menu(ICON_LC_PACKAGE " Prefabs"))
    {
        return;
    }
    for (const model::Prefab &prefab : project.prefabs)
    {
        if (ui::menu_item(prefab.name.c_str()))
        {
            todo.emplace_back(
                [guid = prefab.guid](model::EditorState &s)
                {
                    report(
                        s,
                        model::add_instance(s, guid, model::active_camera(s.viewport).focus)
                            .transform([](const model::Guid &) {}));
                });
        }
    }
    ui::end_menu();
}

auto draw_add_actor_items(const model::Project &project, actions &todo) -> void
{
    draw_prefab_menu(project, todo);
    const auto part_item{[&](const char *const label, const char *const part_class)
                         {
                             if (ui::menu_item(label))
                             {
                                 todo.emplace_back([part_class](model::EditorState &s)
                                                   { add_at_focus(s, model::make_actor_of_part(part_class)); });
                             }
                         }};
    constexpr std::string_view plain_actor{"actor::Actor"};
    if (ui::menu_item(ICON_LC_BOXES " Empty Actor"))
    {
        todo.emplace_back([plain_actor](model::EditorState &s) { add_at_focus(s, model::make_actor(plain_actor)); });
    }
    part_item(ICON_LC_BOX " Mesh", "actor::MeshPart");
    part_item(ICON_LC_VIDEO " Camera", "actor::CameraPart");
    part_item(ICON_LC_SUN " Directional Light", "actor::DirectionalLightPart");
    part_item(ICON_LC_LIGHTBULB " Point Light", "actor::PointLightPart");
    part_item(ICON_LC_LIGHTBULB " Spot Light", "actor::SpotLightPart");
    std::vector<std::string> classes{model::actor_classes()};
    std::erase(classes, plain_actor);
    if (classes.empty())
    {
        return;
    }
    ui::separator();
    for (const std::string &name : classes)
    {
        if (ui::menu_item(name.c_str()))
        {
            todo.emplace_back([name](model::EditorState &s) { add_at_focus(s, model::make_actor(name)); });
        }
    }
}

// A menu of class names that calls `add(state, name)` for the chosen one.
template <class Add>
auto draw_class_menu(actions &todo, const char *const label, const std::vector<std::string> &classes, const Add &add)
    -> void
{
    if (classes.empty() || !ui::begin_menu(label))
    {
        return;
    }
    for (const std::string &name : classes)
    {
        if (ui::menu_item(name.c_str()))
        {
            todo.emplace_back([name, add](model::EditorState &s) { add(s, name); });
        }
    }
    ui::end_menu();
}

auto draw_add_part_menu(actions &todo, const model::Guid &actor, const model::Guid &parent) -> void
{
    draw_class_menu(
        todo,
        "Add Part",
        model::part_classes(),
        [actor, parent](model::EditorState &s, const std::string &name)
        { report(s, model::add_part(s, actor, parent, name).transform([](const model::Guid &) {})); });
}

// The selected row may be in a closed one now: it is made visible again.
auto hang(model::EditorState &state, const model::edit_result &result) -> void
{
    report(state, result);
    state.outliner.shown = {};
}

// The actor, or all that are selected with it, on the part, or on none.
auto hang_actors(model::EditorState &state, const std::string_view dropped, const model::Guid &part) -> void
{
    const model::Guid actor{model::guid_from_text(dropped).value_or(model::Guid{})};
    hang(state, model::attach_actors(state, with_selected(state, actor), part));
}

// An actor or a part that was dropped on the part.
auto take_drops(actions &todo, const model::Guid &part) -> void
{
    if (const auto actor{ui::drop_target(actor_payload)})
    {
        todo.emplace_back([part, dropped = *actor](model::EditorState &s) { hang_actors(s, dropped, part); });
    }
    if (const auto dropped{ui::drop_target(part_payload)})
    {
        todo.emplace_back([part, guid = model::guid_from_text(*dropped).value_or(model::Guid{})](model::EditorState &s)
                          { hang(s, model::set_part_parent(s, guid, part)); });
    }
}

auto draw_actor(Drawing &drawing, const model::Actor &actor, bool is_parent_enabled) -> void;

auto draw_part(Drawing &drawing, const model::Actor &actor, const model::Part &part, const bool is_parent_enabled)
    -> void
{
    const bool is_enabled{is_parent_enabled && part.is_enabled};
    const bool has_children{
        std::ranges::contains(actor.parts, part.guid, &model::Part::parent) ||
        std::ranges::contains(drawing.scene.actors, part.guid, &model::Actor::attached_to)};
    const model::Selection self{model::select_part(actor.guid, part.guid)};
    const ui::TreeRowResult row{draw_row(
        drawing.state,
        drawing.todo,
        self,
        {.id = to_text(part.guid),
         .label = std::format("{} {}", icon_of(part.class_name), part.name),
         .detail = part.class_name,
         .is_dimmed = !is_enabled,
         .has_children = has_children,
         .is_open_by_default = true,
         .must_open = drawing.to_open.contains(part.guid)})};
    const bool is_instance{actor.prefab.is_valid()}; // its parts are the prefab's
    const bool is_fixed{is_instance || model::is_made_by_class(actor, part)};
    if (row.is_double_clicked && !is_fixed)
    {
        drawing.todo.emplace_back(&start_rename);
    }
    if (!is_fixed)
    {
        ui::drag_source(part_payload, to_text(part.guid), part.name);
    }
    take_drops(drawing.todo, part.guid);
    if (ui::begin_context_menu("##part menu"))
    {
        if (!is_instance)
        {
            draw_add_part_menu(drawing.todo, actor.guid, part.guid);
        }
        rename_item(drawing.todo, self, !is_fixed);
        delete_item(drawing.todo, self, !is_fixed);
        ui::end_context_menu();
    }
    draw_rename(drawing.state, drawing.todo, self, part.name);
    if (!row.is_open)
    {
        return;
    }
    for (const model::Part &child : actor.parts)
    {
        if (child.parent == part.guid)
        {
            draw_part(drawing, actor, child, is_enabled);
        }
    }
    for (const model::Actor &attached : drawing.scene.actors)
    {
        if (attached.attached_to == part.guid)
        {
            draw_actor(drawing, attached, is_enabled);
        }
    }
    ui::end_tree_row();
}

auto draw_behavior(Drawing &drawing, const model::Actor &actor, const u32 index) -> void
{
    const model::Behavior &behavior{actor.behaviors[index]};
    const model::Selection self{model::select_behavior(actor.guid, index)};
    const ui::TreeRowResult row{draw_row(
        drawing.state,
        drawing.todo,
        self,
        {.id = std::format("behavior {}", index), .label = std::format("{} {}", ICON_LC_COG, behavior.class_name)})};
    if (ui::begin_context_menu("##behavior menu"))
    {
        delete_item(drawing.todo, self, !actor.prefab.is_valid());
        ui::end_context_menu();
    }
    if (row.is_open)
    {
        ui::end_tree_row();
    }
}

// What the row says about the actor: its class, or its prefab.
auto detail_of(const Drawing &drawing, const model::Actor &actor) -> std::string
{
    if (!actor.prefab.is_valid() || !drawing.state.project)
    {
        return actor.class_name;
    }
    const model::Prefab *const prefab{model::find_prefab(drawing.state.project->prefabs, actor.prefab)};
    return prefab != nullptr ? prefab->name : "missing prefab";
}

auto draw_prefab_items(actions &todo, const model::Actor &actor) -> void
{
    if (!actor.prefab.is_valid())
    {
        if (ui::menu_item("Save as Prefab"))
        {
            todo.emplace_back([guid = actor.guid](model::EditorState &s)
                              { report(s, model::save_as_prefab(s, guid).transform([](const model::Guid &) {})); });
        }
        return;
    }
    const bool is_there{!model::is_prefab_missing(actor)};
    if (ui::menu_item("Edit Prefab", nullptr, is_there))
    {
        todo.emplace_back([prefab = actor.prefab](model::EditorState &s) { report(s, model::open_prefab(s, prefab)); });
    }
    if (ui::menu_item("Unpack Prefab", nullptr, is_there))
    {
        todo.emplace_back([guid = actor.guid](model::EditorState &s) { report(s, model::unpack_instance(s, guid)); });
    }
}

auto draw_actor(Drawing &drawing, const model::Actor &actor, const bool is_parent_enabled) -> void
{
    const bool is_instance{actor.prefab.is_valid()};
    const bool is_opened_prefab{drawing.state.prefab_session.has_value()};
    const bool is_enabled{is_parent_enabled && actor.is_enabled};
    const model::Selection self{model::select_actor(actor.guid)};
    drawing.actor_rows.push_back(actor.guid);
    const ui::TreeRowResult row{draw_row(
        drawing.state,
        drawing.todo,
        self,
        {.id = to_text(actor.guid),
         .label = std::format(
             "{} {}",
             !is_instance                      ? ICON_LC_BOXES
             : model::is_prefab_missing(actor) ? ICON_LC_PACKAGE_X
                                               : ICON_LC_PACKAGE,
             actor.name),
         .detail = detail_of(drawing, actor),
         .is_dimmed = !is_enabled,
         .has_children = true,
         .must_open = drawing.to_open.contains(actor.guid)})};
    if (row.is_double_clicked)
    {
        drawing.todo.emplace_back(&start_rename);
    }
    const size_t dragged{with_selected(drawing.state, actor.guid).size()};
    ui::drag_source(actor_payload, to_text(actor.guid), dragged == 1 ? actor.name : std::format("{} actors", dragged));
    take_drops(drawing.todo, actor.parts.front().guid);
    if (ui::begin_context_menu("##actor menu"))
    {
        if (!is_instance)
        {
            draw_add_part_menu(drawing.todo, actor.guid, {});
            draw_class_menu(
                drawing.todo,
                "Add Behavior",
                model::behavior_classes(),
                [guid = actor.guid](model::EditorState &s, const std::string &name)
                { report(s, model::add_behavior(s, guid, name)); });
        }
        if (!is_opened_prefab)
        {
            draw_prefab_items(drawing.todo, actor);
        }
        if (ui::menu_item("Detach", nullptr, actor.attached_to.is_valid()))
        {
            drawing.todo.emplace_back([guid = actor.guid](model::EditorState &s)
                                      { report(s, model::attach_actors(s, with_selected(s, guid), {})); });
        }
        ui::separator();
        selection_item(drawing.todo, self, "Cut", "Ctrl+X", !is_opened_prefab, &cut_selected);
        selection_item(drawing.todo, self, "Copy", "Ctrl+C", !is_opened_prefab, &copy_selected);
        paste_item(drawing.state, drawing.todo);
        selection_item(drawing.todo, self, "Duplicate", "Ctrl+D", !is_opened_prefab, &duplicate_selected);
        ui::separator();
        rename_item(drawing.todo, self, !is_opened_prefab);
        delete_item(drawing.todo, self, !is_opened_prefab);
        ui::end_context_menu();
    }
    draw_rename(drawing.state, drawing.todo, self, actor.name);
    if (!row.is_open)
    {
        return;
    }
    draw_part(drawing, actor, actor.parts.front(), is_enabled);
    for (u32 i{0}; i < actor.behaviors.size(); ++i)
    {
        draw_behavior(drawing, actor, i);
    }
    ui::end_tree_row();
}

// Everything that has the selected object in it.
auto ancestors_of(const model::Scene &scene, const model::Selection &selection) -> std::set<model::Guid>
{
    std::set<model::Guid> ancestors;
    const model::Actor *actor{model::find_actor(scene, selection.actor)};
    model::Guid at{selection.part};
    if (actor != nullptr && selection.kind != model::SelectionKind::actor)
    {
        ancestors.insert(actor->guid);
    }
    while (actor != nullptr)
    {
        while (at.is_valid())
        {
            const auto part{std::ranges::find(actor->parts, at, &model::Part::guid)};
            at = part == actor->parts.end() ? model::Guid{} : part->parent;
            ancestors.insert(at);
        }
        at = actor->attached_to;
        actor = at.is_valid() ? model::owner_of(scene, at) : nullptr;
        if (actor != nullptr)
        {
            ancestors.insert({at, actor->guid});
        }
    }
    return ancestors;
}

auto draw_scene(
    const model::EditorState &state,
    const model::Project &project,
    const u32 index,
    actions &todo,
    std::vector<model::Guid> &actor_rows) -> void
{
    const model::ProjectScene &entry{project.scenes[index]};
    const bool is_active{index == project.active_scene};
    const model::Selection self{model::select_scene(entry.path)};
    const std::string &name{entry.problem ? entry.path : entry.scene.name};
    const ui::TreeRowResult row{draw_row(
        state,
        todo,
        self,
        {.id = entry.path,
         .label = std::format("{} {}", ICON_LC_CLAPPERBOARD, name),
         .detail = entry.problem ? "can't be opened" : "",
         .is_dimmed = !is_active,
         .is_accented = is_active,
         .has_children = is_active && !entry.scene.actors.empty(),
         .is_open_by_default = true,
         .must_open = is_active && state.selection != state.outliner.shown})};
    const auto open{[index](model::EditorState &s) { report(s, model::set_active_scene(s, index)); }};
    if (row.is_double_clicked && !is_active)
    {
        todo.emplace_back(open);
    }
    if (const auto actor{is_active ? ui::drop_target(actor_payload) : std::nullopt})
    {
        todo.emplace_back([dropped = *actor](model::EditorState &s) { hang_actors(s, dropped, {}); });
    }
    if (ui::begin_context_menu("##scene menu"))
    {
        if (ui::menu_item("Open", nullptr, !is_active))
        {
            todo.emplace_back(open);
        }
        if (is_active && !entry.problem && !state.prefab_session && ui::begin_menu("Add Actor"))
        {
            draw_add_actor_items(project, todo);
            ui::end_menu();
        }
        if (is_active)
        {
            paste_item(state, todo);
        }
        rename_item(todo, self, !entry.problem && !state.prefab_session);
        delete_item(todo, self, project.scenes.size() > 1);
        ui::end_context_menu();
    }
    draw_rename(state, todo, self, name);
    if (!row.is_open)
    {
        return;
    }
    if (is_active)
    {
        Drawing drawing{.state = state, .scene = entry.scene, .to_open = {}, .actor_rows = {}, .todo = {}};
        if (state.selection != state.outliner.shown)
        {
            drawing.to_open = ancestors_of(entry.scene, state.selection);
            for (const model::Guid &actor : state.selection.others)
            {
                drawing.to_open.merge(ancestors_of(entry.scene, model::select_actor(actor)));
            }
        }
        for (const model::Actor &actor : entry.scene.actors)
        {
            if (!actor.attached_to.is_valid())
            {
                draw_actor(drawing, actor, true);
            }
        }
        std::ranges::move(drawing.todo, std::back_inserter(todo));
        actor_rows = std::move(drawing.actor_rows);
    }
    ui::end_tree_row();
}

auto draw_toolbar(const model::EditorState &state, const model::Project &project, actions &todo) -> void
{
    const bool can_add{
        !state.prefab_session && project.active_scene < project.scenes.size() &&
        !project.scenes[project.active_scene].problem};
    if (ui::begin_menu_button(ICON_LC_PLUS " Add Actor", can_add))
    {
        draw_add_actor_items(project, todo);
        ui::end_context_menu();
    }
}

}

auto draw_outliner(model::EditorState &state) -> void
{
    if (!state.project)
    {
        ui::text(ui::Color::disabled, "No project is open.");
        return;
    }
    if (state.outliner.rename &&
        model::resolve(*state.project, state.outliner.rename->target).scene == nullptr) // it was removed
    {
        state.outliner.rename.reset();
    }
    actions todo;
    std::vector<model::Guid> actor_rows;
    const model::Project &project{*state.project};
    draw_toolbar(state, project, todo);
    ui::separator();
    if (ui::begin_region("##tree"))
    {
        for (u32 i{0}; i < project.scenes.size(); ++i)
        {
            draw_scene(state, project, i, todo, actor_rows);
        }
        if (ui::begin_empty_space_menu("##outliner menu"))
        {
            if (ui::menu_item("New Scene", nullptr, !state.prefab_session))
            {
                todo.emplace_back(&add_new_scene);
            }
            paste_item(state, todo);
            ui::end_context_menu();
        }
        if (const auto actor{ui::free_space_drop_target(actor_payload)})
        {
            todo.emplace_back([dropped = *actor](model::EditorState &s) { hang_actors(s, dropped, {}); });
        }
    }
    ui::end_region();
    state.outliner.shown = state.selection;
    state.outliner.actor_rows = std::move(actor_rows);
    // After every panel: a text field in another one still belongs to what was selected.
    std::ranges::move(todo, std::back_inserter(state.after_panels));
}

auto can_rename_selected(const model::EditorState &state) -> bool
{
    if (!state.project)
    {
        return false;
    }
    const model::Selected selected{model::resolve(*state.project, state.selection)};
    switch (state.selection.kind)
    {
        case model::SelectionKind::scene:
            return selected.scene != nullptr && !selected.scene->problem && !state.prefab_session;
        case model::SelectionKind::actor:
            return selected.actor != nullptr && state.selection.others.empty() && !state.prefab_session;
        case model::SelectionKind::part:
            return selected.part != nullptr && !selected.actor->prefab.is_valid() &&
                   !model::is_made_by_class(*selected.actor, *selected.part);
        case model::SelectionKind::none:
        case model::SelectionKind::behavior: return false;
    }
    return false;
}

auto start_rename(model::EditorState &state) -> void
{
    if (can_rename_selected(state))
    {
        state.outliner.rename = {.target = state.selection};
    }
}

auto add_new_scene(model::EditorState &state) -> void
{
    const model::edit_result added{model::add_scene(state, "New Scene")};
    report(state, added);
    if (added)
    {
        start_rename(state);
    }
}

auto can_paste(const model::EditorState &state) -> bool
{
    if (!state.project || state.prefab_session)
    {
        return false;
    }
    const model::Project &project{*state.project};
    return project.active_scene < project.scenes.size() && !project.scenes[project.active_scene].problem;
}

auto can_copy_selected(const model::EditorState &state) -> bool
{
    return can_paste(state) && state.selection.kind == model::SelectionKind::actor;
}

auto duplicate_selected(model::EditorState &state) -> void
{
    report(state, model::duplicate_actors(state, model::selected_actors(state.selection)));
}

auto copy_selected(model::EditorState &state) -> void
{
    report(
        state,
        model::copy_actors(state, model::selected_actors(state.selection))
            .transform([](const std::string &text) { ui::set_clipboard_text(text); }));
}

auto cut_selected(model::EditorState &state) -> void
{
    report(
        state,
        model::cut_actors(state, model::selected_actors(state.selection))
            .transform([](const std::string &text) { ui::set_clipboard_text(text); }));
}

auto paste(model::EditorState &state) -> void
{
    report(state, model::paste_actors(state, ui::clipboard_text()));
}

}
