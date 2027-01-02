// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ViewportPicking.h"

#include "Common/PrimitiveTypes.h"
#include "EditorState.h"
#include "SceneMarkers.h"
#include "SceneView.h"
#include "ViewMath.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace primal::editor::model
{
namespace
{

constexpr f32 marker_reach{6.f}; // pixels to each side of a line

auto distance_to_line(const math::v2 point, const math::v2 a, const math::v2 b) -> f32
{
    const math::v2 along{.x = b.x - a.x, .y = b.y - a.y};
    const math::v2 from_a{.x = point.x - a.x, .y = point.y - a.y};
    const f32 length_squared{along.x * along.x + along.y * along.y};
    const f32 t{
        length_squared > 0.f ? std::clamp((from_a.x * along.x + from_a.y * along.y) / length_squared, 0.f, 1.f) : 0.f};
    return std::hypot(from_a.x - along.x * t, from_a.y - along.y * t);
}

auto select_picked(EditorState &state, const Guid &part, const ViewPick &pick) -> void
{
    const Scene *const scene{active_scene(state)};
    const Actor *const actor{scene != nullptr ? owner_of(*scene, part) : nullptr};
    if (actor == nullptr)
    {
        return;
    }
    const bool is_in_prefab{state.prefab_session.has_value()}; // where there is only one actor
    if (is_in_prefab || (pick.is_part && !pick.is_toggle && !actor->prefab.is_valid()))
    {
        state.selection = select_part(actor->guid, part);
    }
    else if (pick.is_toggle)
    {
        state.selection = toggled(state.selection, actor->guid);
    }
    else
    {
        state.selection = select_actor(actor->guid);
    }
}

}

auto marker_at(
    const Scene &scene,
    const EditorCamera &camera,
    const shown_meshes &meshes,
    const math::v2 position,
    const math::v2 size) -> std::optional<Guid>
{
    if (size.x <= 0.f || size.y <= 0.f)
    {
        return std::nullopt;
    }
    const math::m4x4 view_projection{camera.view_projection(size.x / size.y)};
    std::optional<Guid> nearest;
    f32 nearest_distance{marker_reach};
    // As without a selection: how far a selected light reaches is no place to click it.
    for (const MarkerLine &line : scene_markers(scene, {}, camera, meshes))
    {
        const auto pixels{project_line(view_projection, line.a, line.b, size)};
        if (!pixels)
        {
            continue;
        }
        if (const f32 distance{distance_to_line(position, (*pixels)[0], (*pixels)[1])}; distance < nearest_distance)
        {
            nearest_distance = distance;
            nearest = line.part;
        }
    }
    return nearest;
}

auto click_view(EditorState &state, const ViewPick &pick) -> void
{
    const Scene *const scene{active_scene(state)};
    if (scene == nullptr)
    {
        return;
    }
    const ViewState &view{state.viewport.views.at(pick.view)};
    const math::v2 size{.x = static_cast<f32>(view.wanted_size.x), .y = static_cast<f32>(view.wanted_size.y)};
    if (const std::optional<Guid> marker{marker_at(*scene, view.camera, state.meshes, pick.position, size)})
    {
        select_picked(state, *marker, pick);
        return;
    }
    state.viewport.pick = pick;
}

auto answer_pick(EditorState &state, const SceneView &view, const ViewPick &pick, const id::id_type entity) -> void
{
    if (id::is_valid(entity))
    {
        if (const std::optional<Guid> part{view.part_of(entity)})
        {
            select_picked(state, *part, pick);
        }
    }
    else if (!pick.is_toggle) // one that misses while a selection is collected doesn't throw it away
    {
        state.selection = {};
    }
}

auto selected_parts(const Scene &scene, const Selection &selection) -> std::vector<Guid>
{
    if (selection.kind == SelectionKind::part)
    {
        return {selection.part};
    }
    std::vector<Guid> parts;
    const std::vector<Guid> actors{
        selection.kind == SelectionKind::behavior ? std::vector{selection.actor} : selected_actors(selection)};
    for (const Guid &guid : actors)
    {
        if (const Actor *const actor{find_actor(scene, guid)})
        {
            std::ranges::transform(actor->parts, std::back_inserter(parts), &Part::guid);
        }
    }
    return parts;
}

}
