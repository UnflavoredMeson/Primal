// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "EditorState.h"

#include <filesystem>
#include <string>

// Opening, making and leaving projects. What leaves the open project first asks about its unsaved changes.
namespace primal::editor::model
{

// Runs the action now, or when the user answered the prompt about unsaved changes (state.prompt). While the prompt
// shows, only exit takes the place of what it is about.
auto request(EditorState &state, const ProjectAction &action) -> void;

// Whether the open project, or the prefab that is edited, has changes that aren't saved.
[[nodiscard]] auto is_modified(const EditorState &state) -> bool;
// Only the prefab while one is edited. False when it can't be written; state.problem says why.
auto save_open_project(EditorState &state) -> bool;

enum class PromptChoice : u8
{
    save, // the prompt stays when the project can't be saved
    discard,
    cancel,
};
auto resolve_prompt(EditorState &state, PromptChoice choice) -> void;

// Acts on what a file dialog chose since the last frame.
auto handle_dialog_results(EditorState &state) -> void;

// "Ship* - Primal Editor": the project, and a star for unsaved changes.
[[nodiscard]] auto window_caption(const EditorState &state) -> std::string;

// Shows the project browser, its lists read again.
auto show_browser(EditorState &state, BrowserTab tab) -> void;
// Reads the browser's lists when they aren't current.
auto update_browser_lists(EditorState &state) -> void;
// The folder, or the closest one above it that is there: a file dialog can start in it.
[[nodiscard]] auto existing_folder(std::filesystem::path folder) -> std::filesystem::path;
// Checks the browser's name and location when they changed since the last check.
auto check_new_project(BrowserState &browser) -> void;

}
