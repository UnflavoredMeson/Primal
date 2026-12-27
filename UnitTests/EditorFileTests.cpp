// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EngineAPI/Actor.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/Reflection.h"
#include "Model/FieldValues.h"
#include "Model/FileError.h"
#include "Model/Guid.h"
#include "Model/JsonFile.h"
#include "Model/PrefabInstances.h"
#include "Model/Project.h"
#include "Model/Scene.h"
#include "Model/SceneFile.h"
#include "TestFolder.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace primal;

namespace editor_file_test
{

enum class Mood : u8
{
    calm = 1,
    angry = 200,
};

inline constexpr std::array mood_entries{
    reflect::EnumEntry{.name = "calm", .value = std::to_underlying(Mood::calm)},
    reflect::EnumEntry{.name = "angry", .value = std::to_underlying(Mood::angry)}};

inline auto primal_enum_info(Mood) -> const reflect::EnumInfo &
{
    static const reflect::EnumInfo info{
        .name = "editor_file_test::Mood",
        .name_hash = reflect::name_hash("editor_file_test::Mood"),
        .size = sizeof(Mood),
        .is_signed = false,
        .entries = mood_entries};
    return info;
}

// A field of every type.
struct Everything
{
    bool flag{false};
    s32 small{0};
    u32 count{0};
    s64 big{0};
    u64 seed{0};
    f32 speed{0.f};
    math::v2 v2{};
    math::v3 v3{};
    math::v4 v4{};
    math::m4x4 matrix{};
    game_entity::Entity target;
    actor::ActorRef<actor::Actor> leader;
    actor::PartRef<actor::Part> seat;
    actor::PrefabRef bullet{"Bullet"};
    Mood mood{Mood::calm};
    std::array<u64, 2> seeds{};
    std::vector<f32> list;
    std::vector<Mood> moods;
    std::string text;

    static auto primal_fields() -> std::span<const reflect::FieldInfo>
    {
        static const std::array fields{
            reflect::make_field<Everything, &Everything::flag>("flag"),
            reflect::make_field<Everything, &Everything::small>("small"),
            reflect::make_field<Everything, &Everything::count>("count"),
            reflect::make_field<Everything, &Everything::big>("big"),
            reflect::make_field<Everything, &Everything::seed>("seed"),
            reflect::make_field<Everything, &Everything::speed>("speed", {.min = 0.1f, .max = 100.f}),
            reflect::make_field<Everything, &Everything::v2>("v2"),
            reflect::make_field<Everything, &Everything::v3>("v3"),
            reflect::make_field<Everything, &Everything::v4>("v4"),
            reflect::make_field<Everything, &Everything::matrix>("matrix"),
            reflect::make_field<Everything, &Everything::target>("target"),
            reflect::make_field<Everything, &Everything::leader>("leader"),
            reflect::make_field<Everything, &Everything::seat>("seat"),
            reflect::make_field<Everything, &Everything::bullet>("bullet"),
            reflect::make_field<Everything, &Everything::mood>("mood"),
            reflect::make_field<Everything, &Everything::seeds>("seeds"),
            reflect::make_field<Everything, &Everything::list>("list"),
            reflect::make_field<Everything, &Everything::moods>("moods"),
            reflect::make_field<Everything, &Everything::text>("text")};
        return fields;
    }
};

}

namespace
{

namespace model = editor::model;
using editor_file_test::Everything;
using editor_file_test::Mood;

constexpr const char *everything_class{"EditorFileTestEverything"};

auto everything_type() -> const reflect::TypeInfo &
{
    static const reflect::TypeInfo info{
        .name = everything_class,
        .name_hash = reflect::name_hash(everything_class),
        .kind = reflect::TypeKind::game_script,
        .size = sizeof(Everything),
        .alignment = alignof(Everything),
        .fields = Everything::primal_fields(),
        .identity = reflect::detail::type_identity<Everything>()};
    static const u32 index{reflect::register_type(info)};
    return *reflect::type_at(index);
}

auto field_named(const std::string_view name) -> const reflect::FieldInfo &
{
    const reflect::FieldInfo *const field{reflect::find_field(everything_type(), name)};
    REQUIRE(field != nullptr);
    return *field;
}

auto full_object() -> Everything
{
    Everything object{
        .flag = true,
        .small = std::numeric_limits<s32>::min(),
        .count = std::numeric_limits<u32>::max(),
        .big = std::numeric_limits<s64>::min(),
        .seed = (1ull << 53) + 1, // the first integer a double can't hold
        .speed = 0.1f,
        .v2 = {.x = 1.f, .y = -0.f},
        .v3 = {.x = 1e-30f, .y = 3.4028235e38f, .z = 16777216.f},
        .v4 = {.x = 0.3f, .y = 1.f / 3.f, .z = 1e10f, .w = -7.25f},
        .mood = Mood::angry,
        .seeds = {std::numeric_limits<u64>::max(), 0},
        .list = {0.5f, 2.f},
        .moods = {Mood::angry, Mood::calm},
        .text = "Bl\xc3\xb6"
                "cke \"und\"\n"};
    object.matrix._11 = 1.f;
    object.matrix._14 = 0.7f;
    object.matrix._41 = -2.5f;
    return object;
}

auto guid(const u64 number) -> model::Guid
{
    return {.high = 0xabcd, .low = number};
}

auto read_text(const std::filesystem::path &file) -> std::string
{
    std::ifstream stream{file, std::ios::binary};
    return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

// A field of every type, a tree of parts, an attachment, a prefab instance and a class nobody knows.
auto full_scene() -> model::Scene
{
    const Everything object{full_object()};
    std::vector<model::Field> fields;
    for (const reflect::FieldInfo &field : everything_type().fields)
    {
        fields.push_back(
            {.name = field.name,
             .value = model::is_reference(field) ? '"' + to_text(guid(2)) + '"'
                                                 : model::field_text(field, &object).value_or("")});
    }
    const model::Component mesh{
        .type = "render::MeshRenderer",
        .fields = {{.name = "visible", .value = "false"}},
        .assets = {{.name = "geometry", .assets = {guid(90)}}, {.name = "materials", .assets = {guid(91), guid(92)}}}};
    return {
        .name = "H\xc3\xb6hle",
        .actors = {
            {.guid = guid(1),
             .name = "Tank",
             .class_name = "game::Tank",
             .fields = {{.name = "unknown", .value = R"({"a": [1, "2", null], "b": 0.5})"}},
             .parts =
                 {{.guid = guid(2), .name = "Hull", .class_name = "actor::MeshPart", .components = {mesh}},
                  {.guid = guid(3),
                   .name = "Turret",
                   .class_name = "actor::Part",
                   .parent = guid(2),
                   .is_enabled = false,
                   .transform =
                       {.position = {.x = 0.1f, .y = 2.f, .z = 0.f},
                        .rotation_degrees = {.x = 0.f, .y = 90.f, .z = 0.f},
                        .scale = {.x = 1.f, .y = 1.f, .z = 2.f}}}},
             .behaviors = {{.class_name = everything_class, .fields = std::move(fields)}}},
            {.guid = guid(4),
             .name = "Flag",
             .class_name = "actor::Actor",
             .is_enabled = false,
             .attached_to = guid(3),
             .parts = {{.guid = guid(5), .name = "Pole", .class_name = "actor::Part"}}},
            // An instance as it is when its prefab isn't there.
            {.guid = guid(6),
             .name = "Crate",
             .prefab = guid(80),
             .fields = {{.name = "weight", .value = "3.0"}},
             .parts = {
                 {.guid = model::instance_part_guid(guid(6), {}),
                  .name = "Root",
                  .class_name = "actor::Part",
                  .transform = {.position = {.x = 1.f, .y = 2.f, .z = 3.f}}}}}}};
}

auto with_text(std::string text, const std::string_view from, const std::string_view to) -> std::string
{
    const size_t at{text.find(from)};
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

}

TEST_SUITE_BEGIN("editor_files");

TEST_CASE("guid: each is new, and its text comes back")
{
    const model::Guid a{model::new_guid()};
    const model::Guid b{model::new_guid()};
    CHECK(a.is_valid());
    CHECK(a != b);
    CHECK(model::guid_from_text(to_text(a)) == a);
    CHECK(to_text(a)[14] == '4');
    const std::string_view text{"01234567-89ab-cdef-0123-456789abcdef"};
    const auto read{model::guid_from_text(text)};
    CHECK(read == model::Guid{.high = 0x0123'4567'89ab'cdef, .low = 0x0123'4567'89ab'cdef});
    CHECK(to_text(read.value_or(model::Guid{})) == text);
    for (const std::string_view wrong :
         {"",
          "01234567-89ab-cdef-0123-456789abcde",
          "0123456789ab-cdef-0123-456789abcdef-",
          "01234567-89ab-cdef-0123-456789abcdeg",
          "-1234567-89ab-cdef-0123-456789abcdef"})
    {
        CAPTURE(wrong);
        CHECK_FALSE(model::guid_from_text(wrong).has_value());
    }
}

TEST_CASE("json text: short lists on one line, keys in their order, numbers with few digits")
{
    model::json_value json{{"z", 1}, {"a", {model::to_json(0.1f), model::to_json(2.f), model::to_json(1e20f)}}};
    json["paths"] = model::json_value::array({"x", "y"});
    json["none"] = model::json_value::array();
    CHECK(
        model::to_file_text(json) ==
        "{\n    \"z\": 1,\n    \"a\": [0.1, 2.0, 1e+20],\n    \"paths\": [\n        \"x\",\n        \"y\"\n    ],\n"
        "    \"none\": []\n}");
    CHECK(model::to_compact_text(json) == R"({"z": 1, "a": [0.1, 2.0, 1e+20], "paths": ["x", "y"], "none": []})");
}

TEST_CASE("field values: every type comes back exactly")
{
    const Everything object{full_object()};
    Everything copy{};
    for (const reflect::FieldInfo &field : everything_type().fields)
    {
        CAPTURE(field.name);
        const auto text{model::field_text(field, &object)};
        if (model::is_reference(field))
        {
            CHECK(text.error() == model::FieldError::is_reference);
            CHECK(model::check_field(field, R"("")").has_value());
            CHECK(model::set_field(field, R"("")", &copy).error() == model::FieldError::is_reference);
            continue;
        }
        REQUIRE(text.has_value());
        CHECK(model::check_field(field, *text).has_value());
        REQUIRE(model::set_field(field, *text, &copy).has_value());
        CHECK(model::field_text(field, &copy) == text);
    }
    CHECK(copy.seed == object.seed);
    CHECK(copy.big == object.big);
    CHECK(copy.v3.x == object.v3.x);
    CHECK(copy.v3.y == object.v3.y);
    CHECK(copy.v4.y == object.v4.y);
    CHECK(copy.matrix._41 == object.matrix._41);
    CHECK(copy.moods == object.moods);
    CHECK(copy.text == object.text);
    CHECK(model::field_text(field_named("seed"), &object) == R"("9007199254740993")");
    CHECK(model::field_text(field_named("speed"), &object) == "0.1");
    CHECK(model::field_text(field_named("mood"), &object) == R"("angry")");
}

TEST_CASE("field values: a prefab is named, and one read from an object is its name's hash")
{
    const reflect::FieldInfo &bullet{field_named("bullet")};
    CHECK_FALSE(model::is_reference(bullet));
    Everything object{};
    const std::string hash{std::format("\"#{}\"", reflect::name_hash("Bullet"))};
    CHECK(model::field_text(bullet, &object) == hash);

    REQUIRE(model::set_field(bullet, R"("Tower")", &object).has_value());
    CHECK(object.bullet == actor::PrefabRef{"Tower"});
    REQUIRE(model::set_field(bullet, hash, &object).has_value());
    CHECK(object.bullet == actor::PrefabRef{"Bullet"});
    REQUIRE(model::set_field(bullet, R"("")", &object).has_value());
    CHECK_FALSE(object.bullet.is_set());
    CHECK(model::field_text(bullet, &object) == R"("")");

    // Not a whole number after the '#': a name like any other.
    REQUIRE(model::set_field(bullet, R"("#12 mm")", &object).has_value());
    CHECK(object.bullet == actor::PrefabRef{"#12 mm"});
    CHECK(model::set_field(bullet, "12", &object).error() == model::FieldError::wrong_type);
    CHECK(object.bullet == actor::PrefabRef{"#12 mm"});
}

TEST_CASE("field values: what a field can't hold is refused and changes nothing")
{
    using enum model::FieldError;
    struct Refused
    {
        const char *field;
        const char *text;
        model::FieldError error;
    };
    const Refused refused[]{
        {.field = "flag", .text = "1", .error = wrong_type},
        {.field = "flag", .text = "tru", .error = not_json},
        {.field = "small", .text = "2147483648", .error = out_of_range},
        {.field = "small", .text = "1.5", .error = wrong_type},
        {.field = "count", .text = "-1", .error = out_of_range},
        {.field = "seed", .text = "5", .error = wrong_type}, // a number may have lost digits already
        {.field = "seed", .text = R"("-1")", .error = wrong_type},
        {.field = "seed", .text = R"("18446744073709551616")", .error = out_of_range},
        {.field = "seed", .text = R"("12 ")", .error = wrong_type},
        {.field = "speed", .text = "0.05", .error = out_of_range}, // the field's own limit
        {.field = "v2", .text = "[1.0, 1e39]", .error = out_of_range},
        {.field = "v2", .text = "[1.0, -3.4028236e38]", .error = out_of_range},
        {.field = "v2", .text = "[1.0]", .error = wrong_type},
        {.field = "v3", .text = R"([1.0, 2.0, "3"])", .error = wrong_type},
        {.field = "matrix", .text = "[1.0, 2.0, 3.0, 4.0]", .error = wrong_type},
        {.field = "target", .text = R"("nobody")", .error = wrong_type},
        {.field = "mood", .text = R"("sad")", .error = unknown_entry},
        {.field = "mood", .text = "1", .error = wrong_type},
        {.field = "seeds", .text = R"(["1"])", .error = wrong_type},
        {.field = "list", .text = "[1.0, null]", .error = wrong_type},
        {.field = "text", .text = "null", .error = wrong_type}};
    for (const auto &[field, text, error] : refused)
    {
        CAPTURE(field);
        CAPTURE(text);
        Everything object{full_object()};
        CHECK(model::check_field(field_named(field), text).error() == error);
        CHECK(model::set_field(field_named(field), text, &object).error() == error);
        CHECK(object.list == full_object().list);
        CHECK(object.v2.x == full_object().v2.x);
    }
    const Everything broken{
        .speed = std::numeric_limits<f32>::quiet_NaN(),
        .mood = static_cast<Mood>(7),
        .list = {std::numeric_limits<f32>::infinity()}};
    CHECK(model::field_text(field_named("speed"), &broken).error() == not_finite);
    CHECK(model::field_text(field_named("list"), &broken).error() == not_finite);
    CHECK(model::field_text(field_named("mood"), &broken).error() == unknown_entry);
}

TEST_CASE("scene file: everything comes back, and saving it again gives the same bytes")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "a.scene"};
    const model::Scene scene{full_scene()};
    REQUIRE(model::save_scene(file, scene).has_value());
    const auto loaded{model::load_scene(file)};
    REQUIRE(loaded.has_value());
    CHECK(*loaded == scene);
    const std::string text{read_text(file)};
    REQUIRE(model::save_scene(file, *loaded).has_value());
    CHECK(read_text(file) == text);
    CHECK(text.starts_with(
        "{\n    \"format\": \"primal-scene\",\n    \"version\": 3,\n    \"name\": \"H\xc3\xb6hle\",\n"));
    CHECK(text.contains(R"("seed": "9007199254740993")"));
    CHECK(text.contains(R"("position": [0.1, 2.0, 0.0])"));
}

TEST_CASE("scene file: one of the first version opens")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "a.scene"};
    model::Scene scene{full_scene()};
    scene.actors.pop_back(); // there were no instances
    REQUIRE(model::save_scene(file, scene).has_value());
    write_text(file, with_text(read_text(file), R"("version": 3)", R"("version": 1)"));
    const auto loaded{model::load_scene(file)};
    REQUIRE(loaded.has_value());
    CHECK(*loaded == scene);
}

TEST_CASE("scene file: a change of one field changes one line")
{
    const TestFolder folder{};
    model::Scene scene{full_scene()};
    const auto lines{[&]
                     {
                         const std::filesystem::path file{folder.path() / "a.scene"};
                         REQUIRE(model::save_scene(file, scene).has_value());
                         std::ifstream stream{file};
                         std::vector<std::string> all;
                         for (std::string line; std::getline(stream, line);)
                         {
                             all.push_back(line);
                         }
                         return all;
                     }};
    const auto before{lines()};
    const auto changed_lines{
        [&]
        {
            const auto after{lines()};
            REQUIRE(after.size() == before.size());
            return std::ranges::count(std::views::zip_transform(std::not_equal_to{}, before, after), true);
        }};
    CHECK(changed_lines() == 0);
    scene.actors[0].behaviors[0].fields[7].value = "[9.0, 8.0, 7.0]";
    CHECK(changed_lines() == 1);
    scene = full_scene();
    scene.actors[0].parts[1].transform.position.y = 5.f;
    CHECK(changed_lines() == 1);
}

TEST_CASE("scene file: a bad value gets the default, and what isn't known stays")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "a.scene"};
    REQUIRE(model::save_scene(file, full_scene()).has_value());
    const std::string text{read_text(file)};
    const auto fields_after{[&](const std::string_view from, const std::string_view to)
                            {
                                write_text(file, with_text(text, from, to));
                                const auto scene{model::load_scene(file)};
                                REQUIRE(scene.has_value());
                                return scene->actors[0].behaviors[0].fields;
                            }};
    const std::vector<model::Field> all{full_scene().actors[0].behaviors[0].fields};
    const auto has{[](const std::vector<model::Field> &fields, const std::string_view name)
                   { return std::ranges::contains(fields, name, &model::Field::name); }};

    const auto wrong{fields_after(R"("mood": "angry")", R"("mood": "sad")")};
    CHECK(wrong.size() == all.size() - 1);
    CHECK_FALSE(has(wrong, "mood"));
    const auto renamed{fields_after(R"("mood":)", R"("old_mood":)")};
    CHECK(renamed.size() == all.size());
    CHECK(has(renamed, "old_mood"));
    const auto dead{fields_after(R"("target": ")" + to_text(guid(2)), R"("target": ")" + to_text(guid(77)))};
    CHECK(dead.size() == all.size() - 1);
    CHECK_FALSE(has(dead, "target"));
}

TEST_CASE("scene file: broken ones are refused")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "a.scene"};
    CHECK(model::load_scene(file).error() == model::FileError::missing_file);
    REQUIRE(model::save_scene(file, full_scene()).has_value());
    const std::string text{read_text(file)};
    using enum model::FileError;
    const std::string tank{to_text(guid(1))};
    const std::string hull{to_text(guid(2))};
    const std::pair<std::string, model::FileError> refused[]{
        {text.substr(0, text.size() / 2), wrong_format},
        {"\xef\xbb\xbf <?xml version=\"1.0\"?>", old_project},
        {with_text(text, "primal-scene", "primal-prefab"), wrong_format},
        {with_text(text, R"("version": 3)", R"("version": 4)"), newer_version},
        {with_text(text, R"("actors": [)", R"("actors": 1, "x": [)"), bad_data},
        {with_text(text, R"("actors": [)", R"("actors": [3, )"), bad_data},
        {with_text(text, R"("name": "Tank")", R"("name": 3)"), bad_data},
        {with_text(text, R"("class": "game::Tank")", R"("class": "")"), bad_data},
        {with_text(text, tank, "tank"), bad_data},
        {with_text(text, tank, hull), bad_data}, // twice
        {with_text(text, R"("position": [0.0, 0.0, 0.0])", R"("position": [0.0, 0.0])"), bad_data},
        {with_text(text, R"("parent": ")" + hull, R"("parent": ")" + to_text(guid(5))), bad_data},
        {with_text(text, R"("fields": {)", R"("fields": 1, "x": {)"), bad_data},
        {with_text(text, R"("geometry": [)", R"("geometry": [1, )"), bad_data}};
    for (const auto &[broken, error] : refused)
    {
        CAPTURE(broken);
        write_text(file, broken);
        const auto scene{model::load_scene(file)};
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error() == error);
    }
}

TEST_CASE("scene: what hangs together wrongly is found, and not written")
{
    const auto problem_after{[](const auto &change)
                             {
                                 model::Scene scene{full_scene()};
                                 change(scene.actors);
                                 return model::find_problem(scene.actors);
                             }};
    using actor_list = std::vector<model::Actor>;
    CHECK(problem_after([](actor_list &) {}).empty());
    CHECK_FALSE(problem_after([](actor_list &actors) { actors[0].guid = {}; }).empty());
    CHECK_FALSE(problem_after([](actor_list &actors) { actors[0].parts[0].parent = guid(3); }).empty());
    CHECK_FALSE(problem_after([](actor_list &actors) { actors[0].parts[1].parent = {}; }).empty());
    CHECK_FALSE(problem_after([](actor_list &actors) { actors[0].parts[1].parent = guid(3); }).empty());
    CHECK_FALSE(problem_after([](actor_list &actors) { actors[1].attached_to = guid(4); }).empty()); // not a part
    CHECK_FALSE(problem_after([](actor_list &actors) { actors[1].attached_to = guid(5); }).empty()); // its own
    CHECK_FALSE(problem_after([](actor_list &actors) { actors[0].attached_to = guid(5); }).empty()); // a circle

    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "a.scene"};
    for (const auto &change :
         std::initializer_list<std::function<void(model::Actor &)>>{
             [](model::Actor &actor) { actor.guid = {}; },
             [](model::Actor &actor) { actor.class_name.clear(); },
             [](model::Actor &actor) { actor.fields[0].value = "oops"; },
             [](model::Actor &actor) { actor.parts[0].transform.scale.x = std::numeric_limits<f32>::infinity(); }})
    {
        model::Scene scene{full_scene()};
        change(scene.actors[0]);
        CHECK(model::save_scene(file, scene).error() == model::FileError::bad_data);
        CHECK_FALSE(std::filesystem::exists(file));
    }
}

TEST_CASE("prefab file: it comes back, and what it refers to is in it")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "Tank.prefab"};
    model::Prefab prefab{.guid = guid(80), .name = "Tank", .actor = full_scene().actors[0]};
    REQUIRE(model::save_prefab(file, prefab).has_value());
    const auto loaded{model::load_prefab(file)};
    REQUIRE(loaded.has_value());
    CHECK(*loaded == prefab);
    CHECK(model::load_scene(file).error() == model::FileError::wrong_format);

    const std::string text{read_text(file)};
    write_text(file, with_text(text, R"("actor":)", R"("actors":)"));
    CHECK(model::load_prefab(file).error() == model::FileError::bad_data);
    write_text(file, text);
    prefab.actor.attached_to = guid(70);
    CHECK(model::save_prefab(file, prefab).error() == model::FileError::bad_data);
    prefab.actor.attached_to = {};
    prefab.guid = {};
    CHECK(model::save_prefab(file, prefab).error() == model::FileError::bad_data);
    CHECK(read_text(file) == text);
}

TEST_CASE("project file: two scenes come back, and a broken one is left alone")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "Ship.primal"};
    model::Project project{
        .name = "Ship",
        .file = file,
        .scenes =
            {{.path = "Scenes/Main.scene", .scene = {.name = "Main"}},
             {.path = "Scenes/H\xc3\xb6hle.scene", .scene = full_scene()}},
        .active_scene = 1};
    REQUIRE(model::save_project(project).has_value());
    const auto loaded{model::load_project(file)};
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->scenes.size() == 2);
    CHECK(loaded->active_scene == 1);
    CHECK(loaded->scenes[1].path == project.scenes[1].path);
    CHECK(loaded->scenes[0].scene == project.scenes[0].scene);
    CHECK(loaded->scenes[1].scene == project.scenes[1].scene);
    CHECK_FALSE(loaded->scenes[1].problem.has_value());

    const std::filesystem::path main{folder.path() / "Scenes" / "Main.scene"};
    const std::string text{read_text(file)};
    write_text(main, "{ my work");
    write_text(file, with_text(text, R"("scenes": [)", R"("scenes": ["../out.scene", "Scenes/gone.scene", )"));
    const auto partly{model::load_project(file)};
    REQUIRE(partly.has_value());
    REQUIRE(partly->scenes.size() == 4);
    CHECK(partly->scenes[0].problem == model::FileError::outside_project);
    CHECK(partly->scenes[1].problem == model::FileError::missing_file);
    CHECK(partly->scenes[2].problem == model::FileError::wrong_format);
    CHECK_FALSE(partly->scenes[3].problem.has_value());
    CHECK(partly->active_scene == 3);
    REQUIRE(model::save_project(*partly).has_value());
    CHECK(read_text(main) == "{ my work");
    CHECK_FALSE(std::filesystem::exists(folder.path() / "Scenes" / "gone.scene"));
    CHECK_FALSE(std::filesystem::exists(folder.path().parent_path() / "out.scene"));
    CHECK(read_text(file).contains("../out.scene"));
}

TEST_CASE("project file: scene paths stay in the project, and a scene that can't be saved stops everything")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "Ship.primal"};
    model::Project project{.name = "Ship", .file = file, .scenes = {{.path = "a.scene", .scene = {.name = "A"}}}};
    for (const char *const path :
         {"", ".", "../a.scene", "b/../../a.scene", "/a.scene", "C:/a.scene", "b\\a.scene", "b/"})
    {
        CAPTURE(path);
        project.scenes.resize(1);
        project.scenes.push_back({.path = path});
        CHECK(model::save_project(project).error() == model::FileError::outside_project);
    }
    project.scenes[1] = {.path = "b.scene", .scene = full_scene()};
    project.scenes[1].scene.actors[0].guid = {};
    CHECK(model::save_project(project).error() == model::FileError::bad_data);
    CHECK(std::filesystem::is_empty(folder.path()));

    // A folder has the scene's name: the project file isn't written either.
    project.scenes[1] = {.path = "b.scene", .scene = full_scene()};
    std::filesystem::create_directories(folder.path() / "b.scene" / "x");
    CHECK(model::save_project(project).error() == model::FileError::cannot_write);
    CHECK_FALSE(std::filesystem::exists(file));
}

TEST_CASE("project file: one without scenes opens, one with a wrong list doesn't")
{
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "Ship.primal"};
    write_text(file, R"({"format": "primal-project", "name": "Ship", "version": 1})");
    const auto project{model::load_project(file)};
    REQUIRE(project.has_value());
    CHECK(project->scenes.empty());
    REQUIRE(model::save_project(*project).has_value());
    CHECK(model::load_project(file).has_value());
    for (const std::string_view scenes : {"{}", "[1]", "null"})
    {
        write_text(
            file,
            R"({"format": "primal-project", "version": 1, "name": "Ship", "scenes": )" + std::string{scenes} + "}");
        CHECK(model::load_project(file).error() == model::FileError::bad_data);
    }
}

TEST_SUITE_END();
