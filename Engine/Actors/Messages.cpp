// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "../EngineAPI/Messages.h"

#include "../EngineAPI/Actor.h"
#include "../EngineAPI/Event.h"
#include "ActorSystem.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace primal::actor
{
namespace
{

static_assert(
    __STDCPP_DEFAULT_NEW_ALIGNMENT__ >= max_message_alignment,
    "a vector of bytes is aligned enough for every message");

struct Envelope
{
    detail::Subscriber receiver{};
    u32 offset{0}; // of the message in the batch's bytes
    // In the library that sent it. Only read when the receiver is still there: then no library was unloaded.
    const detail::MessageType *type{nullptr};
};

struct Batch
{
    std::vector<Envelope> envelopes;
    std::vector<std::byte> bytes;

    auto clear() -> void
    {
        envelopes.clear();
        bytes.clear();
    }
};

struct State
{
    std::mutex mutex;
    Batch waiting;
    Batch delivered; // empty between the deliveries; kept for its memory
    // Message and class: what was warned about already.
    std::set<std::pair<u64, u64>> unhandled;
};

auto state() -> State &
{
    static State instance{};
    return instance;
}

// The offset of the copy. Under the lock.
auto store(std::vector<std::byte> &bytes, const detail::MessageType &type, const void *const message) -> u32
{
    const size_t offset{(bytes.size() + max_message_alignment - 1) / max_message_alignment * max_message_alignment};
    bytes.resize(offset + type.size);
    std::memcpy(bytes.data() + offset, message, type.size);
    return static_cast<u32>(offset);
}

// "auto f() [T = game::DriverEntered]", as the compilers write it, is "game::DriverEntered".
auto class_name_in(std::string_view text) -> std::string_view
{
#if defined(_MSC_VER) && !defined(__clang__)
    constexpr std::string_view before{"class_text<"};
    constexpr std::string_view after{">(void)"};
#else
    constexpr std::string_view before{"T = "};
    constexpr std::string_view after{"]"};
#endif
    if (const size_t begin{text.find(before)}; begin != std::string_view::npos)
    {
        text.remove_prefix(begin + before.size());
    }
    return text.substr(0, text.rfind(after));
}

auto add(std::vector<detail::MessageHandler> &handlers, const detail::MessageHandler &handler) -> void
{
    const bool is_there{std::ranges::any_of(
        handlers,
        [&](const detail::MessageHandler &h)
        { return h.message == handler.message && h.function == handler.function; })};
    if (!is_there)
    {
        handlers.push_back(handler);
    }
}

}

struct MessageAccess
{
    static auto subscriber_of(const Actor &actor) -> detail::Subscriber
    {
        return {.actor = actor._id};
    }

    static auto subscriber_of(const Behavior &behavior) -> detail::Subscriber
    {
        return {.actor = behavior._owner->_id, .behavior = behavior._number};
    }

    // Whether one of them takes the message. A handler may add others, which don't get this message.
    template <class Receiver>
    static auto call_handlers(Receiver &receiver, const u64 message, const void *const data) -> bool
    {
        if (!receiver._is_playing)
        {
            return false;
        }
        bool is_handled{false};
        const size_t count{receiver._message_handlers.size()};
        for (size_t i{0}; i < count; ++i)
        {
            const detail::MessageHandler handler{receiver._message_handlers[i]};
            if (handler.message == message)
            {
                handler.call(&receiver, data);
                is_handled = true;
            }
        }
        return is_handled;
    }

    static auto deliver(Actor &actor, const detail::MessageType &type, const void *const data) -> void
    {
        bool is_handled{call_handlers(actor, type.identity, data)};
        // By index: a handler may add behaviors. Removals wait for the next sync point.
        for (size_t i{0}; i < actor._behavior_list.size(); ++i)
        {
            is_handled = call_handlers(*actor._behavior_list[i], type.identity, data) || is_handled;
        }
        if (!is_handled)
        {
            warn(actor, type);
        }
    }

    static auto deliver(Actor &actor, const u64 behavior, const detail::MessageType &type, const void *const data)
        -> void
    {
        const auto found{std::ranges::find(actor._behavior_list, behavior, &Behavior::_number)};
        if (found == actor._behavior_list.end())
        {
            return;
        }
        Behavior &receiver{**found}; // the list may move while it runs, the behavior doesn't
        if (!call_handlers(receiver, type.identity, data))
        {
            warn(receiver, type);
        }
    }

    template <class Receiver>
    static auto warn(const Receiver &receiver, const detail::MessageType &type) -> void
    {
        if (state().unhandled.emplace(type.identity, reflect::name_hash(receiver.class_name())).second)
        {
            receiver.log_warning(
                "nothing in it handles the message {}; it isn't reported again for a {}",
                class_name_in(type.text),
                receiver.class_name());
        }
    }
};

auto Actor::add_handler(const detail::MessageHandler &handler) -> void
{
    add(_message_handlers, handler);
}

auto Behavior::add_handler(const detail::MessageHandler &handler) -> void
{
    add(_message_handlers, handler);
}

namespace detail
{

auto send(const ActorId receiver, const MessageType &type, const void *const message) -> void
{
    State &s{state()};
    const std::scoped_lock lock{s.mutex};
    const u32 offset{store(s.waiting.bytes, type, message)};
    s.waiting.envelopes.push_back({.receiver = {.actor = receiver}, .offset = offset, .type = &type});
}

auto subscriber_of(const Actor &actor) -> Subscriber
{
    return MessageAccess::subscriber_of(actor);
}

auto subscriber_of(const Behavior &behavior) -> Subscriber
{
    return MessageAccess::subscriber_of(behavior);
}

auto subscribe(std::vector<Subscriber> &subscribers, const Subscriber &subscriber) -> void
{
    const std::scoped_lock lock{state().mutex};
    if (std::ranges::contains(subscribers, subscriber))
    {
        return;
    }
    if (subscribers.size() == subscribers.capacity())
    {
        // Before it grows. It gets room for as many as stay, so that this isn't done again for each one that comes.
        std::erase_if(subscribers, [](const Subscriber &s) { return !system::is_there(s.actor, s.behavior); });
        subscribers.reserve(std::max(size_t{8}, subscribers.size() * 2));
    }
    subscribers.push_back(subscriber);
}

auto unsubscribe(std::vector<Subscriber> &subscribers, const Subscriber &subscriber) -> void
{
    const std::scoped_lock lock{state().mutex};
    std::erase(subscribers, subscriber);
}

auto send(const std::vector<Subscriber> &subscribers, const MessageType &type, const void *const message) -> void
{
    State &s{state()};
    const std::scoped_lock lock{s.mutex};
    if (subscribers.empty())
    {
        return;
    }
    const u32 offset{store(s.waiting.bytes, type, message)};
    for (const Subscriber &subscriber : subscribers)
    {
        s.waiting.envelopes.push_back({.receiver = subscriber, .offset = offset, .type = &type});
    }
}

auto subscriber_count(const std::vector<Subscriber> &subscribers) -> u32
{
    const std::scoped_lock lock{state().mutex};
    return static_cast<u32>(subscribers.size());
}

}

namespace system
{

auto deliver_messages() -> void
{
    State &s{state()};
    {
        const std::scoped_lock lock{s.mutex};
        std::swap(s.waiting, s.delivered);
    }
    for (const auto &[receiver, offset, type] : s.delivered.envelopes)
    {
        Actor *const actor{detail::find(receiver.actor)};
        if (actor == nullptr)
        {
            continue;
        }
        const void *const message{s.delivered.bytes.data() + offset};
        if (receiver.behavior == 0)
        {
            MessageAccess::deliver(*actor, *type, message);
        }
        else
        {
            MessageAccess::deliver(*actor, receiver.behavior, *type, message);
        }
    }
    s.delivered.clear();
}

auto drop_messages() -> void
{
    State &s{state()};
    const std::scoped_lock lock{s.mutex};
    s.waiting.clear();
    s.unhandled.clear();
}

auto waiting_messages() -> u32
{
    State &s{state()};
    const std::scoped_lock lock{s.mutex};
    return static_cast<u32>(s.waiting.envelopes.size());
}

}
}
