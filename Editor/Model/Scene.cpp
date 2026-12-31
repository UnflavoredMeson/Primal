// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Scene.h"

#include "Core/Log.h"
#include "EngineAPI/Reflection.h"
#include "FieldValues.h"
#include "JsonFile.h"
#include "PrefabInstances.h"

#include <algorithm>
#include <format>
#include <map>
#include <set>

namespace primal::editor::model
{
namespace
{

auto are_equal(const math::v3 &a, const math::v3 &b) -> bool
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

// Whether following `next` from some key comes back to it. Every value is a key or none.
auto has_loop(const std::map<Guid, Guid> &next) -> bool
{
    std::set<Guid> finished;
    for (const auto &[start, unused] : next)
    {
        std::set<Guid> path;
        for (Guid at{start}; at.is_valid() && !finished.contains(at); at = next.at(at))
        {
            if (!path.insert(at).second)
            {
                return true;
            }
        }
        finished.merge(path);
    }
    return false;
}

auto find_part_problem(const Actor &actor) -> std::string
{
    if (actor.parts.empty())
    {
        return std::format(R"("{}" has no parts)", actor.name);
    }
    std::map<Guid, Guid> parents;
    for (const Part &part : actor.parts)
    {
        parents.emplace(part.guid, part.parent);
    }
    for (const Part &part : actor.parts)
    {
        const bool is_root{&part == &actor.parts.front()};
        if (is_root == part.parent.is_valid())
        {
            return std::format(R"(the first part of "{}" must be its only root)", actor.name);
        }
        if (!is_root && !parents.contains(part.parent))
        {
            return std::format(R"(the parent of the part "{}" isn't in "{}")", part.name, actor.name);
        }
    }
    return has_loop(parents) ? std::format(R"(the parts of "{}" are each other's parents)", actor.name) : std::string{};
}

auto drop_dead(
    const std::string_view class_name,
    std::vector<Field> &fields,
    const std::set<Guid> &known,
    const std::span<const Actor> actors,
    const std::string_view file) -> void
{
    const reflect::TypeInfo *const type{reflect::find_type(class_name)};
    if (type == nullptr)
    {
        return;
    }
    std::erase_if(
        fields,
        [&](const Field &field)
        {
            const reflect::FieldInfo *const info{reflect::find_field(*type, field.name)};
            if (info == nullptr || !is_reference(*info))
            {
                return false;
            }
            const json_value value = json_value::parse(field.value, nullptr, false);
            const auto is_dead{
                [&](const json_value &text)
                {
                    const Guid guid{
                        guid_from_text(text.is_string() ? text.get<std::string>() : std::string{}).value_or(Guid{})};
                    return guid.is_valid() && !known.contains(guid) && owner_of_missing_part(actors, guid) == nullptr;
                }};
            if (!(value.is_array() ? std::ranges::any_of(value, is_dead) : is_dead(value)))
            {
                return false;
            }
            log::warning(
                log::Category::editor,
                "{}: {}.{} refers to something that isn't there. It gets its default.",
                file,
                class_name,
                field.name);
            return true;
        });
}

}

auto Transform::operator==(const Transform &other) const -> bool
{
    return are_equal(position, other.position) && are_equal(rotation_degrees, other.rotation_degrees) &&
           are_equal(scale, other.scale);
}

auto find_actor(const Scene &scene, const Guid &guid) -> const Actor *
{
    const auto found{std::ranges::find(scene.actors, guid, &Actor::guid)};
    return found == scene.actors.end() ? nullptr : &*found;
}

auto owner_of(const Scene &scene, const Guid &part) -> const Actor *
{
    const auto found{std::ranges::find_if(
        scene.actors, [&](const Actor &actor) { return std::ranges::contains(actor.parts, part, &Part::guid); })};
    return found == scene.actors.end() ? nullptr : &*found;
}

auto topmost_actors(const Scene &scene, const std::span<const Guid> actors) -> std::vector<Guid>
{
    const auto hangs_on_another{[&](const Guid &guid)
                                {
                                    const Actor *actor{find_actor(scene, guid)};
                                    while (actor != nullptr && actor->attached_to.is_valid())
                                    {
                                        actor = owner_of(scene, actor->attached_to);
                                        if (actor != nullptr && std::ranges::contains(actors, actor->guid))
                                        {
                                            return true;
                                        }
                                    }
                                    return false;
                                }};
    std::vector<Guid> topmost{actors.begin(), actors.end()};
    std::erase_if(topmost, hangs_on_another);
    return topmost;
}

auto find_problem(const std::span<const Actor> actors) -> std::string
{
    std::set<Guid> guids;
    std::map<Guid, Guid> actor_of_part;
    const auto is_new{[&](const Guid &guid) { return guid.is_valid() && guids.insert(guid).second; }};
    for (const Actor &actor : actors)
    {
        if (!is_new(actor.guid))
        {
            return std::format(R"(the actor "{}" has no GUID of its own)", actor.name);
        }
        for (const Part &part : actor.parts)
        {
            if (!is_new(part.guid))
            {
                return std::format(R"(the part "{}" of "{}" has no GUID of its own)", part.name, actor.name);
            }
            actor_of_part.emplace(part.guid, actor.guid);
        }
        if (std::string problem{find_part_problem(actor)}; !problem.empty())
        {
            return problem;
        }
    }
    std::map<Guid, Guid> attachments;
    for (const Actor &actor : actors)
    {
        const auto target{actor_of_part.find(actor.attached_to)};
        Guid holder{target != actor_of_part.end() ? target->second : Guid{}};
        if (actor.attached_to.is_valid() && !holder.is_valid())
        {
            const Actor *const unseen{owner_of_missing_part(actors, actor.attached_to)};
            if (unseen == nullptr)
            {
                return std::format(R"("{}" is attached to a part that isn't there)", actor.name);
            }
            holder = unseen->guid;
        }
        attachments.emplace(actor.guid, holder);
    }
    return has_loop(attachments) ? "actors are attached to each other in a circle" : std::string{};
}

auto drop_dead_references(const std::span<Actor> actors, const std::string_view file) -> void
{
    std::set<Guid> known;
    for (const Actor &actor : actors)
    {
        known.insert(actor.guid);
        for (const Part &part : actor.parts)
        {
            known.insert(part.guid);
        }
    }
    for (Actor &actor : actors)
    {
        drop_dead(actor.class_name, actor.fields, known, actors, file);
        for (Behavior &behavior : actor.behaviors)
        {
            drop_dead(behavior.class_name, behavior.fields, known, actors, file);
        }
        for (Part &part : actor.parts)
        {
            drop_dead(part.class_name, part.fields, known, actors, file);
            for (Component &component : part.components)
            {
                drop_dead(component.type, component.fields, known, actors, file);
            }
        }
    }
}

}
