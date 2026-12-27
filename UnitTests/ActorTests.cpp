// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Actors/ActorSystem.h"
#include "Common/CommonDefinitions.h"
#include "Components/Entity.h"
#include "Components/Transform.h"
#include "Core/Log.h"
#include "EngineAPI/Actor.h"

#include <doctest.h>

#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <ostream> // doctest prints string views with it (MSVC)
#include <string>
#include <thread>
#include <utility>
#include <vector>

import primal.frame;

using namespace primal;

TEST_SUITE_BEGIN("actors");

namespace
{

std::vector<std::string> events;

// Actors are global: a test starts and ends without any, also when it fails halfway.
class NoActors
{
  public:
    NoActors()
    {
        clean();
    }
    ~NoActors()
    {
        clean();
    }
    DISABLE_COPY_AND_MOVE(NoActors);

  private:
    static auto clean() -> void
    {
        actor::destroy_all();
        events.clear();
    }
};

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

auto run_frame() -> void
{
    frame::run(1.f / 60.f, [] {});
}

auto are_near(const math::v3 a, const math::v3 b) -> bool
{
    return std::abs(a.x - b.x) < 1e-4f && std::abs(a.y - b.y) < 1e-4f && std::abs(a.z - b.z) < 1e-4f;
}

// Records its lifetime and ticks; `label` tells the instances apart.
class Recorder : public actor::Behavior
{
    PRIMAL_ACTOR_CLASS(Recorder, actor::Behavior)
  public:
    Recorder(const actor::BehaviorInit &init, std::string label)
        : Behavior{init}
        , _label{std::move(label)}
    {
    }
    auto begin_play() -> void override
    {
        events.push_back(_label + ".begin");
    }
    auto update(f32) -> void override
    {
        events.push_back(_label + ".update");
    }
    auto late_update(f32) -> void override
    {
        events.push_back(_label + ".late");
    }
    auto end_play() -> void override
    {
        events.push_back(_label + ".end");
    }

  private:
    std::string _label;
};

// A behavior that never ticks.
class Quiet : public actor::Behavior
{
    PRIMAL_ACTOR_CLASS(Quiet, actor::Behavior)
  public:
    using Behavior::Behavior;
};

class Light : public actor::Part
{
    PRIMAL_ACTOR_CLASS(Light, actor::Part)
  public:
    using Part::Part;
};

class FlickeringLight : public Light
{
    PRIMAL_ACTOR_CLASS(FlickeringLight, Light)
  public:
    using Light::Light;
};

// An actor with default parts (a base, a head on it, a light on the head) that records its lifetime.
class Turret : public actor::Actor
{
    PRIMAL_ACTOR_CLASS(Turret, actor::Actor)
  public:
    explicit Turret(const actor::ActorInit &init)
        : Actor{init}
    {
        add_part("Base");
        head = add_part("Head", {.position = {.y = 2.f}});
        add_part<FlickeringLight>("Flash", {}, head);
        events.push_back(std::string{name()} + ".construct");
    }
    auto begin_play() -> void override
    {
        events.push_back(std::string{name()} + ".begin");
    }
    auto update(f32) -> void override
    {
        events.push_back(std::string{name()} + ".update");
        if (spawn_in_update)
        {
            spawned = actor::spawn<Turret>({.name = "Spawned"});
            spawn_in_update = false;
        }
    }
    auto end_play() -> void override
    {
        events.push_back(std::string{name()} + ".end");
    }

    actor::Part *head{nullptr};
    bool spawn_in_update{false};
    actor::ActorRef<Turret> spawned;
};

// A plain actor class that overrides nothing it would be ticked for.
class Prop : public actor::Actor
{
    PRIMAL_ACTOR_CLASS(Prop, actor::Actor)
  public:
    using Actor::Actor;
};

auto parent_entity(const actor::Part &part) -> game_entity::EntityId
{
    return transform::parent_of(part.entity().get_id());
}

}

TEST_CASE_FIXTURE(NoActors, "an actor's parts are entities, attached like its part tree, each with ActorOwner")
{
    const actor::ActorRef<Turret> ref{actor::spawn<Turret>({.name = "T", .transform = {.position = {.x = 1.f}}})};
    Turret *const turret{ref.get()};
    REQUIRE(turret != nullptr);
    REQUIRE(turret->parts().size() == 3);

    actor::Part *const base{turret->root()};
    REQUIRE(base != nullptr);
    CHECK(base->name() == "Base");
    CHECK(base->is_root());
    CHECK_FALSE(id::is_valid(parent_entity(*base)));
    CHECK(parent_entity(*turret->head) == base->entity().get_id());
    actor::Part *const flash{turret->part("Flash")};
    REQUIRE(flash != nullptr);
    CHECK(flash->parent() == turret->head);
    CHECK(parent_entity(*flash) == turret->head->entity().get_id());

    for (const actor::Part *const part : turret->parts())
    {
        const actor::ActorOwner *const owner{part->get<actor::ActorOwner>()};
        REQUIRE(owner != nullptr);
        CHECK(owner->actor == turret->id());
        CHECK(actor::owner_of(part->entity().get_id()) == turret);
        CHECK(part->has<transform::Position>());
    }

    // The actor's transform is its root's; parts follow it.
    transform::update_matrices();
    CHECK(are_near(turret->position(), {.x = 1.f, .y = 0.f, .z = 0.f}));
    CHECK(are_near(turret->head->position(), {.x = 1.f, .y = 2.f, .z = 0.f}));
    turret->set_position({.x = 5.f, .y = 0.f, .z = 0.f});
    transform::update_matrices();
    CHECK(are_near(turret->head->position(), {.x = 5.f, .y = 2.f, .z = 0.f}));
    CHECK(are_near(turret->head->local_position(), {.x = 0.f, .y = 2.f, .z = 0.f}));

    actor::destroy_all();
    CHECK(ref.get() == nullptr);
    events.clear();
}

TEST_CASE_FIXTURE(NoActors, "an actor without parts gets a root, and part names are unique")
{
    actor::Actor *const a{actor::spawn({.name = "Plain"}).get()};
    REQUIRE(a != nullptr);
    REQUIRE(a->root() != nullptr);
    CHECK(a->root()->name() == "Root");

    const QuietLog quiet_log{}; // the errors are expected
    CHECK(a->add_part("Root") == nullptr);
    CHECK(a->add_part("") == nullptr);
    CHECK(a->parts().size() == 1);
}

TEST_CASE_FIXTURE(NoActors, "parts are found by name and class")
{
    Turret *const turret{actor::spawn<Turret>({.name = "T"}).get()};
    REQUIRE(turret != nullptr);
    CHECK(turret->part<Light>("Flash") != nullptr);
    CHECK(turret->part<FlickeringLight>("Flash") != nullptr);
    CHECK(turret->part<actor::Part>("Head") == turret->head);
    const QuietLog quiet_log{};
    CHECK(turret->part<Light>("Head") == nullptr);    // not a Light
    CHECK(turret->part<Light>("Nothing") == nullptr); // no such part
    CHECK(turret->parts_of<Light>().size() == 1);
    CHECK(turret->parts_of<actor::Part>().size() == 3);
    CHECK(turret->part_of(turret->head->entity().get_id()) == turret->head);

    // PartRef: by entity, from anywhere.
    const actor::PartRef<Light> flash{turret->part<Light>("Flash")};
    CHECK(flash.get() == turret->part("Flash"));
    actor::destroy_all();
    CHECK(flash.get() == nullptr);
    events.clear();
}

TEST_CASE_FIXTURE(NoActors, "a part attaches within its actor; the root and cycles are refused")
{
    Turret *const turret{actor::spawn<Turret>({.name = "T"}).get()};
    Turret *const other{actor::spawn<Turret>({.name = "O"}).get()};
    REQUIRE(turret != nullptr);
    REQUIRE(other != nullptr);
    actor::Part *const base{turret->root()};
    actor::Part *const flash{turret->part("Flash")};
    REQUIRE(base != nullptr);
    REQUIRE(flash != nullptr);
    transform::update_matrices();
    const math::v3 flash_world{flash->position()};

    // Moved under the root, keeping its place in the world.
    REQUIRE(flash->attach_to(*base));
    CHECK(flash->parent() == base);
    CHECK(parent_entity(*flash) == base->entity().get_id());
    CHECK(turret->head->children().empty());
    transform::update_matrices();
    CHECK(are_near(flash->position(), flash_world));

    const QuietLog quiet_log{};
    CHECK_FALSE(flash->attach_to(*other->root())); // another actor's part
    CHECK_FALSE(base->attach_to(*turret->head));   // the root
    REQUIRE(turret->head->attach_to(*flash));
    CHECK_FALSE(flash->attach_to(*turret->head)); // its own descendant
}

TEST_CASE_FIXTURE(NoActors, "an actor attached to another stays an actor and is detached when the other goes")
{
    Turret *const hand{actor::spawn<Turret>({.name = "Hand", .transform = {.position = {.z = 10.f}}}).get()};
    actor::Actor *const sword{actor::spawn({.name = "Sword", .transform = {.position = {.x = 1.f}}}).get()};
    REQUIRE(hand != nullptr);
    REQUIRE(sword != nullptr);
    transform::update_matrices();

    REQUIRE(sword->attach_to(*hand->head, transform::KeepWorld::no));
    CHECK(sword->attached_to() == hand->head);
    CHECK(actor::owner_of(sword->root()->entity().get_id()) == sword);
    transform::update_matrices();
    CHECK(are_near(sword->position(), {.x = 1.f, .y = 2.f, .z = 10.f}));

    // No cycles: the hand can't be attached to the sword, which hangs from it.
    const QuietLog quiet_log{};
    CHECK_FALSE(hand->attach_to(*sword->root()));
    CHECK_FALSE(sword->attach_to(*sword->root()));

    // A plain entity on the hand goes with it.
    transform::InitInfo info{};
    const game_entity::Entity plain{
        game_entity::create({.transform = &info, .parent = hand->root()->entity().get_id()})};

    const actor::ActorRef<actor::Actor> sword_ref{sword};
    hand->destroy();
    REQUIRE(sword_ref.get() == sword);
    CHECK(sword->attached_to() == nullptr);
    CHECK_FALSE(id::is_valid(parent_entity(*sword->root())));
    transform::update_matrices();
    CHECK(are_near(sword->position(), {.x = 1.f, .y = 2.f, .z = 10.f})); // kept its place in the world
    CHECK_FALSE(game_entity::is_alive(plain.get_id()));

    // Detaching on request.
    Turret *const other{actor::spawn<Turret>({.name = "Other"}).get()};
    REQUIRE(other != nullptr);
    REQUIRE(sword->attach_to(*other->root()));
    sword->detach();
    CHECK(sword->attached_to() == nullptr);
}

TEST_CASE_FIXTURE(NoActors, "removing a plain entity detaches an actor attached to it")
{
    transform::InitInfo info{};
    const game_entity::Entity plain{game_entity::create({.transform = &info})};
    actor::Actor *const a{actor::spawn({.name = "OnPlain"}).get()};
    REQUIRE(a != nullptr);
    REQUIRE(game_entity::set_parent(a->root()->entity().get_id(), plain.get_id()));
    game_entity::remove(plain.get_id());
    REQUIRE(actor::actor_count() == 1);
    CHECK(game_entity::is_alive(a->root()->entity().get_id()));
    CHECK_FALSE(id::is_valid(parent_entity(*a->root())));
}

TEST_CASE_FIXTURE(NoActors, "remove_part removes a part with the parts on it, and detaches actors on it")
{
    Turret *const turret{actor::spawn<Turret>({.name = "T"}).get()};
    actor::Actor *const rider{actor::spawn({.name = "Rider"}).get()};
    REQUIRE(turret != nullptr);
    REQUIRE(rider != nullptr);
    actor::Part *const flash{turret->part("Flash")};
    REQUIRE(flash != nullptr);
    const game_entity::EntityId head_entity{turret->head->entity().get_id()};
    const game_entity::EntityId flash_entity{flash->entity().get_id()};
    REQUIRE(rider->attach_to(*flash));

    turret->remove_part(*turret->head);
    CHECK(turret->parts().size() == 1);
    CHECK(turret->root()->children().empty());
    CHECK_FALSE(game_entity::is_alive(head_entity));
    CHECK_FALSE(game_entity::is_alive(flash_entity));
    CHECK(rider->attached_to() == nullptr);
    CHECK(game_entity::is_alive(rider->root()->entity().get_id()));

    const QuietLog quiet_log{};
    turret->remove_part(*turret->root()); // refused
    CHECK(turret->parts().size() == 1);
}

TEST_CASE_FIXTURE(NoActors, "an actor spawned between frames begins play at the sync point, behaviors first")
{
    events.clear();
    Turret *const turret{actor::spawn<Turret>({.name = "T"}).get()};
    REQUIRE(turret != nullptr);
    turret->add_behavior<Recorder>("A");
    turret->add_behavior<Recorder>("B");
    CHECK(events == std::vector<std::string>{"T.construct"});
    CHECK_FALSE(turret->is_playing());

    run_frame();
    CHECK(turret->is_playing());
    CHECK(
        events ==
        std::vector<std::string>{
            "T.construct", "A.begin", "B.begin", "T.begin", "T.update", "A.update", "B.update", "A.late", "B.late"});

    // Destroyed: behaviors in reverse order, then the actor.
    events.clear();
    actor::destroy_all();
    CHECK(events == std::vector<std::string>{"B.end", "A.end", "T.end"});
    events.clear();
}

TEST_CASE_FIXTURE(NoActors, "inside a frame, spawn and destroy wait for the next sync point")
{
    events.clear();
    Turret *const first{actor::spawn<Turret>({.name = "First"}).get()};
    REQUIRE(first != nullptr);
    run_frame(); // begins play
    events.clear();

    first->spawn_in_update = true;
    run_frame();
    // Queued in update(): the reference is set, the actor isn't built yet.
    CHECK(first->spawned.is_set());
    CHECK(first->spawned.get() == nullptr);
    CHECK(actor::actor_count() == 1);

    run_frame();
    Turret *const spawned{first->spawned.get()};
    REQUIRE(spawned != nullptr);
    CHECK(spawned->is_playing());
    CHECK(actor::actor_count() == 2);

    // destroy() inside a frame (from a behavior) is queued: the actor plays out the frame.
    class Destroyer : public actor::Behavior
    {
        PRIMAL_ACTOR_CLASS(Destroyer, actor::Behavior)
      public:
        using Behavior::Behavior;
        auto update(f32) -> void override
        {
            owner().destroy();
            still_there = actor::actor_count();
        }
        u32 still_there{0};
    };
    Destroyer *const destroyer{spawned->add_behavior<Destroyer>()};
    REQUIRE(destroyer != nullptr);
    const actor::ActorRef<Turret> spawned_ref{spawned};
    events.clear();
    run_frame(); // the behavior begins play at the sync point; its update() queues destroy()
    CHECK(destroyer->still_there == 2);
    CHECK(spawned_ref.get() == spawned);
    run_frame(); // destroyed at the sync point
    CHECK(spawned_ref.get() == nullptr);
    CHECK(actor::actor_count() == 1);
}

TEST_CASE_FIXTURE(NoActors, "parts and behaviors added inside a frame arrive at the next sync point")
{
    class Grower : public actor::Behavior
    {
        PRIMAL_ACTOR_CLASS(Grower, actor::Behavior)
      public:
        using Behavior::Behavior;
        auto update(f32) -> void override
        {
            if (!grown)
            {
                owner().queue_add_part<Light>("Lamp");
                owner().queue_add_behavior<Quiet>();
                grown = true;
            }
        }
        bool grown{false};
    };
    actor::Actor *const a{actor::spawn({.name = "Grows"}).get()};
    REQUIRE(a != nullptr);
    a->add_behavior<Grower>();
    run_frame(); // begin play, update queues
    const QuietLog quiet_log{};
    CHECK(a->part<Light>("Lamp") == nullptr);
    CHECK(a->behavior<Quiet>() == nullptr);

    run_frame();
    CHECK(a->part<Light>("Lamp") != nullptr);
    Quiet *const quiet{a->behavior<Quiet>()};
    REQUIRE(quiet != nullptr);
    CHECK(quiet->is_playing()); // added to a playing actor: began play at that sync point
}

TEST_CASE_FIXTURE(NoActors, "actors tick in spawn order; ones with nothing to tick aren't ticked")
{
    events.clear();
    Turret *const one{actor::spawn<Turret>({.name = "One"}).get()};
    actor::Actor *const prop{actor::spawn<Prop>({.name = "Prop"}).get()};
    Turret *const two{actor::spawn<Turret>({.name = "Two"}).get()};
    REQUIRE(one != nullptr);
    REQUIRE(prop != nullptr);
    REQUIRE(two != nullptr);
    prop->add_behavior<Quiet>();
    run_frame();
    events.clear();
    run_frame();
    CHECK(events == std::vector<std::string>{"One.update", "Two.update"});

    // A behavior that ticks makes its actor tick.
    prop->add_behavior<Recorder>("P");
    run_frame(); // P begins play
    events.clear();
    run_frame();
    CHECK(events == std::vector<std::string>{"One.update", "P.update", "Two.update", "P.late"});
}

TEST_CASE_FIXTURE(NoActors, "references and finding actors by class")
{
    Turret *const turret{actor::spawn<Turret>({.name = "T"}).get()};
    actor::Actor *const plain{actor::spawn({.name = "Plain"}).get()};
    REQUIRE(turret != nullptr);
    REQUIRE(plain != nullptr);

    const actor::ActorRef<actor::Actor> as_actor{turret};
    CHECK(as_actor.get() == turret);
    CHECK(turret->class_name() == "Turret");
    CHECK(plain->class_name() == "actor::Actor");
    const actor::ActorRef<Turret> wrong{actor::ActorRef<Turret>{plain->id()}};
    CHECK(wrong.get() == nullptr); // not a Turret
    CHECK(actor::find_actors<Turret>() == std::vector<Turret *>{turret});
    CHECK(actor::find_actors<actor::Actor>().size() == 2);
    CHECK(turret->behavior<Quiet>() == nullptr);

    // A destroyed actor's slot is reused with a new generation: old references stay empty. (Freed slots are reused
    // oldest first: spawn until one lands in the turret's.)
    const actor::ActorRef<Turret> old{turret};
    turret->destroy();
    CHECK(old.get() == nullptr);
    CHECK(actor::find_actors<Turret>().empty());
    bool reused{false};
    for (u32 i{0}; i < 1000 && !reused; ++i)
    {
        const actor::Actor *const next{actor::spawn({.name = "Next"}).get()};
        REQUIRE(next != nullptr);
        reused = id::index(next->id()) == id::index(old.id());
    }
    CHECK(reused);
    CHECK(old.get() == nullptr);

    // An empty reference: nothing to find, and destroying it, or an actor that is gone, does nothing.
    const u32 count{actor::actor_count()};
    const actor::ActorRef<actor::Actor> empty{};
    CHECK(empty.get() == nullptr);
    actor::destroy(empty.id());
    actor::destroy(old.id());
    CHECK(actor::actor_count() == count);
}

TEST_CASE_FIXTURE(NoActors, "a part's writes reach its entity immediately")
{
    Turret *const turret{actor::spawn<Turret>({.name = "T"}).get()};
    REQUIRE(turret != nullptr);
    turret->head->set_local_position({.x = 0.f, .y = 3.f, .z = 0.f});
    const transform::Position *const position{turret->head->get<transform::Position>()};
    REQUIRE(position != nullptr);
    CHECK(are_near(position->value, {.x = 0.f, .y = 3.f, .z = 0.f}));
    turret->head->set_position({.x = 7.f, .y = 7.f, .z = 7.f});
    transform::update_matrices();
    CHECK(are_near(turret->head->position(), {.x = 7.f, .y = 7.f, .z = 7.f}));
}

TEST_CASE_FIXTURE(NoActors, "the editor's case: actors between frames never begin play")
{
    events.clear();
    actor::Actor *const a{actor::spawn({.name = "Edited"}).get()};
    REQUIRE(a != nullptr);
    a->add_behavior<Recorder>("E");
    a->remove_behavior(*a->behavior<Recorder>());
    CHECK(a->behaviors().empty());
    actor::destroy_all();
    CHECK(events.empty());
}

namespace
{

// Runs what a test gives it at one point of its life.
class Hooked : public actor::Behavior
{
    PRIMAL_ACTOR_CLASS(Hooked, actor::Behavior)
  public:
    struct Hooks
    {
        std::function<void(Hooked &)> begin;
        std::function<void(Hooked &)> update;
        std::function<void(Hooked &)> end;
    };
    Hooked(const actor::BehaviorInit &init, Hooks hooks)
        : Behavior{init}
        , _hooks{std::move(hooks)}
    {
    }
    ~Hooked() override
    {
        events.emplace_back("deleted");
    }
    DISABLE_COPY_AND_MOVE(Hooked);

    auto begin_play() -> void override
    {
        call(_hooks.begin);
    }
    auto update(f32) -> void override
    {
        call(_hooks.update);
    }
    auto end_play() -> void override
    {
        call(_hooks.end);
        events.push_back("ended " + std::string{owner().name()}); // it and its owner are still there
    }

  private:
    auto call(const std::function<void(Hooked &)> &hook) -> void
    {
        if (hook)
        {
            hook(*this);
        }
    }

    Hooks _hooks;
};

}

TEST_CASE_FIXTURE(NoActors, "an actor may destroy itself while it ends, and is destroyed once")
{
    actor::Actor *const doomed{actor::spawn({.name = "Doomed"}).get()};
    REQUIRE(doomed != nullptr);
    doomed->add_behavior<Hooked>(Hooked::Hooks{
        .end = [](Hooked &self)
        {
            self.owner().destroy();
            self.owner().remove_behavior(self);
        }});
    run_frame();
    doomed->destroy();
    CHECK(events == std::vector<std::string>{"ended Doomed", "deleted"});
    CHECK(actor::actor_count() == 0);

    // Its behavior ends alone and takes the actor with it.
    actor::Actor *const other{actor::spawn({.name = "Other"}).get()};
    REQUIRE(other != nullptr);
    Hooked *const last{other->add_behavior<Hooked>(Hooked::Hooks{.end = [](Hooked &self) { self.owner().destroy(); }})};
    REQUIRE(last != nullptr);
    run_frame();
    events.clear();
    other->remove_behavior(*last);
    CHECK(events == std::vector<std::string>{"ended Other", "deleted"});
    CHECK(actor::actor_count() == 0);
}

TEST_CASE_FIXTURE(NoActors, "an actor may destroy itself in its constructor")
{
    class Stillborn : public actor::Actor
    {
        PRIMAL_ACTOR_CLASS(Stillborn, actor::Actor)
      public:
        explicit Stillborn(const actor::ActorInit &init)
            : Actor{init}
        {
            destroy();
            add_part("Late");
            events.emplace_back("constructed");
        }
    };
    CHECK(actor::spawn<Stillborn>().get() == nullptr);
    CHECK(events == std::vector<std::string>{"constructed"});
    CHECK(actor::actor_count() == 0);

    // At the sync point it waits for the next one.
    actor::Actor *const spawner{actor::spawn().get()};
    REQUIRE(spawner != nullptr);
    actor::ActorRef<Stillborn> made{};
    spawner->add_behavior<Hooked>(Hooked::Hooks{.begin = [&](Hooked &) { made = actor::spawn<Stillborn>(); }});
    run_frame();
    CHECK(made.get() != nullptr);
    run_frame();
    CHECK(made.get() == nullptr);
    CHECK(actor::actor_count() == 1);
}

TEST_CASE_FIXTURE(NoActors, "a part or a behavior may destroy its actor in its constructor")
{
    class LastStraw : public actor::Behavior
    {
        PRIMAL_ACTOR_CLASS(LastStraw, Behavior)
      public:
        explicit LastStraw(const actor::BehaviorInit &init)
            : Behavior{init}
        {
            owner().destroy();
            was_there = owner().root() != nullptr && actor::actor_count() == 1;
        }
        bool was_there{false};
    };
    class Fuse : public actor::Part
    {
        PRIMAL_ACTOR_CLASS(Fuse, Part)
      public:
        explicit Fuse(const actor::PartInit &init)
            : Part{init}
        {
            owner().destroy();
        }
    };

    const auto with_behavior{actor::spawn({.name = "Behavior"})};
    REQUIRE(with_behavior.get() != nullptr);
    CHECK(with_behavior.get()->add_behavior<LastStraw>() == nullptr);
    CHECK(with_behavior.get() == nullptr);

    const auto with_part{actor::spawn({.name = "Part"})};
    REQUIRE(with_part.get() != nullptr);
    CHECK(with_part.get()->add_part<Fuse>("Fuse") == nullptr);
    CHECK(with_part.get() == nullptr);
    CHECK(actor::actor_count() == 0);

    // The usual case still gives the object, also in a constructor that spawns.
    const auto usual{actor::spawn({.name = "Usual"})};
    CHECK(usual.get()->add_part("Extra") != nullptr);
}

TEST_CASE_FIXTURE(NoActors, "actors that end can spawn and destroy others")
{
    actor::Actor *const first{actor::spawn({.name = "First"}).get()};
    const actor::ActorRef<actor::Actor> second{actor::spawn({.name = "Second"})};
    REQUIRE(first != nullptr);
    first->add_behavior<Hooked>(Hooked::Hooks{
        .end = [&](Hooked &)
        {
            for (u32 i{0}; i < 100; ++i) // enough to move the runtime's lists
            {
                actor::spawn({.name = "Child"});
            }
            actor::destroy(second.id());
            CHECK(second.get() != nullptr); // it waits until this has returned
        }});
    run_frame();
    first->destroy();
    CHECK(second.get() == nullptr);
    CHECK(actor::actor_count() == 100);
}

TEST_CASE_FIXTURE(NoActors, "destroy_all ends although an actor spawns another when it ends")
{
    const QuietLog quiet_log{};
    actor::Actor *const actor{actor::spawn({.name = "Hydra"}).get()};
    REQUIRE(actor != nullptr);
    bool is_refused{false};
    actor->add_behavior<Hooked>(
        Hooked::Hooks{.end = [&](Hooked &) { is_refused = !actor::spawn({.name = "Head"}).is_set(); }});
    run_frame();
    actor::destroy_all();
    CHECK(is_refused);
    CHECK(actor::actor_count() == 0);
    CHECK(actor::spawn().get() != nullptr); // and works again
}

TEST_CASE_FIXTURE(NoActors, "destroy_all takes spawns and changes that still wait")
{
    actor::Actor *const actor{actor::spawn().get()};
    REQUIRE(actor != nullptr);
    actor::ActorRef<actor::Actor> queued{};
    actor->add_behavior<Hooked>(Hooked::Hooks{
        .update = [&](Hooked &self)
        {
            queued = actor::spawn({.name = "Queued"});
            self.owner().queue_add_part("Late");
        }});
    run_frame();
    CHECK(queued.is_set());
    actor::destroy_all();
    run_frame();
    CHECK(queued.get() == nullptr);
    CHECK(actor::actor_count() == 0);
}

TEST_CASE_FIXTURE(NoActors, "a queued spawn that is destroyed first is never made")
{
    actor::Actor *const actor{actor::spawn().get()};
    REQUIRE(actor != nullptr);
    actor::ActorRef<Turret> queued{};
    actor->add_behavior<Hooked>(Hooked::Hooks{
        .update = [&](Hooked &)
        {
            if (!queued.is_set())
            {
                queued = actor::spawn<Turret>({.name = "Never"});
            }
        }});
    run_frame();
    actor::destroy(queued.id());
    run_frame();
    CHECK(queued.get() == nullptr);
    CHECK(events.empty());
}

TEST_CASE_FIXTURE(NoActors, "parts and behaviors removed inside a frame go at the next sync point")
{
    Turret *const turret{actor::spawn<Turret>({.name = "T"}).get()};
    REQUIRE(turret != nullptr);
    turret->add_behavior<Hooked>(Hooked::Hooks{
        .update = [turret](Hooked &self)
        {
            turret->remove_part(*turret->head);
            turret->remove_part(*turret->head); // twice does no harm
            turret->remove_behavior(self);
            turret->remove_behavior(self);
        }});
    run_frame();
    CHECK(turret->parts().size() == 3);
    CHECK(turret->behaviors().size() == 1);
    events.clear();
    run_frame();
    CHECK(turret->parts().size() == 1);
    CHECK(turret->behaviors().empty());
    CHECK(events == std::vector<std::string>{"ended T", "deleted", "T.update"});
}

TEST_CASE_FIXTURE(NoActors, "attaching inside a frame waits for the next sync point")
{
    Turret *const turret{actor::spawn<Turret>({.name = "T"}).get()};
    actor::Actor *const rider{actor::spawn({.name = "Rider"}).get()};
    REQUIRE(turret != nullptr);
    REQUIRE(rider != nullptr);
    actor::Part *const flash{turret->part("Flash")};
    REQUIRE(flash != nullptr);
    bool is_done{false};
    rider->add_behavior<Hooked>(Hooked::Hooks{
        .update = [&](Hooked &)
        {
            if (!is_done)
            {
                CHECK(flash->attach_to(*turret->root()));
                CHECK(rider->attach_to(*turret->head));
            }
            is_done = true;
        }});
    run_frame();
    CHECK(flash->parent() == turret->head);
    CHECK(rider->attached_to() == nullptr);
    run_frame();
    CHECK(flash->parent() == turret->root());
    CHECK(rider->attached_to() == turret->head);
}

TEST_CASE_FIXTURE(NoActors, "what begin_play adds begins at the same sync point")
{
    actor::Actor *const actor{actor::spawn({.name = "A"}).get()};
    REQUIRE(actor != nullptr);
    actor::ActorRef<Turret> spawned{};
    actor->add_behavior<Hooked>(Hooked::Hooks{
        .begin = [&](Hooked &self)
        {
            self.owner().add_behavior<Recorder>("B");
            spawned = actor::spawn<Turret>({.name = "T"});
        }});
    run_frame();
    CHECK(events == std::vector<std::string>{"T.construct", "B.begin", "T.begin", "B.update", "T.update", "B.late"});
}

TEST_CASE_FIXTURE(NoActors, "spawn passes its arguments on, also ones that can only be moved")
{
    class Cargo : public actor::Actor
    {
        PRIMAL_ACTOR_CLASS(Cargo, actor::Actor)
      public:
        Cargo(const actor::ActorInit &init, std::unique_ptr<u32> weight)
            : Actor{init}
            , load{std::move(weight)}
        {
        }
        std::unique_ptr<u32> load;
    };
    const Cargo *const cargo{actor::spawn<Cargo>({}, std::make_unique<u32>(7)).get()};
    REQUIRE(cargo != nullptr);
    CHECK(*cargo->load == 7);
}

TEST_CASE_FIXTURE(NoActors, "actors can be destroyed from several threads inside a frame")
{
    std::vector<actor::ActorRef<actor::Actor>> refs;
    for (u32 i{0}; i < 200; ++i)
    {
        refs.push_back(actor::spawn());
    }
    frame::run(
        1.f / 60.f,
        [&]
        {
            std::vector<std::thread> threads;
            for (u32 t{0}; t < 4; ++t)
            {
                threads.emplace_back(
                    [&refs, t]
                    {
                        for (size_t i{t}; i < refs.size(); i += 2) // each actor twice
                        {
                            actor::destroy(refs[i].id());
                        }
                    });
            }
            for (std::thread &thread : threads)
            {
                thread.join();
            }
        });
    CHECK(actor::actor_count() == 200);
    run_frame();
    CHECK(actor::actor_count() == 0);
}

TEST_CASE_FIXTURE(NoActors, "destroying many actors costs the same for each, in any order")
{
    constexpr u32 count{10'000};
    enum class Order : u8
    {
        newest_first,
        oldest_first,
        mixed,
        all,
    };
    for (const Order order : {Order::newest_first, Order::oldest_first, Order::mixed, Order::all})
    {
        CAPTURE(std::to_underlying(order));
        std::vector<actor::ActorId> ids;
        for (u32 i{0}; i < count; ++i)
        {
            ids.push_back(actor::spawn().id());
        }
        const u64 before{actor::system::removal_steps()};
        for (u32 i{0}; i < count && order != Order::all; ++i)
        {
            const u32 shuffled{i * 7919 % count}; // a prime: every index once
            actor::destroy(ids[order == Order::newest_first ? count - 1 - i : order == Order::mixed ? shuffled : i]);
            if (i == count / 3)
            {
                CHECK(actor::actor_count() == count - 1 - i);
                CHECK(actor::find_actors<actor::Actor>().size() == actor::actor_count());
            }
        }
        actor::destroy_all();
        CHECK(actor::actor_count() == 0);
        CHECK(actor::system::removal_steps() - before <= 5ull * count);
    }
}

TEST_CASE_FIXTURE(NoActors, "late updates have a phase of their own after every update")
{
    actor::Actor *const actor{actor::spawn({.name = "A"}).get()};
    REQUIRE(actor != nullptr);
    actor->add_behavior<Recorder>("B");
    actor->add_behavior<Hooked>(
        Hooked::Hooks{.update = [](Hooked &) { CHECK(frame::phase() == frame::Phase::game_update); }});
    run_frame();
    CHECK(events == std::vector<std::string>{"B.begin", "B.update", "B.late"});
}

#if defined(NDEBUG)
TEST_CASE_FIXTURE(NoActors, "an actor's entity can't be removed behind its back")
{
    const QuietLog quiet_log{};
    const actor::Actor *const actor{actor::spawn().get()};
    REQUIRE(actor != nullptr);
    const game_entity::EntityId entity{actor->root()->entity().get_id()};
    game_entity::remove(entity);
    CHECK(game_entity::is_alive(entity));
    game_entity::queue_remove(entity);
    run_frame();
    CHECK(game_entity::is_alive(entity));
}
#endif

TEST_SUITE_END();
