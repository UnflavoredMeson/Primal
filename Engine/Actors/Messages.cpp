// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "../EngineAPI/Messages.h"

#include "../EngineAPI/Actor.h"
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
    ActorId receiver{id::invalid_id};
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
        if (!is_handled && state().unhandled.emplace(type.identity, reflect::name_hash(actor.class_name())).second)
        {
            actor.log_warning(
                "nothing in it handles the message {}; it isn't reported again for a {}",
                class_name_in(type.text),
                actor.class_name());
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
    std::vector<std::byte> &bytes{s.waiting.bytes};
    const size_t offset{(bytes.size() + max_message_alignment - 1) / max_message_alignment * max_message_alignment};
    bytes.resize(offset + type.size);
    std::memcpy(bytes.data() + offset, message, type.size);
    s.waiting.envelopes.push_back({.receiver = receiver, .offset = static_cast<u32>(offset), .type = &type});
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
        if (Actor *const actor{detail::find(receiver)})
        {
            MessageAccess::deliver(*actor, *type, s.delivered.bytes.data() + offset);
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
