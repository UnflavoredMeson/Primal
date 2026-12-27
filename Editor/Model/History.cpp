// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "History.h"

#include <algorithm>
#include <cassert>
#include <ranges>
#include <utility>

namespace primal::editor::model
{
namespace
{

// `from` and `to` are the change's before and after, or the other way round to undo it.
template <class T>
auto change_list(std::vector<T> &list, const u32 index, const std::optional<T> &from, const std::optional<T> &to)
    -> void
{
    if (from && to)
    {
        list[index] = *to;
    }
    else if (to)
    {
        list.insert(list.begin() + index, *to);
    }
    else if (from)
    {
        list.erase(list.begin() + index);
    }
}

auto apply(Project &project, const Command &command) -> void
{
    if (const auto &scene{command.scene})
    {
        change_list(project.scenes, scene->index, scene->before, scene->after);
    }
    project.active_scene = command.active_scene_after;
    for (const ActorChange &change : command.actors)
    {
        change_list(project.scenes[project.active_scene].scene.actors, change.index, change.before, change.after);
    }
}

auto revert(Project &project, const Command &command) -> void
{
    for (const ActorChange &change : command.actors | std::views::reverse)
    {
        change_list(project.scenes[project.active_scene].scene.actors, change.index, change.after, change.before);
    }
    if (const auto &scene{command.scene})
    {
        change_list(project.scenes, scene->index, scene->after, scene->before);
    }
    project.active_scene = command.active_scene_before;
}

}

auto History::execute(Project &project, Selection &selection, Command command) -> void
{
    const bool merges{
        _is_merging && command.merge_key != 0 && !_undo.empty() && _undo.back().command.merge_key == command.merge_key};
    if (!merges)
    {
        end_merge();
    }
    apply(project, command);
    command.selection_before = std::exchange(
        selection, command.selection_after ? *command.selection_after : closest_selection(project, selection));
    command.selection_after = selection;
    _redo.clear();
    if (!merges)
    {
        _is_merging = command.merge_key != 0;
        _undo.push_back({.command = std::move(command), .version = ++_last_version});
        return;
    }
    Step &step{_undo.back()};
    assert(!command.scene);
    // They change actors where they are, so an index is the same actor in both.
    for (ActorChange &change : command.actors)
    {
        assert(change.before && change.after);
        const auto known{std::ranges::find(step.command.actors, change.index, &ActorChange::index)};
        if (known != step.command.actors.end())
        {
            known->after = std::move(change.after);
        }
        else
        {
            step.command.actors.push_back(std::move(change));
        }
    }
    step.command.selection_after = std::move(command.selection_after);
    step.version = ++_last_version;
}

auto History::end_merge() -> void
{
    if (!std::exchange(_is_merging, false))
    {
        return;
    }
    if (std::ranges::all_of(
            _undo.back().command.actors, [](const ActorChange &change) { return change.before == change.after; }))
    {
        _undo.pop_back();
    }
}

auto History::undo(Project &project, Selection &selection) -> bool
{
    end_merge();
    if (_undo.empty())
    {
        return false;
    }
    _redo.push_back(std::move(_undo.back()));
    _undo.pop_back();
    const Command &command{_redo.back().command};
    revert(project, command);
    selection = command.selection_before;
    return true;
}

auto History::redo(Project &project, Selection &selection) -> bool
{
    end_merge();
    if (_redo.empty())
    {
        return false;
    }
    _undo.push_back(std::move(_redo.back()));
    _redo.pop_back();
    const Command &command{_undo.back().command};
    apply(project, command);
    selection = command.selection_after.value_or(Selection{});
    return true;
}

auto History::undo_label() const -> std::string_view
{
    return _undo.empty() ? std::string_view{} : std::string_view{_undo.back().command.label};
}

auto History::redo_label() const -> std::string_view
{
    return _redo.empty() ? std::string_view{} : std::string_view{_redo.back().command.label};
}

}
