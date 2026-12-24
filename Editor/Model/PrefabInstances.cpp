// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "PrefabInstances.h"

#include "Core/Log.h"
#include "EngineAPI/Reflection.h"
#include "WorldTransforms.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace primal::editor::model
{
namespace
{

constexpr size_t guid_length{36};

// Calls function(std::vector<Field> &) for each list of fields in the actor.
template <class Function>
auto for_each_field_list(Actor &actor, const Function &function) -> void
{
    function(actor.fields);
    for (Behavior &behavior : actor.behaviors)
    {
        function(behavior.fields);
    }
    for (Part &part : actor.parts)
    {
        function(part.fields);
        for (Component &component : part.components)
        {
            function(component.fields);
        }
    }
}

// Calls function(const Guid &) -> std::optional<Guid> for each GUID in the value, and puts what it returns in its
// place. The value is JSON text: a GUID in it is a string of its own.
template <class Function>
auto for_each_guid(std::string &value, const Function &function) -> void
{
    for (size_t quote{value.find('"')}; quote != std::string::npos; quote = value.find('"', quote + 1))
    {
        const size_t end{quote + 1 + guid_length};
        if (end >= value.size() || value[end] != '"')
        {
            continue;
        }
        const auto guid{guid_from_text(std::string_view{value}.substr(quote + 1, guid_length))};
        if (const std::optional<Guid> replaced{guid ? function(*guid) : std::nullopt})
        {
            const std::string text{replaced->is_valid() ? to_text(*replaced) : std::string{}};
            value.replace(quote + 1, guid_length, text);
            quote += 1 + text.size(); // the closing quote
        }
    }
}

template <class Function>
auto for_each_guid(Actor &actor, const Function &function) -> void
{
    for_each_field_list(
        actor,
        [&](std::vector<Field> &fields)
        {
            for (Field &field : fields)
            {
                for_each_guid(field.value, function);
            }
        });
}

// The instance's GUIDs for those of the prefab.
auto guids_of(const Prefab &prefab, const Guid &instance) -> std::map<Guid, Guid>
{
    std::map<Guid, Guid> guids{{prefab.actor.guid, instance}};
    for (const Part &part : prefab.actor.parts)
    {
        guids.emplace(part.guid, instance_part_guid(instance, part.guid));
    }
    return guids;
}

// The prefab's actor as this instance has it.
auto copy_for(const Prefab &prefab, const Guid &instance) -> Actor
{
    const std::map<Guid, Guid> guids{guids_of(prefab, instance)};
    Actor copy{prefab.actor};
    copy.guid = instance;
    copy.prefab = prefab.guid;
    replace_guids(copy, guids);
    for (Part &part : copy.parts)
    {
        part.guid = guids.at(part.guid);
        part.parent = part.parent.is_valid() ? guids.at(part.parent) : Guid{};
    }
    return copy;
}

// Moves the overrides of the instance's old behaviors to the new ones.
auto keep_overrides(const Actor &old, std::vector<Behavior> &behaviors) -> bool
{
    bool are_all_kept{true};
    for (size_t i{0}; i < old.behaviors.size(); ++i)
    {
        const Behavior &saved{old.behaviors[i]};
        auto before{std::count_if(
            old.behaviors.begin(),
            old.behaviors.begin() + static_cast<std::ptrdiff_t>(i),
            [&](const Behavior &behavior) { return behavior.class_name == saved.class_name; })};
        const auto found{std::ranges::find_if(
            behaviors,
            [&](const Behavior &behavior) { return behavior.class_name == saved.class_name && before-- == 0; })};
        if (found != behaviors.end())
        {
            found->fields = saved.fields;
        }
        else if (!saved.fields.empty())
        {
            are_all_kept = false;
            log::warning(
                log::Category::editor,
                R"("{}" loses what was set on its {}: the prefab doesn't have it any more.)",
                old.name,
                saved.class_name);
        }
    }
    return are_all_kept;
}

auto is_instance(const Actor &actor) -> bool
{
    return actor.prefab.is_valid();
}

// Actors that hung on a part that the prefab lost stay where they are.
auto detach_lost(Scene &scene, const Scene &old, const std::string_view file) -> void
{
    for (Actor &actor : scene.actors)
    {
        const auto holder{std::ranges::find_if(
            scene.actors,
            [&](const Actor &other) { return is_instance(other) && is_instance_part(other.guid, actor.attached_to); })};
        if (!actor.attached_to.is_valid() || holder == scene.actors.end() || is_prefab_missing(*holder) ||
            std::ranges::contains(holder->parts, actor.attached_to, &Part::guid))
        {
            continue;
        }
        log::warning(
            log::Category::editor,
            R"({}: "{}" was attached to a part that the prefab of "{}" doesn't have any more.)",
            file,
            actor.name,
            holder->name);
        Part &root{actor.parts.front()};
        root.transform = local_transform(world_matrix(old, root.guid), world_matrix(old, {})).value_or(root.transform);
        actor.attached_to = {};
    }
}

}

auto instance_part_guid(const Guid &instance, const Guid &prefab_part) -> Guid
{
    const std::string text{to_text(instance)};
    // The bits that say "version 8, custom" in RFC 9562. The first half names the instance, see is_instance_part().
    return {
        .high = (reflect::name_hash(text) & ~0xf000ull) | 0x8000ull,
        .low = (reflect::name_hash(text + to_text(prefab_part)) & ~(0b11ull << 62)) | (0b10ull << 62)};
}

auto is_instance_part(const Guid &instance, const Guid &part) -> bool
{
    return part.high == instance_part_guid(instance, {}).high;
}

auto find_prefab(const std::span<const Prefab> prefabs, const Guid &guid) -> const Prefab *
{
    const auto found{std::ranges::find(prefabs, guid, &Prefab::guid)};
    return found != prefabs.end() ? &*found : nullptr;
}

auto is_prefab_missing(const Actor &actor) -> bool
{
    return is_instance(actor) && actor.class_name.empty();
}

auto owner_of_missing_part(const std::span<const Actor> actors, const Guid &part) -> const Actor *
{
    const auto found{std::ranges::find_if(
        actors, [&](const Actor &actor) { return is_prefab_missing(actor) && is_instance_part(actor.guid, part); })};
    return found != actors.end() ? &*found : nullptr;
}

auto missing_parts(const Scene &scene, const Actor &instance) -> std::set<Guid>
{
    std::set<Guid> parts;
    const auto add{
        [&](const Guid &guid) -> std::optional<Guid>
        {
            if (is_prefab_missing(instance) && is_instance_part(instance.guid, guid))
            {
                parts.insert(guid);
            }
            return std::nullopt;
        }};
    for (Actor actor : scene.actors) // a copy, since the function could change it
    {
        add(actor.attached_to);
        for_each_guid(actor, add);
    }
    return parts;
}

auto make_instance(const Prefab &prefab) -> Actor
{
    Actor instance{
        .guid = new_guid(),
        .name = prefab.name,
        .prefab = prefab.guid,
        .parts = {{.transform = prefab.actor.parts.front().transform}}};
    fill_instance(prefab, instance);
    return instance;
}

auto fill_instance(const Prefab &prefab, Actor &instance) -> bool
{
    Actor filled{copy_for(prefab, instance.guid)};
    filled.name = std::move(instance.name);
    filled.is_enabled = instance.is_enabled;
    filled.attached_to = instance.attached_to;
    filled.fields = std::move(instance.fields);
    filled.parts.front().transform = instance.parts.front().transform;
    for (Behavior &behavior : filled.behaviors)
    {
        behavior.fields.clear();
    }
    instance.name = filled.name; // for the warnings
    const bool are_all_kept{keep_overrides(instance, filled.behaviors)};
    instance = std::move(filled);
    return are_all_kept;
}

auto update_instances(Scene &scene, const std::span<const Prefab> prefabs, const std::string_view file) -> bool
{
    if (std::ranges::none_of(scene.actors, is_instance))
    {
        return true;
    }
    const Scene old{scene};
    bool are_all_kept{true};
    for (Actor &actor : scene.actors)
    {
        if (const Prefab *const prefab{is_instance(actor) ? find_prefab(prefabs, actor.prefab) : nullptr})
        {
            are_all_kept = fill_instance(*prefab, actor) && are_all_kept;
        }
    }
    const Scene filled{scene};
    detach_lost(scene, old, file);
    drop_dead_references(scene.actors, file);
    return are_all_kept && scene == filled;
}

auto inherited_fields(const Prefab &prefab, const Actor &instance) -> std::vector<Field>
{
    return copy_for(prefab, instance.guid).fields;
}

auto inherited_fields(const Prefab &prefab, const Actor &instance, const u32 behavior) -> std::vector<Field>
{
    Actor copy{copy_for(prefab, instance.guid)};
    return behavior < copy.behaviors.size() ? std::move(copy.behaviors[behavior].fields) : std::vector<Field>{};
}

auto replace_guids(Actor &actor, const std::map<Guid, Guid> &guids) -> void
{
    for_each_guid(
        actor,
        [&](const Guid &guid)
        {
            const auto found{guids.find(guid)};
            return found != guids.end() ? std::optional{found->second} : std::nullopt;
        });
}

}
