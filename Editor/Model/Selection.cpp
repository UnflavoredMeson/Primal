// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Selection.h"

#include "Project.h"

#include <algorithm>
#include <utility>

namespace primal::editor::model
{

auto select_scene(std::string path) -> Selection
{
    return {.kind = SelectionKind::scene, .scene = std::move(path)};
}

auto select_actor(const Guid &actor) -> Selection
{
    return {.kind = SelectionKind::actor, .actor = actor};
}

auto select_actors(const std::span<const Guid> actors) -> Selection
{
    if (actors.empty())
    {
        return {};
    }
    Selection selection{select_actor(actors.back())};
    for (const Guid &actor : actors.first(actors.size() - 1))
    {
        if (actor != selection.actor && !std::ranges::contains(selection.others, actor))
        {
            selection.others.push_back(actor);
        }
    }
    return selection;
}

auto select_part(const Guid &actor, const Guid &part) -> Selection
{
    return {.kind = SelectionKind::part, .actor = actor, .part = part};
}

auto select_behavior(const Guid &actor, const u32 index) -> Selection
{
    return {.kind = SelectionKind::behavior, .actor = actor, .behavior = index};
}

auto selected_actors(const Selection &selection) -> std::vector<Guid>
{
    if (selection.kind != SelectionKind::actor)
    {
        return {};
    }
    std::vector<Guid> actors{selection.others};
    actors.push_back(selection.actor);
    return actors;
}

auto contains(const Selection &selection, const Selection &one) -> bool
{
    return one.kind == SelectionKind::actor ? std::ranges::contains(selected_actors(selection), one.actor)
                                            : selection == one;
}

auto toggled(const Selection &selection, const Guid &actor) -> Selection
{
    std::vector<Guid> actors{selected_actors(selection)};
    if (std::erase(actors, actor) == 0)
    {
        actors.push_back(actor);
    }
    return select_actors(actors);
}

auto resolve(const Project &project, const Selection &selection) -> Selected
{
    if (selection.kind == SelectionKind::none)
    {
        return {};
    }
    if (selection.kind == SelectionKind::scene)
    {
        const auto scene{std::ranges::find(project.scenes, selection.scene, &ProjectScene::path)};
        return {.scene = scene == project.scenes.end() ? nullptr : &*scene};
    }
    if (project.active_scene >= project.scenes.size())
    {
        return {};
    }
    const ProjectScene &scene{project.scenes[project.active_scene]};
    const Actor *const actor{find_actor(scene.scene, selection.actor)};
    if (actor == nullptr)
    {
        return {};
    }
    Selected selected{.scene = &scene, .actor = actor};
    if (selection.kind == SelectionKind::part)
    {
        const auto part{std::ranges::find(actor->parts, selection.part, &Part::guid)};
        if (part == actor->parts.end())
        {
            return {};
        }
        selected.part = &*part;
    }
    else if (selection.kind == SelectionKind::behavior)
    {
        if (selection.behavior >= actor->behaviors.size())
        {
            return {};
        }
        selected.behavior = &actor->behaviors[selection.behavior];
    }
    return selected;
}

auto closest_selection(const Project &project, const Selection &selection) -> Selection
{
    if (!selection.others.empty())
    {
        std::vector<Guid> actors{selected_actors(selection)};
        std::erase_if(
            actors, [&](const Guid &actor) { return resolve(project, select_actor(actor)).actor == nullptr; });
        return select_actors(actors);
    }
    if (resolve(project, selection).scene != nullptr)
    {
        return selection;
    }
    const Selection actor{select_actor(selection.actor)};
    return resolve(project, actor).scene != nullptr ? actor : Selection{};
}

}
