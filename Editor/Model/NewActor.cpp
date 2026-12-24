// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "NewActor.h"

#include "ClassProbe.h"

#include <map>
#include <utility>

namespace primal::editor::model
{
namespace
{

constexpr const char *plain_actor_class{"actor::Actor"};
constexpr const char *plain_part_class{"actor::Part"};
constexpr const char *root_name{"Root"}; // as the engine names the root of a class that adds no part

auto make_root(const std::string_view class_name) -> Part
{
    return {.guid = new_guid(), .name = root_name, .class_name = std::string{class_name}};
}

}

auto display_name(std::string_view class_name) -> std::string
{
    if (const size_t colons{class_name.rfind("::")}; colons != std::string_view::npos)
    {
        class_name.remove_prefix(colons + 2);
    }
    constexpr std::string_view suffix{"Part"};
    if (class_name.size() > suffix.size() && class_name.ends_with(suffix))
    {
        class_name.remove_suffix(suffix.size());
    }
    std::string name;
    for (const char c : class_name)
    {
        if (c >= 'A' && c <= 'Z' && !name.empty() && name.back() >= 'a' && name.back() <= 'z')
        {
            name += ' ';
        }
        name += c;
    }
    return name;
}

auto make_actor(const std::string_view class_name) -> Actor
{
    Actor actor{.guid = new_guid(), .name = display_name(class_name), .class_name = std::string{class_name}};
    if (const ProbedClass *const probed{probe_class(class_name)})
    {
        std::map<std::string, Guid> guids;
        for (const ProbedPart &made : probed->parts)
        {
            Part part{
                .guid = new_guid(),
                .name = made.name,
                .class_name = made.class_name,
                .parent = made.parent_name.empty() ? Guid{} : guids.at(made.parent_name),
                .transform = made.transform};
            guids.emplace(part.name, part.guid);
            actor.parts.push_back(std::move(part));
        }
    }
    if (actor.parts.empty())
    {
        actor.parts.push_back(make_root(plain_part_class));
    }
    return actor;
}

auto make_actor_of_part(const std::string_view part_class) -> Actor
{
    return {
        .guid = new_guid(),
        .name = display_name(part_class),
        .class_name = plain_actor_class,
        .parts = {make_root(part_class)}};
}

auto make_scene(std::string name) -> Scene
{
    Actor light{make_actor_of_part("actor::DirectionalLightPart")};
    light.parts.front().transform = {
        .position = {.x = 0.f, .y = 5.f, .z = 0.f}, .rotation_degrees = {.x = 50.f, .y = -30.f, .z = 0.f}};
    return {.name = std::move(name), .actors = {std::move(light)}};
}

}
