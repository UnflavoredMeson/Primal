// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"
#include "FileError.h"
#include "Guid.h"
#include "JsonFile.h"

#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// An imported asset, "<name>.asset" in the project's Content folder: what it was made from as JSON, then the bytes that
// content::create_resource() takes.
namespace primal::editor::model
{

inline constexpr std::string_view asset_extension{".asset"};

enum class AssetKind : u8
{
    mesh,
    texture,
};

struct AssetInfo
{
    Guid guid; // what a scene names it by. It stays when the asset is imported again
    AssetKind kind{AssetKind::mesh};
    std::vector<std::string> sources;           // the files it was made from, see source_text()
    json_value settings = json_value::object(); // of the import. Braces would make an array of it

    [[nodiscard]] auto operator==(const AssetInfo &) const -> bool = default;
};

struct Asset
{
    AssetInfo info;
    std::vector<u8> data;
};

// What a file says before its data.
struct AssetHead
{
    AssetInfo info;
    // The engine reads another format by now. Only importing it again helps.
    bool is_outdated{false};
};

// Doesn't read the data. A failure is logged, here and below.
[[nodiscard]] auto read_asset_head(const std::filesystem::path &file) -> std::expected<AssetHead, FileError>;
// FileError::outdated_asset for one that has to be imported again.
[[nodiscard]] auto read_asset(const std::filesystem::path &file) -> std::expected<Asset, FileError>;

// All that comes before the data, for assets that are written together (PendingFile.h).
[[nodiscard]] auto asset_file_start(const AssetInfo &info, u64 data_size) -> std::string;
[[nodiscard]] auto write_asset(const std::filesystem::path &file, const AssetInfo &info, std::span<const u8> data)
    -> std::expected<void, FileError>;

// How an asset names a source file: relative to the project's folder when the file is in it, so that the project can
// move, and absolute otherwise. With '/' on every system.
[[nodiscard]] auto source_text(const std::filesystem::path &project_folder, const std::filesystem::path &source)
    -> std::string;
[[nodiscard]] auto source_file(const std::filesystem::path &project_folder, std::string_view text)
    -> std::filesystem::path;

}
