// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/PrimitiveTypes.h"
#include "Actor.h"
#include "Messages.h"

#include <vector>

namespace primal::actor
{
namespace detail
{

struct Subscriber
{
    ActorId actor{id::invalid_id};
    u64 behavior{0}; // its number, or 0 for the actor

    [[nodiscard]] constexpr auto operator==(const Subscriber &) const -> bool = default;
};

[[nodiscard]] PRIMAL_API auto subscriber_of(const Actor &actor) -> Subscriber;
[[nodiscard]] PRIMAL_API auto subscriber_of(const Behavior &behavior) -> Subscriber;
PRIMAL_API auto subscribe(std::vector<Subscriber> &subscribers, const Subscriber &subscriber) -> void;
PRIMAL_API auto unsubscribe(std::vector<Subscriber> &subscribers, const Subscriber &subscriber) -> void;
PRIMAL_API auto send(const std::vector<Subscriber> &subscribers, const MessageType &type, const void *message) -> void;
[[nodiscard]] PRIMAL_API auto subscriber_count(const std::vector<Subscriber> &subscribers) -> u32;

}

// Something that happens to an actor or a behavior, for others to react to. The one that has the event doesn't know who
// they are:
//
//     class Signal : public actor::Actor
//     {
//       public:
//         actor::Event<PhaseChanged> phase_changed;
//         ...
//             phase_changed.send({.phase = Phase::green});
//     };
//
//     auto Lamp::begin_play() -> void // which has said on_message<&Lamp::show>() in its constructor
//     {
//         _signal.get()->phase_changed.subscribe(*this);
//     }
//
// What is sent is a message like any other (Messages.h), and arrives with them, in one order. A subscriber that listens
// to several events of one type needs the sender in the message to tell them apart.
//
// A subscription ends by itself when the subscriber or the event is gone.
template <MessageData M>
class Event
{
  public:
    Event() = default;
    ~Event() = default;
    DISABLE_COPY_AND_MOVE(Event);

    // An actor gets it like a message that is sent to it, with its behaviors; a behavior gets it alone. Nothing happens
    // when it is subscribed already. subscribe() and unsubscribe() are for the frame thread.
    auto subscribe(const Actor &subscriber) -> void
    {
        detail::subscribe(_subscribers, detail::subscriber_of(subscriber));
    }
    auto subscribe(const Behavior &subscriber) -> void
    {
        detail::subscribe(_subscribers, detail::subscriber_of(subscriber));
    }
    // What was sent before still arrives.
    auto unsubscribe(const Actor &subscriber) -> void
    {
        detail::unsubscribe(_subscribers, detail::subscriber_of(subscriber));
    }
    auto unsubscribe(const Behavior &subscriber) -> void
    {
        detail::unsubscribe(_subscribers, detail::subscriber_of(subscriber));
    }

    // To everyone who is subscribed now, in the order they did, at the next sync point; also when this event is gone by
    // then. From any thread.
    auto send(const M &message) const -> void
    {
        detail::send(_subscribers, detail::message_type_of<M>, &message);
    }

    // Those that are gone count until a later subscribe() cleans them out.
    [[nodiscard]] auto subscriber_count() const -> u32
    {
        return detail::subscriber_count(_subscribers);
    }

  private:
    std::vector<detail::Subscriber> _subscribers; // guarded by the lock of the messages
};

}
