// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/Guid.h"
#include "Model/NewActor.h"
#include "Model/PrefabEditing.h"
#include "Model/PrefabEdits.h"
#include "Model/PrefabInstances.h"
#include "Model/Project.h"
#include "Model/ProjectActions.h"
#include "Model/Scene.h"
#include "Model/SceneFile.h"
#include "Model/Selection.h"
#include "Model/ViewLayout.h"
#include "Model/ViewportState.h"
#include "Model/WorldTransforms.h"
#include "TestFolder.h"

#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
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

auto read_text(const std::filesystem::path &file) -> std::string
{
    std::ifstream stream{file, std::ios::binary};
    return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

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
            .scenes = {{.path = "Scenes/Main.scene", .scene = {.name = "Main"}}}};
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
    [[nodiscard]] auto part_of(const model::Guid &guid, const std::string_view name) -> const model::Part &
    {
        const std::vector<model::Part> &parts{actor(guid).parts};
        const auto found{std::ranges::find(parts, name, &model::Part::name)};
        REQUIRE(found != parts.end());
        return *found;
    }
    [[nodiscard]] auto prefab(const model::Guid &guid) -> const model::Prefab &
    {
        const model::Prefab *const found{model::find_prefab(project().prefabs, guid)};
        REQUIRE(found != nullptr);
        return *found;
    }
    auto add(const std::string_view class_name) -> model::Guid
    {
        const auto added{model::add_actor(state, model::make_actor(class_name))};
        REQUIRE(added.has_value());
        return *added;
    }
    auto place(const model::Guid &prefab) -> model::Guid
    {
        const auto added{model::add_instance(state, prefab)};
        REQUIRE(added.has_value());
        return *added;
    }
    auto set(const model::FieldOwner &owner, const std::string_view name, const std::string &value) -> void
    {
        REQUIRE(model::set_field(state, owner, name, value).has_value());
        model::end_merge(state);
    }
    // A crane with an extra part, a Swing, and references to its own lamp.
    auto make_crane() -> model::Guid
    {
        const model::Guid crane{add(crane_class)};
        REQUIRE(model::add_part(state, crane, part_of(crane, "Arm").guid, "actor::MeshPart").has_value());
        REQUIRE(model::add_behavior(state, crane, swing_class).has_value());
        set({.object = crane}, "speed", "4.0");
        set({.object = crane, .behavior = 0}, "steps", "8");
        set({.object = crane}, "lamps", "[" + quoted(part_of(crane, "Lamp").guid) + ", \"\"]");
        set({.object = crane}, "partner", quoted(crane));
        return crane;
    }
    // Its prefab. The crane is an instance of it afterwards.
    auto make_prefab(const model::Guid &crane) -> model::Guid
    {
        const auto saved{model::save_as_prefab(state, crane)};
        REQUIRE(saved.has_value());
        return *saved;
    }
    auto reopen() -> void
    {
        REQUIRE(model::save_open_project(state));
        auto loaded{model::load_project(project().file)};
        REQUIRE(loaded.has_value());
        state.project = *std::move(loaded);
        state.history = {};
    }
};

template <class Edit>
auto check_step(Editing &editing, const std::string_view label, const Edit &edit) -> void
{
    CAPTURE(label);
    const std::vector<model::ProjectScene> before{editing.project().scenes};
    REQUIRE(edit().has_value());
    const std::vector<model::ProjectScene> after{editing.project().scenes};
    CHECK(before != after);
    CHECK(model::find_problem(editing.scene().actors).empty());
    CHECK(editing.state.history.undo_label() == label);
    REQUIRE(model::undo(editing.state));
    CHECK(editing.project().scenes == before);
    REQUIRE(model::redo(editing.state));
    CHECK(editing.project().scenes == after);
}

template <class Edit>
auto check_refused(Editing &editing, const EditError error, const Edit &edit) -> void
{
    const std::vector<model::ProjectScene> before{editing.project().scenes};
    const auto result{edit()};
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error() == error);
    CHECK_FALSE(model::to_message(result.error()).empty());
    CHECK(editing.project().scenes == before);
}

}

TEST_SUITE_BEGIN("editor prefabs");

TEST_CASE("instance guids: the same every time, different for each part and instance, and recognized")
{
    const model::Guid instance{.high = 0x0123'4567'89ab'4def, .low = 0x8123'4567'89ab'cdef};
    const model::Guid part{.high = 1, .low = 2};
    const model::Guid guid{model::instance_part_guid(instance, part)};
    // Files have these: it may never change.
    CHECK(to_text(guid) == "d999373d-0ddb-8f2e-919b-7e3ee57ae86b");
    CHECK(model::is_instance_part(instance, guid));
    CHECK_FALSE(model::is_instance_part(instance, part));
    const model::Guid other_instance{model::new_guid()};
    CHECK_FALSE(model::is_instance_part(other_instance, guid));
    CHECK(model::instance_part_guid(other_instance, part) != guid);
    CHECK(model::instance_part_guid(instance, {.high = 2, .low = 1}) != guid);
}

TEST_CASE("save as prefab: the actor becomes an instance, and what refers to its parts follows")
{
    Editing editing{};
    const model::Guid crane{editing.make_crane()};
    const model::Guid lamp{editing.part_of(crane, "Lamp").guid};
    const model::Guid other{editing.add(crane_class)};
    editing.set({.object = other}, "partner", quoted(crane));
    editing.set({.object = other}, "lamps", "[" + quoted(lamp) + ", \"\"]");
    REQUIRE(model::attach_actor(editing.state, other, lamp).has_value());
    // What it refers to outside of itself.
    editing.set({.object = crane}, "partner", quoted(other));
    editing.set(
        {.object = crane}, "lamps", "[" + quoted(lamp) + ", " + quoted(editing.part_of(other, "Lamp").guid) + "]");
    REQUIRE(model::rename_actor(editing.state, crane, "Big: Crane").has_value());
    model::end_merge(editing.state);
    REQUIRE(
        model::set_transform(
            editing.state,
            editing.actor(crane).parts[0].guid,
            {.position = {.x = 5.f}, .scale = {.x = 2.f, .y = 2.f, .z = 2.f}})
            .has_value());
    model::end_merge(editing.state);
    editing.state.selection = model::select_part(crane, lamp);

    model::Guid prefab{};
    check_step(
        editing,
        "Save as Prefab",
        [&]
        {
            const auto saved{model::save_as_prefab(editing.state, crane)};
            prefab = saved.value_or(model::Guid{});
            return saved;
        });
    const model::Actor &instance{editing.actor(crane)};
    CHECK(instance.prefab == prefab);
    CHECK(instance.name == "Big: Crane");
    CHECK(instance.class_name == crane_class);
    REQUIRE(instance.parts.size() == 4);
    CHECK(instance.parts[0].transform.position.x == 5.f);
    CHECK(value_of(instance.fields, "speed") == "none"); // the prefab's
    const model::Guid new_lamp{editing.part_of(crane, "Lamp").guid};
    CHECK(new_lamp != lamp);
    CHECK(model::is_instance_part(crane, new_lamp));
    CHECK(editing.state.selection == model::select_actor(crane));

    CHECK(editing.actor(other).attached_to == new_lamp);
    CHECK(value_of(editing.actor(other).fields, "lamps") == "[" + quoted(new_lamp) + ", \"\"]");
    CHECK(value_of(editing.actor(other).fields, "partner") == quoted(crane));
    // It still refers to the other one, but the prefab doesn't.
    CHECK(value_of(instance.fields, "partner") == quoted(other));
    CHECK(
        value_of(instance.fields, "lamps") ==
        "[" + quoted(new_lamp) + ", " + quoted(editing.part_of(other, "Lamp").guid) + "]");

    const model::Prefab &saved{editing.prefab(prefab)};
    CHECK(saved.name == "Big_ Crane");
    CHECK(value_of(saved.actor.fields, "speed") == "4.0");
    CHECK(value_of(saved.actor.fields, "partner") == R"("")");
    CHECK(value_of(saved.actor.fields, "lamps") == "[" + quoted(lamp) + ", \"\"]");
    CHECK(saved.actor.parts[0].transform.position.x == 0.f);
    CHECK(saved.actor.parts[0].transform.scale.x == 2.f);
    const auto file{model::load_prefab(editing.folder.path() / "Prefabs" / "Big_ Crane.prefab")};
    REQUIRE(file.has_value());
    CHECK(*file == saved);

    // Undo gives the actor back and leaves the file.
    REQUIRE(model::undo(editing.state));
    CHECK(editing.actor(other).attached_to == lamp);
    CHECK_FALSE(editing.actor(crane).prefab.is_valid());
    CHECK(std::filesystem::exists(editing.folder.path() / "Prefabs" / "Big_ Crane.prefab"));
}

TEST_CASE("save as prefab: names are unique and files are never overwritten; what can't be saved changes nothing")
{
    Editing editing{};
    const auto prefab_name{[&](const std::string &actor_name)
                           {
                               const model::Guid crane{editing.add(crane_class)};
                               REQUIRE(model::rename_actor(editing.state, crane, actor_name).has_value());
                               return editing.prefab(editing.make_prefab(crane)).name;
                           }};
    CHECK(prefab_name("Crane") == "Crane");
    CHECK(prefab_name("cRANE") == "cRANE 2"); // the same file on Windows
    write_text(editing.folder.path() / "Prefabs" / "Tower.prefab", "mine");
    CHECK(prefab_name("Tower") == "Tower 2");
    CHECK(read_text(editing.folder.path() / "Prefabs" / "Tower.prefab") == "mine");
    CHECK(prefab_name("#12") == "12"); // "#12" is a hash in a PrefabRef field

    const model::Guid crane{editing.actor(editing.scene().actors[0].guid).guid};
    check_refused(editing, EditError::is_instance, [&] { return model::save_as_prefab(editing.state, crane); });
    check_refused(editing, EditError::not_found, [&] { return model::save_as_prefab(editing.state, {}); });

    const model::Guid plain{editing.add(crane_class)};
    std::filesystem::remove_all(editing.folder.path() / "Prefabs");
    write_text(editing.folder.path() / "Prefabs", "a file has the folder's name");
    const size_t count{editing.project().prefabs.size()};
    check_refused(editing, EditError::cannot_write, [&] { return model::save_as_prefab(editing.state, plain); });
    CHECK(editing.project().prefabs.size() == count);
}

TEST_CASE("a prefab edit reaches every instance, and each keeps its overrides")
{
    Editing editing{};
    const model::Guid first{editing.make_crane()};
    const model::Guid prefab{editing.make_prefab(first)};
    const model::Guid second{editing.place(prefab)};
    CHECK(editing.actor(second).name != editing.actor(first).name);
    CHECK(editing.actor(second).parts.size() == 4);
    editing.set({.object = second}, "speed", "9.0");
    editing.set({.object = second, .behavior = 0}, "steps", "20");
    REQUIRE(model::attach_actor(editing.state, first, editing.part_of(second, "Lamp").guid).has_value());
    REQUIRE(model::add_scene(editing.state, "Other").has_value());
    const model::Guid far{editing.place(prefab)};
    REQUIRE(model::set_active_scene(editing.state, 0).has_value());

    // Another Swing comes before the one there is, the mesh moves, and a light joins.
    model::Prefab changed{editing.prefab(prefab)};
    changed.actor.fields = {{.name = "speed", .value = "1.0"}};
    changed.actor.behaviors.insert(changed.actor.behaviors.begin(), {.class_name = "Patrol"});
    changed.actor.parts[3].transform.position.y = 7.f;
    changed.actor.parts.push_back(
        {.guid = model::new_guid(),
         .name = "Glow",
         .class_name = "actor::PointLightPart",
         .parent = changed.actor.parts[0].guid});
    const auto check_instances{[&]
                               {
                                   for (const model::Guid &guid : {first, second})
                                   {
                                       const model::Actor &instance{editing.actor(guid)};
                                       REQUIRE(instance.parts.size() == 5);
                                       CHECK(instance.parts[3].transform.position.y == 7.f);
                                       CHECK(instance.parts[4].parent == instance.parts[0].guid);
                                       REQUIRE(instance.behaviors.size() == 2);
                                       CHECK(instance.behaviors[0].class_name == "Patrol");
                                   }
                                   CHECK(value_of(editing.actor(first).fields, "speed") == "none");
                                   CHECK(value_of(editing.actor(second).fields, "speed") == "9.0");
                                   CHECK(value_of(editing.actor(second).behaviors[1].fields, "steps") == "20");
                                   CHECK(editing.actor(first).attached_to == editing.part_of(second, "Lamp").guid);
                               }};
    const u64 version_before{editing.state.history.version()};
    REQUIRE(model::update_prefab(editing.state, changed).has_value());
    CHECK(editing.state.history.version() == version_before);
    check_instances();
    CHECK(model::find_actor(editing.project().scenes[1].scene, far)->parts.size() == 5);

    // Undo doesn't bring the old prefab back into an instance.
    editing.set({.object = second}, "speed", "3.0");
    REQUIRE(model::undo(editing.state));
    check_instances();
    while (model::undo(editing.state))
    {
        for (const model::Actor &actor : editing.scene().actors)
        {
            CHECK((!actor.prefab.is_valid() || actor.parts.size() == 5));
        }
    }
    while (model::redo(editing.state))
    {
    }
    REQUIRE(model::undo(editing.state));
    REQUIRE(model::undo(editing.state) == true);
    while (model::redo(editing.state))
    {
    }
    REQUIRE(model::set_active_scene(editing.state, 0).has_value());
    editing.set({.object = second}, "speed", "9.0");
    check_instances();

    const std::vector<model::ProjectScene> scenes{editing.project().scenes};
    editing.reopen();
    CHECK(editing.project().scenes == scenes);
    check_instances();
}

TEST_CASE("an instance keeps its attachment and state, and the prefab its name")
{
    Editing editing{};
    const model::Guid holder{editing.add(crane_class)};
    const model::Guid crane{editing.make_crane()};
    const model::Guid lamp{editing.part_of(holder, "Lamp").guid};
    REQUIRE(model::attach_actor(editing.state, crane, lamp).has_value());
    REQUIRE(model::set_actor_enabled(editing.state, crane, false).has_value());
    const model::Guid prefab{editing.make_prefab(crane)};
    CHECK_FALSE(editing.prefab(prefab).actor.attached_to.is_valid());
    CHECK(editing.prefab(prefab).actor.is_enabled);

    // A drag that a prefab edit interrupts is two steps.
    const model::Guid root{editing.actor(crane).parts[0].guid};
    REQUIRE(model::set_transform(editing.state, root, {.position = {.x = 1.f}}).has_value());
    model::Prefab changed{editing.prefab(prefab)};
    const std::string name{changed.name};
    changed.name = "Other";
    REQUIRE(model::update_prefab(editing.state, changed).has_value());
    CHECK(editing.prefab(prefab).name == name);
    REQUIRE(model::set_transform(editing.state, root, {.position = {.x = 2.f}}).has_value());
    REQUIRE(model::undo(editing.state));
    CHECK(editing.actor(crane).parts[0].transform.position.x == 1.f);

    CHECK(editing.actor(crane).attached_to == lamp);
    CHECK_FALSE(editing.actor(crane).is_enabled);
    editing.reopen();
    CHECK(editing.actor(crane).attached_to == lamp);
    CHECK_FALSE(editing.actor(crane).is_enabled);
}

TEST_CASE("a prefab edit that removes a part or a behavior lets go of what hung on it")
{
    Editing editing{};
    const model::Guid crane{editing.make_crane()};
    const model::Guid prefab{editing.make_prefab(crane)};
    editing.set({.object = crane, .behavior = 0}, "steps", "20");
    const model::Guid other{editing.add(crane_class)};
    const model::Guid lamp{editing.part_of(crane, "Lamp").guid};
    REQUIRE(model::attach_actor(editing.state, other, lamp).has_value());
    editing.set({.object = other}, "lamps", "[" + quoted(lamp) + ", \"\"]");
    REQUIRE(model::rename_actor(editing.state, other, "Rider").has_value());
    const model::Guid root{editing.actor(other).parts[0].guid};
    REQUIRE(model::set_transform(editing.state, root, {.position = {.x = 2.f}}).has_value());
    model::end_merge(editing.state);
    const math::m4x4 world{model::world_matrix(editing.scene(), root)};
    editing.state.selection = model::select_part(crane, lamp);

    // An edit that every instance can follow leaves the scenes' files right, and one that loses something doesn't.
    REQUIRE(model::save_open_project(editing.state));
    model::Prefab changed{editing.prefab(prefab)};
    changed.actor.fields.clear();
    REQUIRE(model::update_prefab(editing.state, changed).has_value());
    CHECK_FALSE(model::is_modified(editing.state));
    changed.actor.behaviors.clear();
    REQUIRE(model::update_prefab(editing.state, changed).has_value());
    CHECK(model::is_modified(editing.state));
    REQUIRE(model::save_open_project(editing.state));
    CHECK_FALSE(model::is_modified(editing.state));
    std::erase_if(changed.actor.parts, [](const model::Part &part) { return part.name == "Lamp"; });
    REQUIRE(model::update_prefab(editing.state, changed).has_value());
    CHECK(model::is_modified(editing.state));
    CHECK(editing.actor(crane).behaviors.empty());
    CHECK_FALSE(editing.actor(other).attached_to.is_valid());
    CHECK(value_of(editing.actor(other).fields, "lamps") == "none");
    // It stays where it was.
    const math::m4x4 world_after{model::world_matrix(editing.scene(), root)};
    CHECK(std::abs(world_after._41 - world._41) < 1e-4f);
    CHECK(std::abs(world_after._42 - world._42) < 1e-4f);
    CHECK(editing.state.selection == model::select_actor(crane));
    CHECK(model::find_problem(editing.scene().actors).empty());
    while (model::undo(editing.state))
    {
        REQUIRE(model::find_problem(editing.scene().actors).empty());
    }

    model::Prefab unknown{changed};
    unknown.guid = model::new_guid();
    CHECK(model::update_prefab(editing.state, unknown).error() == EditError::prefab_missing);
    changed.actor.parts.clear();
    changed.actor.parts.push_back({.guid = {}, .name = "Base", .class_name = "actor::Part"});
    CHECK(model::update_prefab(editing.state, changed).error() == EditError::cannot_write);
    CHECK(editing.prefab(prefab).actor.parts.size() == 3);
}

TEST_CASE("overrides: a field goes back to the prefab's value, one or all")
{
    Editing editing{};
    const model::Guid first{editing.make_crane()};
    const model::Guid prefab{editing.make_prefab(first)};
    const model::Guid crane{editing.place(prefab)};
    const auto inherited{
        [&](const std::string_view name)
        { return value_of(model::inherited_fields(editing.prefab(prefab), editing.actor(crane)), name); }};
    CHECK(inherited("speed") == "4.0");
    // The prefab's references, to the instance's own parts.
    CHECK(inherited("partner") == quoted(crane));
    CHECK(inherited("lamps") == "[" + quoted(editing.part_of(crane, "Lamp").guid) + ", \"\"]");
    CHECK(value_of(model::inherited_fields(editing.prefab(prefab), editing.actor(crane), 0), "steps") == "8");
    CHECK(model::inherited_fields(editing.prefab(prefab), editing.actor(crane), 5).empty());

    editing.set({.object = crane}, "speed", "9.0");
    CHECK(inherited("speed") == "4.0");
    check_step(editing, "Reset speed", [&] { return model::reset_field(editing.state, {.object = crane}, "speed"); });
    CHECK(value_of(editing.actor(crane).fields, "speed") == "none");

    editing.set({.object = crane}, "speed", "9.0");
    editing.set({.object = crane, .behavior = 0}, "steps", "20");
    REQUIRE(model::rename_actor(editing.state, crane, "Mine").has_value());
    check_step(editing, "Revert to Prefab", [&] { return model::revert_instance(editing.state, crane); });
    CHECK(editing.actor(crane).name == "Mine");
    CHECK(editing.actor(crane).fields.empty());
    CHECK(editing.actor(crane).behaviors[0].fields.empty());

    const model::Guid plain{editing.add(crane_class)};
    check_refused(editing, EditError::prefab_missing, [&] { return model::revert_instance(editing.state, plain); });
    check_refused(editing, EditError::prefab_missing, [&] { return model::unpack_instance(editing.state, plain); });
    check_refused(editing, EditError::prefab_missing, [&] { return model::add_instance(editing.state, plain); });
}

TEST_CASE("unpack: a normal actor with the same values and parts")
{
    Editing editing{};
    const model::Guid first{editing.make_crane()};
    const model::Guid prefab{editing.make_prefab(first)};
    const model::Guid crane{editing.place(prefab)};
    editing.set({.object = crane}, "speed", "9.0");
    const model::Actor before{editing.actor(crane)};
    check_step(editing, "Unpack Prefab", [&] { return model::unpack_instance(editing.state, crane); });
    const model::Actor &after{editing.actor(crane)};
    CHECK_FALSE(after.prefab.is_valid());
    CHECK(after.parts == before.parts);
    CHECK(value_of(after.fields, "speed") == "9.0");
    CHECK(value_of(after.fields, "partner") == quoted(crane));
    CHECK(std::ranges::count(after.fields, "speed", &model::Field::name) == 1);
    CHECK(value_of(after.behaviors[0].fields, "steps") == "8");
    // It no longer follows the prefab, and can be changed.
    model::Prefab changed{editing.prefab(prefab)};
    changed.actor.behaviors.clear();
    REQUIRE(model::update_prefab(editing.state, changed).has_value());
    CHECK(editing.actor(crane).behaviors.size() == 1);
    CHECK(model::add_part(editing.state, crane, {}, "actor::MeshPart").has_value());
    // And saved as another one.
    CHECK(editing.make_prefab(crane) != prefab);
}

TEST_CASE("an instance's parts and behaviors belong to the prefab")
{
    Editing editing{};
    const model::Guid crane{editing.make_crane()};
    static_cast<void>(editing.make_prefab(crane));
    model::EditorState &state{editing.state};
    const model::Guid root{editing.actor(crane).parts[0].guid};
    const model::Guid mesh{editing.part_of(crane, "Mesh").guid};
    const model::Guid lamp{editing.part_of(crane, "Lamp").guid};
    const auto refused{[&](const auto &edit) { check_refused(editing, EditError::from_prefab, edit); }};
    refused([&] { return model::add_part(state, crane, root, "actor::MeshPart"); });
    refused([&] { return model::remove_part(state, mesh); });
    refused([&] { return model::rename_part(state, mesh, "New"); });
    refused([&] { return model::set_part_enabled(state, mesh, false); });
    refused([&] { return model::set_part_parent(state, mesh, root); });
    refused([&] { return model::set_transform(state, mesh, {.position = {.x = 1.f}}); });
    refused([&] { return model::add_behavior(state, crane, swing_class); });
    refused([&] { return model::remove_behavior(state, crane, 0); });
    refused([&] { return model::add_component(state, root, "render::MeshRenderer"); });
    refused([&] { return model::remove_component(state, root, "render::MeshRenderer"); });
    refused([&]
            { return model::set_field(state, {.object = lamp, .component = "render::PointLight"}, "range", "3.0"); });
    refused([&] { return model::reset_field(state, {.object = lamp, .component = "render::PointLight"}, "range"); });

    CHECK(model::set_transform(state, root, {.position = {.x = 1.f}}).has_value());
    CHECK(model::set_actor_enabled(state, crane, false).has_value());
    CHECK(model::rename_actor(state, crane, "Mine").has_value());
}

TEST_CASE("scene file: an instance has its overrides and nothing of the prefab")
{
    Editing editing{};
    const model::Guid first{editing.make_crane()};
    const model::Guid prefab{editing.make_prefab(first)};
    REQUIRE(model::remove_actor(editing.state, first).has_value());
    const model::Guid crane{editing.place(prefab)};
    const std::filesystem::path file{editing.folder.path() / "a.scene"};
    REQUIRE(model::save_scene(file, editing.scene()).has_value());
    std::string text{read_text(file)};
    CHECK(text.contains(R"("prefab": )" + quoted(prefab)));
    CHECK(text.contains(R"("position": [0.0, 0.0, 0.0])"));
    for (const char *const word : {"parts", "fields", "behaviors", "class", "Lamp", "speed"})
    {
        CAPTURE(word);
        CHECK_FALSE(text.contains(word));
    }

    editing.set({.object = crane}, "speed", "9.0");
    editing.set({.object = crane, .behavior = 0}, "steps", "20");
    REQUIRE(model::save_scene(file, editing.scene()).has_value());
    text = read_text(file);
    CHECK(text.contains(R"("speed": 9.0)"));
    CHECK(text.contains(R"("steps": 20)"));
    const auto loaded{model::load_scene(file, editing.project().prefabs)};
    REQUIRE(loaded.has_value());
    CHECK(*loaded == editing.scene());

    // A value the field can't have gives the prefab's.
    write_text(file, text.replace(text.find("9.0"), 3, "\"x\""));
    const auto wrong{model::load_scene(file, editing.project().prefabs)};
    REQUIRE(wrong.has_value());
    CHECK(wrong->actors[0].fields.empty());
}

TEST_CASE("scene file: the second of two behaviors of a class keeps its override")
{
    Editing editing{};
    const model::Guid crane{editing.make_crane()};
    REQUIRE(model::add_behavior(editing.state, crane, swing_class).has_value());
    static_cast<void>(editing.make_prefab(crane));
    editing.set({.object = crane, .behavior = 1}, "steps", "20");
    editing.reopen();
    const auto written{[&]
                       {
                           REQUIRE(model::save_open_project(editing.state));
                           const std::string text{read_text(editing.folder.path() / "Scenes" / "Main.scene")};
                           u32 count{0};
                           for (size_t at{text.find(R"("class")")}; at != std::string::npos;
                                at = text.find(R"("class")", at + 1))
                           {
                               ++count;
                           }
                           return count;
                       }};
    CHECK(written() == 2);
    CHECK(editing.actor(crane).behaviors[0].fields.empty());
    CHECK(value_of(editing.actor(crane).behaviors[1].fields, "steps") == "20");

    // Only as many as it takes to find it again.
    editing.set({.object = crane, .behavior = 0}, "steps", "10");
    REQUIRE(model::reset_field(editing.state, {.object = crane, .behavior = 1}, "steps").has_value());
    CHECK(written() == 1);
    model::Prefab changed{editing.project().prefabs.at(0)};
    changed.actor.behaviors.insert(changed.actor.behaviors.begin(), {.class_name = "Patrol"});
    REQUIRE(model::update_prefab(editing.state, changed).has_value());
    CHECK(written() == 1);
}

TEST_CASE("a prefab that is gone loses nothing: the scene opens, and is saved as it was")
{
    Editing editing{};
    const model::Guid crane{editing.make_crane()};
    const model::Guid prefab{editing.make_prefab(crane)};
    editing.set({.object = crane}, "speed", "9.0");
    editing.set({.object = crane, .behavior = 0}, "steps", "20");
    REQUIRE(
        model::set_transform(editing.state, editing.actor(crane).parts[0].guid, {.position = {.x = 5.f}}).has_value());
    const model::Guid other{editing.add(crane_class)};
    const model::Guid lamp{editing.part_of(crane, "Lamp").guid};
    REQUIRE(model::attach_actor(editing.state, other, lamp).has_value());
    editing.set({.object = other}, "lamps", "[" + quoted(lamp) + ", \"\"]");
    REQUIRE(model::save_open_project(editing.state));
    const std::vector<model::ProjectScene> scenes{editing.project().scenes};
    const std::filesystem::path scene_file{editing.folder.path() / "Scenes" / "Main.scene"};
    const std::string scene_text{read_text(scene_file)};
    const std::filesystem::path file{editing.folder.path() / "Prefabs" / (editing.prefab(prefab).name + ".prefab")};
    const std::string prefab_text{read_text(file)};

    for (const bool is_broken : {true, false})
    {
        if (is_broken)
        {
            write_text(file, "{ broken");
        }
        else
        {
            std::filesystem::remove(file);
        }
        editing.reopen();
        CHECK(editing.project().prefabs.empty());
        CHECK_FALSE(editing.project().scenes[0].problem.has_value());
        const model::Actor &missing{editing.actor(crane)};
        CHECK(model::is_prefab_missing(missing));
        CHECK(missing.parts.size() == 1);
        CHECK(missing.parts[0].transform.position.x == 5.f);
        CHECK(editing.actor(other).attached_to == lamp);
        // Other edits work beside it.
        REQUIRE(model::rename_actor(editing.state, other, "New").has_value());
        REQUIRE(model::undo(editing.state));
        check_refused(editing, EditError::prefab_missing, [&] { return model::unpack_instance(editing.state, crane); });
        editing.reopen();
        CHECK(read_text(scene_file) == scene_text);
    }
    write_text(file, prefab_text);
    editing.reopen();
    CHECK(editing.project().scenes == scenes);
}

TEST_CASE("a missing prefab's instance still holds what hung on it, until it goes")
{
    Editing editing{};
    const model::Guid crane{editing.make_crane()};
    const model::Guid prefab{editing.make_prefab(crane)};
    const model::Guid rider{editing.add(crane_class)};
    const model::Guid lamp{editing.part_of(crane, "Lamp").guid};
    REQUIRE(model::attach_actor(editing.state, rider, lamp).has_value());
    editing.set({.object = rider}, "lamps", "[" + quoted(lamp) + ", \"\"]");
    REQUIRE(model::save_open_project(editing.state));
    std::filesystem::remove(editing.folder.path() / "Prefabs" / (editing.prefab(prefab).name + ".prefab"));
    editing.reopen();
    REQUIRE(model::is_prefab_missing(editing.actor(crane)));

    const model::Guid seat{editing.part_of(rider, "Arm").guid};
    check_refused(editing, EditError::loop, [&] { return model::attach_actor(editing.state, crane, seat); });
    check_step(editing, "Remove Actor", [&] { return model::remove_actor(editing.state, crane); });
    CHECK_FALSE(editing.actor(rider).attached_to.is_valid());
    CHECK(value_of(editing.actor(rider).fields, "lamps") == R"(["", ""])");
    CHECK(model::save_open_project(editing.state));
}

TEST_CASE("project: prefabs are read by their file's name, and a copied file isn't a second one")
{
    Editing editing{};
    const model::Guid prefab{editing.make_prefab(editing.make_crane())};
    const std::filesystem::path folder{editing.folder.path() / "Prefabs"};
    const std::string name{editing.prefab(prefab).name};
    std::filesystem::rename(folder / (name + ".prefab"), folder / "Tower.prefab");
    std::filesystem::copy_file(folder / "Tower.prefab", folder / "Zoo.prefab");
    write_text(folder / "notes.txt", "x");
    std::filesystem::create_directory(folder / "Folder.prefab");
    editing.reopen();
    REQUIRE(editing.project().prefabs.size() == 1);
    CHECK(editing.project().prefabs[0].name == "Tower");
    CHECK(editing.scene().actors[0].parts.size() == 4);

    model::Prefab nested{editing.prefab(prefab)};
    nested.actor.prefab = prefab;
    CHECK(model::save_prefab(folder / "Nested.prefab", nested).error() == model::FileError::bad_data);
}

TEST_CASE("edit prefab: it is alone in a scene of its own, and the project comes back as it was")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid crane{editing.make_crane()};
    const model::Guid prefab{editing.make_prefab(crane)};
    const model::Guid second{editing.place(prefab)};
    editing.set({.object = second}, "speed", "9.0");
    REQUIRE(model::add_scene(state, "Other").has_value());
    const model::Guid far{editing.place(prefab)};
    REQUIRE(model::save_open_project(state));
    state.viewport.views[0].camera.focus = {.x = 5.f};
    state.viewport.views[3].camera.focus = {.x = 7.f};
    model::set_view_kind(state.viewport, 1, model::ViewKind::right);
    state.viewport.views[2].camera.orbit(0.5f, 0.2f); // makes it User
    const model::view_cameras cameras{model::cameras_of(state.viewport)};
    const std::vector<model::ProjectScene> scenes{editing.project().scenes};
    const model::Selection selection{state.selection};
    const u64 version_before{state.history.version()};

    REQUIRE(model::open_prefab(state, prefab).has_value());
    REQUIRE(model::opened_prefab(state) != nullptr);
    CHECK(model::opened_prefab(state)->guid == prefab);
    REQUIRE(editing.scene().actors.size() == 1);
    CHECK(editing.scene().actors[0] == editing.prefab(prefab).actor);
    const model::Guid edited{editing.scene().actors[0].guid};
    CHECK(state.selection == model::select_actor(edited));
    CHECK_FALSE(state.history.can_undo());
    CHECK_FALSE(model::is_modified(state));
    CHECK(state.viewport.views[0].camera.focus.x == 0.f);
    CHECK(state.viewport.views[3].camera.focus.x == 0.f);
    CHECK(state.viewport.views[1].camera.kind == model::ViewKind::right);
    CHECK(state.viewport.views[2].camera.kind == model::ViewKind::left);
    CHECK(model::open_prefab(state, prefab).error() == EditError::in_prefab);

    editing.set({.object = edited}, "speed", "1.0");
    REQUIRE(model::add_part(state, edited, {}, "actor::PointLightPart").has_value());
    CHECK(model::is_prefab_modified(state));
    CHECK(model::is_modified(state));
    CHECK(value_of(editing.prefab(prefab).actor.fields, "speed") == "4.0");
    model::set_fly_speed(state.viewport, 33.f);
    model::set_view_kind(state.viewport, 1, model::ViewKind::back);

    SUBCASE("closed without saving")
    {
        model::close_prefab(state);
        CHECK(model::opened_prefab(state) == nullptr);
        CHECK(editing.project().scenes == scenes);
        CHECK(value_of(editing.prefab(prefab).actor.fields, "speed") == "4.0");
    }
    SUBCASE("saved")
    {
        REQUIRE(model::save_opened_prefab(state));
        CHECK_FALSE(model::is_prefab_modified(state));
        CHECK_FALSE(model::is_modified(state));
        CHECK(editing.scene().actors.size() == 1);
        CHECK(value_of(editing.prefab(prefab).actor.fields, "speed") == "1.0");
        // Its own undo goes on, and is a change to save again.
        REQUIRE(model::undo(state));
        CHECK(model::is_prefab_modified(state));
        REQUIRE(model::redo(state));
        CHECK_FALSE(model::is_prefab_modified(state));
        model::close_prefab(state);
        CHECK(editing.actor(far).parts.size() == 5);
        REQUIRE(model::set_active_scene(state, 0).has_value());
        CHECK(editing.actor(second).parts.size() == 5);
        CHECK(value_of(editing.actor(second).fields, "speed") == "9.0");
        REQUIRE(model::undo(state));
    }
    CHECK(state.selection == selection);
    CHECK(state.history.version() == version_before);
    CHECK(state.history.can_undo());
    for (u32 i{0}; i < model::view_count; ++i)
    {
        const model::EditorCamera &camera{state.viewport.views[i].camera};
        CHECK(camera.kind == cameras[i].kind);
        CHECK(camera.focus.x == cameras[i].focus.x);
        CHECK(camera.orientation.y == cameras[i].orientation.y);
        CHECK(camera.fly_speed == 33.f); // the user's setting
    }
    CHECK(state.viewport.layout.kinds[1] == model::ViewKind::right);
    CHECK(state.viewport.layout.kinds[2] == model::ViewKind::left); // User is never the chosen one
    CHECK_FALSE(model::is_modified(state));
    CHECK(model::open_prefab(state, {}).error() == EditError::prefab_missing);
}

TEST_CASE("edit prefab: what belongs to the project's scenes waits")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid prefab{editing.make_prefab(editing.make_crane())};
    REQUIRE(model::open_prefab(state, prefab).has_value());
    const model::Guid edited{editing.scene().actors.at(0).guid};
    const auto refused{[&](const auto &edit) { check_refused(editing, EditError::in_prefab, edit); }};
    refused([&] { return model::add_actor(state, model::make_actor(crane_class)); });
    refused([&] { return model::add_instance(state, prefab); });
    refused([&] { return model::save_as_prefab(state, edited); });
    refused([&] { return model::remove_actor(state, edited); });
    refused([&] { return model::rename_actor(state, edited, "New"); });
    refused([&] { return model::set_actor_enabled(state, edited, false); });
    refused([&] { return model::add_scene(state, "New"); });
    refused([&] { return model::rename_scene(state, 0, "New"); });
    refused([&] { return model::remove_scene(state, 0); });

    // Its light is only in the picture.
    model::Scene storage;
    const model::Scene *const shown{model::scene_to_show(state, storage)};
    REQUIRE(shown != nullptr);
    REQUIRE(shown->actors.size() == 2);
    CHECK(shown->actors[0].guid == edited);
    CHECK(shown->actors[1].parts.at(0).class_name == "actor::DirectionalLightPart");
    model::Scene again;
    CHECK(*model::scene_to_show(state, again) == *shown); // the same GUIDs: nothing is made again
    model::close_prefab(state);
    CHECK(model::scene_to_show(state, storage) == &editing.scene());
}

TEST_CASE("edit prefab: Save, closing and leaving ask for what isn't saved")
{
    using action_type = model::ProjectAction::Type;
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid prefab{editing.make_prefab(editing.make_crane())};
    const auto change{[&](const std::string &speed)
                      { editing.set({.object = editing.scene().actors.at(0).guid}, "speed", speed); }};
    const auto saved_speed{
        [&]
        {
            const auto file{model::load_prefab(model::prefab_file(editing.project(), editing.prefab(prefab).name))};
            REQUIRE(file.has_value());
            return value_of(file->actor.fields, "speed");
        }};
    // The project itself has changes too: they don't matter for closing the prefab.
    REQUIRE(model::is_modified(state));
    REQUIRE(model::open_prefab(state, prefab).has_value());
    CHECK(model::is_modified(state));
    CHECK_FALSE(model::is_prefab_modified(state));
    CHECK(model::window_caption(state) == editing.prefab(prefab).name + " - Ship - Primal Editor");
    model::request(state, {.type = action_type::close_prefab});
    CHECK(model::opened_prefab(state) == nullptr);

    REQUIRE(model::open_prefab(state, prefab).has_value());
    change("1.0");
    CHECK(model::window_caption(state) == editing.prefab(prefab).name + "* - Ship - Primal Editor");
    model::request(state, {.type = action_type::close_prefab});
    REQUIRE(state.prompt.has_value());
    model::resolve_prompt(state, model::PromptChoice::cancel);
    CHECK(model::opened_prefab(state) != nullptr);
    model::request(state, {.type = action_type::close_prefab});
    model::resolve_prompt(state, model::PromptChoice::discard);
    CHECK(model::opened_prefab(state) == nullptr);
    CHECK(saved_speed() == "4.0");

    REQUIRE(model::open_prefab(state, prefab).has_value());
    change("2.0");
    model::request(state, {.type = action_type::close_prefab});
    model::resolve_prompt(state, model::PromptChoice::save);
    CHECK(model::opened_prefab(state) == nullptr);
    CHECK(saved_speed() == "2.0");
    CHECK(model::is_modified(state)); // the project

    // Ctrl+S saves the prefab, and the project waits.
    REQUIRE(model::open_prefab(state, prefab).has_value());
    change("3.0");
    REQUIRE(model::save_open_project(state));
    CHECK(saved_speed() == "3.0");
    CHECK(model::opened_prefab(state) != nullptr);
    CHECK_FALSE(std::filesystem::exists(editing.project().file));

    // Leaving asks also when only the project has changes, and saves both.
    model::request(state, {.type = action_type::exit});
    REQUIRE(state.prompt.has_value());
    model::resolve_prompt(state, model::PromptChoice::cancel);
    change("5.0");
    model::request(state, {.type = action_type::exit});
    model::resolve_prompt(state, model::PromptChoice::save);
    CHECK(state.is_exit_wanted);
    CHECK(saved_speed() == "5.0");
    const auto loaded{model::load_project(editing.project().file)};
    REQUIRE(loaded.has_value());
    CHECK(loaded->scenes == editing.project().scenes);

    // Another project takes the prefab with it.
    REQUIRE(model::open_prefab(state, prefab).has_value());
    model::request(state, {.type = action_type::open, .file = editing.project().file});
    CHECK(model::opened_prefab(state) == nullptr);
    CHECK(editing.project().scenes == loaded->scenes);
}

TEST_CASE("edit prefab: one that can't be written stays open")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid prefab{editing.make_prefab(editing.make_crane())};
    REQUIRE(model::open_prefab(state, prefab).has_value());
    editing.set({.object = editing.scene().actors.at(0).guid}, "speed", "1.0");
    std::filesystem::remove_all(editing.folder.path() / "Prefabs");
    write_text(editing.folder.path() / "Prefabs", "a file has the folder's name");
    model::request(state, {.type = model::ProjectAction::Type::close_prefab});
    model::resolve_prompt(state, model::PromptChoice::save);
    CHECK(state.prompt.has_value());
    CHECK_FALSE(state.problem.empty());
    CHECK(model::opened_prefab(state) != nullptr);
    CHECK(model::is_prefab_modified(state));
    CHECK(editing.scene().actors.size() == 1);
    CHECK(value_of(editing.prefab(prefab).actor.fields, "speed") == "4.0");
}

TEST_CASE("place a prefab: where the camera looks")
{
    Editing editing{};
    const model::Guid prefab{editing.make_prefab(editing.make_crane())};
    const auto placed{model::add_instance(editing.state, prefab, {.x = 1.f, .y = 2.f, .z = 3.f})};
    REQUIRE(placed.has_value());
    CHECK(editing.actor(*placed).parts[0].transform.position.z == 3.f);
    CHECK(editing.state.history.undo_label() == "Add Actor");
}

TEST_CASE("edit prefab: its root's rotation and scale reach the copies that didn't set their own")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid first{editing.make_crane()};
    const model::Guid prefab{editing.make_prefab(first)};
    const model::Guid second{editing.place(prefab)};
    const auto root{[&](const model::Guid &guid) -> const model::Part & { return editing.actor(guid).parts.at(0); }};
    const auto transform{[&](const model::Guid &guid, const model::Transform &value)
                         {
                             REQUIRE(model::set_transform(state, root(guid).guid, value).has_value());
                             model::end_merge(state);
                         }};
    transform(first, {.position = {.x = 5.f}});
    transform(second, {.position = {.x = 9.f}, .scale = {.x = 3.f, .y = 3.f, .z = 3.f}});
    const auto change_prefab{[&](const f32 degrees, const f32 scale)
                             {
                                 REQUIRE(model::open_prefab(state, prefab).has_value());
                                 transform(
                                     editing.scene().actors.at(0).guid,
                                     {.position = {.x = 1.f},
                                      .rotation_degrees = {.y = degrees},
                                      .scale = {.x = scale, .y = scale, .z = scale}});
                                 REQUIRE(model::save_opened_prefab(state));
                                 model::close_prefab(state);
                             }};
    const auto check{[&](const f32 degrees, const f32 scale)
                     {
                         CHECK(root(first).transform.position.x == 5.f);
                         CHECK(root(first).transform.rotation_degrees.y == degrees);
                         CHECK(root(first).transform.scale.x == scale);
                         CHECK(root(second).transform.position.x == 9.f);
                         CHECK(root(second).transform.rotation_degrees.y == degrees);
                         CHECK(root(second).transform.scale.x == 3.f);
                     }};
    change_prefab(30.f, 2.f);
    check(30.f, 2.f);
    editing.reopen();
    check(30.f, 2.f);
    change_prefab(45.f, 4.f);
    check(45.f, 4.f);

    // Back to the prefab's, one or all, and undone.
    check_step(editing, "Reset Scale", [&] { return model::revert_scale(state, second); });
    CHECK(root(second).transform.scale.x == 4.f);
    transform(
        second, {.position = {.x = 9.f}, .rotation_degrees = {.y = 10.f}, .scale = {.x = 4.f, .y = 4.f, .z = 4.f}});
    CHECK_FALSE(editing.actor(second).has_own_scale);
    check_step(editing, "Reset Rotation", [&] { return model::revert_rotation(state, second); });
    CHECK(root(second).transform.rotation_degrees.y == 45.f);
    transform(second, {.position = {.x = 9.f}, .scale = {.x = 3.f, .y = 3.f, .z = 3.f}});
    check_step(editing, "Revert to Prefab", [&] { return model::revert_instance(state, second); });
    CHECK(root(second).transform.position.x == 9.f);
    CHECK(root(second).transform.rotation_degrees.y == 45.f);
    CHECK(root(second).transform.scale.x == 4.f);

    // An undone change follows the prefab as it is now.
    transform(second, {.position = {.x = 9.f}, .scale = {.x = 3.f, .y = 3.f, .z = 3.f}});
    change_prefab(60.f, 5.f);
    REQUIRE(model::undo(state));
    CHECK(root(second).transform.scale.x == 5.f);
    CHECK(root(second).transform.rotation_degrees.y == 60.f);

    // Unpacked, it is a normal actor.
    REQUIRE(model::unpack_instance(state, second).has_value());
    CHECK(root(second).transform.scale.x == 5.f);
    CHECK_FALSE(editing.actor(second).has_own_scale);
    const model::Guid plain{editing.add(crane_class)};
    transform(plain, {.scale = {.x = 2.f, .y = 2.f, .z = 2.f}});
    CHECK_FALSE(editing.actor(plain).has_own_scale);
}

TEST_CASE("an instance that is attached stays where it is, and follows the prefab where that allows it")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid prefab{editing.make_prefab(editing.make_crane())};
    const model::Guid rider{editing.place(prefab)};
    const model::Guid straight{editing.add(crane_class)};
    const model::Guid turned{editing.add(crane_class)};
    REQUIRE(model::set_transform(state, editing.actor(straight).parts[0].guid, {.position = {.x = 3.f}}).has_value());
    REQUIRE(
        model::set_transform(
            state,
            editing.actor(turned).parts[0].guid,
            {.rotation_degrees = {.y = 90.f}, .scale = {.x = 2.f, .y = 2.f, .z = 2.f}})
            .has_value());
    model::end_merge(state);
    REQUIRE(model::attach_actor(state, rider, editing.actor(straight).parts[0].guid).has_value());
    CHECK_FALSE(editing.actor(rider).has_own_rotation);
    CHECK_FALSE(editing.actor(rider).has_own_scale);
    REQUIRE(model::attach_actor(state, rider, editing.actor(turned).parts[0].guid).has_value());
    CHECK(editing.actor(rider).has_own_rotation);
    CHECK(editing.actor(rider).has_own_scale);
    CHECK(editing.actor(rider).parts[0].transform.scale.x == doctest::Approx(0.5f));
    // The same when what it hangs on goes.
    REQUIRE(model::remove_actor(state, turned).has_value());
    CHECK(editing.actor(rider).parts[0].transform.scale.x == doctest::Approx(1.f));
    CHECK(editing.actor(rider).has_own_scale);
}

TEST_CASE("scene file: version 2 had the whole transform of an instance")
{
    Editing editing{};
    const model::Guid prefab{editing.make_prefab(editing.make_crane())};
    model::Prefab changed{editing.prefab(prefab)};
    changed.actor.parts[0].transform.scale = {.x = 2.f, .y = 2.f, .z = 2.f};
    changed.actor.parts[0].transform.rotation_degrees = {.y = 30.f};
    REQUIRE(model::update_prefab(editing.state, changed).has_value());
    const std::filesystem::path file{editing.folder.path() / "a.scene"};
    // As it is made, with the prefab's values, and with values of its own.
    write_text(
        file,
        R"({"format": "primal-scene", "version": 2, "name": "Old", "actors": [
            {"guid": "cd9f335f-d7d3-4437-a496-763831545a01", "name": "A", "prefab": )" +
            quoted(prefab) + R"(, "position": [1, 0, 0], "rotation_degrees": [0, 0, 0], "scale": [1, 1, 1]},
            {"guid": "cd9f335f-d7d3-4437-a496-763831545a02", "name": "B", "prefab": )" +
            quoted(prefab) + R"(, "position": [2, 0, 0], "rotation_degrees": [0, 30, 0], "scale": [5, 5, 5]}]})");
    const auto scene{model::load_scene(file, editing.project().prefabs)};
    REQUIRE(scene.has_value());
    const model::Actor &a{scene->actors.at(0)};
    CHECK(a.parts[0].transform.position.x == 1.f);
    CHECK(a.parts[0].transform.scale.x == 2.f);
    CHECK(a.parts[0].transform.rotation_degrees.y == 30.f);
    const model::Actor &b{scene->actors.at(1)};
    CHECK_FALSE(b.has_own_rotation);
    CHECK(b.has_own_scale);
    CHECK(b.parts[0].transform.scale.x == 5.f);
}

TEST_CASE("random edits with prefabs: undo and redo keep the scene whole, and it comes back from its files")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    std::mt19937 random{47}; // NOLINT(bugprone-random-generator-seed): the same edits in every run
    const auto pick{[&](const size_t count) { return static_cast<size_t>(random() % count); }};
    const model::Guid first{editing.make_crane()};
    static_cast<void>(editing.make_prefab(first));
    const auto any_actor{[&]
                         {
                             const std::vector<model::Actor> &actors{editing.scene().actors};
                             return actors.empty() ? model::Guid{} : actors[pick(actors.size())].guid;
                         }};
    const auto any_part{[&]
                        {
                            const std::vector<model::Actor> &actors{editing.scene().actors};
                            if (actors.empty())
                            {
                                return model::Guid{};
                            }
                            const std::vector<model::Part> &parts{actors[pick(actors.size())].parts};
                            return parts[pick(parts.size())].guid;
                        }};
    const auto attempt{[](const auto &) {}};
    for (u32 i{0}; i < 1500; ++i)
    {
        const std::string number{std::to_string(pick(9))};
        std::vector<model::Prefab> &prefabs{editing.project().prefabs};
        switch (pick(16))
        {
            case 0: attempt(model::add_actor(state, model::make_actor(crane_class))); break;
            case 1:
            case 2: attempt(model::add_instance(state, prefabs[pick(prefabs.size())].guid)); break;
            case 3: attempt(model::remove_actor(state, any_actor())); break;
            case 4: attempt(model::attach_actor(state, any_actor(), any_part())); break;
            case 5: attempt(model::set_field(state, {.object = any_actor()}, "speed", number + ".0")); break;
            case 6: attempt(model::set_field(state, {.object = any_actor()}, "partner", quoted(any_actor()))); break;
            case 7:
                attempt(
                    model::set_field(state, {.object = any_actor()}, "lamps", "[" + quoted(any_part()) + ", \"\"]"));
                break;
            case 8:
                if (prefabs.size() < 5)
                {
                    attempt(model::save_as_prefab(state, any_actor()));
                }
                break;
            case 9: attempt(model::unpack_instance(state, any_actor())); break;
            case 10: attempt(model::revert_instance(state, any_actor())); break;
            case 11: attempt(model::add_part(state, any_actor(), {}, "actor::PointLightPart")); break;
            case 12:
            {
                // A part comes or goes.
                model::Prefab changed{prefabs[pick(prefabs.size())]};
                if (changed.actor.parts.size() > 3)
                {
                    const model::Guid last{changed.actor.parts.back().guid};
                    if (std::ranges::contains(changed.actor.parts, last, &model::Part::parent))
                    {
                        break;
                    }
                    changed.actor.parts.pop_back();
                }
                else
                {
                    changed.actor.parts.push_back(
                        {.guid = model::new_guid(),
                         .name = "Extra " + std::to_string(i),
                         .class_name = "actor::PointLightPart",
                         .parent = changed.actor.parts[0].guid});
                }
                REQUIRE(model::update_prefab(state, changed).has_value());
                break;
            }
            case 13:
            case 14: attempt(model::undo(state)); break;
            default: attempt(model::redo(state)); break;
        }
        REQUIRE(model::find_problem(editing.scene().actors).empty());
        const model::Selected selected{model::resolve(editing.project(), state.selection)};
        REQUIRE((state.selection.kind == model::SelectionKind::none) == (selected.scene == nullptr));
        for (const model::Actor &actor : editing.scene().actors)
        {
            if (actor.prefab.is_valid())
            {
                REQUIRE(actor.parts.size() == editing.prefab(actor.prefab).actor.parts.size());
            }
        }
        if (i % 100 == 0)
        {
            const std::vector<model::ProjectScene> scenes{editing.project().scenes};
            REQUIRE(model::save_open_project(state));
            const auto loaded{model::load_project(editing.project().file)};
            REQUIRE(loaded.has_value());
            REQUIRE(loaded->scenes == scenes);
        }
    }
    while (model::undo(state))
    {
        REQUIRE(model::find_problem(editing.scene().actors).empty());
    }
}

TEST_SUITE_END();
