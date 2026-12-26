// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "AssetFile.h"

#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "FileFormat.h"
#include "PathText.h"
#include "PendingFile.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <optional>
#include <type_traits>
#include <utility>

namespace primal::editor::model
{
namespace
{

constexpr FileFormat asset_format{.name = "primal asset", .version = 1};

// The file starts with this. The info as JSON and the data follow, and nothing after them.
struct FileStart
{
    std::array<char, 8> mark;
    u64 info_size;
    u64 data_size;
};
static_assert(sizeof(FileStart) == 24 && std::is_trivially_copyable_v<FileStart>);

constexpr std::array<char, 8> file_mark{'P', 'R', 'I', 'M', 'A', 'L', 'A', 'S'};

struct KindName
{
    AssetKind kind;
    std::string_view name;
    u32 data_version;
};

constexpr std::array kind_names{
    KindName{.kind = AssetKind::mesh, .name = "mesh", .data_version = content::mesh_data_version},
    KindName{.kind = AssetKind::texture, .name = "texture", .data_version = content::texture_data_version}};

auto fail(const std::filesystem::path &file, const FileError error, const std::string_view reason)
    -> std::unexpected<FileError>
{
    log::warning(log::Category::editor, "{} can't be opened: {}.", to_utf8(file), reason);
    return std::unexpected{error};
}

// The value of a key, or nothing when it is missing or isn't text.
auto text_at(const json_value &json, const std::string_view key) -> std::string_view
{
    const auto found{json.find(key)};
    return found != json.end() && found->is_string() ? std::string_view{found->get_ref<const std::string &>()}
                                                     : std::string_view{};
}

// Nothing when something in it can't be.
auto head_from_json(const json_value &json) -> std::optional<AssetHead>
{
    const auto guid{guid_from_text(text_at(json, "guid"))};
    const auto kind{std::ranges::find(kind_names, text_at(json, "kind"), &KindName::name)};
    const auto data_version{json.find("data_version")};
    const auto sources{json.find("sources")};
    const auto settings{json.find("settings")};
    if (!guid || !guid->is_valid() || kind == kind_names.end() || data_version == json.end() ||
        !data_version->is_number_integer() || sources == json.end() || !sources->is_array() ||
        !std::ranges::all_of(*sources, [](const json_value &source) { return source.is_string(); }) ||
        settings == json.end() || !settings->is_object())
    {
        return std::nullopt;
    }
    AssetHead head{};
    head.info.guid = *guid;
    head.info.kind = kind->kind;
    head.info.settings = *settings;
    head.is_outdated = *data_version != kind->data_version;
    head.info.sources.reserve(sources->size());
    for (const json_value &source : *sources)
    {
        head.info.sources.push_back(source.get<std::string>());
    }
    return head;
}

// Leaves the stream where the data begins.
auto read_head(const std::filesystem::path &file, std::ifstream &stream, u64 &data_size)
    -> std::expected<AssetHead, FileError>
{
    std::error_code error{};
    if (!std::filesystem::exists(file, error))
    {
        return fail(file, FileError::missing_file, "it doesn't exist");
    }
    const u64 file_size{std::filesystem::is_regular_file(file, error) ? std::filesystem::file_size(file, error) : 0};
    stream.open(file, std::ios::binary);
    if (error || !stream || !std::filesystem::is_regular_file(file, error))
    {
        return fail(file, FileError::cannot_read, "it can't be read");
    }
    FileStart start{};
    if (file_size < sizeof(start) || !stream.read(reinterpret_cast<char *>(&start), sizeof(start)) ||
        start.mark != file_mark)
    {
        return fail(file, FileError::wrong_format, "it isn't an asset");
    }
    const u64 size{file_size - sizeof(start)};
    if (start.info_size > size || start.data_size != size - start.info_size)
    {
        return fail(file, FileError::bad_data, "it isn't as long as it says");
    }
    std::string text(static_cast<size_t>(start.info_size), '\0');
    if (!stream.read(text.data(), static_cast<std::streamsize>(text.size())))
    {
        return fail(file, FileError::cannot_read, "it can't be read");
    }
    const json_value json = json_value::parse(text, nullptr, false); // braces would make an array of it
    if (json.is_discarded())
    {
        return fail(file, FileError::bad_data, "its description isn't valid JSON");
    }
    if (const auto checked{check_format(json, to_utf8(file), asset_format)}; !checked)
    {
        return std::unexpected{checked.error()};
    }
    auto head{head_from_json(json)};
    if (!head)
    {
        return fail(file, FileError::bad_data, "its description is incomplete");
    }
    data_size = start.data_size;
    return *std::move(head);
}

}

auto read_asset_head(const std::filesystem::path &file) -> std::expected<AssetHead, FileError>
{
    std::ifstream stream;
    u64 data_size{0};
    return read_head(file, stream, data_size);
}

auto read_asset(const std::filesystem::path &file) -> std::expected<Asset, FileError>
{
    std::ifstream stream;
    u64 data_size{0};
    auto head{read_head(file, stream, data_size)};
    if (!head)
    {
        return std::unexpected{head.error()};
    }
    if (head->is_outdated)
    {
        return fail(file, FileError::outdated_asset, "the engine reads another format, import it again");
    }
    Asset asset{.info = std::move(head->info), .data = std::vector<u8>(static_cast<size_t>(data_size))};
    if (!stream.read(reinterpret_cast<char *>(asset.data.data()), static_cast<std::streamsize>(data_size)))
    {
        return fail(file, FileError::cannot_read, "it can't be read");
    }
    return asset;
}

auto asset_file_start(const AssetInfo &info, const u64 data_size) -> std::string
{
    const auto kind{std::ranges::find(kind_names, info.kind, &KindName::kind)};
    json_value json = begin_format(asset_format); // braces would make an array of it
    json["guid"] = to_text(info.guid);
    json["kind"] = kind->name;
    json["data_version"] = kind->data_version;
    json["sources"] = info.sources;
    json["settings"] = info.settings;
    const std::string text{to_file_text(json) + '\n'};
    const FileStart start{.mark = file_mark, .info_size = text.size(), .data_size = data_size};
    return std::string{reinterpret_cast<const char *>(&start), sizeof(start)} + text;
}

auto write_asset(const std::filesystem::path &file, const AssetInfo &info, const std::span<const u8> data)
    -> std::expected<void, FileError>
{
    const std::string start{asset_file_start(info, data.size())};
    auto pending{PendingFile::write(file, {std::as_bytes(std::span{start}), std::as_bytes(data)})};
    if (!pending || !pending->commit())
    {
        return std::unexpected{FileError::cannot_write};
    }
    return {};
}

auto source_text(const std::filesystem::path &project_folder, const std::filesystem::path &source) -> std::string
{
    std::error_code error{};
    const std::filesystem::path folder{std::filesystem::absolute(project_folder, error).lexically_normal()};
    const std::filesystem::path file{std::filesystem::absolute(source, error).lexically_normal()};
    const std::filesystem::path relative{file.lexically_relative(folder)};
    // Empty on another drive.
    const bool is_inside{!relative.empty() && *relative.begin() != ".."};
    return to_portable_text(is_inside ? relative : file);
}

auto source_file(const std::filesystem::path &project_folder, const std::string_view text) -> std::filesystem::path
{
    return project_folder / path_from_utf8(text); // an absolute one replaces the folder
}

}
