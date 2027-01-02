// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Content/ContentToEngine.h"
#include "Model/AssetFile.h"
#include "Model/AssetLibrary.h"
#include "Model/FileError.h"
#include "Model/Guid.h"
#include "Model/JsonFile.h"
#include "Model/PathText.h"
#include "Model/PendingFile.h"
#include "TestFolder.h"

#include <doctest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <ostream> // doctest prints string views with it (MSVC)
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace primal;

namespace
{

namespace model = editor::model;
using model::FileError;

// Narrow text with these letters depends on the code page of MSVC.
auto utf8(const std::u8string_view text) -> std::string
{
    return {text.begin(), text.end()};
}

auto text_of(const std::filesystem::path &file) -> std::string
{
    std::ifstream stream{file, std::ios::binary};
    return {std::istreambuf_iterator<char>{stream}, {}};
}

auto bytes_of(const std::string_view text) -> std::span<const std::byte>
{
    return std::as_bytes(std::span{text});
}

auto mesh_info() -> model::AssetInfo
{
    return {
        .guid = model::new_guid(),
        .kind = model::AssetKind::mesh,
        .sources = {utf8(u8"Art/\u30d5\u30a9.fbx")},
        .settings = {{"smoothing_angle", 30.5}, {"group", "Ro\"tor"}}};
}

// The file format, written out once more: other versions of the editor have to agree on it.
auto file_of(const std::string_view head, const std::string_view data) -> std::string
{
    const std::array<u64, 2> sizes{head.size(), data.size()};
    std::string text{"PRIMALAS"};
    text.append(reinterpret_cast<const char *>(sizes.data()), sizeof(sizes));
    return text.append(head).append(data);
}

auto head_of(const std::string_view guid, const std::string_view kind, const u32 data_version) -> std::string
{
    return std::format(
        R"({{"format": "primal asset", "version": 1, "guid": "{}", "kind": "{}", "data_version": {}, "sources": ["a.fbx"], "settings": {{}}}})",
        guid,
        kind,
        data_version);
}

constexpr std::string_view some_guid{"0f8fad5b-d9cb-469f-a165-70867728950e"};

auto write(const std::filesystem::path &file, const model::AssetInfo &info, const std::string_view data = "abc") -> void
{
    const std::vector<u8> bytes{data.begin(), data.end()};
    REQUIRE(model::write_asset(file, info, bytes));
}

// The paths, with '!' after one with a problem and '=' and the other's path after one that is hidden.
auto summary(const model::AssetLibrary &library) -> std::string
{
    std::string text;
    for (const model::LibraryAsset &asset : library.assets())
    {
        text += (text.empty() ? "" : " ") + asset.path + (asset.problem ? "!" : "");
        if (!asset.hidden_by.empty())
        {
            text += '=' + asset.hidden_by;
        }
    }
    return text;
}

auto found_path(const model::AssetLibrary &library, const model::Guid &guid) -> std::string
{
    const model::LibraryAsset *const asset{library.find(guid)};
    return asset != nullptr ? asset->path : std::string{"none"};
}

}

TEST_SUITE_BEGIN("editor assets");

TEST_CASE("An asset file gives back what was written")
{
    const TestFolder folder;
    const std::filesystem::path file{folder.path() / "Content" / "Props" / u8"\u30d5.asset"};
    const model::AssetInfo info{mesh_info()};
    const std::vector<u8> data{0, 1, 0, 255, 13, 10, 26};
    REQUIRE(model::write_asset(file, info, data));

    const auto asset{model::read_asset(file)};
    REQUIRE(asset);
    CHECK(asset->info == info);
    CHECK(asset->data == data);
    const auto head{model::read_asset_head(file)};
    REQUIRE(head);
    CHECK(head->info == info);
    CHECK(!head->is_outdated);

    // Over the old one, with nothing left beside it.
    const model::AssetInfo texture{.guid = info.guid, .kind = model::AssetKind::texture};
    REQUIRE(model::write_asset(file, texture, {}));
    const auto replaced{model::read_asset(file)};
    REQUIRE(replaced);
    CHECK(replaced->info == texture);
    CHECK(replaced->data.empty());
    CHECK(std::distance(std::filesystem::directory_iterator{file.parent_path()}, {}) == 1);
}

TEST_CASE("The asset file format is the one that other versions of the editor read")
{
    const TestFolder folder;
    const std::filesystem::path file{folder.path() / "a.asset"};
    write_text(file, file_of(head_of(some_guid, "mesh", content::mesh_data_version), "data"));
    const auto asset{model::read_asset(file)};
    REQUIRE(asset);
    CHECK(to_text(asset->info.guid) == some_guid);
    CHECK(asset->info.kind == model::AssetKind::mesh);
    CHECK(asset->info.sources == std::vector<std::string>{"a.fbx"});
    CHECK(asset->data == std::vector<u8>{'d', 'a', 't', 'a'});

    const std::filesystem::path written{folder.path() / "b.asset"};
    REQUIRE(model::write_asset(written, asset->info, asset->data));
    const std::string text{text_of(written)};
    REQUIRE(text.size() > 24);
    u64 head_size{0};
    std::memcpy(&head_size, text.data() + 8, sizeof(head_size));
    CHECK(text == file_of(std::string_view{text}.substr(24, head_size), "data"));
    CHECK(text.contains("\"primal asset\""));
}

TEST_CASE("Asset files that can't be used are refused")
{
    const TestFolder folder;
    const std::filesystem::path file{folder.path() / "a.asset"};
    const std::string good{file_of(head_of(some_guid, "mesh", content::mesh_data_version), "data")};
    const auto check{[&](const std::string_view text, const FileError error)
                     {
                         CAPTURE(text);
                         write_text(file, text);
                         const auto asset{model::read_asset(file)};
                         REQUIRE(!asset);
                         CHECK(asset.error() == error);
                         const auto head{model::read_asset_head(file)};
                         REQUIRE(!head);
                         CHECK(head.error() == error);
                     }};
    CHECK(model::read_asset(file).error() == FileError::missing_file);
    CHECK(model::read_asset(folder.path()).error() == FileError::cannot_read);
    check("", FileError::wrong_format);
    check("PRIMALAS", FileError::wrong_format);
    check(std::string{"X"} + good.substr(1), FileError::wrong_format);
    check(good.substr(0, 60), FileError::bad_data);              // cut in the head
    check(good.substr(0, good.size() - 1), FileError::bad_data); // cut in the data
    check(good + "x", FileError::bad_data);
    check(file_of("{", "data"), FileError::bad_data);
    check(file_of("[]", "data"), FileError::wrong_format);

    // Sizes whose sum is right only when it overflows.
    std::string overflow{good};
    const std::array<u64, 2> sizes{~u64{0}, good.size() - 24 + 1};
    std::memcpy(overflow.data() + 8, sizes.data(), sizeof(sizes));
    check(overflow, FileError::bad_data);

    const auto check_head{[&](const std::string_view from, const std::string_view to, const FileError error)
                          {
                              std::string head{head_of(some_guid, "mesh", content::mesh_data_version)};
                              const size_t at{head.find(from)};
                              REQUIRE(at != std::string::npos);
                              check(file_of(head.replace(at, from.size(), to), "data"), error);
                          }};
    check_head("primal asset", "primal scene", FileError::wrong_format);
    check_head("\"version\": 1", "\"version\": 2", FileError::newer_version);
    check_head(some_guid, "nothing", FileError::bad_data);
    check_head(some_guid, "00000000-0000-0000-0000-000000000000", FileError::bad_data);
    check_head("\"mesh\"", "\"song\"", FileError::bad_data);
    check_head("\"mesh\"", "7", FileError::bad_data);
    check_head("[\"a.fbx\"]", "[1]", FileError::bad_data);
    check_head("[\"a.fbx\"]", "\"a.fbx\"", FileError::bad_data);
    check_head("{}", "3", FileError::bad_data);
    check_head(
        std::format("\"data_version\": {}", content::mesh_data_version), R"("data_version": "1")", FileError::bad_data);
}

TEST_CASE("An asset with data of another engine has to be imported again")
{
    const TestFolder folder;
    const std::filesystem::path file{folder.path() / "a.asset"};
    write_text(file, file_of(head_of(some_guid, "mesh", content::mesh_data_version + 1), "data"));
    CHECK(model::read_asset(file).error() == FileError::outdated_asset);
    const auto head{model::read_asset_head(file)};
    REQUIRE(head);
    CHECK(head->is_outdated);
    CHECK(head->info.sources == std::vector<std::string>{"a.fbx"});
    CHECK(!model::to_message(FileError::outdated_asset).empty());

    // A texture has a version of its own.
    write_text(file, file_of(head_of(some_guid, "texture", content::texture_data_version), "data"));
    CHECK(model::read_asset(file));
    write_text(file, file_of(head_of(some_guid, "texture", 0), "data"));
    CHECK(model::read_asset(file).error() == FileError::outdated_asset);
}

TEST_CASE("An asset that can't be written leaves the old one alone")
{
    const TestFolder folder;
    const model::AssetInfo info{mesh_info()};
    write_text(folder.path() / "file", "x");
    CHECK(model::write_asset(folder.path() / "file" / "a.asset", info, {}).error() == FileError::cannot_write);

    // Another program has a folder where the new file goes.
    const std::filesystem::path file{folder.path() / "a.asset"};
    write(file, info, "old");
    std::filesystem::create_directories(folder.path() / "a.asset.tmp" / "x");
    CHECK(model::write_asset(file, info, {}).error() == FileError::cannot_write);
    const auto asset{model::read_asset(file)};
    REQUIRE(asset);
    CHECK(asset->data == std::vector<u8>{'o', 'l', 'd'});
}

TEST_CASE("Files that belong together replace the old ones only when all are written")
{
    const TestFolder folder;
    const std::filesystem::path a{folder.path() / "a"};
    const std::filesystem::path b{folder.path() / "b"};
    const std::filesystem::path pending{folder.path() / "a.tmp"};
    write_text(a, "old");
    {
        const auto first{model::PendingFile::write(a, {bytes_of("ne"), bytes_of("w")})};
        REQUIRE(first);
        CHECK(text_of(a) == "old");
        CHECK(text_of(pending) == "new");
        std::filesystem::create_directories(folder.path() / "b.tmp" / "x");
        CHECK(!model::PendingFile::write(b, {bytes_of("new")}));
    }
    CHECK(text_of(a) == "old");
    CHECK(!std::filesystem::exists(pending));

    {
        auto written{model::PendingFile::write(a, {bytes_of("new")})};
        REQUIRE(written);
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): required above
        model::PendingFile moved{*std::move(written)};
        written.reset(); // the one that was moved from owns nothing
        CHECK(std::filesystem::exists(pending));
        CHECK(moved.commit());
        write_text(pending, "next"); // of the one that comes after it
    }
    CHECK(text_of(a) == "new");
    CHECK(text_of(pending) == "next");
}

TEST_CASE("An asset names its source relative to the project when it is inside")
{
    const TestFolder folder;
    const std::filesystem::path project{folder.path() / "Ship"};
    const std::filesystem::path inside{project / "Art" / u8"\u30d5.fbx"};
    const std::filesystem::path outside{folder.path() / "Ship 2" / "a.fbx"};
    CHECK(model::source_text(project, inside) == utf8(u8"Art/\u30d5.fbx"));
    CHECK(model::source_text(project / "", project / "Art" / ".." / "a.fbx") == "a.fbx");
    CHECK(model::source_text(project, project / ".." / "Ship" / "..a.fbx") == "..a.fbx");
    CHECK(std::filesystem::path{model::path_from_utf8(model::source_text(project, outside))}.is_absolute());
    CHECK(!model::source_text(project, outside).contains('\\'));

    for (const std::filesystem::path &source : {inside, outside})
    {
        CHECK(model::source_file(project, model::source_text(project, source)) == source);
    }
    // The project moved.
    CHECK(model::source_file(folder.path() / "New", "Art/a.fbx") == folder.path() / "New" / "Art" / "a.fbx");
}

TEST_CASE("The library finds assets by GUID")
{
    const TestFolder folder;
    const model::AssetInfo a{mesh_info()};
    const model::AssetInfo b{mesh_info()};
    CHECK(model::AssetLibrary::scan(folder.path() / "missing", {}).assets().empty());

    write(folder.path() / "b.asset", b);
    write(folder.path() / "Props" / u8"\u30d5" / "a.asset", a);
    write_text(folder.path() / "a.asset.tmp", "x");
    write_text(folder.path() / "notes.txt", "x");
    write_text(folder.path() / "broken.asset", "x");
    write_text(folder.path() / "old.asset", file_of(head_of(some_guid, "mesh", 0), "data"));
    write_text(folder.path() / "SHOUT.ASSET", "x");
    std::filesystem::create_directories(folder.path() / "folder.asset");

    const model::AssetLibrary library{model::AssetLibrary::scan(folder.path(), {})};
    CHECK(summary(library) == utf8(u8"Props/\u30d5/a.asset SHOUT.ASSET! b.asset broken.asset! old.asset!"));
    CHECK(found_path(library, a.guid) == utf8(u8"Props/\u30d5/a.asset"));
    CHECK(found_path(library, b.guid) == "b.asset");
    CHECK(found_path(library, model::new_guid()) == "none");
    CHECK(found_path(library, {}) == "none");
    const model::LibraryAsset *const found{library.find(a.guid)};
    REQUIRE(found != nullptr);
    CHECK(found->info == a);

    // It has to be imported again, but the editor knows from what.
    const model::LibraryAsset *const old{library.find(model::guid_from_text(some_guid).value_or(model::Guid{}))};
    REQUIRE(old != nullptr);
    CHECK(old->problem == FileError::outdated_asset);
    CHECK(old->info.sources == std::vector<std::string>{"a.fbx"});
}

TEST_CASE("Scanning again sees what changed on disk, and reads only that")
{
    const TestFolder folder;
    const model::AssetInfo a{mesh_info()};
    model::AssetInfo b{mesh_info()};
    write(folder.path() / "a.asset", a);
    write(folder.path() / "b.asset", b);
    const model::AssetLibrary first{model::AssetLibrary::scan(folder.path(), {})};

    // A file with other contents, but the time and size of before: whoever reads it sees the difference.
    const std::filesystem::path unread{folder.path() / "a.asset"};
    const auto time{std::filesystem::last_write_time(unread)};
    write_text(unread, std::string(std::filesystem::file_size(unread), 'x'));
    std::filesystem::last_write_time(unread, time);

    b.sources = {"other.fbx"};
    write(folder.path() / "b.asset", b);
    write(folder.path() / "c.asset", mesh_info());
    const model::AssetLibrary second{model::AssetLibrary::scan(folder.path(), first)};
    CHECK(summary(second) == "a.asset b.asset c.asset");
    CHECK(found_path(second, a.guid) == "a.asset");
    const model::LibraryAsset *const changed{second.find(b.guid)};
    REQUIRE(changed != nullptr);
    CHECK(changed->info.sources == b.sources);

    // Of the same size, but later.
    std::filesystem::last_write_time(unread, time + std::chrono::seconds{2});
    std::filesystem::remove(folder.path() / "c.asset");
    const model::AssetLibrary third{model::AssetLibrary::scan(folder.path(), second)};
    CHECK(summary(third) == "a.asset! b.asset");
    CHECK(found_path(third, a.guid) == "none");
}

TEST_CASE("Two assets with one GUID are reported, and the first one stays the one that is found")
{
    const TestFolder folder;
    const model::AssetInfo info{mesh_info()};
    write(folder.path() / "hull.asset", info);
    // The copy comes first by name, but a copy's name is mostly the longer one.
    write(folder.path() / "hull (copy).asset", info);
    const model::AssetLibrary fresh{model::AssetLibrary::scan(folder.path(), {})};
    CHECK(summary(fresh) == "hull (copy).asset=hull.asset hull.asset");
    CHECK(found_path(fresh, info.guid) == "hull.asset");

    // The editor knew the asset before a copy with a shorter name came.
    write(folder.path() / "a.asset", info);
    const model::AssetLibrary known{model::AssetLibrary::scan(folder.path(), fresh)};
    CHECK(summary(known) == "a.asset=hull.asset hull (copy).asset=hull.asset hull.asset");

    // Without the first one, another takes its place, and nothing is said about a single one.
    std::filesystem::remove(folder.path() / "hull.asset");
    std::filesystem::remove(folder.path() / "a.asset");
    const model::AssetLibrary last{model::AssetLibrary::scan(folder.path(), known)};
    CHECK(summary(last) == "hull (copy).asset");
    CHECK(found_path(last, info.guid) == "hull (copy).asset");
}

TEST_SUITE_END();
