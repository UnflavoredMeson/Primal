// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/PrimitiveTypes.h"
#include "Reflection.h"

#include <functional>
#include <string_view>
#include <type_traits>

// Messages between actors: how game code talks to an actor without knowing its class.
//
//     struct DriverEntered
//     {
//         actor::ActorRef<Player> driver;
//     };
//
//     explicit Car(const actor::ActorInit &init) : Actor{init}
//     {
//         on_message<&Car::driver_entered>(); // auto driver_entered(const DriverEntered &message) -> void;
//     }
//
//     actor::send(car, DriverEntered{.driver = this});
//
// A message is never handled right away. It waits for the next sync point, where all of them are delivered in the order
// they were sent, after the actors' commands and begin_play(), and before the updates. So a handler runs when nothing
// else does, and may spawn, add and remove. What a handler sends waits for the sync point after that.
//
// Any thread may send.
namespace primal::actor
{

inline constexpr u32 max_message_alignment{16};

// A struct of plain data, since the engine copies its bytes. References to actors are fine; a pointer in it may point
// to something that is gone when the message arrives.
template <class T>
concept MessageData =
    std::is_class_v<T> && std::is_trivially_copyable_v<T> && alignof(T) <= max_message_alignment && !std::is_const_v<T>;

namespace detail
{

// Tells classes apart (games have no RTTI). It is the same in every library of the process. It comes from the class's
// qualified name, so two classes with one name in the unnamed namespaces of two files can't be told apart.
template <class T>
consteval auto class_identity() -> u64
{
#if defined(_MSC_VER) && !defined(__clang__)
    return reflect::name_hash(__FUNCSIG__);
#else
    return reflect::name_hash(__PRETTY_FUNCTION__);
#endif
}

// The compiler's text with the class's name in it, for the log.
template <class T>
consteval auto class_text() -> const char *
{
#if defined(_MSC_VER) && !defined(__clang__)
    return __FUNCSIG__;
#else
    return __PRETTY_FUNCTION__;
#endif
}

struct MessageType
{
    u64 identity{0};
    u32 size{0};
    const char *text{nullptr}; // class_text()
};

template <MessageData M>
inline constexpr MessageType
    message_type_of{.identity = class_identity<M>(), .size = static_cast<u32>(sizeof(M)), .text = class_text<M>()};

// A function of an actor or a behavior that takes one type of message. It holds nothing that has to be freed.
struct MessageHandler
{
    u64 message{0};  // class_identity()
    u64 function{0}; // tells the functions apart; their addresses don't, since a linker may merge equal ones
    void (*call)(void *receiver, const void *message){nullptr};
};

template <class C, class M>
auto message_of(void (C::*)(const M &)) -> std::type_identity<M>;
template <class C, class M>
auto message_of(void (C::*)(const M &) const) -> std::type_identity<M>;

template <auto Handler>
consteval auto function_identity() -> u64
{
#if defined(_MSC_VER) && !defined(__clang__)
    return reflect::name_hash(__FUNCSIG__);
#else
    return reflect::name_hash(__PRETTY_FUNCTION__);
#endif
}

// Root is Actor or Behavior, which is what the engine calls the handler with; Self is the class that has it.
template <auto Handler, class Root, class Self>
[[nodiscard]] constexpr auto handler_of() -> MessageHandler
{
    using message = decltype(message_of(Handler))::type;
    static_assert(MessageData<message>, "a message is a struct of plain data");
    return {
        .message = class_identity<message>(),
        .function = function_identity<Handler>(),
        .call = [](void *const receiver, const void *const data) -> void
        {
            Self &self{*static_cast<Self *>(static_cast<Root *>(receiver))};
            std::invoke(Handler, self, *static_cast<const message *>(data));
        }};
}

}
}
