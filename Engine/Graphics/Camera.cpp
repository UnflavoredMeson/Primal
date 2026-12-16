// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported from Arash Khatami's Direct3D12/D3D12Camera.cpp (moved from Direct3D12/D3D12Camera.cpp); shared by both
// backends.
#include "Camera.h"

#include "Components/Entity.h"
#include "EngineAPI/GameEntity.h"

namespace primal::graphics::camera
{

RenderCamera::RenderCamera(
    const render::Camera &camera,
    const math::v3 position,
    const math::v3 direction,
    const math::v3 up)
    : _position{math::load(position)}
    , _direction{math::load(direction)}
    , _up{math::load(up)}
    , _near_z{camera.near_z}
    , _far_z{camera.far_z}
    , _field_of_view{camera.field_of_view}
    , _aspect_ratio{camera.aspect_ratio}
    , _view_width{camera.view_width}
    , _view_height{camera.view_height}
    , _projection_type{camera.projection}
{
    // The view follows the entity's own axes; the component's up vector isn't used (as before components).
    _view = math::look_to_rh(_position, _direction, _up);
    // NOTE: _near_z and _far_z are swapped because the renderer uses reversed (inverse) depth.
    _projection = (_projection_type == render::Projection::perspective)
                      ? math::perspective_fov_rh(_field_of_view * math::pi, _aspect_ratio, _far_z, _near_z)
                      : math::orthographic_rh(_view_width, _view_height, _far_z, _near_z);
    _inverse_projection = math::inverse(_projection);
    _view_projection = math::mul(_view, _projection);
    _inverse_view_projection = math::inverse(_view_projection);
}

auto camera_of(const id::id_type entity) -> std::optional<RenderCamera>
{
    const game_entity::EntityId id{entity};
    if (!id::is_valid(id) || !game_entity::is_alive(id))
    {
        return std::nullopt;
    }

    const game_entity::Entity camera_entity{id};
    const render::Camera *const camera{game_entity::world().get<render::Camera>(id)};
    if (camera == nullptr)
    {
        return std::nullopt;
    }

    return RenderCamera{*camera, camera_entity.position(), camera_entity.front(), camera_entity.up()};
}

}
