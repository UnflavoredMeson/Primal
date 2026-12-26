// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Core/Log.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/Guid.h"
#include "Model/JsonFile.h"
#include "Model/NewActor.h"
#include "Model/PrefabEditing.h"
#include "Model/PrefabEdits.h"
#include "Model/PrefabInstances.h"
#include "Model/Project.h"
#include "Model/Scene.h"
#include "Model/SceneFile.h"
#include "Model/Selection.h"
#include "Model/WorldTransforms.h"
#include "TestFolder.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <ostream> // doctest prints string views with it (MSVC)
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace primal;

namespace
{

namespace model = editor::model;
using model::EditError;

// Registered by the tests of the edits: a base, an arm on it and a lamp on the arm, and a behavior with `steps`.
constexpr const char *crane_class{"EditTestCrane"};
constexpr const char *swing_class{"EditTestSwing"};

auto quoted(const model::Guid &guid) -> std::string
{
    return '"' + to_text(guid) + '"';
}

auto value_of(const std::vector<model::Field> &fields, const std::string_view name) -> std::string
{
    const auto found{std::ranges::find(fields, name, &model::Field::name)};
    return found == fields.end() ? std::string{"none"} : found->value;
}

auto is_near(const math::m4x4 &a, const math::m4x4 &b) -> bool
{
    const std::span<const f32, 16> x{&a._11, 16};
    const std::span<const f32, 16> y{&b._11, 16};
    return std::ranges::equal(x, y, [](const f32 p, const f32 q) { return std::abs(p - q) < 1e-3f; });
}

class QuietLog
{
  public:
    QuietLog()
    {
        log::enable_console(false);
    }
    ~QuietLog()
    {
        log::flush();
        log::enable_console(true);
    }
    DISABLE_COPY_AND_MOVE(QuietLog);
};

// A project on the disk with one empty scene.
struct Editing
{
    TestFolder folder;
    model::EditorState state{};

    Editing()
    {
        state.project = model::Project{
            .name = "Ship",
            .file = folder.path() / "Ship.primal",
            .scenes = {
                {.path = "Scenes/Main.scene", .scene = {.name = "Main"}},
                {.path = "Scenes/Other.scene", .scene = {.name = "Other"}}}};
    }

    [[nodiscard]] auto project() -> model::Project &
    {
        REQUIRE(state.project.has_value());
        return *state.project; // NOLINT(bugprone-unchecked-optional-access): required above
    }
    [[nodiscard]] auto scene() -> const model::Scene &
    {
        return project().scenes.at(project().active_scene).scene;
    }
    [[nodiscard]] auto actor(const model::Guid &guid) -> const model::Actor &
    {
        const model::Actor *const found{model::find_actor(scene(), guid)};
        REQUIRE(found != nullptr);
        return *found;
    }
    [[nodiscard]] auto part_of(const model::Guid &guid, const std::string_view name) -> model::Guid
    {
        const std::vector<model::Part> &parts{actor(guid).parts};
        const auto found{std::ranges::find(parts, name, &model::Part::name)};
        REQUIRE(found != parts.end());
        return found->guid;
    }
    [[nodiscard]] auto world(const model::Guid &guid) -> math::m4x4
    {
        return model::world_matrix(scene(), actor(guid).parts.front().guid);
    }
    auto add(const std::string_view class_name) -> model::Guid
    {
        const auto added{model::add_actor(state, model::make_actor(class_name))};
        REQUIRE(added.has_value());
        return *added;
    }
    auto place(const model::Guid &guid, const model::Transform &transform) -> void
    {
        REQUIRE(model::set_transform(state, actor(guid).parts.front().guid, transform).has_value());
        model::end_merge(state);
    }
    auto attach(const model::Guid &guid, const model::Guid &part) -> void
    {
        REQUIRE(model::attach_actor(state, guid, part).has_value());
    }
    auto set(const model::FieldOwner &owner, const std::string_view name, const std::string &value) -> void
    {
        REQUIRE(model::set_field(state, owner, name, value).has_value());
        model::end_merge(state);
    }
    [[nodiscard]] auto copy(const std::vector<model::Guid> &actors) const -> std::string
    {
        const auto text{model::copy_actors(state, actors)};
        REQUIRE(text.has_value());
        return *text;
    }
    // The new actors, in the order of the scene.
    auto paste(const std::string_view text) -> std::vector<model::Guid>
    {
        const size_t before{scene().actors.size()};
        REQUIRE(model::paste_actors(state, text).has_value());
        return added_since(before);
    }
    auto duplicate(const std::vector<model::Guid> &actors) -> std::vector<model::Guid>
    {
        const size_t before{scene().actors.size()};
        REQUIRE(model::duplicate_actors(state, actors).has_value());
        return added_since(before);
    }
    [[nodiscard]] auto added_since(const size_t before) -> std::vector<model::Guid>
    {
        CHECK(model::find_problem(scene().actors).empty());
        std::vector<model::Guid> added;
        for (size_t i{before}; i < scene().actors.size(); ++i)
        {
            added.push_back(scene().actors[i].guid);
        }
        return added;
    }
};

// What an actor is without its name and GUIDs: a copy has the same.
auto content_of(const model::Actor &actor) -> model::Actor
{
    model::Actor same{actor};
    same.name.clear();
    same.guid = {};
    same.attached_to = {};
    std::map<model::Guid, model::Guid> guids{{actor.guid, {.high = 1, .low = 1}}};
    for (u64 i{0}; i < actor.parts.size(); ++i)
    {
        guids.emplace(actor.parts[i].guid, model::Guid{.high = 2, .low = i + 1});
    }
    model::replace_guids(same, guids);
    for (model::Part &part : same.parts)
    {
        part.guid = guids.at(part.guid);
        part.parent = part.parent.is_valid() ? guids.at(part.parent) : model::Guid{};
    }
    return same;
}

// The edit may be refused.
template <class Result>
auto attempt(const Result &) -> void
{
}

// The edit is one step: undone, the scene and the selection are as before, and redone as after.
template <class Edit>
auto check_step(Editing &editing, const std::string_view label, const Edit &edit) -> void
{
    CAPTURE(label);
    const std::vector<model::ProjectScene> before{editing.project().scenes};
    const model::Selection selected_before{editing.state.selection};
    REQUIRE(edit().has_value());
    const std::vector<model::ProjectScene> after{editing.project().scenes};
    const model::Selection selected_after{editing.state.selection};
    CHECK(before != after);
    CHECK(model::find_problem(editing.scene().actors).empty());
    CHECK(editing.state.history.undo_label() == label);
    REQUIRE(model::undo(editing.state));
    CHECK(editing.project().scenes == before);
    CHECK(editing.state.selection == selected_before);
    REQUIRE(model::redo(editing.state));
    CHECK(editing.project().scenes == after);
    CHECK(editing.state.selection == selected_after);
}

template <class Edit>
auto check_refused(Editing &editing, const EditError error, const Edit &edit) -> void
{
    const std::vector<model::ProjectScene> before{editing.project().scenes};
    const u64 version_before{editing.state.history.version()};
    const auto result{edit()};
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error() == error);
    CHECK_FALSE(model::to_message(result.error()).empty());
    CHECK(editing.project().scenes == before);
    CHECK(editing.state.history.version() == version_before);
}

}

TEST_SUITE_BEGIN("editor copies");

TEST_CASE("duplicate: the same actor with GUIDs of its own, in its place, and selected")
{
    Editing editing{};
    const model::Guid crane{editing.add(crane_class)};
    REQUIRE(model::add_behavior(editing.state, crane, swing_class).has_value());
    editing.set({.object = crane}, "speed", "4.0");
    editing.set({.object = crane, .behavior = 0}, "steps", "8");
    editing.place(crane, {.position = {.x = 1.f, .y = 2.f, .z = 3.f}, .rotation_degrees = {.y = 30.f}});
    REQUIRE(model::set_actor_enabled(editing.state, crane, false).has_value());
    editing.state.selection = model::select_actor(crane);

    check_step(editing, "Duplicate Actor", [&] { return model::duplicate_actors(editing.state, std::array{crane}); });
    REQUIRE(editing.scene().actors.size() == 2);
    const model::Actor &copy{editing.scene().actors[1]};
    CHECK(copy.guid != crane);
    CHECK(content_of(copy) == content_of(editing.actor(crane)));
    CHECK(copy.name == editing.actor(crane).name + " 2");
    CHECK(editing.state.selection == model::select_actor(copy.guid));
}

TEST_CASE("duplicate: references and attachments between the copies follow them, others stay")
{
    Editing editing{};
    const model::Guid a{editing.add(crane_class)};
    const model::Guid b{editing.add(crane_class)};
    const model::Guid c{editing.add("actor::Actor")};
    const model::Guid outside{editing.add(crane_class)};
    editing.attach(b, editing.part_of(a, "Arm"));
    editing.attach(c, editing.part_of(b, "Lamp"));
    editing.attach(a, editing.part_of(outside, "Arm"));
    editing.set({.object = a}, "partner", quoted(b));
    editing.set({.object = b}, "partner", quoted(outside));
    editing.set(
        {.object = b},
        "lamps",
        "[" + quoted(editing.part_of(a, "Lamp")) + ", " + quoted(editing.part_of(outside, "Lamp")) + "]");

    check_step(
        editing, "Duplicate Actors", [&] { return model::duplicate_actors(editing.state, std::array{c, b, a}); });
    const std::vector<model::Guid> copies{editing.added_since(4)};
    REQUIRE(copies.size() == 3); // in the order of the scene
    CHECK(editing.actor(copies[1]).attached_to == editing.part_of(copies[0], "Arm"));
    CHECK(editing.actor(copies[2]).attached_to == editing.part_of(copies[1], "Lamp"));
    CHECK(editing.actor(copies[0]).attached_to == editing.part_of(outside, "Arm"));
    CHECK(value_of(editing.actor(copies[0]).fields, "partner") == quoted(copies[1]));
    CHECK(value_of(editing.actor(copies[1]).fields, "partner") == quoted(outside));
    const std::string lamps{value_of(editing.actor(copies[1]).fields, "lamps")};
    CHECK(lamps.contains(quoted(editing.part_of(copies[0], "Lamp"))));
    CHECK(lamps.contains(quoted(editing.part_of(outside, "Lamp"))));
    CHECK(value_of(editing.actor(a).fields, "partner") == quoted(b));
    // The main actor stays the main one: the last that was chosen.
    CHECK(editing.state.selection == model::select_actors(std::array{copies[2], copies[1], copies[0]}));
}

TEST_CASE("duplicate: an actor that hangs on a copied one isn't copied with it")
{
    Editing editing{};
    const model::Guid a{editing.add(crane_class)};
    const model::Guid b{editing.add("actor::Actor")};
    editing.attach(b, editing.part_of(a, "Arm"));
    CHECK(editing.duplicate({a}).size() == 1);
    CHECK(editing.duplicate({a, a}).size() == 1);
    CHECK(editing.actor(b).attached_to == editing.part_of(a, "Arm"));
}

TEST_CASE("copies get names of their own, counted on from the number at the end")
{
    Editing editing{};
    const auto name_of_copy{[&](const std::string &name)
                            {
                                const model::Guid actor{editing.add("actor::Actor")};
                                REQUIRE(model::rename_actor(editing.state, actor, name).has_value());
                                return editing.actor(editing.duplicate({actor}).at(0)).name;
                            }};
    CHECK(name_of_copy("Box") == "Box 2");
    CHECK(name_of_copy("Box 2") == "Box 3");
    CHECK(name_of_copy("Box 41") == "Box 4");
    CHECK(name_of_copy("Level 01") == "Level 01 2");
    CHECK(name_of_copy("7") == "7 2");
    CHECK(name_of_copy("R2D2") == "R2D2 2");
    CHECK(name_of_copy("Car 99999999999999999999") == "Car 99999999999999999999 2");
}

TEST_CASE("copy and paste: the clipboard's text gives the same as duplicate, as often as wanted")
{
    Editing editing{};
    const model::Guid a{editing.add(crane_class)};
    const model::Guid b{editing.add(crane_class)};
    editing.attach(b, editing.part_of(a, "Arm"));
    editing.set({.object = a}, "partner", quoted(b));
    const u64 version_before{editing.state.history.version()};
    const std::string text{editing.copy({b, a})};
    CHECK(editing.state.history.version() == version_before);

    check_step(editing, "Paste Actors", [&] { return model::paste_actors(editing.state, text); });
    const std::vector<model::Guid> first{editing.added_since(2)};
    const std::vector<model::Guid> second{editing.paste(text)};
    REQUIRE(first.size() == 2);
    REQUIRE(second.size() == 2);
    CHECK(first[0] != second[0]);
    for (const std::vector<model::Guid> &copies : {first, second})
    {
        CHECK(content_of(editing.actor(copies[1])) == content_of(editing.actor(b)));
        CHECK(editing.actor(copies[1]).attached_to == editing.part_of(copies[0], "Arm"));
        CHECK(value_of(editing.actor(copies[0]).fields, "partner") == quoted(copies[1]));
    }
    CHECK(editing.state.selection == model::select_actors(second));
}

TEST_CASE("paste: what isn't in the scene is let go, and the actor stays where it was in the world")
{
    const QuietLog quiet{};
    Editing editing{};
    const model::Guid holder{editing.add(crane_class)};
    const model::Guid actor{editing.add(crane_class)};
    editing.place(
        holder,
        {.position = {.x = 5.f, .y = 1.f, .z = -2.f},
         .rotation_degrees = {.x = 20.f, .y = 50.f},
         .scale = {.x = 2.f, .y = 2.f, .z = 2.f}});
    editing.attach(actor, editing.part_of(holder, "Arm"));
    editing.place(actor, {.position = {.x = 1.f}, .rotation_degrees = {.z = 15.f}});
    editing.set({.object = actor}, "partner", quoted(holder));
    const math::m4x4 world{editing.world(actor)};
    const std::string text{editing.copy({actor})};

    // Its scene still has them.
    const std::vector<model::Guid> here{editing.paste(text)};
    REQUIRE(here.size() == 1);
    CHECK(editing.actor(here[0]).attached_to == editing.part_of(holder, "Arm"));
    CHECK(value_of(editing.actor(here[0]).fields, "partner") == quoted(holder));

    REQUIRE(model::set_active_scene(editing.state, 1).has_value());
    const std::vector<model::Guid> there{editing.paste(text)};
    REQUIRE(there.size() == 1);
    CHECK_FALSE(editing.actor(there[0]).attached_to.is_valid());
    CHECK(is_near(editing.world(there[0]), world));
    CHECK(value_of(editing.actor(there[0]).fields, "partner") == "none");
    CHECK(editing.actor(there[0]).name == "Edit Test Crane 2");
}

TEST_CASE("cut: gone in one step, and pasted again with the references among them")
{
    const QuietLog quiet{};
    Editing editing{};
    const model::Guid a{editing.add(crane_class)};
    const model::Guid b{editing.add(crane_class)};
    const model::Guid stays{editing.add(crane_class)};
    editing.attach(b, editing.part_of(a, "Arm"));
    editing.set({.object = a}, "partner", quoted(b));
    editing.set({.object = stays}, "partner", quoted(a));
    const std::string name{editing.actor(a).name};

    std::string text;
    check_step(
        editing,
        "Cut Actors",
        [&]
        {
            auto cut{model::cut_actors(editing.state, std::array{a, b})};
            text = cut.value_or(std::string{});
            return cut;
        });
    CHECK(editing.scene().actors.size() == 1);
    const std::vector<model::Guid> pasted{editing.paste(text)};
    REQUIRE(pasted.size() == 2);
    CHECK(editing.actor(pasted[0]).name == name);
    CHECK(editing.actor(pasted[1]).attached_to == editing.part_of(pasted[0], "Arm"));
    CHECK(value_of(editing.actor(pasted[0]).fields, "partner") == quoted(pasted[1]));
}

TEST_CASE("a copied instance is one of the same prefab, with its overrides and what hangs on its parts")
{
    Editing editing{};
    const model::Guid crane{editing.add(crane_class)};
    REQUIRE(model::add_behavior(editing.state, crane, swing_class).has_value());
    editing.set({.object = crane}, "partner", quoted(crane));
    const auto prefab{model::save_as_prefab(editing.state, crane)};
    REQUIRE(prefab.has_value());
    editing.set({.object = crane}, "speed", "9.0");
    editing.set({.object = crane, .behavior = 0}, "steps", "77");
    editing.place(crane, {.position = {.x = 3.f}, .rotation_degrees = {.y = 45.f}});
    const model::Guid child{editing.add(crane_class)};
    editing.attach(child, editing.part_of(crane, "Lamp"));
    editing.set({.object = child}, "lamps", "[" + quoted(editing.part_of(crane, "Lamp")) + R"(, ""])");

    const std::string text{editing.copy({crane, child})};
    for (const std::vector<model::Guid> &copies : {editing.duplicate({crane, child}), editing.paste(text)})
    {
        REQUIRE(copies.size() == 2);
        const model::Actor &copy{editing.actor(copies[0])};
        CHECK(copy.prefab == *prefab);
        CHECK(content_of(copy) == content_of(editing.actor(crane)));
        CHECK(copy.has_own_rotation);
        CHECK_FALSE(copy.has_own_scale);
        CHECK(value_of(copy.behaviors.at(0).fields, "steps") == "77");
        CHECK(editing.actor(copies[1]).attached_to == editing.part_of(copies[0], "Lamp"));
        CHECK(value_of(editing.actor(copies[1]).fields, "lamps").contains(quoted(editing.part_of(copies[0], "Lamp"))));
    }
    // The parts' GUIDs are those that the prefab gives them, or they would change with the next load.
    model::Scene again{editing.scene()};
    CHECK(model::update_instances(again, editing.project().prefabs, "test"));
    CHECK(again == editing.scene());
}

TEST_CASE("a copied instance whose prefab is missing is kept, and what hangs on its unseen parts stays there")
{
    const QuietLog quiet{};
    Editing editing{};
    const model::Guid crane{editing.add(crane_class)};
    REQUIRE(model::save_as_prefab(editing.state, crane).has_value());
    editing.set({.object = crane}, "speed", "9.0");
    const model::Guid child{editing.add(crane_class)};
    editing.attach(child, editing.part_of(crane, "Lamp"));
    editing.set({.object = child}, "partner", quoted(crane));
    const model::Guid lamp{editing.part_of(crane, "Lamp")};
    const std::string with_prefab{editing.copy({crane, child})};
    const math::m4x4 child_world{editing.world(child)};

    // As it is loaded without the prefab.
    const std::filesystem::path file{editing.folder.path() / "a.scene"};
    REQUIRE(model::save_scene(file, editing.scene()).has_value());
    const auto loaded{model::load_scene(file)};
    REQUIRE(loaded.has_value());
    editing.project().prefabs.clear();
    editing.project().scenes[0].scene = *loaded;
    editing.state.history = {};
    REQUIRE(model::is_prefab_missing(editing.actor(crane)));

    const std::string text{editing.copy({crane, child})};
    for (const std::vector<model::Guid> &copies : {editing.duplicate({crane, child}), editing.paste(text)})
    {
        REQUIRE(copies.size() == 2);
        CHECK(model::is_prefab_missing(editing.actor(copies[0])));
        CHECK(value_of(editing.actor(copies[0]).fields, "speed") == "9.0");
        CHECK(editing.actor(copies[1]).attached_to == lamp);
        CHECK(value_of(editing.actor(copies[1]).fields, "partner") == quoted(copies[0]));
    }
    CHECK(model::save_scene(file, editing.scene()).has_value());
    CHECK(model::load_scene(file) == editing.scene());

    // Copied while the prefab was there, to a project that doesn't have it.
    REQUIRE(model::set_active_scene(editing.state, 1).has_value());
    const std::vector<model::Guid> copies{editing.paste(with_prefab)};
    REQUIRE(copies.size() == 2);
    CHECK_FALSE(editing.actor(copies[1]).attached_to.is_valid());
    CHECK(is_near(editing.world(copies[1]), child_world));
}

TEST_CASE("paste: text that isn't of copied actors changes nothing")
{
    const QuietLog quiet{};
    Editing editing{};
    const model::Guid crane{editing.add(crane_class)};
    const std::string good{editing.copy({crane})};
    const auto with{[&](const std::string_view what, const std::string_view instead)
                    {
                        std::string text{good};
                        const size_t at{text.find(what)};
                        REQUIRE(at != std::string::npos);
                        return text.replace(at, what.size(), instead);
                    }};
    const std::string root{to_text(editing.part_of(crane, "Base"))};
    for (const std::string &text : {
             std::string{},
             std::string{"Hello"},
             std::string{"[1, 2]"},
             std::string{"{}"},
             std::string{R"({"format": "primal-actors", "version": 1})"},
             std::string{R"({"format": "primal-actors", "version": 1, "actors": [{}]})"},
             std::string{R"({"format": "primal-actors", "version": 1, "actors": 7})"},
             good.substr(0, good.size() / 2),
             with("primal-actors", "primal-scene"),
             with("\"version\": 1", "\"version\": 99"),
             with(to_text(crane), root), // two objects with one GUID
             with("\"parts\"", "\"Parts\""),
             with("\"parent\"", "\"Parent\""),
         })
    {
        CAPTURE(text);
        check_refused(editing, EditError::nothing_to_paste, [&] { return model::paste_actors(editing.state, text); });
    }
    CHECK(model::paste_actors(editing.state, good).has_value());
}

TEST_CASE("a scene file with an actor without parts isn't opened")
{
    const QuietLog quiet{};
    const TestFolder folder{};
    const std::filesystem::path file{folder.path() / "a.scene"};
    model::Scene scene{.name = "A", .actors = {model::make_actor("actor::Actor")}};
    scene.actors[0].parts.clear();
    CHECK_FALSE(model::find_problem(scene.actors).empty());
    CHECK_FALSE(model::save_scene(file, scene).has_value());
}

TEST_CASE("copies are refused without a scene, without actors, and while a prefab is edited")
{
    Editing editing{};
    const model::Guid crane{editing.add(crane_class)};
    const std::string text{editing.copy({crane})};
    const std::vector<model::Guid> unknown{model::new_guid()};
    const auto check_all{
        [&](const EditError error, const std::vector<model::Guid> &actors)
        {
            check_refused(editing, error, [&] { return model::duplicate_actors(editing.state, actors); });
            check_refused(editing, error, [&] { return model::copy_actors(editing.state, actors); });
            check_refused(editing, error, [&] { return model::cut_actors(editing.state, actors); });
        }};
    check_all(EditError::not_found, {});
    check_all(EditError::not_found, unknown);
    check_all(EditError::not_found, {crane, unknown[0]});

    editing.project().scenes[1].problem = model::FileError::bad_data;
    editing.project().active_scene = 1;
    check_all(EditError::scene_not_open, {crane});
    check_refused(editing, EditError::scene_not_open, [&] { return model::paste_actors(editing.state, text); });
    editing.project().active_scene = 0;

    const auto prefab{model::save_as_prefab(editing.state, crane)};
    REQUIRE(prefab.has_value());
    REQUIRE(model::open_prefab(editing.state, *prefab).has_value());
    check_all(EditError::in_prefab, {editing.scene().actors.at(0).guid});
    check_refused(editing, EditError::in_prefab, [&] { return model::paste_actors(editing.state, text); });
}

TEST_CASE("random copies: the scene stays whole, and comes back from its file")
{
    const QuietLog quiet{};
    Editing editing{};
    std::mt19937 random{144}; // NOLINT(bugprone-random-generator-seed): the same edits in every run
    const auto below{[&](const size_t count) { return std::uniform_int_distribution<size_t>{0, count - 1}(random); }};
    const model::Guid first{editing.add(crane_class)};
    REQUIRE(model::save_as_prefab(editing.state, first).has_value());
    editing.add(crane_class);
    std::string text{editing.copy({first})};
    size_t most_actors{0};
    for (u32 i{0}; i < 300; ++i)
    {
        CAPTURE(i);
        std::vector<model::Guid> some;
        const std::vector<model::Actor> actors{editing.scene().actors};
        for (const model::Actor &actor : actors)
        {
            if (below(3) == 0)
            {
                some.push_back(actor.guid);
            }
        }
        switch (actors.size() > 40 ? 3 : below(6))
        {
            case 0: attempt(model::duplicate_actors(editing.state, some)); break;
            case 1: attempt(model::paste_actors(editing.state, text)); break;
            case 2: text = model::copy_actors(editing.state, some).value_or(text); break;
            case 3: text = model::cut_actors(editing.state, some).value_or(text); break;
            case 4:
                if (!actors.empty())
                {
                    const std::vector<model::Part> &parts{actors[below(actors.size())].parts};
                    attempt(model::attach_actors(editing.state, some, parts[below(parts.size())].guid));
                }
                break;
            default:
                if (!some.empty())
                {
                    attempt(
                        model::set_field(
                            editing.state, {.object = some[0]}, "partner", quoted(actors[below(actors.size())].guid)));
                    model::end_merge(editing.state);
                }
                break;
        }
        REQUIRE(model::find_problem(editing.scene().actors).empty());
        most_actors = std::max(most_actors, editing.scene().actors.size());
        if (i % 20 == 0)
        {
            const std::filesystem::path file{editing.folder.path() / "a.scene"};
            REQUIRE(model::save_scene(file, editing.scene()).has_value());
            REQUIRE(model::load_scene(file, editing.project().prefabs) == editing.scene());
        }
    }
    CHECK(most_actors > 20);
    const std::vector<model::ProjectScene> after{editing.project().scenes};
    u32 steps{0};
    while (model::undo(editing.state))
    {
        ++steps;
    }
    CHECK(editing.scene().actors.empty());
    for (u32 i{0}; i < steps; ++i)
    {
        REQUIRE(model::redo(editing.state));
    }
    CHECK(editing.project().scenes == after);
}

TEST_SUITE_END();
