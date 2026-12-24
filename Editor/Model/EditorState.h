// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "EditorCamera.h"
#include "GizmoDrag.h"
#include "Graphics/Renderer.h"
#include "Guid.h"
#include "History.h"
#include "LogView.h"
#include "NewProject.h"
#include "Platform/Window.h"
#include "Project.h"
#include "RecentProjects.h"
#include "Scene.h"
#include "Selection.h"
#include "Utilities/MathTypes.h"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Everything the editor's panels show and change. The app makes one; panels keep nothing of their own.
namespace primal::editor::model
{

struct ViewportState
{
    graphics::Surface surface; // made and resized by the app
    math::u32v2 wanted_size{}; // the panel's size in pixels; (0, 0) until it was drawn once
    bool is_visible{false};    // drawn in this frame: nothing is rendered for a closed or hidden panel
};

enum class BrowserTab : u8
{
    open,
    new_project,
};

// The project browser: what it lists, and what the user typed and chose in it.
struct BrowserState
{
    struct RecentEntry
    {
        RecentProject project;
        bool is_there{false}; // its file, when the list was read
    };

    bool is_shown{true};
    BrowserTab tab{BrowserTab::open};
    bool are_lists_current{false}; // false: read again when the browser is drawn
    std::vector<RecentEntry> recent;
    u32 selected_recent{0};
    std::vector<ProjectTemplate> templates;
    u32 selected_template{0};

    std::string new_name{"NewProject"};
    std::string new_location; // UTF-8
    // The name and location that were checked last, and what is wrong with them: looking at the disk in every frame
    // would hold the editor on a slow drive.
    std::optional<std::string> checked_name;
    std::string checked_location;
    std::optional<NewProjectError> new_problem;
};

struct OutlinerState
{
    // The name being changed, of a scene, an actor or a part.
    struct Rename
    {
        Selection target;
        bool is_new{true}; // not drawn yet
    };
    std::optional<Rename> rename;
    Selection shown; // the selection when the tree was drawn last: another one is made visible
};

// Something that leaves the open project.
struct ProjectAction
{
    enum class Type : u8
    {
        open,         // `file`
        create,       // what the browser's New Project tab says
        close_prefab, // back to the project's scenes
        exit,
    };
    Type type{Type::exit};
    std::filesystem::path file{};
};

// The project's scenes with everything that belongs to them, while a prefab is edited in their place.
struct PrefabSession
{
    Guid prefab;
    Actor light; // shown with the prefab, and not a part of it
    std::vector<ProjectScene> scenes;
    u32 active_scene{0};
    History history;
    u64 saved_version{0};
    Selection selection;
    EditorCamera camera{};
};

struct EditorState
{
    std::optional<Project> project;
    History history;
    u64 saved_version{0};                    // the history's when the project was opened or saved, see is_modified()
    static constexpr u64 never_saved{~0ull}; // a saved_version for changes that no step stands for
    Selection selection{};
    std::optional<PrefabSession> prefab_session; // see PrefabEditing.h
    BrowserState browser;
    std::optional<ProjectAction> prompt; // waits for the user's answer about the unsaved changes
    std::string problem;                 // what went wrong last, shown in the browser, the prompt or the menu bar
    // What a file dialog chose; the next frame acts on it.
    std::optional<std::filesystem::path> chosen_project;
    std::optional<std::filesystem::path> chosen_location;

    std::filesystem::path recent_projects_file;
    std::filesystem::path templates_folder;
    platform::Window window; // the file dialogs' parent

    OutlinerState outliner;
    // What the panels want done once all of them are drawn: they draw from the project that it changes.
    std::vector<std::function<void(EditorState &)>> after_panels;

    LogView log;
    LogFilter log_filter{};
    bool log_follows_end{true};

    EditorCamera camera{};
    ViewportState viewport{};
    GizmoState gizmo{};

    bool is_layout_checked{false};      // whether the layout file knows every panel
    bool is_layout_reset_wanted{false}; // the next frame docks the panels as at the first start
    bool is_exit_wanted{false};
};

// The scene that is open, or null: without a project, or when its file couldn't be read.
[[nodiscard]] inline auto active_scene(const EditorState &state) -> const Scene *
{
    if (!state.project || state.project->active_scene >= state.project->scenes.size())
    {
        return nullptr;
    }
    const ProjectScene &active{state.project->scenes[state.project->active_scene]};
    return active.problem ? nullptr : &active.scene;
}

// The time a frame moves things by. A file dialog or a debugger can hold the editor for minutes between two frames,
// and the camera must not jump that far.
[[nodiscard]] constexpr auto frame_seconds(const f32 measured) -> f32
{
    constexpr f32 longest{0.1f};
    return std::clamp(measured, 0.f, longest);
}

}
