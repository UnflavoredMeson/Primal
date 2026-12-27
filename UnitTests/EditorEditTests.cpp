// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EngineAPI/Actor.h"
#include "EngineAPI/Reflection.h"
#include "EngineAPI/RenderParts.h"
#include "Model/ClassProbe.h"
#include "Model/EditorState.h"
#include "Model/Edits.h"
#include "Model/Guid.h"
#include "Model/NewActor.h"
#include "Model/ProjectActions.h"
#include "Model/Scene.h"
#include "Model/Selection.h"
#include "Model/SharedValues.h"
#include "Model/WorldTransforms.h"
#include "TestFolder.h"
#include "Utilities/Math.h"
#include "Utilities/MathTypes.h"
#include "Utilities/Vector.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <ostream> // doctest prints string views with it (MSVC)
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "EditorEditTests.generated.h"

using namespace primal;

namespace editor_edit_test
{

PRIMAL_ACTOR(.name = "EditTestCrane")
class Crane : public actor::Actor
{
    PRIMAL_GENERATED_BODY()
  public:
    explicit Crane(const actor::ActorInit &init)
        : Actor{init}
    {
        add_part("Base");
        actor::Part *const arm{add_part("Arm", {.position = {.x = 0.f, .y = 3.f, .z = 0.f}})};
        add_part<actor::PointLightPart>("Lamp", {}, arm, render::PointLight{.intensity = 7.f});
        // Someone else's actor must not stay in the editor's world.
        actor::spawn({.name = "Helper"});
    }

    PRIMAL_PROPERTY(.min = 0.f, .max = 10.f)
    f32 speed{2.5f};
    PRIMAL_PROPERTY()
    actor::ActorRef<Crane> partner;
    PRIMAL_PROPERTY()
    std::array<actor::PartRef<actor::PointLightPart>, 2> lamps{};
};

PRIMAL_ACTOR(.name = "EditTestTallCrane")
class TallCrane : public Crane
{
    PRIMAL_GENERATED_BODY()
  public:
    using Crane::Crane;
    PRIMAL_PROPERTY()
    u64 serial{18446744073709551615ull};
    PRIMAL_PROPERTY()
    utl::vector<math::v2> route;
};

PRIMAL_BEHAVIOR(.name = "EditTestSwing")
class Swing : public actor::Behavior
{
    PRIMAL_GENERATED_BODY()
  public:
    using Behavior::Behavior;
    PRIMAL_PROPERTY(.max = 500.f)
    u32 steps{4};
    PRIMAL_PROPERTY()
    actor::PrefabRef load;
};

}

namespace
{

namespace model = editor::model;
using model::EditError;

constexpr const char *crane_class{"EditTestCrane"};
constexpr const char *swing_class{"EditTestSwing"};
constexpr const char *mesh_component{"render::MeshRenderer"};

// An open project with one empty scene, and what the tests ask of it.
struct Editing
{
    model::EditorState state{};

    Editing()
    {
        state.project = model::Project{
            .name = "Ship",
            .file = "Ship.primal",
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
    [[nodiscard]] auto part(const model::Guid &guid) -> const model::Part &
    {
        const model::Actor *const owner{model::owner_of(scene(), guid)};
        REQUIRE(owner != nullptr);
        return *std::ranges::find(owner->parts, guid, &model::Part::guid);
    }
    auto add(const std::string_view class_name) -> model::Guid
    {
        const auto added{model::add_actor(state, model::make_actor(class_name))};
        REQUIRE(added.has_value());
        return *added;
    }
    // The part of that name in the actor.
    [[nodiscard]] auto part_of(const model::Guid &guid, const std::string_view name) -> model::Guid
    {
        const std::vector<model::Part> &parts{actor(guid).parts};
        const auto found{std::ranges::find(parts, name, &model::Part::name)};
        REQUIRE(found != parts.end());
        return found->guid;
    }
    [[nodiscard]] auto root(const model::Guid &guid) -> model::Guid
    {
        return actor(guid).parts.at(0).guid;
    }
    [[nodiscard]] auto steps() -> u32
    {
        const model::Selection selection{state.selection};
        u32 count{0};
        while (model::undo(state))
        {
            ++count;
        }
        for (u32 i{0}; i < count; ++i)
        {
            REQUIRE(model::redo(state));
        }
        state.selection = selection;
        return count;
    }
};

struct Content
{
    std::vector<model::ProjectScene> scenes;
    u32 active_scene{0};

    [[nodiscard]] auto operator==(const Content &) const -> bool = default;
};

auto content(Editing &editing) -> Content
{
    return {.scenes = editing.project().scenes, .active_scene = editing.project().active_scene};
}

// The edit succeeds as one step. Undone, everything is as before, the selection too, and redone as after.
template <class Edit>
auto check_step(Editing &editing, const std::string_view label, const Edit &edit) -> void
{
    CAPTURE(label);
    const Content before{content(editing)};
    const model::Selection selected_before{editing.state.selection};
    const u32 steps{editing.steps()};
    REQUIRE(edit().has_value());
    const Content after{content(editing)};
    const model::Selection selected_after{editing.state.selection};
    CHECK(before != after);
    CHECK(editing.steps() == steps + 1);
    CHECK(editing.state.history.undo_label() == label);
    CHECK(model::find_problem(editing.scene().actors).empty());
    REQUIRE(model::undo(editing.state));
    CHECK(content(editing) == before);
    CHECK(editing.state.selection == selected_before);
    CHECK(editing.state.history.redo_label() == label);
    REQUIRE(model::redo(editing.state));
    CHECK(content(editing) == after);
    CHECK(editing.state.selection == selected_after);
}

// The edit is refused and changes nothing.
template <class Edit>
auto check_refused(Editing &editing, const EditError error, const Edit &edit) -> void
{
    const Content before{content(editing)};
    const u64 version_before{editing.state.history.version()};
    const auto result{edit()};
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error() == error);
    CHECK_FALSE(model::to_message(result.error()).empty());
    CHECK(content(editing) == before);
    CHECK(editing.state.history.version() == version_before);
}

// The edit may be refused.
template <class Result>
auto attempt(const Result &) -> void
{
}

auto is_near(const math::v3 &a, const math::v3 &b, const f32 tolerance = 1e-4f) -> bool
{
    return std::abs(a.x - b.x) < tolerance && std::abs(a.y - b.y) < tolerance && std::abs(a.z - b.z) < tolerance;
}

auto translation(const math::m4x4 &matrix) -> math::v3
{
    return {.x = matrix._41, .y = matrix._42, .z = matrix._43};
}

auto value_of(const std::vector<model::Field> &fields, const std::string_view name) -> std::string
{
    const auto found{std::ranges::find(fields, name, &model::Field::name)};
    return found == fields.end() ? std::string{"none"} : found->value;
}

}

TEST_SUITE_BEGIN("editor edits");

TEST_CASE("class probe: an actor class's parts and defaults, with inherited fields")
{
    const u32 actors{actor::actor_count()};
    const model::ProbedClass *const crane{model::probe_class(crane_class)};
    REQUIRE(crane != nullptr);
    CHECK(actor::actor_count() == actors);
    CHECK(value_of(crane->defaults, "speed") == "2.5");
    CHECK(value_of(crane->defaults, "partner") == R"("")");
    CHECK(value_of(crane->defaults, "lamps") == R"(["", ""])");
    REQUIRE(crane->parts.size() == 3);
    CHECK(crane->parts[0].name == "Base");
    CHECK(crane->parts[0].parent_name.empty());
    CHECK(crane->parts[1].parent_name == "Base");
    CHECK(crane->parts[1].transform.position.y == 3.f);
    CHECK(crane->parts[2].class_name == "actor::PointLightPart");
    CHECK(crane->parts[2].parent_name == "Arm");
    REQUIRE(crane->parts[2].components.size() == 1);
    CHECK(crane->parts[2].components[0].type == "render::PointLight");
    CHECK(value_of(crane->parts[2].components[0].defaults, "intensity") == "7.0");

    const model::ProbedClass *const tall{model::probe_class("EditTestTallCrane")};
    REQUIRE(tall != nullptr);
    CHECK(value_of(tall->defaults, "speed") == "2.5");
    CHECK(value_of(tall->defaults, "serial") == R"("18446744073709551615")");
    CHECK(tall->parts.size() == 3);

    const model::ProbedClass *const mesh{model::probe_class("actor::MeshPart")};
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->parts.size() == 1);
    REQUIRE(mesh->parts[0].components.size() == 1);
    CHECK(mesh->parts[0].components[0].type == mesh_component);
    const model::ProbedClass *const swing{model::probe_class(swing_class)};
    REQUIRE(swing != nullptr);
    CHECK(value_of(swing->defaults, "steps") == "4");
    CHECK(swing->parts.empty());

    CHECK(model::probe_class("NoSuchClass") == nullptr);
    CHECK(model::probe_class(mesh_component) == nullptr);
    model::clear_class_cache();
    CHECK(model::probe_class(crane_class) != nullptr);
}

TEST_CASE("class probe: the lists the menus show, and component defaults")
{
    CHECK(std::ranges::contains(model::actor_classes(), crane_class));
    CHECK(std::ranges::contains(model::actor_classes(), "actor::Actor"));
    CHECK_FALSE(std::ranges::contains(model::actor_classes(), "actor::MeshPart"));
    CHECK(std::ranges::contains(model::part_classes(), "actor::MeshPart"));
    CHECK(std::ranges::contains(model::behavior_classes(), swing_class));
    const std::vector<std::string> components{model::component_types()};
    CHECK(std::ranges::contains(components, mesh_component));
    CHECK(std::ranges::is_sorted(components));
    CHECK(std::ranges::none_of(components, [](const std::string &name) { return name.starts_with("transform::"); }));
    const std::vector<model::Field> *const light{model::component_defaults("render::PointLight")};
    REQUIRE(light != nullptr);
    CHECK(value_of(*light, "intensity") != "none");
    CHECK(model::component_defaults(crane_class) == nullptr);
}

TEST_CASE("new actors: the class's parts, or a root of a part class")
{
    const model::Actor crane{model::make_actor(crane_class)};
    CHECK(crane.guid.is_valid());
    CHECK(crane.class_name == crane_class);
    REQUIRE(crane.parts.size() == 3);
    CHECK_FALSE(crane.parts[0].parent.is_valid());
    CHECK(crane.parts[1].parent == crane.parts[0].guid);
    CHECK(crane.parts[2].parent == crane.parts[1].guid);
    CHECK(model::find_problem(std::array{crane}).empty());

    const model::Actor light{model::make_actor_of_part("actor::PointLightPart")};
    CHECK(light.name == "Point Light");
    CHECK(light.class_name == "actor::Actor");
    REQUIRE(light.parts.size() == 1);
    CHECK(light.parts[0].class_name == "actor::PointLightPart");
    CHECK(light.parts[0].name == "Root");

    const model::Actor plain{model::make_actor("actor::Actor")};
    CHECK(plain.name == "Actor");
    REQUIRE(plain.parts.size() == 1);
    CHECK(plain.parts[0].name == "Root");

    const model::Scene scene{model::make_scene("Cave")};
    CHECK(scene.name == "Cave");
    REQUIRE(scene.actors.size() == 1);
    CHECK(scene.actors[0].parts.at(0).class_name == "actor::DirectionalLightPart");
}

TEST_CASE("edits: each one is a step that can be undone and redone")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    check_step(editing, "Add Actor", [&] { return model::add_actor(state, model::make_actor(crane_class)); });
    const model::Guid crane{editing.scene().actors.at(0).guid};
    CHECK(state.selection == model::select_actor(crane));
    const model::Guid base{editing.root(crane)};
    const model::Guid arm{editing.part_of(crane, "Arm")};
    const model::Guid flag{editing.add("actor::Actor")};

    check_step(editing, "Rename Actor", [&] { return model::rename_actor(state, crane, "Big Crane"); });
    check_step(editing, "Disable Actor", [&] { return model::set_actor_enabled(state, crane, false); });
    check_step(editing, "Enable Actor", [&] { return model::set_actor_enabled(state, crane, true); });
    check_step(editing, "Attach Actor", [&] { return model::attach_actor(state, flag, arm); });
    CHECK(editing.actor(flag).attached_to == arm);
    check_step(editing, "Detach Actor", [&] { return model::attach_actor(state, flag, {}); });

    check_step(editing, "Add Part", [&] { return model::add_part(state, crane, {}, "actor::MeshPart"); });
    const model::Guid mesh{state.selection.part};
    CHECK(editing.part(mesh).name == "Mesh");
    CHECK(editing.part(mesh).parent == base);
    REQUIRE(model::add_part(state, crane, arm, "actor::MeshPart").has_value());
    const model::Guid second{state.selection.part};
    CHECK(editing.part(second).name == "Mesh 2");
    CHECK(editing.part(second).parent == arm);
    check_step(editing, "Rename Part", [&] { return model::rename_part(state, mesh, "Hook"); });
    check_step(editing, "Disable Part", [&] { return model::set_part_enabled(state, mesh, false); });
    check_step(editing, "Move Part", [&] { return model::set_part_parent(state, mesh, second); });
    check_step(
        editing,
        "Transform",
        [&] { return model::set_transform(state, mesh, {.position = {.x = 1.f, .y = 2.f, .z = 3.f}}); });
    model::end_merge(state);

    check_step(editing, "Add Behavior", [&] { return model::add_behavior(state, crane, swing_class); });
    check_step(
        editing, "Set steps", [&] { return model::set_field(state, {.object = crane, .behavior = 0}, "steps", "9"); });
    check_step(
        editing, "Reset steps", [&] { return model::reset_field(state, {.object = crane, .behavior = 0}, "steps"); });
    check_step(editing, "Remove Behavior", [&] { return model::remove_behavior(state, crane, 0); });

    check_step(editing, "Add Component", [&] { return model::add_component(state, mesh, "render::PointLight"); });
    check_step(editing, "Remove Component", [&] { return model::remove_component(state, mesh, "render::PointLight"); });

    // `second` goes with its child, and the flag that hung on it is free again.
    REQUIRE(model::attach_actor(state, flag, mesh).has_value());
    check_step(editing, "Remove Part", [&] { return model::remove_part(state, second); });
    CHECK(editing.actor(crane).parts.size() == 3);
    CHECK_FALSE(editing.actor(flag).attached_to.is_valid());

    REQUIRE(model::attach_actor(state, flag, arm).has_value());
    check_step(editing, "Remove Actor", [&] { return model::remove_actor(state, crane); });
    CHECK(editing.scene().actors.size() == 1);
    CHECK_FALSE(editing.actor(flag).attached_to.is_valid());
}

TEST_CASE("edits: scenes")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid actor{editing.add("actor::Actor")};
    check_step(editing, "Add Scene", [&] { return model::add_scene(state, "Cave"); });
    CHECK(editing.project().active_scene == 1);
    CHECK(editing.project().scenes[1].path == "Scenes/Cave.scene");
    CHECK(state.selection == model::select_scene("Scenes/Cave.scene"));
    CHECK(editing.scene().actors.size() == 1);
    // Its file name is its own on every system, whatever the scene is called.
    REQUIRE(model::add_scene(state, "cave").has_value());
    CHECK(editing.project().scenes[2].path == "Scenes/cave 2.scene");
    REQUIRE(model::add_scene(state, "A/B: c?").has_value());
    CHECK(editing.project().scenes[3].path == "Scenes/A_B_ c_.scene");
    REQUIRE(model::add_scene(state, "NUL").has_value());
    CHECK(editing.project().scenes[4].path == "Scenes/_NUL.scene");
    check_step(editing, "Rename Scene", [&] { return model::rename_scene(state, 1, "Mine"); });
    CHECK(editing.project().scenes[1].path == "Scenes/Cave.scene");
    check_step(editing, "Open Scene", [&] { return model::set_active_scene(state, 0); });
    state.selection = model::select_actor(actor);
    check_step(editing, "Open Scene", [&] { return model::set_active_scene(state, 3); });
    CHECK(state.selection == model::Selection{});
    check_step(editing, "Remove Scene", [&] { return model::remove_scene(state, 1); });
    CHECK(editing.project().active_scene == 2);
    CHECK(editing.project().scenes[2].path == "Scenes/A_B_ c_.scene");
    check_step(editing, "Remove Scene", [&] { return model::remove_scene(state, 2); });
    CHECK(editing.project().active_scene == 2);
    REQUIRE(model::remove_scene(state, 2).has_value());
    CHECK(editing.project().active_scene == 1);
    REQUIRE(model::remove_scene(state, 1).has_value());
    check_refused(editing, EditError::last_scene, [&] { return model::remove_scene(state, 0); });
    check_refused(editing, EditError::not_found, [&] { return model::remove_scene(state, 9); });
    check_refused(editing, EditError::empty_name, [&] { return model::rename_scene(state, 0, " "); });
    check_refused(editing, EditError::empty_name, [&] { return model::add_scene(state, "\t"); });
}

TEST_CASE("edits: a scene file that is there already is not taken")
{
    const TestFolder folder{};
    Editing editing{};
    editing.project().file = folder.path() / "Ship.primal";
    std::filesystem::create_directories(folder.path() / "Scenes");
    write_text(folder.path() / "Scenes" / "Cave.scene", "someone's");
    REQUIRE(model::add_scene(editing.state, "Cave").has_value());
    CHECK(editing.project().scenes[1].path == "Scenes/Cave 2.scene");
}

TEST_CASE("edits: a scene that couldn't be opened isn't edited")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    editing.project().scenes[0].problem = model::FileError::wrong_format;
    check_refused(
        editing, EditError::scene_not_open, [&] { return model::add_actor(state, model::make_actor(crane_class)); });
    check_refused(editing, EditError::scene_not_open, [&] { return model::rename_scene(state, 0, "Other"); });
    state.project.reset();
    CHECK(model::add_scene(state, "Cave").error() == EditError::not_found);
    CHECK(model::remove_actor(state, model::new_guid()).error() == EditError::not_found);
    CHECK_FALSE(model::undo(state));
    CHECK_FALSE(model::redo(state));
}

TEST_CASE("edits: what can't be done is refused")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid crane{editing.add(crane_class)};
    const model::Guid other{editing.add("actor::Actor")};
    const model::Guid nobody{model::new_guid()};
    const model::Guid base{editing.root(crane)};
    const model::Guid arm{editing.part_of(crane, "Arm")};
    const model::Guid lamp{editing.part_of(crane, "Lamp")};
    const model::Guid mesh{model::add_part(state, crane, lamp, "actor::MeshPart").value_or(model::Guid{})};
    const model::Guid child{model::add_part(state, crane, mesh, "actor::Part").value_or(model::Guid{})};

    using enum EditError;
    check_refused(editing, not_found, [&] { return model::remove_actor(state, nobody); });
    check_refused(editing, not_found, [&] { return model::remove_part(state, crane); });
    check_refused(editing, not_found, [&] { return model::attach_actor(state, other, nobody); });
    check_refused(editing, not_found, [&] { return model::add_part(state, other, arm, "actor::Part"); });
    check_refused(editing, not_found, [&] { return model::set_part_parent(state, mesh, editing.root(other)); });
    check_refused(editing, not_found, [&] { return model::remove_behavior(state, crane, 0); });
    check_refused(editing, not_found, [&] { return model::remove_component(state, mesh, "render::Camera"); });
    check_refused(editing, empty_name, [&] { return model::rename_actor(state, crane, " \n"); });
    check_refused(editing, empty_name, [&] { return model::rename_part(state, mesh, ""); });
    // Game code finds a part by its name.
    check_refused(editing, name_taken, [&] { return model::rename_part(state, mesh, "Arm"); });
    check_refused(editing, loop, [&] { return model::attach_actor(state, crane, arm); });
    check_refused(editing, loop, [&] { return model::set_part_parent(state, mesh, mesh); });
    check_refused(editing, loop, [&] { return model::set_part_parent(state, mesh, child); });
    REQUIRE(model::attach_actor(state, other, arm).has_value());
    check_refused(editing, loop, [&] { return model::attach_actor(state, crane, editing.root(other)); });
    // The class's constructor makes these again.
    check_refused(editing, made_by_class, [&] { return model::remove_part(state, base); });
    check_refused(editing, made_by_class, [&] { return model::remove_part(state, lamp); });
    check_refused(editing, made_by_class, [&] { return model::rename_part(state, lamp, "Light"); });
    check_refused(editing, made_by_class, [&] { return model::set_part_parent(state, lamp, base); });
    check_refused(editing, made_by_class, [&] { return model::remove_component(state, mesh, mesh_component); });
    check_refused(editing, already_there, [&] { return model::add_component(state, mesh, mesh_component); });
    check_refused(editing, wrong_class, [&] { return model::add_component(state, mesh, crane_class); });
    check_refused(editing, wrong_class, [&] { return model::add_component(state, mesh, "transform::Position"); });
    check_refused(editing, wrong_class, [&] { return model::add_part(state, crane, {}, crane_class); });
    check_refused(editing, wrong_class, [&] { return model::add_behavior(state, crane, "NoSuchClass"); });
    constexpr f32 infinity{std::numeric_limits<f32>::infinity()};
    check_refused(
        editing, refused_value, [&] { return model::set_transform(state, mesh, {.position = {.x = infinity}}); });
}

TEST_CASE("edits: one that changes nothing makes no step")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid crane{editing.add(crane_class)};
    const u64 version_before{state.history.version()};
    CHECK(model::rename_actor(state, crane, editing.actor(crane).name).has_value());
    CHECK(model::set_actor_enabled(state, crane, true).has_value());
    CHECK(model::attach_actor(state, crane, {}).has_value());
    CHECK(model::set_transform(state, editing.root(crane), {}).has_value());
    CHECK(model::reset_field(state, {.object = crane}, "speed").has_value());
    CHECK(model::set_active_scene(state, 0).has_value());
    CHECK(state.history.version() == version_before);
}

TEST_CASE("edits: names of actors stay apart")
{
    Editing editing{};
    CHECK(editing.actor(editing.add("actor::Actor")).name == "Actor");
    CHECK(editing.actor(editing.add("actor::Actor")).name == "Actor 2");
    CHECK(editing.actor(editing.add("actor::Actor")).name == "Actor 3");
}

TEST_CASE("fields: checked by their type and limits, and stored only when set")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid crane{editing.add("EditTestTallCrane")};
    const model::FieldOwner owner{.object = crane};
    check_step(editing, "Set speed", [&] { return model::set_field(state, owner, "speed", "3.5"); });
    CHECK(editing.actor(crane).fields == std::vector<model::Field>{{.name = "speed", .value = "3.5"}});
    check_step(
        editing, "Set serial", [&] { return model::set_field(state, owner, "serial", R"("9007199254740993")"); });
    check_step(editing, "Reset speed", [&] { return model::reset_field(state, owner, "speed"); });
    CHECK(editing.actor(crane).fields.size() == 1);

    using enum EditError;
    check_refused(editing, refused_value, [&] { return model::set_field(state, owner, "speed", "11"); });
    check_refused(editing, refused_value, [&] { return model::set_field(state, owner, "speed", "fast"); });
    check_refused(editing, unknown_field, [&] { return model::set_field(state, owner, "sped", "1"); });
    check_refused(
        editing, not_found, [&] { return model::set_field(state, {.object = crane, .behavior = 0}, "steps", "1"); });

    // A component that the part's class adds is in the scene only while a field of it is set.
    const model::Guid lamp{editing.part_of(crane, "Lamp")};
    const model::FieldOwner light{.object = lamp, .behavior = {}, .component = "render::PointLight"};
    check_step(editing, "Set intensity", [&] { return model::set_field(state, light, "intensity", "2.0"); });
    REQUIRE(editing.part(lamp).components.size() == 1);
    check_step(editing, "Reset intensity", [&] { return model::reset_field(state, light, "intensity"); });
    CHECK(editing.part(lamp).components.empty());
    check_refused(
        editing,
        not_found,
        [&]
        {
            return model::set_field(
                state, {.object = lamp, .behavior = {}, .component = "render::Camera"}, "field_of_view", "0.5");
        });
}

TEST_CASE("fields: those of several objects are set and reset in one step")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid a{editing.add(crane_class)};
    const model::Guid b{editing.add("EditTestTallCrane")};
    const model::Guid other{editing.add("actor::Actor")};
    REQUIRE(model::add_behavior(state, other, swing_class).has_value());
    REQUIRE(model::add_behavior(state, a, swing_class).has_value());
    REQUIRE(model::add_behavior(state, a, swing_class).has_value());
    const auto speeds{
        [&](const char *const speed_a, const char *const speed_b)
        {
            return model::set_fields(
                state,
                std::vector<model::FieldChange>{
                    {.owner = {.object = a}, .value = speed_a}, {.owner = {.object = b}, .value = speed_b}},
                "speed");
        }};
    check_step(editing, "Set speed", [&] { return speeds("3.5", "4.5"); });
    CHECK(value_of(editing.actor(a).fields, "speed") == "3.5");
    CHECK(value_of(editing.actor(b).fields, "speed") == "4.5");
    // A drag is one step.
    model::end_merge(state);
    const u32 steps{editing.steps()};
    REQUIRE(speeds("5.0", "5.0").has_value());
    REQUIRE(speeds("6.0", "6.0").has_value());
    model::end_merge(state);
    CHECK(editing.steps() == steps + 1);

    // The same field of other objects is another step, also without a pause between them.
    REQUIRE(model::set_field(state, {.object = a}, "speed", "7.0").has_value());
    REQUIRE(speeds("8.0", "8.0").has_value());
    CHECK(editing.steps() == steps + 3);
    model::end_merge(state);

    using enum EditError;
    check_refused(editing, refused_value, [&] { return speeds("1.0", "99.0"); });
    check_refused(
        editing,
        unknown_field,
        [&]
        {
            return model::set_fields(
                state,
                std::vector<model::FieldChange>{
                    {.owner = {.object = a}, .value = "1.0"}, {.owner = {.object = other}, .value = "1.0"}},
                "speed");
        });
    const std::vector<model::FieldOwner> cranes{{.object = a}, {.object = b}};
    check_step(editing, "Reset speed", [&] { return model::reset_fields(state, cranes, "speed"); });
    CHECK(value_of(editing.actor(a).fields, "speed") == "none");
    CHECK(value_of(editing.actor(b).fields, "speed") == "none");

    // Behaviors at different places in their actors.
    check_step(
        editing,
        "Set steps",
        [&]
        {
            return model::set_fields(
                state,
                std::vector<model::FieldChange>{
                    {.owner = {.object = other, .behavior = 0}, .value = "7"},
                    {.owner = {.object = a, .behavior = 1}, .value = "8"}},
                "steps");
        });
    CHECK(value_of(editing.actor(other).behaviors.at(0).fields, "steps") == "7");
    CHECK(value_of(editing.actor(a).behaviors.at(0).fields, "steps") == "none");
    CHECK(value_of(editing.actor(a).behaviors.at(1).fields, "steps") == "8");
}

TEST_CASE("edits: several actors are disabled in one step")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const std::vector<model::Guid> all{editing.add("actor::Actor"), editing.add(crane_class)};
    REQUIRE(model::set_actor_enabled(state, all[1], false).has_value());
    check_step(editing, "Disable Actors", [&] { return model::set_actors_enabled(state, all, false); });
    CHECK_FALSE(editing.actor(all[0]).is_enabled);
    CHECK_FALSE(editing.actor(all[1]).is_enabled);
    check_step(editing, "Enable Actors", [&] { return model::set_actors_enabled(state, all, true); });
    check_refused(
        editing,
        EditError::not_found,
        [&] { return model::set_actors_enabled(state, std::vector{all[0], model::Guid{}}, false); });
}

TEST_CASE("shared values: what differs is null, by element, and an edit changes only what it set")
{
    using model::json_value;
    using reflect::FieldType;
    const auto check{[](const reflect::FieldInfo &field,
                        const std::vector<std::string> &values,
                        const char *const shared,
                        const char *const edited,
                        const std::vector<std::string> &expected)
                     {
                         CAPTURE(field.name);
                         CAPTURE(shared);
                         std::vector<json_value> parsed;
                         parsed.reserve(values.size());
                         for (const std::string &value : values)
                         {
                             parsed.push_back(json_value::parse(value));
                         }
                         const json_value before = model::shared_value(field, parsed);
                         CHECK(before.dump() == shared);
                         const json_value after = json_value::parse(edited);
                         for (size_t i{0}; i < parsed.size(); ++i)
                         {
                             CHECK(model::with_change(parsed[i], before, after).dump() == expected[i]);
                         }
                     }};
    const reflect::FieldInfo number{.name = "speed", .type = FieldType::f32};
    check(number, {"1.5", "1.5"}, "1.5", "2.0", {"2.0", "2.0"});
    check(number, {"1.5", "2.5"}, "null", "2.5", {"2.5", "2.5"});
    check(number, {"1.5", "2.5"}, "null", "null", {"1.5", "2.5"});
    check(number, {"2", "2.0"}, "2", "2", {"2", "2.0"}); // the same number
    const reflect::FieldInfo vector{.name = "offset", .type = FieldType::v3};
    check(vector, {"[1,2,3]", "[1,5,3]"}, "[1,null,3]", "[1,null,4]", {"[1,2,4]", "[1,5,4]"});
    check(vector, {"[1,2,3]", "[1,5,3]"}, "[1,null,3]", "[1,2,3]", {"[1,2,3]", "[1,2,3]"});
    // A color is one value.
    const reflect::FieldInfo color{.name = "color", .type = FieldType::v3};
    check(color, {"[1,2,3]", "[1,5,3]"}, "null", "[1,2,4]", {"[1,2,4]", "[1,2,4]"});
    const reflect::FieldInfo list{.name = "points", .type = FieldType::list, .element_type = FieldType::v2};
    check(
        list,
        {"[[1,2],[3,4]]", "[[1,2],[3,5]]"},
        "[[1,2],[3,null]]",
        "[[1,2],[9,null]]",
        {"[[1,2],[9,4]]", "[[1,2],[9,5]]"});
    check(list, {"[[1,2],[3,4]]", "[[1,2],[3,5]]"}, "[[1,2],[3,null]]", "[[1,2]]", {"[[1,2]]", "[[1,2]]"});
    check(list, {"[[1,2]]", "[[1,3]]"}, "[[1,null]]", "[[1,null],[0,0]]", {"[[1,2],[0,0]]", "[[1,3],[0,0]]"});
    check(list, {"[[1,2]]", "[[1,2],[3,4]]"}, "null", "null", {"[[1,2]]", "[[1,2],[3,4]]"});
    const reflect::FieldInfo matrix{.name = "matrix", .type = FieldType::m4x4};
    check(
        matrix,
        {"[[1,2],[3,4]]", "[[1,0],[3,4]]"},
        "[[1,null],[3,4]]",
        "[[1,null],[3,8]]",
        {"[[1,2],[3,8]]", "[[1,0],[3,8]]"});
    // An enum's name, a reference, a 64-bit number.
    const reflect::FieldInfo text{.name = "target", .type = FieldType::string};
    check(text, {R"("a")", R"("b")"}, "null", R"("c")", {R"("c")", R"("c")"});
}

TEST_CASE("shared values: the components and behaviors that all of the actors have")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const auto light{[&]
                     {
                         const auto added{model::add_actor(state, model::make_actor_of_part("actor::PointLightPart"))};
                         REQUIRE(added.has_value());
                         return *added;
                     }};
    const model::Guid a{light()};
    const model::Guid b{light()};
    REQUIRE(model::add_component(state, editing.root(a), mesh_component).has_value());
    REQUIRE(model::add_component(state, editing.root(b), "render::Camera").has_value());
    REQUIRE(model::add_component(state, editing.root(b), mesh_component).has_value());
    for (const model::Guid &actor : {a, a, b})
    {
        REQUIRE(model::add_behavior(state, actor, swing_class).has_value());
    }
    std::vector<model::Actor> actors{editing.actor(a), editing.actor(b)};
    CHECK(
        model::component_types_of(actors[1], actors[1].parts[0]) ==
        std::vector<std::string>{"render::PointLight", "render::Camera", mesh_component});
    CHECK(model::shared_components(actors) == std::vector<std::string>{"render::PointLight", mesh_component});
    // One of the class's is in the scene too once a field of it is set, and is still one.
    REQUIRE(
        model::set_field(
            state, {.object = editing.root(b), .behavior = {}, .component = "render::PointLight"}, "intensity", "2.0")
            .has_value());
    CHECK(model::component_types_of(editing.actor(b), editing.actor(b).parts[0]).size() == 3);

    // One that comes before it in the other actor.
    actors[1].behaviors.insert(actors[1].behaviors.begin(), {.class_name = "Gone"});
    std::vector<model::SharedBehavior> behaviors{model::shared_behaviors(actors)};
    REQUIRE(behaviors.size() == 1);
    CHECK(behaviors[0].class_name == swing_class);
    CHECK(behaviors[0].indices == std::vector<u32>{0, 1});
    actors[1].behaviors.push_back({.class_name = swing_class});
    behaviors = model::shared_behaviors(actors);
    REQUIRE(behaviors.size() == 2);
    CHECK(behaviors[1].indices == std::vector<u32>{1, 2});
}

TEST_CASE("fields: a reference names an object of its class, and goes with it")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid crane{editing.add(crane_class)};
    const model::Guid tall{editing.add("EditTestTallCrane")};
    const model::Guid plain{editing.add("actor::Actor")};
    const model::FieldOwner owner{.object = crane};
    const auto quoted{[](const model::Guid &guid) { return '"' + to_text(guid) + '"'; }};
    const model::Guid lamp{editing.part_of(tall, "Lamp")};

    // A class derived from the field's fits too.
    CHECK(model::set_field(state, owner, "partner", quoted(tall)).has_value());
    CHECK(model::set_field(state, owner, "lamps", '[' + quoted(lamp) + R"(,""])").has_value());
    using enum EditError;
    check_refused(editing, refused_value, [&] { return model::set_field(state, owner, "partner", quoted(plain)); });
    check_refused(editing, refused_value, [&] { return model::set_field(state, owner, "partner", quoted(lamp)); });
    check_refused(
        editing, refused_value, [&] { return model::set_field(state, owner, "partner", quoted(model::new_guid())); });
    check_refused(
        editing,
        refused_value,
        [&] { return model::set_field(state, owner, "lamps", '[' + quoted(editing.root(tall)) + R"(,""])"); });

    model::end_merge(state);
    check_step(editing, "Remove Actor", [&] { return model::remove_actor(state, tall); });
    CHECK(value_of(editing.actor(crane).fields, "partner") == R"("")");
    CHECK(value_of(editing.actor(crane).fields, "lamps") == R"(["", ""])");
}

TEST_CASE("history: a drag is one step, and one that ends where it began is none")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid root{editing.root(editing.add("actor::Actor"))};
    const u32 steps{editing.steps()};
    const u64 version_before{state.history.version()};
    const auto drag{[&](const f32 x)
                    { REQUIRE(model::set_transform(state, root, {.position = {.x = x}}).has_value()); }};
    drag(1.f);
    drag(2.f);
    drag(3.f);
    model::end_merge(state);
    drag(4.f);
    model::end_merge(state);
    CHECK(editing.steps() == steps + 2);
    REQUIRE(model::undo(state));
    CHECK(editing.part(root).transform.position.x == 3.f);
    REQUIRE(model::undo(state));
    CHECK(editing.part(root).transform.position.x == 0.f);
    CHECK(state.history.version() == version_before);

    drag(1.f);
    drag(0.f);
    model::end_merge(state);
    CHECK(state.history.version() == version_before);
    CHECK(editing.steps() == steps);

    // Another field, another object or an undo ends a drag too.
    const model::Guid crane{editing.add(crane_class)};
    drag(5.f);
    REQUIRE(model::set_field(state, {.object = crane}, "speed", "1").has_value());
    REQUIRE(model::set_field(state, {.object = crane}, "speed", "2").has_value());
    drag(6.f);
    CHECK(editing.steps() == steps + 4);
    drag(7.f);
    CHECK(editing.steps() == steps + 5);
}

TEST_CASE("history: a new edit forgets what was undone")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid actor{editing.add("actor::Actor")};
    REQUIRE(model::rename_actor(state, actor, "A").has_value());
    REQUIRE(model::undo(state));
    CHECK(state.history.can_redo());
    REQUIRE(model::rename_actor(state, actor, "B").has_value());
    CHECK_FALSE(state.history.can_redo());
    CHECK_FALSE(model::redo(state));
    CHECK(editing.actor(actor).name == "B");
}

TEST_CASE("history: undoing back to what was saved leaves nothing unsaved")
{
    const TestFolder folder{};
    Editing editing{};
    model::EditorState &state{editing.state};
    editing.project().file = folder.path() / "Ship.primal";
    CHECK_FALSE(model::is_modified(state));
    const model::Guid actor{editing.add("actor::Actor")};
    CHECK(model::is_modified(state));
    CHECK(model::window_caption(state) == "Ship* - Primal Editor");
    REQUIRE(model::save_open_project(state));
    CHECK_FALSE(model::is_modified(state));
    REQUIRE(model::rename_actor(state, actor, "A").has_value());
    CHECK(model::is_modified(state));
    REQUIRE(model::undo(state));
    CHECK_FALSE(model::is_modified(state));
    REQUIRE(model::undo(state));
    CHECK(model::is_modified(state));
    // As many steps as when it was saved, but not the same ones.
    editing.add(crane_class);
    CHECK(model::is_modified(state));

    // The opened project starts without steps and without a selection.
    model::request(state, {.type = model::ProjectAction::Type::open, .file = editing.project().file});
    model::resolve_prompt(state, model::PromptChoice::discard);
    CHECK_FALSE(model::is_modified(state));
    CHECK_FALSE(state.history.can_undo());
    CHECK(state.selection == model::Selection{});
    CHECK(editing.actor(actor).name == "Actor");
}

TEST_CASE("selection: it names what is there, and is cleared with it")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid crane{editing.add(crane_class)};
    REQUIRE(model::add_behavior(state, crane, swing_class).has_value());
    REQUIRE(model::add_behavior(state, crane, swing_class).has_value());
    REQUIRE(model::set_field(state, {.object = crane, .behavior = 1}, "steps", "8").has_value());
    CHECK(state.selection == model::select_behavior(crane, 1));
    const model::Selected behavior{model::resolve(editing.project(), state.selection)};
    REQUIRE(behavior.behavior != nullptr);
    CHECK(value_of(behavior.behavior->fields, "steps") == "8");
    CHECK(behavior.actor == &editing.actor(crane));

    // It stays on its behavior when one before it goes.
    REQUIRE(model::remove_behavior(state, crane, 0).has_value());
    CHECK(state.selection == model::select_behavior(crane, 0));
    REQUIRE(model::remove_behavior(state, crane, 0).has_value());
    CHECK(state.selection == model::select_actor(crane));

    const model::Guid mesh{model::add_part(state, crane, {}, "actor::MeshPart").value_or(model::Guid{})};
    CHECK(state.selection == model::select_part(crane, mesh));
    CHECK(model::resolve(editing.project(), state.selection).part == &editing.part(mesh));
    REQUIRE(model::remove_part(state, mesh).has_value());
    CHECK(state.selection == model::select_actor(crane));
    REQUIRE(model::remove_actor(state, crane).has_value());
    CHECK(state.selection == model::Selection{});
    CHECK(model::resolve(editing.project(), model::select_actor(crane)).actor == nullptr);
    CHECK(
        model::resolve(editing.project(), model::select_scene("Scenes/Main.scene")).scene ==
        &editing.project().scenes[0]);
}

TEST_CASE("selection: several actors, the last one is the main one")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid a{editing.add("actor::Actor")};
    const model::Guid b{editing.add("actor::Actor")};
    const model::Guid c{editing.add(crane_class)};
    using guids = std::vector<model::Guid>;

    model::Selection selection{model::toggled(model::select_actor(a), b)};
    selection = model::toggled(selection, c);
    CHECK(selection == model::select_actors(guids{a, b, c}));
    CHECK(selection.actor == c);
    CHECK(model::selected_actors(selection) == guids{a, b, c});
    CHECK(model::contains(selection, model::select_actor(b)));
    CHECK(model::contains(selection, model::select_actor(c)));
    CHECK_FALSE(model::contains(selection, model::select_part(c, editing.root(c))));
    // Without the main one, the one before it is.
    CHECK(model::toggled(selection, c) == model::select_actors(guids{a, b}));
    CHECK(model::toggled(selection, a) == model::select_actors(guids{b, c}));
    CHECK(model::toggled(model::select_actor(a), a) == model::Selection{});
    CHECK(model::select_actors({}) == model::Selection{});
    CHECK(model::select_actors(guids{a}) == model::select_actor(a));
    CHECK(model::select_actors(guids{a, b, a}) == model::select_actors(guids{b, a}));
    CHECK(model::select_actors(guids{a, a, b}) == model::select_actors(guids{a, b}));
    // Only actors are selected together.
    const model::Selection part{model::select_part(a, editing.root(a))};
    CHECK(model::selected_actors(part).empty());
    CHECK(model::contains(part, part));
    CHECK_FALSE(model::contains(part, model::select_actor(a)));
    CHECK(model::toggled(part, b) == model::select_actor(b));
    CHECK(model::toggled(model::select_scene("Scenes/Main.scene"), b) == model::select_actor(b));

    // What goes leaves the selection, and undo brings all of it back.
    state.selection = selection;
    REQUIRE(model::remove_actor(state, c).has_value());
    CHECK(state.selection == model::select_actors(guids{a, b}));
    REQUIRE(model::remove_actor(state, a).has_value());
    CHECK(state.selection == model::select_actor(b));
    REQUIRE(model::undo(state));
    REQUIRE(model::undo(state));
    CHECK(state.selection == selection);
}

TEST_CASE("edits: several actors go in one step")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    using guids = std::vector<model::Guid>;
    const model::Guid a{editing.add("actor::Actor")};
    const model::Guid crane{editing.add(crane_class)};
    const model::Guid stays{editing.add(crane_class)};
    const model::Guid b{editing.add("actor::Actor")};
    REQUIRE(model::set_transform(state, editing.root(b), {.position = {.x = 2.f}}).has_value());
    REQUIRE(model::set_transform(state, editing.root(stays), {.position = {.y = 3.f}}).has_value());
    REQUIRE(model::attach_actor(state, stays, editing.root(b)).has_value());
    REQUIRE(model::set_field(state, {.object = stays}, "partner", "\"" + to_text(crane) + "\"").has_value());
    const math::v3 place{translation(model::world_matrix(editing.scene(), editing.root(stays)))};

    state.selection = model::select_actors(guids{b, a, crane});
    check_step(editing, "Remove Actors", [&] { return model::remove_selected(state); });
    REQUIRE(editing.scene().actors.size() == 1);
    CHECK(state.selection == model::Selection{});
    // The one that hung on a removed one stays where it was, and refers to none of them.
    CHECK_FALSE(editing.actor(stays).attached_to.is_valid());
    CHECK(is_near(translation(model::world_matrix(editing.scene(), editing.root(stays))), place));
    CHECK(value_of(editing.actor(stays).fields, "partner") == "\"\"");

    check_refused(editing, EditError::not_found, [&] { return model::remove_actors(state, guids{stays, a}); });
    check_refused(editing, EditError::not_found, [&] { return model::remove_actors(state, {}); });
    check_step(editing, "Remove Actor", [&] { return model::remove_actors(state, guids{stays, stays}); });
}

TEST_CASE("edits: several actors hang on a part in one step, with what hangs on them")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    using guids = std::vector<model::Guid>;
    const model::Guid a{editing.add("actor::Actor")};
    const model::Guid child{editing.add("actor::Actor")};
    const model::Guid b{editing.add("actor::Actor")};
    const model::Guid target{editing.add("actor::Actor")};
    REQUIRE(model::set_transform(state, editing.root(b), {.position = {.x = 2.f}}).has_value());
    REQUIRE(model::set_transform(state, editing.root(target), {.position = {.x = 7.f}}).has_value());
    REQUIRE(model::attach_actor(state, child, editing.root(a)).has_value());
    model::end_merge(state);

    const guids all{child, a, b};
    CHECK(model::topmost_actors(editing.scene(), all) == guids{a, b});
    check_step(editing, "Attach Actors", [&] { return model::attach_actors(state, all, editing.root(target)); });
    CHECK(editing.actor(a).attached_to == editing.root(target));
    CHECK(editing.actor(b).attached_to == editing.root(target));
    CHECK(editing.actor(child).attached_to == editing.root(a));
    CHECK(is_near(translation(model::world_matrix(editing.scene(), editing.root(b))), {.x = 2.f}));
    CHECK(editing.part(editing.root(b)).transform.position.x == doctest::Approx(-5.f));

    // One of them can't: none does.
    check_refused(
        editing, EditError::loop, [&] { return model::attach_actors(state, guids{b, target}, editing.root(a)); });
    check_step(editing, "Detach Actors", [&] { return model::attach_actors(state, all, {}); });
    CHECK_FALSE(editing.actor(a).attached_to.is_valid());
    CHECK(editing.actor(child).attached_to == editing.root(a));
}

TEST_CASE("history: a drag of several objects is one step, also when some of them pause")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid a{editing.root(editing.add("actor::Actor"))};
    const model::Guid b{editing.root(editing.add("actor::Actor"))};
    const u32 steps{editing.steps()};
    const u64 version_before{state.history.version()};
    const auto drag{[&](const f32 x_a, const f32 x_b)
                    {
                        const std::array<model::PartTransform, 2> both{
                            {{.part = a, .transform = {.position = {.x = x_a}}},
                             {.part = b, .transform = {.position = {.x = x_b}}}}};
                        REQUIRE(model::set_transforms(state, both).has_value());
                    }};
    drag(1.f, 0.f);
    drag(1.f, 2.f);
    drag(3.f, 2.f);
    model::end_merge(state);
    CHECK(editing.part(a).transform.position.x == 3.f);
    CHECK(editing.part(b).transform.position.x == 2.f);
    CHECK(editing.steps() == steps + 1);
    REQUIRE(model::undo(state));
    CHECK(editing.part(a).transform.position.x == 0.f);
    CHECK(editing.part(b).transform.position.x == 0.f);
    CHECK(state.history.version() == version_before);
    REQUIRE(model::redo(state));
    CHECK(editing.part(a).transform.position.x == 3.f);
    CHECK(editing.part(b).transform.position.x == 2.f);
    REQUIRE(model::undo(state));

    // Another object's drag is another step.
    REQUIRE(model::set_transform(state, a, {.position = {.x = 4.f}}).has_value());
    REQUIRE(model::set_transform(state, b, {.position = {.x = 4.f}}).has_value());
    CHECK(editing.steps() == steps + 2);
    REQUIRE(model::undo(state));
    REQUIRE(model::undo(state));

    drag(1.f, 5.f);
    drag(0.f, 0.f);
    model::end_merge(state);
    CHECK(state.history.version() == version_before);
    const std::array<model::PartTransform, 2> bad{{{.part = a, .transform = {.position = {.x = 1.f}}}, {.part = {}}}};
    check_refused(editing, EditError::not_found, [&] { return model::set_transforms(state, bad); });
}

TEST_CASE("world transforms: angles come back from a rotation, also straight up and down")
{
    for (const math::v3 degrees :
         {math::v3{},
          math::v3{.x = 50.f, .y = -30.f, .z = 0.f},
          math::v3{.x = -20.f, .y = 170.f, .z = 65.f},
          math::v3{.x = 90.f, .y = 40.f, .z = 0.f},
          math::v3{.x = -90.f, .y = -75.f, .z = 0.f}})
    {
        const math::v3 back{model::euler_degrees_of(math::quat_from_euler(math::to_radians(degrees)))};
        CAPTURE(degrees.x);
        CHECK(is_near(back, degrees, 0.05f));
    }
}

TEST_CASE("world transforms: they match the engine's, and a new parent leaves the object where it is")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    const model::Guid crane{editing.add(crane_class)};
    const model::Guid base{editing.root(crane)};
    const model::Guid arm{editing.part_of(crane, "Arm")};
    constexpr model::Transform base_transform{
        .position = {.x = 5.f, .y = 1.f, .z = -2.f},
        .rotation_degrees = {.x = 10.f, .y = 80.f, .z = -15.f},
        .scale = {.x = 2.f, .y = 2.f, .z = 2.f}};
    constexpr model::Transform arm_transform{
        .position = {.x = 1.f, .y = 3.f, .z = 0.5f}, .rotation_degrees = {.x = 0.f, .y = 45.f, .z = 30.f}};
    REQUIRE(model::set_transform(state, base, base_transform).has_value());
    REQUIRE(model::set_transform(state, arm, arm_transform).has_value());

    const auto engine_transform{[](const model::Transform &t)
                                {
                                    return actor::Transform{
                                        .position = t.position,
                                        .rotation = math::quat_from_euler(math::to_radians(t.rotation_degrees)),
                                        .scale = t.scale};
                                }};
    const actor::ActorRef<actor::Actor> twin{actor::spawn({.transform = engine_transform(base_transform)})};
    REQUIRE(twin.get() != nullptr);
    const actor::Part *const twin_arm{twin.get()->add_part("Arm", engine_transform(arm_transform))};
    REQUIRE(twin_arm != nullptr);
    CHECK(is_near(translation(model::world_matrix(editing.scene(), arm)), twin_arm->position()));
    twin.get()->destroy();

    const model::Guid flag{editing.add("actor::Actor")};
    const model::Guid pole{editing.root(flag)};
    REQUIRE(model::set_transform(state, pole, {.position = {.x = -4.f, .y = 6.f, .z = 1.f}}).has_value());
    const auto corner{[&](const model::Guid &part)
                      {
                          const math::m4x4 world{model::world_matrix(editing.scene(), part)};
                          return math::v3{
                              .x = world._11 + world._21 + world._31 + world._41,
                              .y = world._12 + world._22 + world._32 + world._42,
                              .z = world._13 + world._23 + world._33 + world._43};
                      }};
    const math::v3 before{corner(pole)};
    REQUIRE(model::attach_actor(state, flag, arm).has_value());
    CHECK(is_near(corner(pole), before, 1e-3f));
    CHECK_FALSE(is_near(editing.part(pole).transform.position, before, 1e-3f));
    REQUIRE(model::attach_actor(state, flag, {}).has_value());
    CHECK(is_near(corner(pole), before, 1e-3f));

    const model::Guid mesh{model::add_part(state, crane, arm, "actor::MeshPart").value_or(model::Guid{})};
    const math::v3 mesh_before{corner(mesh)};
    REQUIRE(model::set_part_parent(state, mesh, base).has_value());
    CHECK(is_near(corner(mesh), mesh_before, 1e-3f));
}

TEST_CASE("edits: edits, undone and redone in any order, come back to the same scenes")
{
    Editing editing{};
    model::EditorState &state{editing.state};
    std::mt19937 random{46}; // NOLINT(bugprone-random-generator-seed): the same edits in every run
    const auto pick{[&](const size_t count) { return static_cast<size_t>(random() % count); }};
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

    // What the project was after each step that is on the undo list, by the history's version.
    std::map<u64, Content> known{{state.history.version(), content(editing)}};
    for (u32 i{0}; i < 3000; ++i)
    {
        const f32 value{static_cast<f32>(pick(9))};
        switch (pick(20))
        {
            case 0:
            case 1: attempt(model::add_actor(state, model::make_actor(crane_class))); break;
            case 2: attempt(model::remove_actor(state, any_actor())); break;
            case 3: attempt(model::rename_actor(state, any_actor(), std::to_string(i))); break;
            case 4: attempt(model::attach_actor(state, any_actor(), any_part())); break;
            case 5: attempt(model::add_part(state, any_actor(), {}, "actor::MeshPart")); break;
            case 6: attempt(model::remove_part(state, any_part())); break;
            case 7: attempt(model::set_part_parent(state, any_part(), any_part())); break;
            case 8:
            case 9: attempt(model::set_transform(state, any_part(), {.position = {.x = value}})); break;
            case 10: model::end_merge(state); break;
            case 11:
                attempt(model::set_field(state, {.object = any_actor()}, "partner", '"' + to_text(any_actor()) + '"'));
                break;
            case 12: attempt(model::add_behavior(state, any_actor(), swing_class)); break;
            case 13: attempt(model::remove_behavior(state, any_actor(), 0)); break;
            case 14: attempt(model::add_scene(state, "Scene")); break;
            case 15: attempt(model::remove_scene(state, static_cast<u32>(pick(3)))); break;
            case 16: attempt(model::set_active_scene(state, static_cast<u32>(pick(3)))); break;
            case 17:
            case 18: attempt(model::undo(state)); break;
            default: attempt(model::redo(state)); break;
        }
        const Content now{content(editing)};
        const auto [entry, is_new]{known.try_emplace(state.history.version(), now)};
        REQUIRE(entry->second == now);
        REQUIRE(model::find_problem(editing.scene().actors).empty());
        const model::Selected selected{model::resolve(editing.project(), state.selection)};
        REQUIRE((state.selection.kind == model::SelectionKind::none) == (selected.scene == nullptr));
    }
    while (model::undo(state))
    {
        REQUIRE(known.at(state.history.version()) == content(editing));
    }
    CHECK(content(editing) == known.at(0));
}

TEST_SUITE_END();
