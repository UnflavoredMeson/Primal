// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"
#include "Utilities/MathSimd.h"

namespace primal::graphics::d3d12::camera
{

class d3d12_camera
{
  public:
    explicit d3d12_camera(CameraInitInfo info);

    void update();
    void up(math::v3 up);
    constexpr void field_of_view(f32 fov);
    constexpr void aspect_ratio(f32 aspect_ratio);
    constexpr void view_width(f32 width);
    constexpr void view_height(f32 height);
    constexpr void near_z(f32 near_z);
    constexpr void far_z(f32 far_z);

    [[nodiscard]] constexpr math::mat view() const
    {
        return _view;
    }
    [[nodiscard]] constexpr math::mat projection() const
    {
        return _projection;
    }
    [[nodiscard]] constexpr math::mat inverse_projection() const
    {
        return _inverse_projection;
    }
    [[nodiscard]] constexpr math::mat view_projection() const
    {
        return _view_projection;
    }
    [[nodiscard]] constexpr math::mat inverse_view_projection() const
    {
        return _inverse_view_projection;
    }
    [[nodiscard]] constexpr math::vec position() const
    {
        return _position;
    }
    [[nodiscard]] constexpr math::vec direction() const
    {
        return _direction;
    }
    [[nodiscard]] constexpr math::vec up() const
    {
        return _up;
    }
    [[nodiscard]] constexpr f32 near_z() const
    {
        return _near_z;
    }
    [[nodiscard]] constexpr f32 far_z() const
    {
        return _far_z;
    }
    [[nodiscard]] constexpr f32 field_of_view() const
    {
        return _field_of_view;
    }
    [[nodiscard]] constexpr f32 aspect_ratio() const
    {
        return _aspect_ratio;
    }
    [[nodiscard]] constexpr f32 view_width() const
    {
        return _view_width;
    }
    [[nodiscard]] constexpr f32 view_height() const
    {
        return _view_height;
    }
    [[nodiscard]] constexpr graphics::Camera::Type projection_type() const
    {
        return _projection_type;
    }
    [[nodiscard]] constexpr id::id_type entity_id() const
    {
        return _entity_id;
    }

  private:
    math::mat _view;
    math::mat _projection;
    math::mat _inverse_projection;
    math::mat _view_projection;
    math::mat _inverse_view_projection;
    math::vec _position{};
    math::vec _direction{};
    math::vec _up;
    f32 _near_z;
    f32 _far_z;
    union
    {
        f32 _field_of_view; // The field of view for perspective camera
        f32 _view_width;    // View width in pixels for orthographic camera
    };
    union
    {
        f32 _aspect_ratio; // Width/height aspect ratio for perspective camera
        f32 _view_height;  // View height in pixels for orthographic camera
    };
    graphics::Camera::Type _projection_type;
    id::id_type _entity_id;
    bool _is_dirty;
};

graphics::Camera create(CameraInitInfo info);
void remove(CameraId id);
void set_parameter(CameraId id, CameraParameter::Parameter parameter, const void *const data, u32 data_size);
void get_parameter(CameraId id, CameraParameter::Parameter parameter, void *const data, u32 data_size);
[[nodiscard]] d3d12_camera &get(CameraId id);
}
