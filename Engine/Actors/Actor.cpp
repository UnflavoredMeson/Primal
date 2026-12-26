// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "../EngineAPI/Actor.h"

#include "../Components/Entity.h"
#include "../Components/Transform.h"
#include "../EngineAPI/RenderParts.h" // registers the engine's parts
#include "ActorSystem.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <deque>
#include <iterator>
#include <mutex>

import primal.frame;

namespace primal::actor
{
namespace
{

auto no_fields() -> std::span<const reflect::FieldInfo>
{
    return {};
}

// Registered by hand: they are what the generated bodies build on.
[[maybe_unused]] const u8 actor_registration{
    detail::register_class<Actor, Actor, reflect::TypeKind::actor>("actor::Actor", &no_fields)};
[[maybe_unused]] const u8 part_registration{
    detail::register_class<Part, Part, reflect::TypeKind::part>("actor::Part", &no_fields)};

struct Slot
{
    std::unique_ptr<Actor> actor; // null while the slot is free, and until a queued spawn is done
    ActorId id{id::invalid_id};   // the one of this actor, or of the next one in a free slot
    u32 order_index{0};
};

using change_function = std::move_only_function<void(Actor &)>;

// Something to do later with an actor. A command for one that is gone by then does nothing.
struct Command
{
    enum class Kind : u8
    {
        spawn,
        destroy,
        change,
    };
    Kind kind{Kind::destroy};
    ActorId id{id::invalid_id};
    change_function change;
    // For a spawn:
    std::string name;
    Transform transform{};
    detail::actor_creator creator;
    detail::TickFlags ticks{};
    detail::BuildStep step;
};

struct State
{
    std::vector<Slot> slots;
    std::deque<u32> free_slots;
    // The actors in the order they were spawned. A removed one leaves an invalid id; they are cleaned out together, so
    // that removing an actor costs the same wherever it is in the list.
    std::vector<ActorId> order;
    u32 order_gaps{0};
    u64 removal_steps{0};
    std::vector<ActorId> ticking; // those of `order` with something to update
    bool is_ticking_current{true};
    std::vector<ActorId> begin_pending;
    u64 next_behavior_number{1};                // 0 is none
    std::vector<u64> behaviors_in_construction; // not in their actor's list yet

    std::mutex queue_mutex;
    std::vector<Command> queue; // for the next sync point

    // Between frames, destroying an object while one of its own functions runs would pull it away from under them. So
    // while constructors, end_play() and destructors run, removals go here, until the outermost of them has returned.
    std::deque<Command> deferred;
    u32 running_callbacks{0};
    bool is_destroying_all{false};
};

auto state() -> State &
{
    static State instance{};
    return instance;
}

class CallbackScope
{
  public:
    CallbackScope()
    {
        ++state().running_callbacks;
    }
    ~CallbackScope()
    {
        --state().running_callbacks;
    }
    DISABLE_COPY_AND_MOVE(CallbackScope);
};

// The slot moves when an actor is spawned: don't keep the pointer over a call into an actor's code.
auto slot_of(const ActorId id) -> Slot *
{
    if (!id::is_valid(id))
    {
        return nullptr;
    }
    State &s{state()};
    const u32 index{id::index(id)};
    return index < s.slots.size() && s.slots[index].id == id ? &s.slots[index] : nullptr;
}

auto reserve_slot() -> ActorId
{
    State &s{state()};
    if (!s.free_slots.empty())
    {
        const u32 index{s.free_slots.front()};
        s.free_slots.pop_front();
        return s.slots[index].id;
    }
    const ActorId id{static_cast<id::id_type>(s.slots.size())};
    s.slots.push_back({.actor = nullptr, .id = id});
    return id;
}

// Returns the actor for the caller to delete, since its destructor may use the slots.
auto release_slot(Slot &slot) -> std::unique_ptr<Actor>
{
    std::unique_ptr<Actor> actor{std::move(slot.actor)};
    const ActorId old{slot.id};
    if (id::generation(old) < id::max_generation)
    {
        slot.id = ActorId{id::new_generation(old)};
        state().free_slots.push_back(id::index(old));
    }
    else
    {
        slot.id = ActorId{id::invalid_id}; // used up: another actor here would get the id of an old one
    }
    return actor;
}

auto add_to_order(Slot &slot) -> void
{
    State &s{state()};
    slot.order_index = static_cast<u32>(s.order.size());
    s.order.push_back(slot.id);
}

auto remove_from_order(const Slot &slot) -> void
{
    State &s{state()};
    s.order[slot.order_index] = ActorId{id::invalid_id};
    ++s.order_gaps;
    ++s.removal_steps;
    while (!s.order.empty() && !id::is_valid(s.order.back()))
    {
        s.order.pop_back();
        --s.order_gaps;
        ++s.removal_steps;
    }
    if (s.order_gaps <= s.order.size() / 2)
    {
        return;
    }
    s.removal_steps += s.order.size();
    std::erase_if(s.order, [](const ActorId id) { return !id::is_valid(id); });
    s.order_gaps = 0;
    for (u32 i{0}; i < s.order.size(); ++i)
    {
        slot_of(s.order[i])->order_index = i;
    }
}

auto is_in_frame() -> bool
{
    return frame::phase() != frame::Phase::between_frames;
}

auto queue(Command command) -> void
{
    State &s{state()};
    const std::scoped_lock lock{s.queue_mutex};
    s.queue.push_back(std::move(command));
}

auto run(Command &command) -> void;

// What waited for a callback, now that none runs.
auto run_deferred() -> void
{
    State &s{state()};
    while (s.running_callbacks == 0 && !s.deferred.empty())
    {
        Command command{std::move(s.deferred.front())};
        s.deferred.pop_front();
        run(command);
    }
}

// Runs a removal now, or when it can't pull an object away from under its own function.
auto run_or_wait(Command command) -> void
{
    State &s{state()};
    if (is_in_frame())
    {
        queue(std::move(command));
    }
    else if (s.running_callbacks != 0)
    {
        s.deferred.push_back(std::move(command));
    }
    else
    {
        run(command);
        run_deferred();
    }
}

auto transform_info(const Transform &transform) -> transform::InitInfo
{
    const auto &[position, rotation, scale]{transform};
    return {
        .position = {position.x, position.y, position.z},
        .rotation = {rotation.x, rotation.y, rotation.z, rotation.w},
        .scale = {scale.x, scale.y, scale.z}};
}

}

// What the runtime needs from the classes' private members.
struct ActorAccess
{
    static auto ticks(const Actor &actor) -> bool
    {
        return actor._ticks.update || actor._ticks.late_update ||
               std::ranges::any_of(
                   actor._behavior_list,
                   [](const Behavior *const behavior)
                   { return behavior->_ticks.update || behavior->_ticks.late_update; });
    }

    static auto has_behavior(const Actor &actor, const u64 number) -> bool
    {
        return std::ranges::contains(actor._behavior_list, number, &Behavior::_number);
    }

    static auto set_ticks(Actor &actor, const detail::TickFlags ticks) -> void
    {
        actor._ticks = ticks;
    }

    static auto mark_default_parts(const Actor &actor) -> void
    {
        for (Part *const part : actor._part_list)
        {
            part->_is_default = true;
        }
    }

    static auto begin_play(Actor &actor) -> void
    {
        // By index: a begin_play() may add behaviors, which begin here too.
        for (size_t i{0}; i < actor._behavior_list.size(); ++i)
        {
            Behavior &behavior{*actor._behavior_list[i]};
            if (!behavior._is_playing)
            {
                behavior._is_playing = true;
                behavior.begin_play();
            }
        }
        if (!actor._is_playing)
        {
            actor._is_playing = true;
            actor.begin_play();
        }
    }

    static auto end_play(Behavior &behavior) -> void
    {
        if (behavior._is_playing)
        {
            behavior._is_playing = false;
            behavior.end_play();
        }
    }

    static auto end_play(Actor &actor) -> void
    {
        for (size_t i{actor._behavior_list.size()}; i > 0; --i)
        {
            end_play(*actor._behavior_list[i - 1]);
        }
        if (actor._is_playing)
        {
            actor._is_playing = false;
            actor.end_play();
        }
    }

    static auto update(Actor &actor, const f32 dt) -> void
    {
        if (actor._is_playing && actor._ticks.update)
        {
            actor.update(dt);
        }
        for (Behavior *const behavior : actor._behavior_list)
        {
            if (behavior->_is_playing && behavior->_ticks.update)
            {
                behavior->update(dt);
            }
        }
    }

    static auto late_update(Actor &actor, const f32 dt) -> void
    {
        if (actor._is_playing && actor._ticks.late_update)
        {
            actor.late_update(dt);
        }
        for (Behavior *const behavior : actor._behavior_list)
        {
            if (behavior->_is_playing && behavior->_ticks.late_update)
            {
                behavior->late_update(dt);
            }
        }
    }

    // Removes the part, the parts on it and their entities.
    static auto remove_part(Actor &actor, const game_entity::EntityId entity) -> void
    {
        Part *const part{actor.part_of(entity)};
        if (part == nullptr)
        {
            return;
        }
        game_entity::detail::remove_owned(entity, actor._id);

        std::vector<Part *> removed{part};
        for (size_t i{0}; i < removed.size(); ++i)
        {
            const std::vector<Part *> &children{removed[i]->_children};
            removed.insert(removed.end(), children.begin(), children.end());
        }
        std::erase(part->_parent->_children, part);
        std::erase_if(actor._part_list, [&](const Part *const p) { return std::ranges::contains(removed, p); });
        std::vector<std::unique_ptr<Part>> objects;
        for (std::unique_ptr<Part> &owned : actor._parts)
        {
            if (std::ranges::contains(removed, owned.get()))
            {
                objects.push_back(std::move(owned));
            }
        }
        std::erase(actor._parts, nullptr);
        const CallbackScope scope{};
        objects.clear();
    }

    static auto remove_behavior(Actor &actor, const u64 number) -> void
    {
        const auto found{std::ranges::find(actor._behaviors, number, [](const auto &b) { return b->_number; })};
        if (found == actor._behaviors.end())
        {
            return;
        }
        Behavior *const behavior{found->get()};
        const CallbackScope scope{};
        end_play(*behavior);
        // Found again: the end_play() may have added behaviors.
        const auto owned{std::ranges::find(actor._behaviors, behavior, &std::unique_ptr<Behavior>::get)};
        const std::unique_ptr<Behavior> object{std::move(*owned)};
        actor._behaviors.erase(owned);
        std::erase(actor._behavior_list, behavior);
        state().is_ticking_current = false;
    }
};

namespace
{

auto build(Command &command) -> void
{
    const Slot *const reserved{slot_of(command.id)};
    if (reserved == nullptr)
    {
        return; // destroyed while it waited
    }
    std::unique_ptr<Actor> created{
        command.creator(ActorInit{.id = command.id, .name = command.name, .transform = command.transform})};
    Actor &actor{*created};
    ActorAccess::mark_default_parts(actor);
    ActorAccess::set_ticks(actor, command.ticks);

    Slot *const slot{slot_of(command.id)}; // again: the constructor may have spawned others
    assert(slot != nullptr);
    slot->actor = std::move(created);
    add_to_order(*slot);
    if (command.step.run)
    {
        command.step.run(actor); // after it is in its slot, so that references to it work
    }
    if (actor.root() == nullptr)
    {
        actor.add_part("Root");
    }
    State &s{state()};
    s.begin_pending.push_back(command.id);
    s.is_ticking_current = false;
}

auto destroy_now(const ActorId id) -> void
{
    Slot *slot{slot_of(id)};
    if (slot == nullptr)
    {
        return;
    }
    if (slot->actor != nullptr)
    {
        Actor &actor{*slot->actor};
        {
            const CallbackScope scope{};
            ActorAccess::end_play(actor);
        }
        game_entity::detail::remove_owned(actor.root()->entity().get_id(), id);
        slot = slot_of(id); // again: end_play() may have spawned others
        remove_from_order(*slot);
        state().is_ticking_current = false;
    }
    const CallbackScope scope{};
    const std::unique_ptr<Actor> actor{release_slot(*slot)};
}

auto run(Command &command) -> void
{
    switch (command.kind)
    {
        case Command::Kind::spawn:
        {
            const CallbackScope scope{};
            build(command);
            break;
        }
        case Command::Kind::destroy: destroy_now(command.id); break;
        case Command::Kind::change:
            if (Actor *const actor{detail::find(command.id)})
            {
                command.change(*actor);
            }
            break;
    }
}

auto update_ticking() -> const std::vector<ActorId> &
{
    State &s{state()};
    if (!s.is_ticking_current)
    {
        s.is_ticking_current = true;
        s.ticking.clear();
        std::ranges::copy_if(
            s.order,
            std::back_inserter(s.ticking),
            [](const ActorId id)
            {
                const Actor *const actor{detail::find(id)};
                return actor != nullptr && ActorAccess::ticks(*actor);
            });
    }
    return s.ticking;
}

}

Part::Part(const PartInit &init)
    : _owner{init.owner}
    , _entity{init.entity}
    , _name{init.name}
{
    assert(_owner != nullptr);
}

auto Part::attach_to(Part &new_parent, const transform::KeepWorld keep) -> bool
{
    if (is_root() || new_parent._owner != _owner)
    {
        _owner->log_error("the part {} can only be attached to parts of its actor, and the root to none", _name);
        return false;
    }
    for (const Part *part{&new_parent}; part != nullptr; part = part->_parent)
    {
        if (part == this)
        {
            _owner->log_error("the part {} can't be attached to itself or a part on it", _name);
            return false;
        }
    }
    if (!frame::structural_changes_allowed())
    {
        _owner->queue_change(
            [child = PartRef<Part>{this}, target = PartRef<Part>{&new_parent}, keep](Actor &)
            {
                Part *const part{child.get()};
                Part *const parent{target.get()};
                if (part != nullptr && parent != nullptr)
                {
                    static_cast<void>(part->attach_to(*parent, keep));
                }
            });
        return true;
    }
    if (!game_entity::set_parent(_entity, new_parent._entity, keep))
    {
        return false;
    }
    std::erase(_parent->_children, this);
    _parent = &new_parent;
    new_parent._children.push_back(this);
    return true;
}

Behavior::Behavior(const BehaviorInit &init)
    : _owner{init.owner}
    , _number{state().next_behavior_number++}
{
    assert(_owner != nullptr);
    state().behaviors_in_construction.push_back(_number);
}

auto Behavior::log_message(const log::Level level, const std::source_location &location, const std::string_view text)
    const -> void
{
    const std::string_view actor_name{_owner->name()};
    const std::string_view behavior_name{class_name()};
    log::detail::write(
        level, log::Category::script, location, "{}.{}: {}", std::make_format_args(actor_name, behavior_name, text));
}

Actor::Actor(const ActorInit &init)
    : _id{init.id}
    , _name{init.name}
    , _spawn_transform{init.transform}
{
}

auto Actor::log_message(const log::Level level, const std::source_location &location, const std::string_view text) const
    -> void
{
    log::detail::write(level, log::Category::script, location, "{}: {}", std::make_format_args(_name, text));
}

auto Actor::part_of(const game_entity::EntityId entity) const -> Part *
{
    const auto found{std::ranges::find(_part_list, entity, &Part::_entity)};
    return found != _part_list.end() ? *found : nullptr;
}

auto Actor::find_part(const std::string_view name) const -> Part *
{
    const auto found{std::ranges::find(_part_list, name, &Part::_name)};
    return found != _part_list.end() ? *found : nullptr;
}

auto Actor::log_missing_part(const std::string_view name) const -> void
{
    log_warning("it has no part {} of that class", name);
}

auto Actor::create_part_entity(const std::string_view name, const Transform &local, const Part *const parent)
    -> game_entity::EntityId
{
    constexpr game_entity::EntityId none{id::invalid_id};
    if (!frame::structural_changes_allowed())
    {
        assert(false && "Inside a frame, use queue_add_part().");
        log_error("the part {} isn't added: inside a frame that is queue_add_part()", name);
        return none;
    }
    if (name.empty() || find_part(name) != nullptr)
    {
        log_error("a part needs a name of its own, not \"{}\"", name);
        return none;
    }
    if (parent != nullptr && parent->_owner != this)
    {
        log_error("the part {} can't be added to a part of another actor", name);
        return none;
    }
    const Part *const attached_to{parent != nullptr ? parent : root()};
    transform::InitInfo info{transform_info(attached_to != nullptr ? local : _spawn_transform)};
    const game_entity::EntityId entity{
        game_entity::create({.transform = &info, .parent = attached_to != nullptr ? attached_to->_entity : none})
            .get_id()};
    game_entity::world().add(entity, ActorOwner{.actor = _id});
    return entity;
}

auto Actor::store_part(std::unique_ptr<Part> part, Part *const parent) -> void
{
    if (Part *const attached_to{parent != nullptr ? parent : root()})
    {
        part->_parent = attached_to;
        attached_to->_children.push_back(part.get());
    }
    _part_list.push_back(part.get());
    _parts.push_back(std::move(part));
}

auto Actor::add_part_by_type(
    const reflect::TypeInfo &type,
    const std::string_view name,
    const Transform &local,
    Part *const parent) -> Part *
{
    if (type.add_part == nullptr)
    {
        log_error("{} can't be added as a part by its name", type.name);
        return nullptr;
    }
    return type.add_part(*this, name, local, parent);
}

auto Actor::queue_add_part_by_type(
    const reflect::TypeInfo &type,
    const std::string_view name,
    const Transform &local,
    Part *const parent) -> void
{
    // The registry never drops a type, so the pointer stays good.
    queue_change(
        [part_type = &type, part_name = std::string{name}, local, parent_ref = PartRef<Part>{parent}](Actor &self)
        {
            Part *const new_parent{parent_ref.get()};
            if (parent_ref.is_set() && new_parent == nullptr)
            {
                self.log_warning("the part {} isn't added: its parent is gone", part_name);
                return;
            }
            self.add_part_by_type(*part_type, part_name, local, new_parent);
        });
}

auto Actor::remove_part(Part &part) -> void
{
    if (part._owner != this || part.is_root())
    {
        log_error("the part {} is its root or another actor's, and can't be removed", part._name);
        return;
    }
    run_or_wait(
        {.kind = Command::Kind::change,
         .id = _id,
         .change = [entity = part._entity](Actor &self) { ActorAccess::remove_part(self, entity); }});
}

auto Actor::can_add_behavior() const -> bool
{
    if (!frame::structural_changes_allowed())
    {
        assert(false && "Inside a frame, use queue_add_behavior().");
        log_error("the behavior isn't added: inside a frame that is queue_add_behavior()");
        return false;
    }
    return true;
}

auto Actor::store_behavior(std::unique_ptr<Behavior> behavior, const detail::TickFlags ticks) -> void
{
    State &s{state()};
    behavior->_ticks = ticks;
    std::erase(s.behaviors_in_construction, behavior->_number);
    _behavior_list.push_back(behavior.get());
    _behaviors.push_back(std::move(behavior));
    s.is_ticking_current = false;
    if (_is_playing)
    {
        s.begin_pending.push_back(_id);
    }
}

auto Actor::add_behavior_by_type(const reflect::TypeInfo &type) -> Behavior *
{
    if (type.add_behavior == nullptr)
    {
        log_error("{} can't be added as a behavior by its name", type.name);
        return nullptr;
    }
    return type.add_behavior(*this);
}

auto Actor::queue_add_behavior_by_type(const reflect::TypeInfo &type) -> void
{
    queue_change([behavior_type = &type](Actor &self) { self.add_behavior_by_type(*behavior_type); });
}

auto Actor::remove_behavior(Behavior &behavior) -> void
{
    if (behavior._owner != this)
    {
        log_error("a behavior of another actor can't be removed");
        return;
    }
    run_or_wait(
        {.kind = Command::Kind::change,
         .id = _id,
         .change = [number = behavior._number](Actor &self) { ActorAccess::remove_behavior(self, number); }});
}

auto Actor::attach_to(Part &part, const transform::KeepWorld keep) -> bool
{
    if (root() == nullptr)
    {
        log_error("a constructor has to add a part before it attaches the actor");
        return false;
    }
    for (const Part *holder{&part}; holder != nullptr; holder = holder->_owner->attached_to())
    {
        if (holder->_owner == this)
        {
            log_error("it can't be attached to its own part {} or to an actor on it", part._name);
            return false;
        }
    }
    if (!frame::structural_changes_allowed())
    {
        queue_change(
            [target = PartRef<Part>{&part}, keep](Actor &self)
            {
                if (Part *const holder{target.get()})
                {
                    static_cast<void>(self.attach_to(*holder, keep));
                }
            });
        return true;
    }
    return game_entity::set_parent(root()->_entity, part._entity, keep);
}

auto Actor::detach(const transform::KeepWorld keep) -> void
{
    if (root() == nullptr)
    {
        return; // in its constructor: it hangs on nothing yet
    }
    if (!frame::structural_changes_allowed())
    {
        queue_change([keep](Actor &self) { self.detach(keep); });
        return;
    }
    static_cast<void>(game_entity::set_parent(root()->_entity, game_entity::EntityId{id::invalid_id}, keep));
}

auto Actor::attached_to() const -> Part *
{
    if (root() == nullptr)
    {
        return nullptr;
    }
    const game_entity::EntityId parent{root()->entity().parent().get_id()};
    const Actor *const other{owner_of(parent)};
    return other != nullptr ? other->part_of(parent) : nullptr;
}

auto Actor::destroy() const -> void
{
    actor::destroy(_id);
}

auto Actor::queue_change(std::move_only_function<void(Actor &)> change) const -> void
{
    queue({.kind = Command::Kind::change, .id = _id, .change = std::move(change)});
}

namespace detail
{

ConstructionScope::ConstructionScope()
{
    ++state().running_callbacks;
}

ConstructionScope::~ConstructionScope()
{
    if (_is_open) // the constructor threw
    {
        --state().running_callbacks;
    }
}

auto ConstructionScope::end(const ActorId actor) -> bool
{
    _is_open = false;
    if (--state().running_callbacks != 0)
    {
        return true; // nothing was removed yet; in its own constructor the actor can't even be found
    }
    run_deferred();
    return find(actor) != nullptr;
}

auto spawn(const SpawnInfo &info, actor_creator creator, const TickFlags ticks, BuildStep *const step) -> ActorId
{
    if (state().is_destroying_all)
    {
        log::error(log::Category::script, "\"{}\" isn't spawned: every actor is being destroyed", info.name);
        return ActorId{id::invalid_id};
    }
    const ActorId id{reserve_slot()};
    Command command{
        .kind = Command::Kind::spawn,
        .id = id,
        .name = std::string{info.name},
        .transform = info.transform,
        .creator = std::move(creator),
        .ticks = ticks,
        .step = step != nullptr ? std::move(*step) : BuildStep{}};
    if (!frame::structural_changes_allowed())
    {
        queue(std::move(command));
        return id;
    }
    run(command);
    run_deferred();
    return id;
}

auto find(const ActorId id) -> Actor *
{
    const Slot *const slot{slot_of(id)};
    return slot != nullptr ? slot->actor.get() : nullptr;
}

auto all() -> std::vector<Actor *>
{
    std::vector<Actor *> actors;
    for (const ActorId id : state().order)
    {
        if (Actor *const actor{find(id)})
        {
            actors.push_back(actor);
        }
    }
    return actors;
}

}

auto spawn_by_type(const reflect::TypeInfo &type, const SpawnInfo &info) -> ActorRef<Actor>
{
    if (type.spawn_actor == nullptr)
    {
        log::error(log::Category::script, "{} can't be spawned by its name", type.name);
        return {};
    }
    return ActorRef<Actor>{ActorId{type.spawn_actor(info, nullptr)}};
}

auto spawn_by_name(const std::string_view class_name, const SpawnInfo &info) -> ActorRef<Actor>
{
    const reflect::TypeInfo *const type{reflect::find_type(class_name)};
    if (type == nullptr)
    {
        log::error(log::Category::script, "No actor class is registered as \"{}\"", class_name);
        return {};
    }
    return spawn_by_type(*type, info);
}

auto destroy(const ActorId id) -> void
{
    if (id::is_valid(id))
    {
        run_or_wait({.kind = Command::Kind::destroy, .id = id});
    }
}

auto destroy_all() -> void
{
    State &s{state()};
    if (is_in_frame() || s.running_callbacks != 0)
    {
        assert(false && "actor::destroy_all() is for between frames, and not for an actor's own code.");
        log::error(log::Category::script, "actor::destroy_all() was called by an actor or inside a frame");
        return;
    }
    s.is_destroying_all = true; // or an end_play() that spawns another actor would keep this going forever
    std::vector<Command> queued;
    {
        const std::scoped_lock lock{s.queue_mutex};
        queued.swap(s.queue);
    }
    for (const Command &command : queued)
    {
        if (command.kind == Command::Kind::spawn)
        {
            destroy_now(command.id);
        }
    }
    while (!s.order.empty())
    {
        destroy_now(s.order.back());
    }
    s.deferred.clear();
    s.begin_pending.clear();
    system::drop_messages(); // their types belong to the library that may be unloaded next
    s.is_destroying_all = false;
}

auto owner_of(const game_entity::EntityId entity) -> Actor *
{
    const ActorOwner *const owner{game_entity::world().get<ActorOwner>(entity)};
    return owner != nullptr ? detail::find(owner->actor) : nullptr;
}

auto actor_count() -> u32
{
    return static_cast<u32>(state().order.size()) - state().order_gaps;
}

namespace system
{

auto process_queued() -> void
{
    State &s{state()};
    std::vector<Command> commands;
    {
        const std::scoped_lock lock{s.queue_mutex};
        commands.swap(s.queue);
    }
    for (Command &command : commands)
    {
        run(command);
    }
}

auto begin_play_new() -> void
{
    std::vector<ActorId> &pending{state().begin_pending};
    // By index: a begin_play() may spawn actors, which begin here too.
    for (size_t i{0}; i < pending.size(); ++i)
    {
        if (Actor *const actor{detail::find(pending[i])})
        {
            ActorAccess::begin_play(*actor);
        }
    }
    pending.clear();
}

auto update(const f32 dt) -> void
{
    for (const ActorId id : update_ticking())
    {
        if (Actor *const actor{detail::find(id)})
        {
            ActorAccess::update(*actor, dt);
        }
    }
}

auto late_update(const f32 dt) -> void
{
    for (const ActorId id : update_ticking())
    {
        if (Actor *const actor{detail::find(id)})
        {
            ActorAccess::late_update(*actor, dt);
        }
    }
}

auto is_there(const ActorId id, const u64 behavior) -> bool
{
    const Slot *const slot{slot_of(id)};
    if (slot == nullptr)
    {
        return false;
    }
    return behavior == 0 || slot->actor == nullptr || ActorAccess::has_behavior(*slot->actor, behavior) ||
           std::ranges::contains(state().behaviors_in_construction, behavior);
}

auto removal_steps() -> u64
{
    return state().removal_steps;
}

}
}
