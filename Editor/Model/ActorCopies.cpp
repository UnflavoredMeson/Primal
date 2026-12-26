// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ActorCopies.h"

#include "Common/PrimitiveTypes.h"
#include "PrefabInstances.h"
#include "WorldTransforms.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace primal::editor::model
{
namespace
{

// "Box 2" is "Box": the next one is "Box 3", not "Box 2 2". "Level 01" and "7" have no number of their own.
auto without_number(const std::string_view name) -> std::string_view
{
    constexpr size_t max_digits{6};
    const size_t space{name.find_last_not_of("0123456789")};
    if (space == std::string_view::npos || space == 0 || name[space] != ' ')
    {
        return name;
    }
    const std::string_view digits{name.substr(space + 1)};
    return digits.empty() || digits.size() > max_digits || digits.front() == '0' ? name : name.substr(0, space);
}

// Names that nothing else has. It counts on for each name, so that many copies of one actor don't try them all again.
class Names
{
  public:
    explicit Names(const std::vector<Actor> &actors)
    {
        std::ranges::transform(actors, std::inserter(_taken, _taken.end()), &Actor::name);
    }

    auto take(const std::string &name) -> std::string
    {
        if (_taken.insert(name).second)
        {
            return name;
        }
        const std::string base{without_number(name)};
        u32 &number{_numbers.try_emplace(base, 2u).first->second};
        while (true)
        {
            std::string numbered{std::format("{} {}", base, number++)};
            if (_taken.insert(numbered).second)
            {
                return numbered;
            }
        }
    }

  private:
    std::set<std::string> _taken;
    std::map<std::string, u32> _numbers; // the next one to try
};

// The new GUIDs of the actor and its parts for the old ones.
auto add_new_guids(const Actor &actor, const std::span<const Prefab> prefabs, std::map<Guid, Guid> &guids) -> void
{
    const Guid guid{new_guid()};
    guids.emplace(actor.guid, guid);
    if (!actor.prefab.is_valid())
    {
        for (const Part &part : actor.parts)
        {
            guids.emplace(part.guid, new_guid());
        }
        return;
    }
    // The parts of an instance have computed ones. Without its prefab there is only the root, which has none there.
    guids.emplace(instance_part_guid(actor.guid, {}), instance_part_guid(guid, {}));
    if (const Prefab *const prefab{find_prefab(prefabs, actor.prefab)})
    {
        for (const Part &part : prefab->actor.parts)
        {
            guids.emplace(instance_part_guid(actor.guid, part.guid), instance_part_guid(guid, part.guid));
        }
    }
}

// The new one, or the same when it wasn't copied.
auto follow(const std::map<Guid, Guid> &guids, const Guid &guid) -> Guid
{
    const auto found{guids.find(guid)};
    return found != guids.end() ? found->second : guid;
}

}

auto take_actors(const Scene &scene, const std::span<const Guid> actors) -> std::vector<CopiedActor>
{
    const std::set<Guid> wanted{actors.begin(), actors.end()};
    std::vector<CopiedActor> taken;
    taken.reserve(wanted.size());
    for (const Actor &actor : scene.actors)
    {
        if (wanted.contains(actor.guid))
        {
            taken.push_back(
                {.actor = actor,
                 .world = actor.attached_to.is_valid()
                              ? local_transform(world_matrix(scene, actor.parts.front().guid), world_matrix(scene, {}))
                              : std::nullopt});
        }
    }
    return taken;
}

auto make_copies(const std::span<const CopiedActor> copied, const Scene &scene, const std::span<const Prefab> prefabs)
    -> std::vector<Actor>
{
    std::map<Guid, Guid> guids;
    for (const CopiedActor &one : copied)
    {
        add_new_guids(one.actor, prefabs, guids);
    }
    std::set<Guid> parts; // what can be hung on
    std::set<Guid> copied_parts;
    for (const Actor &actor : scene.actors)
    {
        std::ranges::transform(actor.parts, std::inserter(parts, parts.end()), &Part::guid);
    }
    for (const auto &[actor, world] : copied)
    {
        std::ranges::transform(actor.parts, std::inserter(copied_parts, copied_parts.end()), &Part::guid);
    }

    Names names{scene.actors};
    std::vector<Actor> all{scene.actors}; // for the references: those to the scene's actors stay
    all.reserve(scene.actors.size() + copied.size());
    for (const auto &[original, world] : copied)
    {
        Actor copy{original};
        copy.name = names.take(original.name);
        copy.guid = guids.at(original.guid);
        replace_guids(copy, guids);
        for (Part &part : copy.parts)
        {
            part.guid = follow(guids, part.guid);
            part.parent = follow(guids, part.parent);
        }
        if (copied_parts.contains(original.attached_to))
        {
            copy.attached_to = follow(guids, original.attached_to);
        }
        else if (
            original.attached_to.is_valid() && !parts.contains(original.attached_to) &&
            owner_of_missing_part(scene.actors, original.attached_to) == nullptr)
        {
            const Transform before{copy.parts.front().transform};
            keep_root_in_place(copy, before, world.value_or(before));
            copy.attached_to = {};
        }
        all.push_back(std::move(copy));
    }
    drop_dead_references(all, "The copy");
    return {
        std::make_move_iterator(all.begin() + static_cast<std::ptrdiff_t>(scene.actors.size())),
        std::make_move_iterator(all.end())};
}

}
