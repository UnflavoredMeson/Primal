// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "AssetFile.h"
#include "Common/PrimitiveTypes.h"
#include "FileError.h"
#include "Guid.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace primal::editor::model
{

struct LibraryAsset
{
    std::string path; // relative to the Content folder, with '/' on every system
    AssetInfo info{}; // empty when the file can't be read
    // Why it can't be used. FileError::outdated_asset still has its info.
    std::optional<FileError> problem;
    // The path of the asset that is found by this one's GUID. Empty when it is this one, as it should be: two files
    // have one GUID when somebody copied an asset outside the editor.
    std::string hidden_by;

    // To see whether the file changed.
    std::filesystem::file_time_type time;
    u64 size{0};
};

// The assets in a project's Content folder, found by GUID. It is a value: a job can scan while the editor uses the last
// one.
class AssetLibrary
{
  public:
    // Reads the heads of the files that changed since `previous`, and takes over the rest. Of two assets with one GUID,
    // the one that `previous` found stays the one that is found.
    [[nodiscard]] static auto scan(const std::filesystem::path &folder, const AssetLibrary &previous) -> AssetLibrary;

    // By path.
    [[nodiscard]] auto assets() const -> std::span<const LibraryAsset>
    {
        return _assets;
    }
    // Null when no asset has it. One with a problem is found too.
    [[nodiscard]] auto find(const Guid &guid) const -> const LibraryAsset *;
    // By path. One that differs only in the case of its letters is found too, since Windows takes it for the same file.
    [[nodiscard]] auto find_path(std::string_view path) const -> const LibraryAsset *;

  private:
    std::vector<LibraryAsset> _assets;
    std::map<Guid, u32> _by_guid;
    std::map<std::string, u32, std::less<>> _by_path; // file_name_key() of the paths
};

}
