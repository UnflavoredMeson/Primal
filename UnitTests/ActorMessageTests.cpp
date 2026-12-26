// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Actors/ActorSystem.h"
#include "Common/CommonDefinitions.h"
#include "Common/PrimitiveTypes.h"
#include "Core/Log.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/Event.h"
#include "EngineAPI/Messages.h"

#include <doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <ostream> // doctest prints string views with it (MSVC)
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

import primal.frame;

using namespace primal;

TEST_SUITE_BEGIN("actor messages");

namespace
{

std::vector<std::string> events;

// Actors and their messages are global: a test starts and ends without any, also when it fails halfway.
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

struct Number
{
    u32 value{0};
};

struct Letter
{
    char value{'a'};
};

// What the engine has to align.
struct alignas(16) Wide
{
    std::array<u64, 4> values{};
};

struct Nobody
{
};

static_assert(actor::MessageData<Number>);
static_assert(actor::MessageData<Wide>);
static_assert(!actor::MessageData<std::string>);
static_assert(!actor::MessageData<const char *>, "a pointer may be gone when the message arrives");

class Listener : public actor::Behavior
{
    PRIMAL_ACTOR_CLASS(Listener, actor::Behavior)
  public:
    Listener(const actor::BehaviorInit &init, std::string label)
        : Behavior{init}
        , _label{std::move(label)}
    {
        on_message<&Listener::number>();
    }
    auto end_play() -> void override
    {
        events.push_back(_label + ".end");
    }

  private:
    auto number(const Number &message) -> void
    {
        events.push_back(_label + ".number " + std::to_string(message.value));
    }

    std::string _label;
};

class Receiver : public actor::Actor
{
    PRIMAL_ACTOR_CLASS(Receiver, actor::Actor)
  public:
    explicit Receiver(const actor::ActorInit &init)
        : Actor{init}
    {
        on_message<&Receiver::number>();
        on_message<&Receiver::letter>();
        on_message<&Receiver::wide>();
    }
    auto begin_play() -> void override
    {
        events.push_back(std::string{name()} + ".begin");
    }
    auto update(f32) -> void override
    {
        events.push_back(std::string{name()} + ".update");
    }

    std::function<void(Receiver &, const Number &)> on_number;

  protected:
    virtual auto letter(const Letter &message) -> void
    {
        events.push_back(std::string{name()} + ".letter " + message.value);
    }

  private:
    auto number(const Number &message) -> void
    {
        events.push_back(std::string{name()} + ".number " + std::to_string(message.value));
        if (on_number)
        {
            on_number(*this, message);
        }
    }
    auto wide(const Wide &message) const -> void
    {
        const bool is_aligned{reinterpret_cast<std::uintptr_t>(&message) % alignof(Wide) == 0};
        u64 sum{0};
        for (const u64 value : message.values)
        {
            sum += value;
        }
        events.push_back(std::string{name()} + (is_aligned ? ".wide " : ".not aligned ") + std::to_string(sum));
    }
};

class LoudReceiver : public Receiver
{
    PRIMAL_ACTOR_CLASS(LoudReceiver, Receiver)
  public:
    explicit LoudReceiver(const actor::ActorInit &init)
        : Receiver{init}
    {
        on_message<&LoudReceiver::second>();
    }

  private:
    auto letter(const Letter &) -> void override
    {
        events.emplace_back("LOUD");
    }
    auto second(const Number &) -> void
    {
        events.emplace_back("second");
    }
};

auto spawn_receiver(const std::string_view name) -> actor::ActorRef<Receiver>
{
    const actor::ActorRef<Receiver> receiver{actor::spawn<Receiver>({.name = name})};
    run_frame();
    events.clear();
    return receiver;
}

auto without_updates() -> std::vector<std::string>
{
    std::vector<std::string> found;
    for (const std::string &event : events)
    {
        if (!event.ends_with(".update"))
        {
            found.push_back(event);
        }
    }
    return found;
}

using event_list = std::vector<std::string>;

}

TEST_CASE_FIXTURE(NoActors, "a message arrives at the next sync point, before the updates, in the order it was sent")
{
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    frame::run(
        1.f / 60.f,
        [&]
        {
            events.clear();
            actor::send(a, Number{.value = 1});
            actor::send(a, Letter{.value = 'x'});
            actor::send(a, Number{.value = 2});
            CHECK(events.empty());
        });
    CHECK(events.empty());
    run_frame();
    CHECK(events == event_list{"a.number 1", "a.letter x", "a.number 2", "a.update"});
    events.clear();
    run_frame();
    CHECK(events == event_list{"a.update"}); // once
}

TEST_CASE_FIXTURE(NoActors, "a message sent between frames waits for the next one")
{
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    actor::send(a, Number{.value = 7});
    CHECK(events.empty());
    run_frame();
    CHECK(without_updates() == event_list{"a.number 7"});
}

TEST_CASE_FIXTURE(NoActors, "a message goes to the actor and then to its behaviors, and only to that actor")
{
    const actor::ActorRef<Receiver> a{actor::spawn<Receiver>({.name = "a"})};
    static_cast<void>(actor::spawn<Receiver>({.name = "b"}));
    a.get()->add_behavior<Listener>("first");
    a.get()->add_behavior<Listener>("second");
    run_frame();
    events.clear();
    actor::send(a, Number{.value = 3});
    run_frame();
    CHECK(without_updates() == event_list{"a.number 3", "first.number 3", "second.number 3"});
}

TEST_CASE_FIXTURE(NoActors, "an actor can be named by its reference, its id or itself")
{
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    actor::send(a, Number{.value = 1});
    actor::send(a.id(), Number{.value = 2});
    actor::send(*a.get(), Number{.value = 3});
    run_frame();
    CHECK(without_updates() == event_list{"a.number 1", "a.number 2", "a.number 3"});
}

TEST_CASE_FIXTURE(NoActors, "a derived class adds handlers, and its overrides are called")
{
    const actor::ActorRef<LoudReceiver> a{actor::spawn<LoudReceiver>({.name = "a"})};
    run_frame();
    events.clear();
    actor::send(a, Number{.value = 1});
    actor::send(a, Letter{});
    run_frame();
    CHECK(without_updates() == event_list{"a.number 1", "second", "LOUD"});
}

TEST_CASE_FIXTURE(NoActors, "messages of different sizes keep their contents and alignment")
{
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    event_list expected;
    for (u32 i{0}; i < 50; ++i)
    {
        actor::send(a, Letter{.value = 'q'});
        actor::send(a, Wide{.values = {i, 1, 2, 3}});
        expected.emplace_back("a.letter q");
        expected.push_back("a.wide " + std::to_string(i + 6));
    }
    run_frame();
    CHECK(without_updates() == expected);
}

TEST_CASE_FIXTURE(NoActors, "an actor spawned inside a frame gets what was sent to it then, after it began")
{
    frame::run(
        1.f / 60.f,
        []
        {
            const actor::ActorRef<Receiver> a{actor::spawn<Receiver>({.name = "a"})};
            CHECK(a.get() == nullptr);
            actor::send(a, Number{.value = 5});
        });
    run_frame();
    CHECK(events == event_list{"a.begin", "a.number 5", "a.update"});
}

TEST_CASE_FIXTURE(NoActors, "a message to an actor that is gone is dropped, also when another one has its place")
{
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    actor::send(a, Number{.value = 1});
    actor::destroy(a.id());
    const actor::ActorRef<Receiver> b{actor::spawn<Receiver>({.name = "b"})};
    actor::send(actor::ActorRef<Receiver>{}, Number{.value = 2});
    run_frame();
    CHECK(events == event_list{"b.begin", "b.update"});
    CHECK(b.get() != nullptr);
}

TEST_CASE_FIXTURE(NoActors, "an actor can destroy itself in a handler, and goes at the next sync point")
{
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    a.get()->on_number = [](const Receiver &self, const Number &) { self.destroy(); };
    actor::send(a, Number{.value = 1});
    actor::send(a, Number{.value = 2});
    run_frame();
    CHECK(events == event_list{"a.number 1", "a.number 2", "a.update"});
    CHECK(a.get() != nullptr);
    run_frame();
    CHECK(a.get() == nullptr);
}

TEST_CASE_FIXTURE(NoActors, "a behavior that was removed gets nothing")
{
    const actor::ActorRef<Receiver> a{actor::spawn<Receiver>({.name = "a"})};
    Listener *const first{a.get()->add_behavior<Listener>("first")};
    REQUIRE(first != nullptr);
    a.get()->add_behavior<Listener>("second");
    run_frame();
    events.clear();
    frame::run(
        1.f / 60.f,
        [&]
        {
            actor::send(a, Number{.value = 1});
            a.get()->remove_behavior(*first);
        });
    run_frame();
    CHECK(without_updates() == event_list{"first.end", "a.number 1", "second.number 1"});
}

TEST_CASE_FIXTURE(NoActors, "what a handler sends arrives one sync point later, so answers can't hang a frame")
{
    const actor::ActorRef<Receiver> a{actor::spawn<Receiver>({.name = "a"})};
    const actor::ActorRef<Receiver> b{actor::spawn<Receiver>({.name = "b"})};
    a.get()->on_number = [b](Receiver &, const Number &message) { actor::send(b, Number{message.value + 1}); };
    b.get()->on_number = [a](Receiver &, const Number &message) { actor::send(a, Number{message.value + 1}); };
    run_frame();
    events.clear();
    actor::send(a, Number{.value = 1});
    run_frame();
    CHECK(without_updates() == event_list{"a.number 1"});
    run_frame();
    CHECK(without_updates() == event_list{"a.number 1", "b.number 2"});
    run_frame();
    CHECK(without_updates() == event_list{"a.number 1", "b.number 2", "a.number 3"});
}

TEST_CASE_FIXTURE(NoActors, "what a handler spawns or adds begins before the updates of the same frame")
{
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    a.get()->on_number = [](Receiver &self, const Number &)
    {
        static_cast<void>(actor::spawn<Receiver>({.name = "b"}));
        self.add_behavior<Listener>("late");
    };
    actor::send(a, Number{.value = 1});
    run_frame();
    CHECK(events == event_list{"a.number 1", "b.begin", "a.update", "b.update"});
    const Listener *const late{a.get()->behavior<Listener>()};
    REQUIRE(late != nullptr);
    CHECK(late->is_playing());
}

TEST_CASE_FIXTURE(NoActors, "a handler that is registered twice is called once")
{
    class Twice : public actor::Actor
    {
        PRIMAL_ACTOR_CLASS(Twice, actor::Actor)
      public:
        explicit Twice(const actor::ActorInit &init)
            : Actor{init}
        {
            on_message<&Twice::number>();
            on_message<&Twice::number>();
        }
        auto number(const Number &) -> void
        {
            events.emplace_back("number");
        }
    };
    const actor::ActorRef<Twice> a{actor::spawn<Twice>()};
    actor::send(a, Number{});
    run_frame();
    CHECK(events == event_list{"number"});
}

TEST_CASE_FIXTURE(NoActors, "messages from several threads all arrive, those of one thread in their order")
{
    constexpr u32 thread_count{4};
    constexpr u32 per_thread{2000};
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    std::array<u32, thread_count> next{};
    bool is_in_order{true};
    u32 count{0};
    a.get()->on_number = [&](Receiver &, const Number &message)
    {
        const u32 thread{message.value / per_thread};
        is_in_order = is_in_order && message.value % per_thread == next[thread];
        ++next[thread];
        ++count;
    };
    frame::run(
        1.f / 60.f,
        [&]
        {
            std::vector<std::thread> threads;
            for (u32 t{0}; t < thread_count; ++t)
            {
                threads.emplace_back(
                    [a, t]
                    {
                        for (u32 i{0}; i < per_thread; ++i)
                        {
                            actor::send(a, Number{.value = t * per_thread + i});
                        }
                    });
            }
            for (std::thread &thread : threads)
            {
                thread.join();
            }
        });
    run_frame();
    CHECK(count == thread_count * per_thread);
    CHECK(is_in_order);
}

TEST_CASE_FIXTURE(NoActors, "a message that nothing in the actor handles is a warning, once for its type and class")
{
    const QuietLog quiet{};
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    const actor::ActorRef<Receiver> b{spawn_receiver("b")};
    const actor::ActorRef<actor::Actor> plain{actor::spawn({.name = "plain"})};
    std::vector<log::StoredMessage> messages;
    const u64 before{log::read_recent(0, messages)};
    messages.clear();
    for (u32 i{0}; i < 3; ++i)
    {
        actor::send(a, Nobody{});
        actor::send(b, Nobody{});
        actor::send(plain, Nobody{});
        actor::send(plain, Number{});
        run_frame();
    }
    log::flush();
    static_cast<void>(log::read_recent(before, messages));
    u32 warnings{0};
    for (const log::StoredMessage &message : messages)
    {
        warnings += message.level == log::Level::warning ? 1u : 0u;
    }
    CHECK(warnings == 3); // Nobody to a Receiver, Nobody to a plain actor, Number to a plain actor
    REQUIRE(!messages.empty());
    CHECK(messages.front().text.contains("Nobody"));
    CHECK(messages.front().text.contains("Receiver"));
}

TEST_CASE_FIXTURE(NoActors, "destroy_all drops the messages that wait")
{
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    actor::send(a, Number{.value = 1});
    actor::destroy_all();
    CHECK(actor::system::waiting_messages() == 0);
    run_frame();
    CHECK(events.empty());
}

namespace
{

// What a Receiver and a Listener take, from an actor and from a behavior.
class Source : public actor::Actor
{
    PRIMAL_ACTOR_CLASS(Source, actor::Actor)
  public:
    using Actor::Actor;
    actor::Event<Number> number;
    actor::Event<Letter> letter;
};

// Subscribes while it is made.
class EagerListener : public Listener
{
    PRIMAL_ACTOR_CLASS(EagerListener, Listener)
  public:
    EagerListener(const actor::BehaviorInit &init, std::string label, Source &source)
        : Listener{init, std::move(label)}
    {
        source.number.subscribe(*this);
    }
};

auto spawn_source() -> actor::ActorRef<Source>
{
    return actor::spawn<Source>({.name = "source"});
}

}

TEST_CASE_FIXTURE(NoActors, "an event reaches who subscribed, in that order, at the next sync point")
{
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<Receiver> a{actor::spawn<Receiver>({.name = "a"})};
    const actor::ActorRef<Receiver> b{actor::spawn<Receiver>({.name = "b"})};
    static_cast<void>(actor::spawn<Receiver>({.name = "c"}));
    source.get()->number.subscribe(*b.get());
    source.get()->number.subscribe(*a.get());
    source.get()->number.subscribe(*b.get()); // already
    run_frame();
    events.clear();
    source.get()->number.send({.value = 4});
    CHECK(events.empty());
    run_frame();
    CHECK(without_updates() == event_list{"b.number 4", "a.number 4"});
}

TEST_CASE_FIXTURE(NoActors, "events and messages arrive in the order they were sent")
{
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    source.get()->number.subscribe(*a.get());
    source.get()->letter.subscribe(*a.get());
    actor::send(a, Number{.value = 1});
    source.get()->number.send({.value = 2});
    source.get()->letter.send({.value = 'z'});
    actor::send(a, Number{.value = 3});
    run_frame();
    CHECK(without_updates() == event_list{"a.number 1", "a.number 2", "a.letter z", "a.number 3"});
}

TEST_CASE_FIXTURE(NoActors, "an actor gets an event with its behaviors, a behavior gets it alone")
{
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<Receiver> a{actor::spawn<Receiver>({.name = "a"})};
    a.get()->add_behavior<Listener>("first");
    const Listener *const second{a.get()->add_behavior<Listener>("second")};
    REQUIRE(second != nullptr);
    run_frame();
    events.clear();
    source.get()->number.subscribe(*second);
    source.get()->number.send({.value = 1});
    run_frame();
    CHECK(without_updates() == event_list{"second.number 1"});
    events.clear();
    source.get()->number.unsubscribe(*second);
    source.get()->number.subscribe(*a.get());
    source.get()->number.send({.value = 2});
    run_frame();
    CHECK(without_updates() == event_list{"a.number 2", "first.number 2", "second.number 2"});
}

TEST_CASE_FIXTURE(NoActors, "who unsubscribes gets only what was sent before")
{
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    source.get()->number.subscribe(*a.get());
    source.get()->number.send({.value = 1});
    source.get()->number.unsubscribe(*a.get());
    source.get()->number.unsubscribe(*a.get());
    source.get()->number.send({.value = 2});
    CHECK(source.get()->number.subscriber_count() == 0);
    run_frame();
    CHECK(without_updates() == event_list{"a.number 1"});
}

TEST_CASE_FIXTURE(NoActors, "a behavior subscribes in its constructor")
{
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<actor::Actor> plain{actor::spawn()};
    plain.get()->add_behavior<EagerListener>("first", *source.get());
    plain.get()->add_behavior<EagerListener>("second", *source.get());
    CHECK(source.get()->number.subscriber_count() == 2);
    run_frame();
    source.get()->number.send({.value = 1});
    run_frame();
    CHECK(events == event_list{"first.number 1", "second.number 1"});
}

TEST_CASE_FIXTURE(NoActors, "a subscription ends when the subscriber goes, and nothing else gets its events")
{
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<Receiver> a{actor::spawn<Receiver>({.name = "a"})};
    Listener *const listener{a.get()->add_behavior<Listener>("listener")};
    REQUIRE(listener != nullptr);
    source.get()->number.subscribe(*listener);
    a.get()->remove_behavior(*listener);
    a.get()->add_behavior<Listener>("other");
    source.get()->number.subscribe(*a.get());
    actor::destroy(a.id());
    static_cast<void>(actor::spawn<Receiver>({.name = "b"}));
    events.clear();
    source.get()->number.send({.value = 1});
    run_frame();
    CHECK(events == event_list{"b.begin", "b.update"});
}

TEST_CASE_FIXTURE(NoActors, "an event that was sent arrives, although its sender is gone")
{
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    source.get()->number.subscribe(*a.get());
    source.get()->number.send({.value = 1});
    actor::destroy(source.id());
    run_frame();
    CHECK(without_updates() == event_list{"a.number 1"});
}

TEST_CASE_FIXTURE(NoActors, "subscribers that are gone don't pile up")
{
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<Receiver> stays{spawn_receiver("stays")};
    source.get()->number.subscribe(*stays.get());
    for (u32 i{0}; i < 1000; ++i)
    {
        const actor::ActorRef<Receiver> goes{actor::spawn<Receiver>()};
        source.get()->number.subscribe(*goes.get());
        actor::destroy(goes.id());
        Listener *const removed{stays.get()->add_behavior<Listener>("removed")};
        REQUIRE(removed != nullptr);
        source.get()->number.subscribe(*removed);
        stays.get()->remove_behavior(*removed);
    }
    CHECK(source.get()->number.subscriber_count() < 40);
    events.clear();
    source.get()->number.send({.value = 1});
    run_frame();
    CHECK(without_updates() == event_list{"stays.number 1"});
}

TEST_CASE_FIXTURE(NoActors, "cleaning out subscribers keeps those that are still being made")
{
    // Each subscribes in its constructor, when neither it nor its actor can be found yet.
    class Newcomer : public Receiver
    {
        PRIMAL_ACTOR_CLASS(Newcomer, Receiver)
      public:
        Newcomer(const actor::ActorInit &init, const actor::ActorRef<Source> source, const u32 more)
            : Receiver{init}
        {
            source.get()->number.subscribe(*this);
            add_behavior<EagerListener>("inner", *source.get());
            if (more > 0)
            {
                static_cast<void>(actor::spawn<Newcomer>({.name = "n"}, source, more - 1));
            }
        }
    };
    const actor::ActorRef<Source> source{spawn_source()};
    static_cast<void>(actor::spawn<Newcomer>({.name = "n"}, source, 99u));
    CHECK(source.get()->number.subscriber_count() == 200);
}

TEST_CASE_FIXTURE(NoActors, "a behavior that is still being made keeps its subscription while others come")
{
    class Host : public Listener
    {
        PRIMAL_ACTOR_CLASS(Host, Listener)
      public:
        Host(const actor::BehaviorInit &init, Source &source)
            : Listener{init, "host"}
        {
            source.number.subscribe(*this);
            for (u32 i{0}; i < 50; ++i)
            {
                source.number.subscribe(*actor::spawn<Receiver>().get());
            }
        }
    };
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<actor::Actor> plain{actor::spawn()};
    plain.get()->add_behavior<Host>(*source.get());
    CHECK(source.get()->number.subscriber_count() == 51);
    run_frame();
    events.clear();
    source.get()->number.send({.value = 1});
    run_frame();
    REQUIRE(!events.empty());
    CHECK(events.front() == "host.number 1");
}

TEST_CASE_FIXTURE(NoActors, "events are sent from several threads")
{
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<Receiver> a{spawn_receiver("a")};
    const actor::ActorRef<Receiver> b{spawn_receiver("b")};
    Source *const sender{source.get()};
    REQUIRE(sender != nullptr);
    sender->number.subscribe(*a.get());
    u32 count{0};
    const auto counts{[&count](Receiver &, const Number &message) { count += message.value; }};
    a.get()->on_number = counts;
    b.get()->on_number = counts;
    std::vector<std::thread> threads;
    for (u32 t{0}; t < 4; ++t)
    {
        threads.emplace_back(
            [sender]
            {
                for (u32 i{0}; i < 1000; ++i)
                {
                    sender->number.send({.value = 1});
                }
            });
    }
    for (u32 i{0}; i < 100; ++i) // while they send
    {
        sender->number.subscribe(*b.get());
        sender->number.unsubscribe(*b.get());
    }
    for (std::thread &thread : threads)
    {
        thread.join();
    }
    run_frame();
    CHECK(count >= 4000);
    CHECK(count <= 8000);
}

TEST_CASE_FIXTURE(NoActors, "a behavior that subscribed without a handler is a warning")
{
    const QuietLog quiet{};
    const actor::ActorRef<Source> source{spawn_source()};
    const actor::ActorRef<Receiver> a{actor::spawn<Receiver>({.name = "a"})};
    const Listener *const listener{a.get()->add_behavior<Listener>("listener")};
    REQUIRE(listener != nullptr);
    source.get()->letter.subscribe(*listener);
    std::vector<log::StoredMessage> messages;
    const u64 before{log::read_recent(0, messages)};
    messages.clear();
    source.get()->letter.send({});
    source.get()->letter.send({});
    run_frame();
    log::flush();
    static_cast<void>(log::read_recent(before, messages));
    REQUIRE(messages.size() == 1);
    CHECK(messages.front().level == log::Level::warning);
    CHECK(messages.front().text.contains("Letter"));
    CHECK(messages.front().text.contains("Listener"));
}

// The two cases that messages and events were designed for.
namespace
{

class Player : public actor::Actor
{
    PRIMAL_ACTOR_CLASS(Player, actor::Actor)
  public:
    using Actor::Actor;
};

struct DriverEntered
{
    actor::ActorRef<Player> driver;
};

class Car : public actor::Actor
{
    PRIMAL_ACTOR_CLASS(Car, actor::Actor)
  public:
    explicit Car(const actor::ActorInit &init)
        : Actor{init}
    {
        on_message<&Car::driver_entered>();
    }
    [[nodiscard]] auto driver() const -> Player *
    {
        return _driver.get();
    }

  private:
    auto driver_entered(const DriverEntered &message) -> void
    {
        _driver = message.driver;
    }
    actor::ActorRef<Player> _driver;
};

enum class Phase : u8
{
    red,
    green,
};

struct PhaseChanged
{
    Phase phase{Phase::red};
};

class Signal : public actor::Actor
{
    PRIMAL_ACTOR_CLASS(Signal, actor::Actor)
  public:
    using Actor::Actor;
    actor::Event<PhaseChanged> phase_changed;
};

class Lamp : public actor::Actor
{
    PRIMAL_ACTOR_CLASS(Lamp, actor::Actor)
  public:
    Lamp(const actor::ActorInit &init, const actor::ActorRef<Signal> signal)
        : Actor{init}
        , _signal{signal}
    {
        on_message<&Lamp::show>();
    }
    auto begin_play() -> void override
    {
        if (Signal *const signal{_signal.get()})
        {
            signal->phase_changed.subscribe(*this);
        }
    }

  private:
    auto show(const PhaseChanged &message) const -> void
    {
        events.push_back(std::string{name()} + (message.phase == Phase::green ? " green" : " red"));
    }
    actor::ActorRef<Signal> _signal;
};

// Counts the phases of any signal, on an actor that knows nothing about it.
class Metrics : public actor::Behavior
{
    PRIMAL_ACTOR_CLASS(Metrics, actor::Behavior)
  public:
    Metrics(const actor::BehaviorInit &init, Signal &signal)
        : Behavior{init}
    {
        on_message<&Metrics::count>();
        signal.phase_changed.subscribe(*this);
    }
    u32 changes{0};

  private:
    auto count(const PhaseChanged &) -> void
    {
        ++changes;
    }
};

}

TEST_CASE_FIXTURE(NoActors, "the player tells a car that it has a driver")
{
    const actor::ActorRef<Player> player{actor::spawn<Player>()};
    const actor::ActorRef<Car> car{actor::spawn<Car>()};
    run_frame();
    actor::send(car, DriverEntered{.driver = player});
    CHECK(car.get()->driver() == nullptr);
    run_frame();
    CHECK(car.get()->driver() == player.get());
}

TEST_CASE_FIXTURE(NoActors, "a signal changes its phase, and lamps and metrics that it doesn't know react")
{
    const actor::ActorRef<Signal> signal{actor::spawn<Signal>()};
    static_cast<void>(actor::spawn<Lamp>({.name = "north"}, signal));
    const actor::ActorRef<Lamp> south{actor::spawn<Lamp>({.name = "south"}, signal)};
    const actor::ActorRef<actor::Actor> city{actor::spawn()};
    const Metrics *const metrics{city.get()->add_behavior<Metrics>(*signal.get())};
    REQUIRE(metrics != nullptr);
    run_frame();
    signal.get()->phase_changed.send({.phase = Phase::green});
    run_frame();
    CHECK(events == event_list{"north green", "south green"});
    CHECK(metrics->changes == 1);
    events.clear();
    south.get()->destroy();
    signal.get()->phase_changed.send({.phase = Phase::red});
    run_frame();
    CHECK(events == event_list{"north red"});
    CHECK(metrics->changes == 2);
}

TEST_SUITE_END();
