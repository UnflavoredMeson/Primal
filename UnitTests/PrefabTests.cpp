// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Actors/Prefab.h"
#include "Common/CommonDefinitions.h"
#include "Components/Entity.h"
#include "Core/Log.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/Reflection.h"
#include "EngineAPI/RenderComponents.h"
#include "EngineAPI/RenderParts.h"

#include <doctest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <ostream> // doctest prints string views with it (MSVC)
#include <string>
#include <string_view>
#include <vector>

#include "PrefabTests.generated.h"

import primal.frame;

using namespace primal;

TEST_SUITE_BEGIN("prefabs");

// Not in the unnamed namespace: a class there has no identity that holds across libraries.
namespace prefab_test
{

PRIMAL_ENUM()
enum class Aim : u8
{
    ground,
    air,
};

PRIMAL_PART()
class Barrel : public actor::Part
{
    PRIMAL_GENERATED_BODY()
  public:
    using Part::Part;
    PRIMAL_PROPERTY()
    f32 length{1.f};
};

PRIMAL_BEHAVIOR()
class Blink : public actor::Behavior
{
    PRIMAL_GENERATED_BODY()
  public:
    using Behavior::Behavior;
    PRIMAL_PROPERTY()
    f32 period{0.5f};
    PRIMAL_PROPERTY()
    actor::PartRef<actor::PointLightPart> light;
};

PRIMAL_BEHAVIOR()
class Cooling : public actor::Behavior
{
    PRIMAL_GENERATED_BODY()
  public:
    using Behavior::Behavior;
    PRIMAL_PROPERTY()
    u32 fans{1};
};

PRIMAL_ACTOR()
class Machine : public actor::Actor
{
    PRIMAL_GENERATED_BODY()
  public:
    using Actor::Actor;
    PRIMAL_PROPERTY()
    std::string label{"none"};
};

// Its constructor makes a base with a head on it, and a Cooling.
PRIMAL_ACTOR(.name = "test::Turret")
class Turret : public Machine
{
    PRIMAL_GENERATED_BODY()
  public:
    explicit Turret(const actor::ActorInit &init)
        : Machine{init}
    {
        add_part<actor::MeshPart>("Base");
        head = add_part("Head", {.position = {.x = 0.f, .y = 1.f, .z = 0.f}});
        add_behavior<Cooling>();
    }
    auto begin_play() -> void override
    {
        speed_at_begin = turn_speed;
        parts_at_begin = static_cast<u32>(parts().size());
    }

    PRIMAL_PROPERTY()
    f32 turn_speed{90.f};
    PRIMAL_PROPERTY()
    Aim aim{Aim::ground};
    PRIMAL_PROPERTY()
    actor::ActorRef<Turret> target;
    PRIMAL_PROPERTY()
    actor::PartRef<actor::PointLightPart> lamp;
    PRIMAL_PROPERTY()
    game_entity::Entity muzzle;
    PRIMAL_PROPERTY()
    actor::PrefabRef bullet;
    PRIMAL_PROPERTY()
    std::array<actor::PrefabRef, 2> spare_bullets{};
    PRIMAL_PROPERTY()
    std::vector<actor::PartRef<actor::Part>> covers;

    actor::Part *head{nullptr};
    f32 speed_at_begin{0.f};
    u32 parts_at_begin{0};
};

// Takes its actor away while the actor is still being built. Only when asked: the editor's tests make every class.
bool should_self_destruct{false};
PRIMAL_BEHAVIOR()
class SelfDestruct : public actor::Behavior
{
    PRIMAL_GENERATED_BODY()
  public:
    explicit SelfDestruct(const actor::BehaviorInit &init)
        : Behavior{init}
    {
        if (should_self_destruct)
        {
            owner().destroy();
        }
    }
};

}

namespace
{

using namespace prefab_test;
using actor::prefab::ActorRecord;

// Actors and prefabs are global: a test starts and ends without any.
class NoPrefabs
{
  public:
    NoPrefabs()
    {
        clean();
    }
    ~NoPrefabs()
    {
        clean();
    }
    DISABLE_COPY_AND_MOVE(NoPrefabs);

  private:
    static auto clean() -> void
    {
        actor::destroy_all();
        actor::prefab::clear();
    }
};

// The warnings and errors that are logged while it lives, kept from the console.
class LogWatcher
{
  public:
    LogWatcher()
        : _sink{log::add_sink(&LogWatcher::receive, this)}
    {
        log::enable_console(false);
    }
    ~LogWatcher()
    {
        log::flush();
        log::remove_sink(_sink);
        log::enable_console(true);
    }
    DISABLE_COPY_AND_MOVE(LogWatcher);

    [[nodiscard]] auto count() const -> size_t
    {
        log::flush();
        return _texts.size();
    }
    [[nodiscard]] auto mentions(const std::string_view word) const -> bool
    {
        log::flush();
        return std::ranges::any_of(_texts, [&](const std::string &text) { return text.contains(word); });
    }

  private:
    static auto receive(const log::Message &message, void *const self) -> void
    {
        if (message.level >= log::Level::warning)
        {
            static_cast<LogWatcher *>(self)->_texts.emplace_back(message.text);
        }
    }

    std::vector<std::string> _texts;
    u32 _sink;
};

auto run_frame() -> void
{
    frame::run(1.f / 60.f, [] {});
}

auto is_at(const math::v3 &a, const math::v3 &b) -> bool
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

// With a barrel on its head, a lamp on the barrel, and references to its own parts.
auto make_turret() -> Turret &
{
    Turret *const turret{actor::spawn<Turret>({.name = "Original"}).get()};
    REQUIRE(turret != nullptr);
    Barrel *const barrel{
        turret->add_part<Barrel>("Barrel", {.position = {.x = 0.f, .y = 0.f, .z = 2.f}}, turret->head)};
    REQUIRE(barrel != nullptr);
    barrel->length = 3.f;
    auto *const lamp{turret->add_part<actor::PointLightPart>(
        "Lamp",
        {.position = {.x = 0.f, .y = 0.5f, .z = 0.f}},
        barrel,
        render::PointLight{.color = {.x = 1.f, .y = 0.5f, .z = 0.25f}, .range = 7.f})};
    turret->head->set_local_position({.x = 0.f, .y = 2.f, .z = 0.f});
    Blink *const blink{turret->add_behavior<Blink>()};
    REQUIRE(blink != nullptr);
    blink->period = 0.25f;
    blink->light = lamp;
    turret->behavior<Cooling>()->fans = 4;
    turret->label = "main";
    turret->turn_speed = 45.f;
    turret->aim = Aim::air;
    turret->target = turret;
    turret->lamp = lamp;
    turret->muzzle = barrel->entity();
    turret->bullet = actor::PrefabRef{"Bullet"};
    turret->spare_bullets[1] = actor::PrefabRef{"Shell"};
    turret->covers = {barrel, nullptr, turret->head};
    return *turret;
}

auto turret_of(const actor::ActorRef<actor::Actor> &reference) -> Turret &
{
    Turret *const turret{actor::ActorRef<Turret>{reference.id()}.get()};
    REQUIRE(turret != nullptr);
    return *turret;
}

// Checks for a copy of make_turret()'s that refers to its own parts.
auto check_turret(Turret &turret) -> void
{
    CHECK(turret.label == "main");
    CHECK(turret.turn_speed == 45.f);
    CHECK(turret.aim == Aim::air);
    CHECK(turret.bullet == actor::PrefabRef{"Bullet"});
    CHECK_FALSE(turret.spare_bullets[0].is_set());
    CHECK(turret.spare_bullets[1] == actor::PrefabRef{"Shell"});
    CHECK(turret.target.get() == &turret);

    REQUIRE(turret.parts().size() == 4);
    CHECK(turret.root()->name() == "Base");
    CHECK(turret.root()->class_name() == "actor::MeshPart");
    CHECK(turret.part("Head") == turret.head);
    CHECK(is_at(turret.head->local_position(), {.x = 0.f, .y = 2.f, .z = 0.f}));
    Barrel *const barrel{turret.part<Barrel>("Barrel")};
    REQUIRE(barrel != nullptr);
    CHECK(barrel->parent() == turret.head);
    CHECK(barrel->length == 3.f);
    CHECK(is_at(barrel->local_position(), {.x = 0.f, .y = 0.f, .z = 2.f}));
    auto *const lamp{turret.part<actor::PointLightPart>("Lamp")};
    REQUIRE(lamp != nullptr);
    CHECK(lamp->parent() == barrel);
    CHECK(lamp->light().range == 7.f);
    CHECK(lamp->light().color.y == 0.5f);
    CHECK(turret.lamp.get() == lamp);
    CHECK(turret.muzzle.get_id() == barrel->entity().get_id());
    REQUIRE(turret.covers.size() == 3);
    CHECK(turret.covers[0].get() == barrel);
    CHECK_FALSE(turret.covers[1].is_set());
    CHECK(turret.covers[2].get() == turret.head);

    REQUIRE(turret.behaviors().size() == 2);
    REQUIRE(turret.behavior<Cooling>() != nullptr);
    CHECK(turret.behavior<Cooling>()->fans == 4);
    const Blink *const blink{turret.behavior<Blink>()};
    REQUIRE(blink != nullptr);
    CHECK(blink->period == 0.25f);
    CHECK(blink->light.get() == lamp);
}

auto shared(ActorRecord record) -> std::shared_ptr<const ActorRecord>
{
    return std::make_shared<const ActorRecord>(std::move(record));
}

// The value of a field of a class, taken from an object that has it.
auto value_of(const std::vector<actor::prefab::FieldValue> &fields, const std::string_view name)
    -> actor::prefab::FieldValue
{
    const auto found{std::ranges::find(fields, name, &actor::prefab::FieldValue::name)};
    REQUIRE(found != fields.end());
    return *found;
}

}

TEST_CASE_FIXTURE(NoPrefabs, "a record describes an actor, and makes the same one again")
{
    Turret &original{make_turret()};
    const auto record{shared(actor::prefab::capture(original))};
    CHECK(record->class_name == "test::Turret");
    REQUIRE(record->parts.size() == 4);
    CHECK(record->parts[0].name == "Base");
    CHECK(record->parts[0].parent == u32_invalid_id);
    CHECK(record->parts[1].is_default);
    CHECK(record->parts[2].name == "Barrel");
    CHECK(record->parts[2].parent == 1);
    CHECK_FALSE(record->parts[2].is_default);
    CHECK(record->behaviors.size() == 2);

    const LogWatcher watcher{};
    Turret &copy{turret_of(
        actor::prefab::spawn(record, {.name = "Copy", .transform = {.position = {.x = 5.f, .y = 0.f, .z = 0.f}}}))};
    CHECK(&copy != &original);
    CHECK(copy.name() == "Copy");
    CHECK(is_at(copy.position(), {.x = 5.f, .y = 0.f, .z = 0.f}));
    check_turret(copy);
    check_turret(original);
    CHECK(watcher.count() == 0);

    // A copy of the copy is the same again.
    check_turret(turret_of(actor::prefab::spawn(shared(actor::prefab::capture(copy)))));
}

TEST_CASE_FIXTURE(NoPrefabs, "a plain actor gets the record's root as its root")
{
    actor::Actor *const lamp_post{actor::spawn({.name = "Post"}).get()};
    REQUIRE(lamp_post != nullptr);
    const LogWatcher watcher{};
    const auto plain{actor::prefab::spawn(shared(actor::prefab::capture(*lamp_post)))};
    REQUIRE(plain.get() != nullptr);
    CHECK(plain.get()->parts().size() == 1);

    ActorRecord record{};
    record.class_name = "actor::Actor";
    record.parts = {
        {.name = "Body",
         .class_name = "actor::MeshPart",
         .parent = u32_invalid_id,
         .local = {.position = {.x = 9.f, .y = 9.f, .z = 9.f}}},
        {.name = "Light", .class_name = "actor::PointLightPart", .parent = 0}};
    actor::Actor *const made{
        actor::prefab::spawn(shared(record), {.transform = {.position = {.x = 1.f, .y = 2.f, .z = 3.f}}}).get()};
    REQUIRE(made != nullptr);
    REQUIRE(made->parts().size() == 2);
    CHECK(made->root()->name() == "Body");
    CHECK(made->root()->class_name() == "actor::MeshPart");
    CHECK(is_at(made->position(), {.x = 1.f, .y = 2.f, .z = 3.f}));

    // Even an empty record makes a whole actor.
    record.parts.clear();
    const auto empty{actor::prefab::spawn(shared(record))};
    REQUIRE(empty.get() != nullptr);
    CHECK(empty.get()->root() != nullptr);
    CHECK(watcher.count() == 0);
}

TEST_CASE_FIXTURE(NoPrefabs, "a part that the prefab moved to another parent is moved in the copy")
{
    const Turret &original{make_turret()};
    actor::Part *const barrel{original.part("Barrel")};
    REQUIRE(barrel != nullptr);
    // The head, made by the constructor, now hangs on a part that is newer than itself.
    REQUIRE(barrel->attach_to(*original.root(), transform::KeepWorld::no));
    REQUIRE(original.head->attach_to(*barrel, transform::KeepWorld::no));

    const Turret &copy{turret_of(actor::prefab::spawn(shared(actor::prefab::capture(original))))};
    CHECK(copy.part("Barrel")->parent() == copy.root());
    CHECK(copy.head->parent() == copy.part("Barrel"));
    CHECK(is_at(copy.head->local_position(), {.x = 0.f, .y = 2.f, .z = 0.f}));
}

TEST_CASE_FIXTURE(NoPrefabs, "references to other actors aren't part of a prefab")
{
    Turret &original{make_turret()};
    const Turret &other{make_turret()};
    original.target = &other;
    original.lamp = other.part<actor::PointLightPart>("Lamp");
    original.muzzle = other.root()->entity();

    const Turret &copy{turret_of(actor::prefab::spawn(shared(actor::prefab::capture(original))))};
    CHECK_FALSE(copy.target.is_set());
    CHECK_FALSE(copy.lamp.is_set());
    CHECK_FALSE(copy.muzzle.is_valid());
}

TEST_CASE_FIXTURE(NoPrefabs, "classes, parts and fields that the game lost give warnings and a whole actor")
{
    ActorRecord record{actor::prefab::capture(make_turret())};
    // A part the constructor once made, classes that are gone, and fields that are gone or have another type.
    record.parts.push_back({.name = "Old", .class_name = "actor::Part", .parent = 0, .is_default = true});
    record.parts.push_back({.name = "Strange", .class_name = "NoSuchPart", .parent = 1});
    record.parts.push_back({.name = "Lost", .class_name = "Barrel", .parent = 77});
    record.parts.back().components.push_back({.type_name = "NoSuchComponent", .fields = {}});
    record.behaviors.push_back({.class_name = "NoSuchBehavior", .fields = {}});
    actor::prefab::FieldValue gone{value_of(record.fields, "turn_speed")};
    gone.name = "no_such_field";
    record.fields.push_back(gone);
    actor::prefab::FieldValue retyped{value_of(record.fields, "aim")};
    retyped.name = "turn_speed";
    record.fields.push_back(retyped);
    actor::prefab::FieldValue cut{value_of(record.fields, "turn_speed")};
    cut.bytes.pop_back();
    record.fields.push_back(cut);

    {
        const LogWatcher watcher{};
        Turret &made{turret_of(actor::prefab::spawn(shared(record), {.name = "Made"}))};
        CHECK(watcher.mentions("Old"));
        CHECK(watcher.mentions("NoSuchPart"));
        CHECK(watcher.mentions("NoSuchBehavior"));
        CHECK(watcher.mentions("NoSuchComponent"));
        CHECK(watcher.mentions("no_such_field"));
        CHECK(watcher.mentions("turn_speed"));
        CHECK(made.turn_speed == 45.f);
        CHECK(made.behaviors().size() == 2);
        REQUIRE(made.part("Old") != nullptr);
        CHECK_FALSE(made.part("Old")->is_default());
        REQUIRE(made.part("Strange") != nullptr);
        CHECK(made.part("Strange")->class_name() == "actor::Part");
        CHECK(made.part("Strange")->parent() == made.head);
        REQUIRE(made.part("Lost") != nullptr);
        CHECK(made.part("Lost")->parent() == made.root());
    }
    {
        // A part class that has no place for its fields any more keeps its components.
        const auto lamp{std::ranges::find(record.parts, "Lamp", &actor::prefab::PartRecord::name)};
        REQUIRE(lamp != record.parts.end());
        lamp->class_name = "NoSuchLight";
        record.class_name = "NoSuchActor";
        const LogWatcher watcher{};
        const auto made{actor::prefab::spawn(shared(record), {.name = "Made"})};
        REQUIRE(made.get() != nullptr);
        CHECK(watcher.mentions("NoSuchActor"));
        CHECK(made.get()->class_name() == "actor::Actor");
        CHECK(made.get()->parts().size() == record.parts.size());
        CHECK(made.get()->root()->name() == "Base");
        CHECK(made.get()->root()->class_name() == "actor::MeshPart");
        const auto *const light{made.get()->part("Lamp")->get<render::PointLight>()};
        REQUIRE(light != nullptr);
        CHECK(light->range == 7.f);
    }
}

TEST_CASE_FIXTURE(NoPrefabs, "an array that got another length or element type keeps the class's values")
{
    const ActorRecord record{actor::prefab::capture(make_turret())};
    const actor::prefab::FieldValue spares{value_of(record.fields, "spare_bullets")};
    REQUIRE(spares.count == 2);
    actor::prefab::FieldValue longer{spares};
    longer.count = 3;
    longer.bytes.insert(longer.bytes.end(), spares.bytes.begin(), spares.bytes.begin() + sizeof(u64));
    actor::prefab::FieldValue retyped{spares};
    retyped.element_type = reflect::FieldType::u64;
    for (const actor::prefab::FieldValue &value : {longer, retyped})
    {
        const LogWatcher watcher{};
        const Turret &made{turret_of(
            actor::prefab::spawn(
                shared({.class_name = "test::Turret", .fields = {value}, .parts = {}, .behaviors = {}})))};
        CHECK(watcher.mentions("spare_bullets"));
        CHECK_FALSE(made.spare_bullets[1].is_set());
    }
}

TEST_CASE_FIXTURE(NoPrefabs, "a class whose constructor made a part of another class keeps its own part")
{
    ActorRecord record{actor::prefab::capture(make_turret())};
    record.parts[1].class_name = "Barrel";
    const LogWatcher watcher{};
    const Turret &made{turret_of(actor::prefab::spawn(shared(record)))};
    CHECK(watcher.mentions("Head"));
    CHECK(made.part("Head") == made.head);
    CHECK(made.head->class_name() == "actor::Part");
    CHECK(is_at(made.head->local_position(), {.x = 0.f, .y = 2.f, .z = 0.f}));
}

TEST_CASE_FIXTURE(NoPrefabs, "prefabs are found and spawned by name")
{
    actor::prefab::add("Tower", actor::prefab::capture(make_turret()));
    actor::prefab::add("Gate", actor::prefab::capture(*actor::spawn({.name = "Gate"}).get()));
    actor::destroy_all();

    const actor::prefab::Prefab *const tower{actor::prefab::find(actor::PrefabRef{"Tower"})};
    REQUIRE(tower != nullptr);
    CHECK(tower->name == "Tower");
    CHECK(actor::prefab::find(actor::PrefabRef{"Missing"}) == nullptr);
    CHECK(actor::prefab::find(actor::PrefabRef{}) == nullptr);
    const std::vector<const actor::prefab::Prefab *> all{actor::prefab::all()};
    REQUIRE(all.size() == 2);
    CHECK(all[0]->name == "Gate");
    CHECK(all[1] == tower);

    Turret &unnamed{turret_of(actor::spawn_prefab(actor::PrefabRef{"Tower"}))};
    CHECK(unnamed.name() == "Tower");
    check_turret(unnamed);
    CHECK(turret_of(actor::spawn_prefab(actor::PrefabRef{"Tower"}, {.name = "North"})).name() == "North");

    // Replacing it changes what is spawned from now on.
    unnamed.turn_speed = 5.f;
    actor::prefab::add("Tower", actor::prefab::capture(unnamed));
    CHECK(actor::prefab::all().size() == 2);
    CHECK(turret_of(actor::spawn_prefab(actor::PrefabRef{"Tower"})).turn_speed == 5.f);

    actor::prefab::remove("Tower");
    const LogWatcher watcher{};
    CHECK_FALSE(actor::spawn_prefab(actor::PrefabRef{"Tower"}).is_set());
    CHECK(watcher.count() == 1);
}

TEST_CASE("a prefab reference knows whether it is set, and is a field type of its own")
{
    CHECK_FALSE(actor::PrefabRef{}.is_set());
    CHECK_FALSE(actor::PrefabRef{""}.is_set());
    CHECK(actor::PrefabRef{"Tower"}.is_set());
    CHECK(actor::PrefabRef{"Tower"} == actor::PrefabRef{reflect::name_hash("Tower")});
    CHECK(actor::PrefabRef{"Tower"} != actor::PrefabRef{"Gate"});

    const reflect::TypeInfo *const type{reflect::find_type("test::Turret")};
    REQUIRE(type != nullptr);
    const reflect::FieldInfo *const bullet{reflect::find_field(*type, "bullet")};
    REQUIRE(bullet != nullptr);
    CHECK(bullet->type == reflect::FieldType::prefab_ref);
    CHECK(bullet->element_size == sizeof(u64));
    const reflect::FieldInfo *const spare{reflect::find_field(*type, "spare_bullets")};
    REQUIRE(spare != nullptr);
    CHECK(spare->element_type == reflect::FieldType::prefab_ref);
}

TEST_CASE_FIXTURE(NoPrefabs, "inside a frame a prefab is spawned at the next sync point, whole before it begins play")
{
    actor::prefab::add("Tower", actor::prefab::capture(make_turret()));
    actor::destroy_all();

    actor::ActorRef<actor::Actor> spawned;
    actor::ActorRef<actor::Actor> destroyed;
    frame::run(
        1.f / 60.f,
        [&]
        {
            spawned = actor::spawn_prefab(actor::PrefabRef{"Tower"});
            destroyed = actor::spawn_prefab(actor::PrefabRef{"Tower"});
            actor::destroy(destroyed.id());
            // The spawns that wait still have it.
            actor::prefab::remove("Tower");
        });
    CHECK(spawned.is_set());
    CHECK(spawned.get() == nullptr);

    run_frame();
    Turret &turret{turret_of(spawned)};
    CHECK(turret.name() == "Tower");
    check_turret(turret);
    CHECK(turret.speed_at_begin == 45.f);
    CHECK(turret.parts_at_begin == 4);
    CHECK(turret.behavior<Blink>()->is_playing());
    CHECK(destroyed.get() == nullptr);
    CHECK(actor::actor_count() == 1);
}

TEST_CASE_FIXTURE(NoPrefabs, "overrides go on top of the prefab, to behaviors by class and order")
{
    Turret &original{make_turret()};
    original.add_behavior<Blink>()->period = 0.75f;
    const auto record{shared(actor::prefab::capture(original))};

    Turret &changed{make_turret()};
    changed.turn_speed = 10.f;
    changed.target = nullptr;
    changed.behavior<Blink>()->period = 2.f;
    changed.behavior<Cooling>()->fans = 9;
    const ActorRecord other{actor::prefab::capture(changed)};
    const auto &cooling{other.behaviors[0]};
    const auto &blink{other.behaviors[1]};
    REQUIRE(blink.class_name == "Blink");

    // For the second Blink only; the behaviors come in another order than the actor's, and one has no counterpart.
    actor::prefab::Overrides overrides{};
    overrides.fields = {value_of(other.fields, "turn_speed"), value_of(other.fields, "target")};
    overrides.behaviors = {
        {.class_name = "Blink", .fields = {}},
        {.class_name = "Blink", .fields = {value_of(blink.fields, "period")}},
        {.class_name = "Blink", .fields = {value_of(blink.fields, "period")}},
        {.class_name = "Cooling", .fields = {value_of(cooling.fields, "fans")}}};

    const LogWatcher watcher{};
    const Turret &instance{turret_of(actor::prefab::spawn(record, {.name = "Instance"}, overrides))};
    CHECK(instance.turn_speed == 10.f);
    CHECK_FALSE(instance.target.is_set());
    CHECK(instance.label == "main");
    CHECK(instance.lamp.get() == instance.part("Lamp"));
    CHECK(instance.behavior<Cooling>()->fans == 9);
    std::vector<f32> periods;
    for (actor::Behavior *const behavior : instance.behaviors())
    {
        if (behavior->is_a(actor::detail::class_identity<Blink>()))
        {
            periods.push_back(static_cast<Blink *>(behavior)->period);
        }
    }
    CHECK(periods == std::vector<f32>{0.25f, 2.f});
    CHECK(instance.behaviors().size() == 3);
    CHECK(watcher.count() == 1);
    CHECK(watcher.mentions("Blink"));

    // The next one has none of it.
    CHECK(turret_of(actor::prefab::spawn(record)).turn_speed == 45.f);
}

TEST_CASE_FIXTURE(NoPrefabs, "an actor may destroy itself while its prefab is still being built")
{
    ActorRecord record{actor::prefab::capture(make_turret())};
    actor::destroy_all();
    record.behaviors.insert(record.behaviors.begin(), {.class_name = "SelfDestruct", .fields = {}});
    should_self_destruct = true;
    const auto spawned{actor::prefab::spawn(shared(record))};
    should_self_destruct = false;
    CHECK(spawned.get() == nullptr);
    CHECK(actor::actor_count() == 0);
}

TEST_SUITE_END();
