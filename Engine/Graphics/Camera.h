// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported from Arash Khatami's Direct3D12/D3D12Camera.h (moved from Direct3D12/D3D12Camera.h); shared by both
// backends. Cameras are render::Camera components: a RenderCamera is made for each frame from an entity's
// component and transform.
#pragma once

#include "Common/Id.h"
#include "Common/PrimitiveTypes.h"
#include "EngineAPI/RenderComponents.h"
#include "Utilities/MathSimd.h"

#include <optional>

namespace primal::graphics::camera
{

// A camera's view and projection for one frame.
class RenderCamera
{
  public:
    // From a render::Camera and the world position and axes of its entity (after transform::update_matrices()).
    PRIMAL_API RenderCamera(const render::Camera &camera, math::v3 position, math::v3 direction, math::v3 up);

    [[nodiscard]] constexpr auto view() const -> math::mat
    {
        return _view;
    }
    [[nodiscard]] constexpr auto projection() const -> math::mat
    {
        return _projection;
    }
    [[nodiscard]] constexpr auto inverse_projection() const -> math::mat
    {
        return _inverse_projection;
    }
    [[nodiscard]] constexpr auto view_projection() const -> math::mat
    {
        return _view_projection;
    }
    [[nodiscard]] constexpr auto inverse_view_projection() const -> math::mat
    {
        return _inverse_view_projection;
    }
    [[nodiscard]] constexpr auto position() const -> math::vec
    {
        return _position;
    }
    [[nodiscard]] constexpr auto direction() const -> math::vec
    {
        return _direction;
    }
    [[nodiscard]] constexpr auto up() const -> math::vec
    {
        return _up;
    }
    [[nodiscard]] constexpr auto near_z() const -> f32
    {
        return _near_z;
    }
    [[nodiscard]] constexpr auto far_z() const -> f32
    {
        return _far_z;
    }
    // Perspective cameras: the vertical field of view as a fraction of pi, and width / height.
    [[nodiscard]] constexpr auto field_of_view() const -> f32
    {
        return _field_of_view;
    }
    [[nodiscard]] constexpr auto aspect_ratio() const -> f32
    {
        return _aspect_ratio;
    }
    // Orthographic cameras: the view's size in world units.
    [[nodiscard]] constexpr auto view_width() const -> f32
    {
        return _view_width;
    }
    [[nodiscard]] constexpr auto view_height() const -> f32
    {
        return _view_height;
    }
    [[nodiscard]] constexpr auto projection_type() const -> render::Projection
    {
        return _projection_type;
    }

  private:
    math::mat _view;
    math::mat _projection;
    math::mat _inverse_projection;
    math::mat _view_projection;
    math::mat _inverse_view_projection;
    math::vec _position;
    math::vec _direction;
    math::vec _up;
    f32 _near_z;
    f32 _far_z;
    f32 _field_of_view;
    f32 _aspect_ratio;
    f32 _view_width;
    f32 _view_height;
    render::Projection _projection_type;
};

// The camera of an entity with a render::Camera (game_entity::EntityId), or nothing: an invalid id, an entity that
// doesn't exist, or one without the component.
[[nodiscard]] PRIMAL_API auto camera_of(id::id_type entity) -> std::optional<RenderCamera>;

}
