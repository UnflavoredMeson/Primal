// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "Project.h"
#include "Scene.h"
#include "Selection.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Undo and redo. A command is a step as data: what it changes, before and after. Doing it writes the one and undoing it
// the other, so an undo can't forget anything, and commands of one drag merge by keeping the first "before" and the
// last "after".
namespace primal::editor::model
{

// An actor of the active scene, by its place in the list at that moment. Without `before` it is inserted there, without
// `after` it is removed.
struct ActorChange
{
    u32 index{0};
    std::optional<Actor> before;
    std::optional<Actor> after;
};

// The same for a scene in the project's list.
struct SceneChange
{
    u32 index{0};
    std::optional<ProjectScene> before;
    std::optional<ProjectScene> after;
};

// Changes scenes or actors, not both.
struct Command
{
    std::string label; // "Undo <label>" in the Edit menu
    // Commands in a row with the same key are one step until end_merge(). 0 never merges. Only for commands that change
    // actors, and neither add nor remove any.
    u64 merge_key{0};
    std::optional<SceneChange> scene;
    u32 active_scene_before{0};
    u32 active_scene_after{0};
    std::vector<ActorChange> actors; // made in this order, and undone in the opposite one
    Selection selection_before;      // execute() sets it
    // Empty: what is left of the selection, which execute() finds out.
    std::optional<Selection> selection_after;
};

class History
{
  public:
    // Does the command. What was undone before can't be redone any more.
    auto execute(Project &project, Selection &selection, Command command) -> void;
    // The drag or the typing is over. A step that ends where it began is dropped.
    auto end_merge() -> void;
    // False when there is nothing to undo or redo.
    auto undo(Project &project, Selection &selection) -> bool;
    auto redo(Project &project, Selection &selection) -> bool;

    [[nodiscard]] auto can_undo() const -> bool
    {
        return !_undo.empty();
    }
    [[nodiscard]] auto can_redo() const -> bool
    {
        return !_redo.empty();
    }
    // Empty when there is none.
    [[nodiscard]] auto undo_label() const -> std::string_view;
    [[nodiscard]] auto redo_label() const -> std::string_view;

    // Names the project's content: the same number means the same content. 0 is the start.
    [[nodiscard]] auto version() const -> u64
    {
        return _undo.empty() ? 0 : _undo.back().version;
    }

  private:
    struct Step
    {
        Command command;
        u64 version{0};
    };

    std::vector<Step> _undo;
    std::vector<Step> _redo;
    u64 _last_version{0}; // a number is never used again
    bool _is_merging{false};
};

}
