// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Actors/References.h"
#include "Common/CommonDefinitions.h"
#include "Components/Entity.h"
#include "Core/Log.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/Reflection.h"
#include "EngineAPI/RenderComponents.h"
#include "EngineAPI/RenderParts.h"

#include <doctest.h>

#include <array>
#include <ostream> // doctest prints string views with it (MSVC)
#include <vector>

#include "ActorReflectionTests.generated.h"

import primal.frame;

using namespace primal;

TEST_SUITE_BEGIN("actor reflection");

// Not in the unnamed namespace: a class there has no identity that holds across libraries.
namespace actor_reflection_test
{

PRIMAL_PART()
class Lantern : public actor::PointLightPart
{
    PRIMAL_GENERATED_BODY()
  public:
    using PointLightPart::PointLightPart;
    PRIMAL_PROPERTY(.min = 0.f)
    f32 flicker{0.5f};
};

PRIMAL_ACTOR()
class Guard : public actor::Actor
{
    PRIMAL_GENERATED_BODY()
  public:
    explicit Guard(const actor::ActorInit &init)
        : Actor{init}
        , lantern{add_part<Lantern>("Lantern")}
    {
    }

    PRIMAL_PROPERTY(.min = 0.f, .tooltip = "Meters per second")
    f32 speed{2.f};
    PRIMAL_PROPERTY()
    actor::ActorRef<Guard> partner;
    PRIMAL_PROPERTY()
    actor::PartRef<actor::PointLightPart> light;
    PRIMAL_PROPERTY()
    std::vector<actor::ActorRef<actor::Actor>> friends;
    PRIMAL_PROPERTY()
    std::array<actor::PartRef<actor::Part>, 2> hands{};

    Lantern *lantern;
};

// Between a marked class and its marked base, and of no interest to files.
class Trained : public Guard
{
    PRIMAL_ACTOR_CLASS(Trained, Guard)
  public:
    using Guard::Guard;
};

class Named
{
  public:
    Named() = default;
    virtual ~Named() = default;
    DISABLE_COPY_AND_MOVE(Named);
    u32 number{7};
};

PRIMAL_ACTOR(.name = "EliteGuard")
class Elite : public Trained, public Named
{
    PRIMAL_GENERATED_BODY()
  public:
    using Trained::Trained;
    PRIMAL_PROPERTY()
    u32 rank{1};
};

PRIMAL_BEHAVIOR()
class Patrol : public actor::Behavior
{
    PRIMAL_GENERATED_BODY()
  public:
    using Behavior::Behavior;
    PRIMAL_PROPERTY()
    u32 waypoints{4};
};

PRIMAL_ACTOR()
class Foreman : public actor::Actor
{
    PRIMAL_GENERATED_BODY()
  public:
    using Actor::Actor;

    auto update(f32) -> void override
    {
        if (made.is_set())
        {
            return;
        }
        made = actor::spawn_by_name("Guard", {.name = "Made"});
        was_made_at_once = made.get() != nullptr;
        queue_add_part_by_type(*reflect::find_type("actor::MeshPart"), "Body");
        queue_add_behavior_by_type(*reflect::find_type("Patrol"));
        was_made_at_once = was_made_at_once || parts().size() != 1 || !behaviors().empty();
    }

    actor::ActorRef<actor::Actor> made;
    bool was_made_at_once{false};
};

PRIMAL_ACTOR()
class Configured : public actor::Actor
{
    PRIMAL_GENERATED_BODY()
  public:
    Configured(const actor::ActorInit &init, const u32 level)
        : Actor{init}
        , _level{level}
    {
    }
    [[nodiscard]] auto level() const -> u32
    {
        return _level;
    }

  private:
    u32 _level;
};

}

namespace
{

using namespace actor_reflection_test;

// Actors are global: a test starts and ends without any.
class NoActors
{
  public:
    NoActors()
    {
        actor::destroy_all();
    }
    ~NoActors()
    {
        actor::destroy_all();
        log::flush();
        log::enable_console(true);
    }
    DISABLE_COPY_AND_MOVE(NoActors);
};

auto type_named(const char *const name) -> const reflect::TypeInfo &
{
    const reflect::TypeInfo *const type{reflect::find_type(name)};
    REQUIRE_MESSAGE(type != nullptr, name);
    return *type;
}

auto field_named(const reflect::TypeInfo &type, const char *const name) -> const reflect::FieldInfo &
{
    const reflect::FieldInfo *const field{reflect::find_field(type, name)};
    REQUIRE_MESSAGE(field != nullptr, name);
    return *field;
}

auto run_frame() -> void
{
    frame::run(1.f / 60.f, [] {});
}

}

TEST_CASE("actor, part and behavior classes register with their kind and fields")
{
    const reflect::TypeInfo &guard{type_named("Guard")};
    CHECK(guard.kind == reflect::TypeKind::actor);
    CHECK(guard.spawn_actor != nullptr);
    CHECK(guard.add_part == nullptr);
    CHECK(guard.add_behavior == nullptr);
    CHECK(guard.class_identity == actor::detail::class_identity<Guard>());
    CHECK(guard.fields.size() == 5);
    const reflect::FieldInfo &speed{field_named(guard, "speed")};
    CHECK(speed.type == reflect::FieldType::f32);
    CHECK(speed.meta.min == 0.f);
    const reflect::FieldInfo &partner{field_named(guard, "partner")};
    CHECK(partner.type == reflect::FieldType::actor_ref);
    CHECK(partner.referenced_class == actor::detail::class_identity<Guard>());
    const reflect::FieldInfo &light{field_named(guard, "light")};
    CHECK(light.type == reflect::FieldType::part_ref);
    CHECK(light.referenced_class == actor::detail::class_identity<actor::PointLightPart>());
    const reflect::FieldInfo &friends{field_named(guard, "friends")};
    CHECK(friends.type == reflect::FieldType::list);
    CHECK(friends.element_type == reflect::FieldType::actor_ref);
    CHECK(friends.referenced_class == actor::detail::class_identity<actor::Actor>());
    const reflect::FieldInfo &hands{field_named(guard, "hands")};
    CHECK(hands.type == reflect::FieldType::array);
    CHECK(hands.element_type == reflect::FieldType::part_ref);
    CHECK(hands.count == 2);

    CHECK(type_named("Lantern").kind == reflect::TypeKind::part);
    CHECK(type_named("Lantern").add_part != nullptr);
    CHECK(type_named("Patrol").kind == reflect::TypeKind::behavior);
    CHECK(type_named("Patrol").add_behavior != nullptr);
    CHECK(type_named("Configured").spawn_actor == nullptr);
    CHECK(reflect::find_type("Trained") == nullptr);
}

TEST_CASE("the engine's own classes are registered")
{
    CHECK(type_named("actor::Actor").spawn_actor != nullptr);
    CHECK(type_named("actor::Part").add_part != nullptr);
    for (const char *const name :
         {"actor::MeshPart",
          "actor::DirectionalLightPart",
          "actor::PointLightPart",
          "actor::SpotLightPart",
          "actor::AmbientLightPart",
          "actor::CameraPart"})
    {
        const reflect::TypeInfo &type{type_named(name)};
        CHECK(type.kind == reflect::TypeKind::part);
        CHECK(type.add_part != nullptr);
        CHECK(reflect::base_of(type) == &type_named("actor::Part")); // the templates between them aren't registered
    }
}

TEST_CASE_FIXTURE(NoActors, "a class has the fields of its base classes")
{
    const reflect::TypeInfo &elite{type_named("EliteGuard")};
    const reflect::TypeInfo &guard{type_named("Guard")};
    CHECK(elite.fields.size() == 1);
    CHECK(reflect::base_of(elite) == &guard);
    CHECK(reflect::base_of(guard) == &type_named("actor::Actor"));
    CHECK(reflect::base_of(type_named("actor::Actor")) == nullptr);
    CHECK(reflect::base_of(type_named("Patrol")) == nullptr);
    CHECK(reflect::base_of(type_named("render::Camera")) == nullptr);
    CHECK(reflect::base_of(type_named("Lantern")) == &type_named("actor::PointLightPart"));

    const reflect::FieldInfo &speed{field_named(elite, "speed")};
    CHECK(&speed == &field_named(guard, "speed"));
    CHECK(reflect::find_field(guard, "rank") == nullptr);

    actor::Actor *const made{actor::spawn_by_type(elite).get()};
    REQUIRE(made != nullptr);
    auto *const object{static_cast<Elite *>(made)};
    CHECK(speed.address(made) == &object->speed);
    CHECK(field_named(elite, "rank").address(made) == &object->rank);
    CHECK(object->number == 7);

    actor::Part *const lantern{object->lantern};
    CHECK(field_named(type_named("Lantern"), "flicker").address(lantern) == &object->lantern->flicker);
}

TEST_CASE_FIXTURE(NoActors, "classes are made by name and know their names")
{
    const actor::ActorRef<actor::Actor> made{
        actor::spawn_by_name("EliteGuard", {.name = "E", .transform = {.position = {.x = 3.f}}})};
    actor::Actor *const elite{made.get()};
    REQUIRE(elite != nullptr);
    CHECK(elite->name() == "E");
    CHECK(elite->position().x == 3.f);
    CHECK(elite->class_name() == "EliteGuard");
    CHECK(actor::ActorRef<Guard>{made.id()}.get() == elite);
    CHECK(actor::ActorRef<Trained>{made.id()}.get() == elite);
    CHECK(actor::ActorRef<Configured>{made.id()}.get() == nullptr);
    CHECK(actor::find_actors<Guard>().size() == 1);
    CHECK(elite->parts().front()->class_name() == "Lantern");
    CHECK(elite->parts().front()->has<render::PointLight>());

    actor::Part *const mesh{elite->add_part_by_type(type_named("actor::MeshPart"), "Body", {.position = {.y = 2.f}})};
    REQUIRE(mesh != nullptr);
    CHECK(mesh->class_name() == "actor::MeshPart");
    CHECK(elite->part<actor::MeshPart>("Body") == mesh);
    CHECK(mesh->has<render::MeshRenderer>());
    CHECK(mesh->local_position().y == 2.f);
    const actor::Part *const eye{elite->add_part_by_type(type_named("actor::CameraPart"), "Eye", {}, mesh)};
    REQUIRE(eye != nullptr);
    CHECK(eye->parent() == mesh);

    actor::Behavior *const patrol{elite->add_behavior_by_type(type_named("Patrol"))};
    REQUIRE(patrol != nullptr);
    CHECK(patrol->class_name() == "Patrol");
    CHECK(elite->behavior<Patrol>() == patrol);
    CHECK(*static_cast<const u32 *>(field_named(type_named("Patrol"), "waypoints").address(patrol)) == 4);

    const actor::Actor *const plain{actor::spawn_by_name("actor::Actor", {.name = "Plain"}).get()};
    REQUIRE(plain != nullptr);
    CHECK(plain->class_name() == "actor::Actor");
    CHECK(plain->root()->class_name() == "actor::Part");
}

TEST_CASE_FIXTURE(NoActors, "unknown names and wrong kinds are refused")
{
    actor::Actor *const plain{actor::spawn({.name = "Plain"}).get()};
    REQUIRE(plain != nullptr);
    log::flush();
    log::enable_console(false);
    CHECK_FALSE(actor::spawn_by_name("NoSuchActor").is_set());
    CHECK_FALSE(actor::spawn_by_name("Lantern").is_set());
    CHECK_FALSE(actor::spawn_by_name("Configured").is_set());
    CHECK_FALSE(actor::spawn_by_name("render::Camera").is_set());
    CHECK(plain->add_part_by_type(type_named("Guard"), "Wrong") == nullptr);
    CHECK(plain->add_part_by_type(type_named("actor::MeshPart"), "Root") == nullptr); // the name is taken
    CHECK(plain->add_behavior_by_type(type_named("actor::MeshPart")) == nullptr);
    CHECK(actor::actor_count() == 1);
    CHECK(plain->parts().size() == 1);
    CHECK(plain->behaviors().empty());
}

TEST_CASE_FIXTURE(NoActors, "inside a frame, making by name waits for the next sync point")
{
    Foreman *const foreman{actor::spawn<Foreman>({.name = "Foreman"}).get()};
    REQUIRE(foreman != nullptr);
    run_frame();
    REQUIRE(foreman->made.is_set());
    CHECK_FALSE(foreman->was_made_at_once);
    run_frame();
    REQUIRE(foreman->made.get() != nullptr);
    CHECK(foreman->made.get()->class_name() == "Guard");
    CHECK(foreman->part<actor::MeshPart>("Body") != nullptr);
    CHECK(foreman->behavior<Patrol>() != nullptr);
}

TEST_CASE_FIXTURE(NoActors, "references are read and written as entities")
{
    Guard *const first{actor::spawn<Guard>({.name = "First"}).get()};
    Guard *const second{actor::spawn<Guard>({.name = "Second"}).get()};
    actor::Actor *const plain{actor::spawn({.name = "Plain"}).get()};
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    REQUIRE(plain != nullptr);
    actor::Part *const extra{second->add_part("Extra")};
    REQUIRE(extra != nullptr);
    const reflect::TypeInfo &type{type_named("Guard")};
    const reflect::FieldInfo &partner{field_named(type, "partner")};
    const reflect::FieldInfo &light{field_named(type, "light")};
    const auto entity_of = [](const actor::Part *const part) { return part->entity().get_id(); };
    const game_entity::EntityId none{id::invalid_id};

    CHECK(actor::reference_entity(partner, &first->partner) == none);
    first->partner = second;
    first->light = second->lantern;
    CHECK(actor::reference_entity(partner, &first->partner) == entity_of(second->root()));
    CHECK(actor::reference_entity(light, &first->light) == entity_of(second->lantern));

    // Any entity of an actor names it.
    CHECK(actor::set_reference(partner, &second->partner, entity_of(extra)).has_value());
    CHECK(second->partner.get() == second);
    CHECK(actor::set_reference(light, &second->light, entity_of(first->lantern)).has_value());
    CHECK(second->light.get() == first->lantern);

    // Refused, and nothing changes.
    const auto wrong_actor{actor::set_reference(partner, &second->partner, entity_of(plain->root()))};
    REQUIRE_FALSE(wrong_actor.has_value());
    CHECK(wrong_actor.error() == actor::ReferenceError::wrong_class);
    CHECK(second->partner.get() == second);
    const auto wrong_part{actor::set_reference(light, &second->light, entity_of(extra))};
    REQUIRE_FALSE(wrong_part.has_value());
    CHECK(wrong_part.error() == actor::ReferenceError::wrong_class);
    CHECK(second->light.get() == first->lantern);
    const auto not_a_reference{
        actor::set_reference(field_named(type, "speed"), &second->speed, entity_of(second->root()))};
    REQUIRE_FALSE(not_a_reference.has_value());
    CHECK(not_a_reference.error() == actor::ReferenceError::not_a_reference);
    CHECK(second->speed == 2.f);

    // Elements of lists and arrays.
    const reflect::FieldInfo &friends{field_named(type, "friends")};
    friends.list->resize(friends.address(static_cast<actor::Actor *>(first)), 1);
    CHECK(actor::set_reference(friends, first->friends.data(), entity_of(plain->root())).has_value());
    CHECK(first->friends[0].get() == plain);
    CHECK(actor::set_reference(field_named(type, "hands"), &first->hands[1], entity_of(extra)).has_value());
    CHECK(first->hands[1].get() == extra);

    CHECK(actor::set_reference(partner, &second->partner, none).has_value());
    CHECK_FALSE(second->partner.is_set());

    // To something that is gone.
    const game_entity::EntityId gone{entity_of(second->root())};
    second->destroy();
    CHECK(actor::reference_entity(partner, &first->partner) == none);
    CHECK(actor::reference_entity(light, &first->light) == none);
    const auto no_object{actor::set_reference(partner, &first->partner, gone)};
    REQUIRE_FALSE(no_object.has_value());
    CHECK(no_object.error() == actor::ReferenceError::no_object);
}

TEST_SUITE_END();
