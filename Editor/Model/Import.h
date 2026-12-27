// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "AssetLibrary.h"
#include "Common/PrimitiveTypes.h"
#include "Guid.h"
#include "ImportSettings.h"
#include "ImportTypes.h"

#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

// The import of FBX and image files into the project. The Import window has a row for each asset source, with its
// settings; starting it runs each row in a background job, which writes the row's assets.
namespace primal::editor::model
{

struct EditorState;

enum class RowState : u8
{
    scanning, // the file is read for its LOD groups
    ready,
    refused, // it can't be imported, ImportRow::problem says why
};

// The asset that a row imports again. It stays where it is, and is replaced without a question.
struct Reimport
{
    std::string path; // in the Content folder
    LodGroupKey group;
};

struct ImportRow
{
    u64 id{0};
    AssetKind kind{AssetKind::mesh};
    std::vector<std::filesystem::path> sources; // several images can make one texture
    std::string folder;                         // for the new assets, in the Content folder; empty for that itself
    MeshImportSettings mesh;
    TextureImportSettings texture;
    std::optional<Reimport> reimport;

    RowState state{RowState::ready};
    std::string problem;
    std::vector<std::string> groups;       // the LOD groups of an FBX file, for each an asset
    std::optional<bool> scanned_coalesced; // the setting that `groups` is for
    bool is_selected{true};
};

// An asset that a row makes.
struct ImportTarget
{
    std::string path;                           // in the Content folder
    bool is_there{false};                       // the asset exists and will be replaced
    bool is_own{false};                         // it is the one to import again, or belongs to that
    LodGroupKey group;                          // of a mesh
    tools::IblMap map{tools::IblMap::specular}; // of an environment light
};
// Where a group is in the list of a file's groups. Nothing when the file doesn't have it.
[[nodiscard]] auto find_group(std::span<const std::string> groups, const LodGroupKey &key) -> std::optional<size_t>;
// Nothing for a row that isn't ready.
[[nodiscard]] auto targets_of(const AssetLibrary &library, const ImportRow &row) -> std::vector<ImportTarget>;
// The other half of an environment light: the asset that its link names, if that names it back.
[[nodiscard]] auto other_half(const AssetLibrary &library, const LibraryAsset &asset) -> const LibraryAsset *;

struct ImportWindow
{
    bool is_open{false};
    std::filesystem::path project; // the file of the one it was opened for
    std::vector<ImportRow> rows;
    bool asks_to_replace{false}; // whether existing assets may be replaced
    std::string problem;         // with the folder that was chosen
};

enum class ProgressState : u8
{
    running,
    done,
    failed,
};

// A row that is being imported, or was a moment ago.
struct ImportProgress
{
    u64 id{0};
    std::string name;
    ProgressState state{ProgressState::running};
    std::optional<f32> fraction; // nothing when it isn't known
    std::string problem;
    f32 seconds_since_end{0.f};
};

// The slow functions, which tests replace.
struct ImportTools
{
    auto (*import_ibl_map)(std::span<const std::filesystem::path> sources, tools::IblMap map, bool mirror)
        -> std::expected<std::vector<u8>, tools::AssetImportError>{nullptr}; // null: the one of ContentTools
};

// What a file dialog chose; the next update_import() acts on it. It can take a while on Linux, and the project that it
// was for may be closed by then.
struct ImportChoice
{
    enum class Type : u8
    {
        files,  // to import
        folder, // for the new assets
        source, // in the place of `source` in `row`
    };
    Type type{Type::files};
    std::filesystem::path project; // its file
    std::vector<std::filesystem::path> paths;
    u64 row{0};
    size_t source{0};
};

struct ImportScan;
struct ImportJob;

struct ImportState
{
    ImportWindow window;
    std::vector<ImportProgress> progress;
    std::vector<std::shared_ptr<ImportScan>> scans; // those that run
    std::vector<std::shared_ptr<ImportJob>> jobs;
    std::optional<ImportChoice> choice;
    ImportTools tools;
    u64 next_id{1};
};

// What an import makes from this kind of file. Nothing when it doesn't know it.
[[nodiscard]] auto kind_made_from(const std::filesystem::path &file) -> std::optional<AssetKind>;
[[nodiscard]] auto to_message(tools::AssetImportError error) -> std::string_view;

// A row for each file, in the window, which opens. Folders, and files that are in the window already, are left out.
// Nothing happens without a project.
auto open_import(EditorState &state, std::span<const std::filesystem::path> files) -> void;
// A row that makes the asset again. For half of an environment light, that is both halves. False when the asset doesn't
// say from what; state.problem has the message.
auto open_reimport(EditorState &state, const std::string &path) -> bool;
auto close_import_window(ImportWindow &window) -> void;

// Paths that two rows would write, or that an import is writing already.
[[nodiscard]] auto find_clashes(const EditorState &state) -> std::vector<std::string>;
// Assets that would be replaced without being asked for. Looks at the disk, so not for every frame.
[[nodiscard]] auto find_replaced(const EditorState &state) -> std::vector<std::string>;
[[nodiscard]] auto can_start_import(const EditorState &state) -> bool;
// Starts the ready rows and closes the window. False when that isn't possible, or when assets would be replaced and
// `may_replace` is false: then the window asks.
auto start_import(EditorState &state, bool may_replace) -> bool;

// Once in each frame, `seconds` after the last one.
auto update_import(EditorState &state, f32 seconds) -> void;
// Waits for everything that runs. The editor has to, before it ends: an import writes into its project.
auto finish_imports(EditorState &state) -> void;
// Finishes the imports and lets go of what they use.
auto shutdown_import(EditorState &state) -> void;

// Changing rows. The settings of the selected ones are set with these; a value that they don't share is mixed.
auto remove_selected_rows(ImportWindow &window) -> void;
// Where the selected rows' new assets go. False when the folder isn't in the project's Content folder.
auto set_import_folder(EditorState &state, const std::filesystem::path &folder) -> bool;
template <class T>
struct SharedSetting
{
    T value{};
    bool is_mixed{false};
};
// The settings of the row's kind, or null when they are of the other.
template <class Settings, class Row>
[[nodiscard]] constexpr auto settings_of_row(Row &row)
{
    if constexpr (std::is_same_v<Settings, MeshImportSettings>)
    {
        return row.kind == AssetKind::mesh ? &row.mesh : nullptr;
    }
    else
    {
        return row.kind == AssetKind::texture ? &row.texture : nullptr;
    }
}

template <class Settings, class T>
[[nodiscard]] auto shared_setting(const ImportWindow &window, T Settings::*const member) -> SharedSetting<T>
{
    std::optional<SharedSetting<T>> shared;
    for (const ImportRow &row : window.rows)
    {
        const Settings *const settings{settings_of_row<Settings>(row)};
        if (!row.is_selected || settings == nullptr)
        {
            continue;
        }
        const T &value{settings->*member};
        if (!shared)
        {
            shared = SharedSetting<T>{.value = value};
        }
        else if (!(shared->value == value))
        {
            shared->is_mixed = true;
        }
    }
    return shared.value_or(SharedSetting<T>{});
}

template <class Settings, class T>
auto set_setting(ImportWindow &window, T Settings::*const member, const T &value) -> void
{
    for (ImportRow &row : window.rows)
    {
        if (Settings *const settings{settings_of_row<Settings>(row)}; row.is_selected && settings != nullptr)
        {
            settings->*member = value;
        }
    }
}

// The images of a texture. `row` and `source` are indices.
[[nodiscard]] auto can_group(const ImportWindow &window, size_t row, size_t target) -> bool;
// Moves the image of a row to the end of another one's.
auto group_rows(ImportWindow &window, size_t row, size_t target) -> void;
// To the place of the one before it, or after it. The first image names a new texture, so it stays the first there.
auto move_source(ImportWindow &window, size_t row, size_t source, bool is_up) -> void;
[[nodiscard]] auto can_move_source(const ImportRow &row, size_t source, bool is_up) -> bool;
// Makes a row of its own of the image.
auto ungroup_source(ImportState &import, size_t row, size_t source) -> void;
// Not the only one.
auto remove_source(ImportWindow &window, size_t row, size_t source) -> void;
// For a source that was moved on disk.
auto replace_source(ImportWindow &window, u64 row_id, size_t source, const std::filesystem::path &file) -> void;
// Looks whether the sources are there and of a kind that can be read, and refuses the row when not.
auto check_sources(ImportRow &row) -> void;

}
