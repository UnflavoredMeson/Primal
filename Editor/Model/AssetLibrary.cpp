// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "AssetLibrary.h"

#include "Core/Log.h"
#include "FileNames.h"
#include "PathText.h"

#include <algorithm>
#include <system_error>
#include <tuple>
#include <utility>

namespace primal::editor::model
{
namespace
{

auto find_exact_path(const std::span<const LibraryAsset> assets, const std::string_view path) -> const LibraryAsset *
{
    const auto found{std::ranges::lower_bound(assets, path, {}, &LibraryAsset::path)};
    return found != assets.end() && found->path == path ? &*found : nullptr;
}

auto read_library_asset(const std::filesystem::path &file, const LibraryAsset &found) -> LibraryAsset
{
    LibraryAsset asset{found};
    auto head{read_asset_head(file)};
    if (!head)
    {
        asset.problem = head.error();
        return asset;
    }
    asset.info = std::move(head->info);
    if (head->is_outdated)
    {
        asset.problem = FileError::outdated_asset;
    }
    return asset;
}

}

auto AssetLibrary::scan(const std::filesystem::path &folder, const AssetLibrary &previous) -> AssetLibrary
{
    AssetLibrary library;
    std::error_code error{};
    std::filesystem::recursive_directory_iterator entries{
        folder, std::filesystem::directory_options::skip_permission_denied, error};
    for (; !error && entries != std::filesystem::recursive_directory_iterator{}; entries.increment(error))
    {
        const std::filesystem::directory_entry &entry{*entries};
        std::error_code missing{}; // it can be gone by now
        if (!is_same_file_name(to_utf8(entry.path().extension()), asset_extension) || !entry.is_regular_file(missing))
        {
            continue;
        }
        const LibraryAsset asset{
            .path = to_portable_text(entry.path().lexically_relative(folder)),
            .time = entry.last_write_time(missing),
            .size = missing ? 0 : entry.file_size(missing)};
        if (missing)
        {
            continue;
        }
        const LibraryAsset *const known{find_exact_path(previous._assets, asset.path)};
        const bool is_unchanged{known != nullptr && known->time == asset.time && known->size == asset.size};
        library._assets.push_back(is_unchanged ? *known : read_library_asset(entry.path(), asset));
    }
    if (error && error != std::errc::no_such_file_or_directory)
    {
        log::warning(log::Category::editor, "{} can't be read completely (error {}).", to_utf8(folder), error.value());
    }
    std::ranges::sort(library._assets, {}, &LibraryAsset::path);

    for (u32 index{0}; index < library._assets.size(); ++index)
    {
        const LibraryAsset &asset{library._assets[index]};
        library._by_path.emplace(file_name_key(asset.path), index);
        if (!asset.info.guid.is_valid())
        {
            continue;
        }
        const auto [found, is_new]{library._by_guid.try_emplace(asset.info.guid, index)};
        if (is_new)
        {
            continue;
        }
        // A copy's name is mostly the longer one.
        const LibraryAsset *const before{previous.find(asset.info.guid)};
        const auto order{[before](const LibraryAsset &one)
                         {
                             const bool was_found{before != nullptr && before->path == one.path};
                             return std::tuple{!was_found, one.path.size()};
                         }};
        if (order(asset) < order(library._assets[found->second]))
        {
            found->second = index;
        }
    }
    for (LibraryAsset &asset : library._assets)
    {
        const LibraryAsset *const found{library.find(asset.info.guid)};
        const std::string hidden_by{found != nullptr && found != &asset ? found->path : std::string{}};
        const LibraryAsset *const known{find_exact_path(previous._assets, asset.path)};
        if (!hidden_by.empty() && (known == nullptr || known->hidden_by != hidden_by))
        {
            log::warning(
                log::Category::editor,
                "{} and {} have the same GUID. Only the second one can be used.",
                asset.path,
                hidden_by);
        }
        asset.hidden_by = hidden_by;
    }
    return library;
}

auto AssetLibrary::find(const Guid &guid) const -> const LibraryAsset *
{
    const auto found{_by_guid.find(guid)};
    return found != _by_guid.end() ? &_assets[found->second] : nullptr;
}

auto AssetLibrary::find_path(const std::string_view path) const -> const LibraryAsset *
{
    if (const LibraryAsset *const exact{find_exact_path(_assets, path)})
    {
        return exact;
    }
    const auto found{_by_path.find(file_name_key(path))};
    return found != _by_path.end() ? &_assets[found->second] : nullptr;
}

}
