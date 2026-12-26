// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/Id.h"
#include "../Common/PrimitiveTypes.h"
#include "../Core/Log.h"
#include "../ECS/Ecs.h"
#include "../Utilities/MathTypes.h"
#include "GameEntity.h"
#include "Messages.h"
#include "Reflection.h"
#include "TransformComponent.h"

#include <format>
#include <functional>
#include <memory>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// Actors: the objects that game code and the editor work with, on top of the ECS.
//
// An actor has a tree of parts and a list of behaviors. Every part owns one entity: its transform, relative to the part
// it is attached to, and its data. The first part is the root, and its transform is the actor's. Behaviors are logic
// without a place in the world. The engine's systems see only the entities, and the objects keep no copy of what the
// entities hold.
//
//     PRIMAL_ACTOR()
//     class Turret : public actor::Actor
//     {
//         PRIMAL_GENERATED_BODY()
//       public:
//         explicit Turret(const actor::ActorInit &init) : Actor{init}
//         {
//             add_part("Base");
//             _head = add_part("Head", {.position = {.x = 0.f, .y = 2.f, .z = 0.f}});
//         }
//         auto update(f32 dt) -> void override { ... }
//
//       private:
//         actor::Part *_head{nullptr};
//     };
//
//     const actor::ActorRef<Turret> turret{actor::spawn<Turret>({.name = "Turret"})};
//
// PRIMAL_ACTOR(), PRIMAL_PART() and PRIMAL_BEHAVIOR() register a class by its name, or by .name = "...", with its
// PRIMAL_PROPERTY() fields (Reflection.h): the editor and files make it from that name. PRIMAL_GENERATED_BODY() comes
// first in the class, and what follows it is private. A class that the generator can't see (a template, or a class in a
// function) says PRIMAL_ACTOR_CLASS(Self, Base) there instead, without a marker, and isn't registered.
//
// When something is made or removed:
// - Between frames and at a frame's sync point (constructors and begin_play() run there), spawn(), add_part() and
//   add_behavior() act right away. In update() and late_update(), spawn() waits for the next sync point, and the
//   queue_add_*() functions take the place of add_*().
// - destroy(), remove_part() and remove_behavior() act right away between frames, and wait for the next sync point
//   inside a frame. Called from a constructor or an end_play() between frames, they wait until that has returned. So an
//   object can always destroy itself, and its code runs to the end.
//
// Everything here is for the frame thread, except send() (Messages.h), and that destroy() may be called from any thread
// inside a frame.
namespace primal::actor
{

DEFINE_TYPED_ID(ActorId);

// On the entity of every part. Entities without it are plain entities.
struct ActorOwner
{
    ActorId actor{id::invalid_id};
};

class Actor;
class Part;
class Behavior;
struct ActorAccess;
struct MessageAccess;

namespace detail
{

// log_info("lost {}", target) of an actor or a behavior: the message starts with the object's name.
template <class Self>
class LogHelpers
{
  public:
    template <typename... Args>
    auto log_debug(const log::detail::Format<std::type_identity_t<Args>...> format, Args &&...args) const -> void
    {
        if constexpr (log::Level::debug >= log::compiled_level)
        {
            write(log::Level::debug, format.location, std::format(format.format, std::forward<Args>(args)...));
        }
    }
    template <typename... Args>
    auto log_info(const log::detail::Format<std::type_identity_t<Args>...> format, Args &&...args) const -> void
    {
        if constexpr (log::Level::info >= log::compiled_level)
        {
            write(log::Level::info, format.location, std::format(format.format, std::forward<Args>(args)...));
        }
    }
    template <typename... Args>
    auto log_warning(const log::detail::Format<std::type_identity_t<Args>...> format, Args &&...args) const -> void
    {
        write(log::Level::warning, format.location, std::format(format.format, std::forward<Args>(args)...));
    }
    template <typename... Args>
    auto log_error(const log::detail::Format<std::type_identity_t<Args>...> format, Args &&...args) const -> void
    {
        write(log::Level::error, format.location, std::format(format.format, std::forward<Args>(args)...));
    }

  private:
    friend Self;
    LogHelpers() = default;

    auto write(const log::Level level, const std::source_location &location, const std::string_view text) const -> void
    {
        static_cast<const Self &>(*this).log_message(level, location, text);
    }
};

// Around the constructor of a part or a behavior and the code that stores the object: when the constructor destroys its
// actor, that waits until the end of this.
class ConstructionScope
{
  public:
    PRIMAL_API ConstructionScope();
    PRIMAL_API ~ConstructionScope();
    DISABLE_COPY_AND_MOVE(ConstructionScope);

    // Whether the actor is still there after what waited was done.
    [[nodiscard]] PRIMAL_API auto end(ActorId actor) -> bool;

  private:
    bool _is_open{true};
};

// &T::update has the type of the class that declares it last, so only a class that overrides it is called every frame.
template <class T, class Base>
constexpr bool overrides_update{!std::is_same_v<decltype(&T::update), decltype(&Base::update)>};
template <class T, class Base>
constexpr bool overrides_late_update{!std::is_same_v<decltype(&T::late_update), decltype(&Base::late_update)>};

struct TickFlags
{
    bool update{false};
    bool late_update{false};
};

template <class T, class Base>
constexpr TickFlags tick_flags_of{.update = overrides_update<T, Base>, .late_update = overrides_late_update<T, Base>};

}

}

// First in the body of an unregistered class derived from Actor, Part or Behavior: its name, and what part<T>(),
// behavior<T>(), find_actors<T>() and the references know it by. A class without it is found as its base class only.
// What follows in the body is private. NOLINTBEGIN(cppcoreguidelines-macro-usage, bugprone-macro-parentheses)
#define PRIMAL_ACTOR_CLASS(Self, Base)                                                                                 \
  public:                                                                                                              \
    [[nodiscard]] auto is_a(const ::u64 class_identity) const -> bool override                                         \
    {                                                                                                                  \
        return class_identity == ::primal::actor::detail::class_identity<Self>() || Base::is_a(class_identity);        \
    }                                                                                                                  \
    [[nodiscard]] auto class_name() const -> ::std::string_view override                                               \
    {                                                                                                                  \
        return #Self;                                                                                                  \
    }                                                                                                                  \
                                                                                                                       \
  private:
// NOLINTEND(cppcoreguidelines-macro-usage, bugprone-macro-parentheses)

namespace primal::actor
{

struct Transform
{
    math::v3 position{};
    math::v4 rotation{.x = 0.f, .y = 0.f, .z = 0.f, .w = 1.f}; // a quaternion
    math::v3 scale{.x = 1.f, .y = 1.f, .z = 1.f};
};

struct SpawnInfo
{
    std::string_view name;
    Transform transform{}; // the root's, in the world
};

// What the engine gives to a constructor, which passes it on to its base class.
struct ActorInit
{
    ActorId id{id::invalid_id};
    std::string_view name;
    Transform transform{};
};

struct PartInit
{
    Actor *owner{nullptr};
    game_entity::EntityId entity{id::invalid_id};
    std::string_view name;
};

struct BehaviorInit
{
    Actor *owner{nullptr};
};

// A piece of an actor with a transform. It lives as long as its actor or until remove_part(), and never moves in
// memory.
class Part
{
  public:
    using primal_root = Part; // what reflection starts from: the type of a field's object
    using primal_type = Part; // the nearest marked class

    PRIMAL_API explicit Part(const PartInit &init);
    // In the header: with a virtual function outside of it, only the engine library would have the vtable.
    virtual ~Part() = default;
    DISABLE_COPY_AND_MOVE(Part);

    [[nodiscard]] virtual auto is_a(const u64 class_identity) const -> bool
    {
        return class_identity == detail::class_identity<Part>();
    }
    [[nodiscard]] virtual auto class_name() const -> std::string_view
    {
        return "actor::Part";
    }

    [[nodiscard]] auto entity() const -> game_entity::Entity
    {
        return game_entity::Entity{_entity};
    }
    [[nodiscard]] auto name() const -> std::string_view
    {
        return _name;
    }
    [[nodiscard]] auto owner() const -> Actor &
    {
        return *_owner;
    }
    // Null for the root.
    [[nodiscard]] auto parent() const -> Part *
    {
        return _parent;
    }
    // Without the actors that are attached to this part.
    [[nodiscard]] auto children() const -> std::span<Part *const>
    {
        return _children;
    }
    [[nodiscard]] auto is_root() const -> bool
    {
        return _parent == nullptr;
    }
    // Whether the constructor of the actor's class made it.
    [[nodiscard]] auto is_default() const -> bool
    {
        return _is_default;
    }

    // Moves this part to another parent in the same actor. False, and logged, for the root, for a part of another actor
    // and for a part that hangs on this one. In update() and late_update() it waits for the next sync point.
    PRIMAL_API auto attach_to(Part &new_parent, transform::KeepWorld keep = transform::KeepWorld::yes) -> bool;

    // In the world; local_*() is relative to the part or actor it is attached to. Writes act right away.
    [[nodiscard]] auto position() const -> math::v3
    {
        return entity().position();
    }
    [[nodiscard]] auto rotation() const -> math::v4
    {
        return entity().rotation();
    }
    [[nodiscard]] auto scale() const -> math::v3
    {
        return entity().scale();
    }
    [[nodiscard]] auto local_position() const -> math::v3
    {
        return entity().local_position();
    }
    [[nodiscard]] auto local_rotation() const -> math::v4
    {
        return entity().local_rotation();
    }
    [[nodiscard]] auto local_scale() const -> math::v3
    {
        return entity().local_scale();
    }
    auto set_position(const math::v3 position) const -> void
    {
        entity().set_position(position);
    }
    auto set_rotation(const math::v4 rotation_quaternion) const -> void
    {
        entity().set_rotation(rotation_quaternion);
    }
    auto set_scale(const math::v3 scale) const -> void
    {
        entity().set_scale(scale);
    }
    auto set_local_position(const math::v3 position) const -> void
    {
        entity().set_local_position(position);
    }
    auto set_local_rotation(const math::v4 rotation_quaternion) const -> void
    {
        entity().set_local_rotation(rotation_quaternion);
    }
    auto set_local_scale(const math::v3 scale) const -> void
    {
        entity().set_local_scale(scale);
    }

    // The entity's components, as in Entity.
    template <ecs::ComponentData T>
    [[nodiscard]] auto get() const -> const T *
    {
        return entity().get<T>();
    }
    template <ecs::ComponentData T>
    [[nodiscard]] auto write() const -> T *
    {
        return entity().write<T>();
    }
    template <ecs::ComponentData T>
    [[nodiscard]] auto has() const -> bool
    {
        return entity().has<T>();
    }

  private:
    friend class Actor;
    friend struct ActorAccess;

    Actor *_owner;
    game_entity::EntityId _entity;
    std::string _name;
    Part *_parent{nullptr};
    std::vector<Part *> _children;
    bool _is_default{false};
};

// Logic of an actor. Only a class that overrides update() or late_update() has it called.
class Behavior : public detail::LogHelpers<Behavior>
{
  public:
    using primal_root = Behavior;
    using primal_type = Behavior;

    PRIMAL_API explicit Behavior(const BehaviorInit &init);
    virtual ~Behavior() = default;
    DISABLE_COPY_AND_MOVE(Behavior);

    [[nodiscard]] virtual auto is_a(const u64 class_identity) const -> bool
    {
        return class_identity == detail::class_identity<Behavior>();
    }
    [[nodiscard]] virtual auto class_name() const -> std::string_view
    {
        return "actor::Behavior";
    }

    // At the sync point after it was added; a new actor's behaviors begin before the actor does.
    virtual auto begin_play() -> void
    {
    }
    // Each frame after its actor's.
    virtual auto update(f32) -> void
    {
    }
    // After the update() of every script, actor and system.
    virtual auto late_update(f32) -> void
    {
    }
    // Before it is removed, if it began. The last behavior ends first, and the actor after its behaviors.
    virtual auto end_play() -> void
    {
    }

    [[nodiscard]] auto owner() const -> Actor &
    {
        return *_owner;
    }
    [[nodiscard]] auto is_playing() const -> bool
    {
        return _is_playing;
    }

  protected:
    // As Actor::on_message().
    template <auto Handler, class Self>
    auto on_message(this Self &self) -> void
    {
        static_cast<Behavior &>(self).add_handler(detail::handler_of<Handler, Behavior, Self>());
    }

  private:
    friend class Actor;
    friend struct ActorAccess;
    friend struct MessageAccess;
    friend class detail::LogHelpers<Behavior>;

    PRIMAL_API auto add_handler(const detail::MessageHandler &handler) -> void;

    PRIMAL_API auto log_message(log::Level level, const std::source_location &location, std::string_view text) const
        -> void;

    Actor *_owner;
    u64 _number{0}; // never used again, unlike an address: a queued removal names the behavior with it
    detail::TickFlags _ticks{};
    bool _is_playing{false};
    std::vector<detail::MessageHandler> _message_handlers;
};

// A reference that knows when its actor is gone. get() is null then, before a queued spawn is done, and when the actor
// isn't a T.
template <class T>
class ActorRef
{
  public:
    static constexpr reflect::FieldType reference_type{reflect::FieldType::actor_ref};
    [[nodiscard]] static consteval auto referenced_class() -> u64
    {
        return detail::class_identity<T>();
    }

    constexpr ActorRef() = default;
    constexpr explicit ActorRef(const ActorId id)
        : _id{id}
    {
    }
    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions): a pointer converts to its reference.
    ActorRef(const T *actor);

    [[nodiscard]] auto get() const -> T *;
    [[nodiscard]] constexpr auto id() const -> ActorId
    {
        return _id;
    }
    // Whether it was set, also when the actor is gone.
    [[nodiscard]] constexpr auto is_set() const -> bool
    {
        return id::is_valid(_id);
    }

  private:
    ActorId _id{id::invalid_id};
};

// The same for a part of any actor.
template <class T>
class PartRef
{
  public:
    static constexpr reflect::FieldType reference_type{reflect::FieldType::part_ref};
    [[nodiscard]] static consteval auto referenced_class() -> u64
    {
        return detail::class_identity<T>();
    }

    constexpr PartRef() = default;
    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions): a pointer converts to its reference.
    PartRef(const T *const part)
        : _entity{part != nullptr ? part->entity().get_id() : game_entity::EntityId{id::invalid_id}}
    {
    }

    [[nodiscard]] auto get() const -> T *;
    [[nodiscard]] constexpr auto entity() const -> game_entity::EntityId
    {
        return _entity;
    }
    [[nodiscard]] constexpr auto is_set() const -> bool
    {
        return id::is_valid(_entity);
    }

  private:
    game_entity::EntityId _entity{id::invalid_id};
};

// Names a prefab: an actor that was set up in the editor. Unlike the other references it says nothing about whether the
// prefab is there.
class PrefabRef
{
  public:
    constexpr PrefabRef() = default;
    constexpr explicit PrefabRef(const std::string_view name)
        : _name_hash{name.empty() ? 0 : reflect::name_hash(name)}
    {
    }
    constexpr explicit PrefabRef(const u64 name_hash)
        : _name_hash{name_hash}
    {
    }

    [[nodiscard]] constexpr auto name_hash() const -> u64
    {
        return _name_hash;
    }
    [[nodiscard]] constexpr auto is_set() const -> bool
    {
        return _name_hash != 0;
    }
    [[nodiscard]] constexpr auto operator==(const PrefabRef &) const -> bool = default;

  private:
    u64 _name_hash{0};
};

// Use it as it is, or derive a class for the actor's logic. Actors are updated in the order they were spawned, each one
// followed by its behaviors.
class Actor : public detail::LogHelpers<Actor>
{
  public:
    using primal_root = Actor;
    using primal_type = Actor;

    PRIMAL_API explicit Actor(const ActorInit &init);
    virtual ~Actor() = default;
    DISABLE_COPY_AND_MOVE(Actor);

    [[nodiscard]] virtual auto is_a(const u64 class_identity) const -> bool
    {
        return class_identity == detail::class_identity<Actor>();
    }
    [[nodiscard]] virtual auto class_name() const -> std::string_view
    {
        return "actor::Actor";
    }

    // As in Behavior. Without frames, as in the editor, nothing plays.
    virtual auto begin_play() -> void
    {
    }
    virtual auto update(f32) -> void
    {
    }
    virtual auto late_update(f32) -> void
    {
    }
    virtual auto end_play() -> void
    {
    }

    [[nodiscard]] auto id() const -> ActorId
    {
        return _id;
    }
    [[nodiscard]] auto name() const -> std::string_view
    {
        return _name;
    }
    [[nodiscard]] auto is_playing() const -> bool
    {
        return _is_playing;
    }

    // An actor whose constructor adds no part gets a plain one named "Root", so only a constructor can see null here.
    [[nodiscard]] auto root() const -> Part *
    {
        return _parts.empty() ? nullptr : _parts.front().get();
    }
    [[nodiscard]] auto parts() const -> std::span<Part *const>
    {
        return _part_list;
    }
    // The part of that name. Null, and logged, when there is none or it isn't a T.
    template <class T = Part>
    [[nodiscard]] auto part(std::string_view name) const -> T *;
    template <class T>
    [[nodiscard]] auto parts_of() const -> std::vector<T *>;
    // Null when the entity isn't one of this actor's.
    [[nodiscard]] PRIMAL_API auto part_of(game_entity::EntityId entity) const -> Part *;

    // Adds a part to the root, or to `parent`. The first part becomes the root and gets the actor's transform instead
    // of `local`. Null, and logged, when the name is empty or taken. Null too when T's constructor destroyed the actor.
    // The arguments go to that constructor after its PartInit.
    template <class T = Part, class... Args>
    auto add_part(std::string_view name, const Transform &local = {}, Part *parent = nullptr, Args &&...args) -> T *;
    // At the next sync point. Nothing is added when the parent is gone by then.
    template <class T = Part>
    auto queue_add_part(std::string_view name, const Transform &local = {}, Part *parent = nullptr) -> void;
    // The same for a class that is known by its registration. Null, and logged, when `type` isn't a part class, needs
    // more than a PartInit, or its library was unloaded.
    PRIMAL_API auto add_part_by_type(
        const reflect::TypeInfo &type,
        std::string_view name,
        const Transform &local = {},
        Part *parent = nullptr) -> Part *;
    PRIMAL_API auto queue_add_part_by_type(
        const reflect::TypeInfo &type,
        std::string_view name,
        const Transform &local = {},
        Part *parent = nullptr) -> void;
    // Removes a part and the parts on it, but never the root. Other actors on them stay where they are in the world.
    PRIMAL_API auto remove_part(Part &part) -> void;

    [[nodiscard]] auto behaviors() const -> std::span<Behavior *const>
    {
        return _behavior_list;
    }
    // The first one that is a T, or null.
    template <class T>
    [[nodiscard]] auto behavior() const -> T *;
    // The arguments go to T's constructor after its BehaviorInit. Null when that destroyed the actor.
    template <class T, class... Args>
    auto add_behavior(Args &&...args) -> T *;
    template <class T>
    auto queue_add_behavior() -> void;
    // As add_part_by_type().
    PRIMAL_API auto add_behavior_by_type(const reflect::TypeInfo &type) -> Behavior *;
    PRIMAL_API auto queue_add_behavior_by_type(const reflect::TypeInfo &type) -> void;
    PRIMAL_API auto remove_behavior(Behavior &behavior) -> void;

    [[nodiscard]] auto position() const -> math::v3
    {
        return root()->position();
    }
    [[nodiscard]] auto rotation() const -> math::v4
    {
        return root()->rotation();
    }
    [[nodiscard]] auto scale() const -> math::v3
    {
        return root()->scale();
    }
    auto set_position(const math::v3 position) const -> void
    {
        root()->set_position(position);
    }
    auto set_rotation(const math::v4 rotation_quaternion) const -> void
    {
        root()->set_rotation(rotation_quaternion);
    }
    auto set_scale(const math::v3 scale) const -> void
    {
        root()->set_scale(scale);
    }

    // Hangs this actor on a part of another one: a sword on a hand. It stays an actor of its own, and when the other
    // actor goes it stays where it is in the world. False, and logged, for a part of this actor or of one that hangs on
    // it. In update() and late_update() it waits for the next sync point.
    PRIMAL_API auto attach_to(Part &part, transform::KeepWorld keep = transform::KeepWorld::yes) -> bool;
    PRIMAL_API auto detach(transform::KeepWorld keep = transform::KeepWorld::yes) -> void;
    // The part it hangs on, or null.
    [[nodiscard]] PRIMAL_API auto attached_to() const -> Part *;

    // See actor::destroy().
    PRIMAL_API auto destroy() const -> void;

  protected:
    // Has a function of this class called for each message of its type that is sent to the actor, from now on:
    // on_message<&Car::driver_entered>(). A constructor is the usual place. The actor's handlers are called before
    // those of its behaviors.
    template <auto Handler, class Self>
    auto on_message(this Self &self) -> void
    {
        static_cast<Actor &>(self).add_handler(detail::handler_of<Handler, Actor, Self>());
    }

  private:
    friend struct ActorAccess;
    friend struct MessageAccess;
    friend class Part;
    friend class detail::LogHelpers<Actor>;

    PRIMAL_API auto log_message(log::Level level, const std::source_location &location, std::string_view text) const
        -> void;
    [[nodiscard]] PRIMAL_API auto find_part(std::string_view name) const -> Part *;
    PRIMAL_API auto log_missing_part(std::string_view name) const -> void;
    // An invalid id when the part can't be added.
    [[nodiscard]] PRIMAL_API auto create_part_entity(std::string_view name, const Transform &local, const Part *parent)
        -> game_entity::EntityId;
    PRIMAL_API auto store_part(std::unique_ptr<Part> part, Part *parent) -> void;
    [[nodiscard]] PRIMAL_API auto can_add_behavior() const -> bool;
    PRIMAL_API auto store_behavior(std::unique_ptr<Behavior> behavior, detail::TickFlags ticks) -> void;
    PRIMAL_API auto queue_change(std::move_only_function<void(Actor &)> change) const -> void;
    PRIMAL_API auto add_handler(const detail::MessageHandler &handler) -> void;

    ActorId _id;
    std::string _name;
    Transform _spawn_transform;
    std::vector<std::unique_ptr<Part>> _parts;
    std::vector<Part *> _part_list; // the same parts, for parts()
    std::vector<std::unique_ptr<Behavior>> _behaviors;
    std::vector<Behavior *> _behavior_list;
    detail::TickFlags _ticks{};
    bool _is_playing{false};
    std::vector<detail::MessageHandler> _message_handlers;
};

namespace detail
{

using actor_creator = std::move_only_function<std::unique_ptr<Actor>(const ActorInit &init)>;

// Finishes an actor that was just constructed, before it gets a default root or begins play.
struct BuildStep
{
    std::move_only_function<void(Actor &actor)> run;
};

// The step is moved from.
PRIMAL_API auto spawn(const SpawnInfo &info, actor_creator creator, TickFlags ticks, BuildStep *step = nullptr)
    -> ActorId;
[[nodiscard]] PRIMAL_API auto find(ActorId id) -> Actor *;
// In the order they were spawned.
[[nodiscard]] PRIMAL_API auto all() -> std::vector<Actor *>;

PRIMAL_API auto send(ActorId receiver, const MessageType &type, const void *message) -> void;

}

// Spawns a T, made from an ActorInit and the arguments. Inside a frame the arguments wait for the next sync point too:
// they are copied or moved, but what they point to is not. The reference is empty when the actor destroyed itself in
// its constructor, and while destroy_all() runs.
template <class T = Actor, class... Args>
auto spawn(const SpawnInfo &info = {}, Args &&...args) -> ActorRef<T>
{
    static_assert(std::is_base_of_v<Actor, T>, "spawn<T>(): T must be an actor class");
    return ActorRef<T>{detail::spawn(
        info,
        [... arguments = std::forward<Args>(args)](const ActorInit &init) mutable -> std::unique_ptr<Actor>
        { return std::make_unique<T>(init, std::move(arguments)...); },
        detail::tick_flags_of<T, Actor>)};
}

// Spawns an actor of a registered class, like spawn<T>(). The reference is empty, and it is logged, when the class is
// unknown, isn't an actor class, needs more than an ActorInit, or its library was unloaded.
PRIMAL_API auto spawn_by_type(const reflect::TypeInfo &type, const SpawnInfo &info = {}) -> ActorRef<Actor>;
PRIMAL_API auto spawn_by_name(std::string_view class_name, const SpawnInfo &info = {}) -> ActorRef<Actor>;

// Spawns a copy of a prefab, like spawn(). Without a name in `info` it gets the prefab's. The reference is empty, and
// it is logged, when no prefab of that name is loaded.
PRIMAL_API auto spawn_prefab(PrefabRef prefab, const SpawnInfo &info = {}) -> ActorRef<Actor>;

// Ends the actor's play and removes it with its entities. Plain entities on them go too; other actors on them stay
// where they are in the world. Nothing happens when it is gone already.
PRIMAL_API auto destroy(ActorId id) -> void;
// Every actor, the newest first, between frames. For the end of a game: before its scripts end, and before the library
// that has the actors' classes is unloaded.
PRIMAL_API auto destroy_all() -> void;

// Sends a copy of the message to an actor, whose handlers get it at the next sync point (Messages.h). An actor that was
// spawned in this frame gets it too; for one that is gone by then nothing happens. When neither the actor nor a
// behavior handles it, that is logged. From any thread.
template <MessageData M>
auto send(const ActorId receiver, const M &message) -> void
{
    detail::send(receiver, detail::message_type_of<M>, &message);
}
template <class T, MessageData M>
auto send(const ActorRef<T> receiver, const M &message) -> void
{
    detail::send(receiver.id(), detail::message_type_of<M>, &message);
}
template <MessageData M>
auto send(const Actor &receiver, const M &message) -> void
{
    detail::send(receiver.id(), detail::message_type_of<M>, &message);
}

// The actor whose part has this entity, or null for a plain one.
[[nodiscard]] PRIMAL_API auto owner_of(game_entity::EntityId entity) -> Actor *;
[[nodiscard]] PRIMAL_API auto actor_count() -> u32;

// In the order they were spawned.
template <class T>
[[nodiscard]] auto find_actors() -> std::vector<T *>
{
    std::vector<T *> found;
    for (Actor *const actor : detail::all())
    {
        if (actor->is_a(detail::class_identity<T>()))
        {
            found.push_back(static_cast<T *>(actor));
        }
    }
    return found;
}

template <class T>
ActorRef<T>::ActorRef(const T *const actor)
    : _id{actor != nullptr ? actor->id() : ActorId{id::invalid_id}}
{
}

template <class T>
auto ActorRef<T>::get() const -> T *
{
    Actor *const actor{detail::find(_id)};
    return actor != nullptr && actor->is_a(detail::class_identity<T>()) ? static_cast<T *>(actor) : nullptr;
}

template <class T>
auto PartRef<T>::get() const -> T *
{
    const Actor *const actor{owner_of(_entity)};
    Part *const part{actor != nullptr ? actor->part_of(_entity) : nullptr};
    return part != nullptr && part->is_a(detail::class_identity<T>()) ? static_cast<T *>(part) : nullptr;
}

template <class T>
auto Actor::part(const std::string_view name) const -> T *
{
    Part *const found{find_part(name)};
    if (found == nullptr || !found->is_a(detail::class_identity<T>()))
    {
        log_missing_part(name);
        return nullptr;
    }
    return static_cast<T *>(found);
}

template <class T>
auto Actor::parts_of() const -> std::vector<T *>
{
    std::vector<T *> found;
    for (Part *const part : _part_list)
    {
        if (part->is_a(detail::class_identity<T>()))
        {
            found.push_back(static_cast<T *>(part));
        }
    }
    return found;
}

template <class T, class... Args>
auto Actor::add_part(const std::string_view name, const Transform &local, Part *const parent, Args &&...args) -> T *
{
    static_assert(std::is_base_of_v<Part, T>, "add_part<T>(): T must be a part class");
    const game_entity::EntityId entity{create_part_entity(name, local, parent)};
    if (!id::is_valid(entity))
    {
        return nullptr;
    }
    detail::ConstructionScope scope{};
    auto part{
        std::make_unique<T>(PartInit{.owner = this, .entity = entity, .name = name}, std::forward<Args>(args)...)};
    T *const added{part.get()};
    store_part(std::move(part), parent);
    return scope.end(_id) ? added : nullptr;
}

template <class T>
auto Actor::queue_add_part(const std::string_view name, const Transform &local, Part *const parent) -> void
{
    queue_change(
        [part_name = std::string{name}, local, parent_ref = PartRef<Part>{parent}](Actor &self)
        {
            Part *const new_parent{parent_ref.get()};
            if (parent_ref.is_set() && new_parent == nullptr)
            {
                self.log_warning("the part {} isn't added: its parent is gone", part_name);
                return;
            }
            self.add_part<T>(part_name, local, new_parent);
        });
}

template <class T>
auto Actor::behavior() const -> T *
{
    for (Behavior *const behavior : _behavior_list)
    {
        if (behavior->is_a(detail::class_identity<T>()))
        {
            return static_cast<T *>(behavior);
        }
    }
    return nullptr;
}

template <class T, class... Args>
auto Actor::add_behavior(Args &&...args) -> T *
{
    static_assert(std::is_base_of_v<Behavior, T>, "add_behavior<T>(): T must be a behavior class");
    if (!can_add_behavior())
    {
        return nullptr;
    }
    detail::ConstructionScope scope{};
    auto behavior{std::make_unique<T>(BehaviorInit{.owner = this}, std::forward<Args>(args)...)};
    T *const added{behavior.get()};
    store_behavior(std::move(behavior), detail::tick_flags_of<T, Behavior>);
    return scope.end(_id) ? added : nullptr;
}

template <class T>
auto Actor::queue_add_behavior() -> void
{
    queue_change([](Actor &self) { self.add_behavior<T>(); });
}

namespace detail
{

template <class Self>
constexpr auto spawner_of() -> reflect::actor_spawner
{
    if constexpr (std::is_constructible_v<Self, const ActorInit &>)
    {
        return [](const SpawnInfo &info, BuildStep *const step) -> u32
        {
            return detail::spawn( // not the template of the same name
                info,
                [](const ActorInit &init) -> std::unique_ptr<Actor> { return std::make_unique<Self>(init); },
                tick_flags_of<Self, Actor>,
                step);
        };
    }
    else
    {
        return nullptr;
    }
}

template <class Self>
constexpr auto part_adder_of() -> reflect::part_adder
{
    if constexpr (std::is_constructible_v<Self, const PartInit &>)
    {
        return [](Actor &owner, const std::string_view name, const Transform &local, Part *const parent) -> Part *
        { return owner.add_part<Self>(name, local, parent); };
    }
    else
    {
        return nullptr;
    }
}

template <class Self>
constexpr auto behavior_adder_of() -> reflect::behavior_adder
{
    if constexpr (std::is_constructible_v<Self, const BehaviorInit &>)
    {
        return [](Actor &owner) -> Behavior * { return owner.add_behavior<Self>(); };
    }
    else
    {
        return nullptr;
    }
}

// The generated body calls it from a static member of the class. Base is the class's first base class.
template <class Self, class Base, reflect::TypeKind kind>
auto register_class(const char *const name, auto (*const fields)()->std::span<const reflect::FieldInfo>) -> u8
{
    static_assert(std::is_base_of_v<Base, Self>);
    reflect::TypeInfo type{
        .name = name,
        .name_hash = reflect::name_hash(name),
        .kind = kind,
        .size = static_cast<u32>(sizeof(Self)),
        .alignment = static_cast<u32>(alignof(Self)),
        .fields = fields(),
        .class_identity = class_identity<Self>(),
        .base_class = std::is_same_v<Self, Base> ? 0 : class_identity<typename Base::primal_type>(),
        .identity = reflect::detail::type_identity<Self>()};
    if constexpr (kind == reflect::TypeKind::actor)
    {
        static_assert(std::is_base_of_v<Actor, Self>, "A PRIMAL_ACTOR() derives from actor::Actor");
        type.spawn_actor = spawner_of<Self>();
    }
    else if constexpr (kind == reflect::TypeKind::part)
    {
        static_assert(std::is_base_of_v<Part, Self>, "A PRIMAL_PART() derives from actor::Part");
        type.add_part = part_adder_of<Self>();
    }
    else
    {
        static_assert(kind == reflect::TypeKind::behavior, "Other types register with reflect::detail");
        static_assert(std::is_base_of_v<Behavior, Self>, "A PRIMAL_BEHAVIOR() derives from actor::Behavior");
        type.add_behavior = behavior_adder_of<Self>();
    }
    static const reflect::TypeInfo info{type}; // the registry keeps a pointer to it
    return reflect::register_type(info) != u32_invalid_id ? 1 : 0;
}

}

}
