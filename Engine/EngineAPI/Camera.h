// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/Id.h"
#include "../Common/PrimitiveTypes.h"
#include "../Utilities/MathTypes.h"

namespace primal::graphics
{

DEFINE_TYPED_ID(CameraId);

class Camera
{
  public:
    enum class Type : u32
    {
        perspective,
        orthographic
    };

    constexpr explicit Camera(CameraId id)
        : _id{id}
    {
    }
    constexpr Camera() = default;
    constexpr auto get_id() const -> CameraId
    {
        return _id;
    }
    constexpr auto is_valid() const -> bool
    {
        return id::is_valid(_id);
    }

    PRIMAL_API auto up(math::v3 up) const -> void;
    PRIMAL_API auto field_of_view(f32 fov) const -> void;
    PRIMAL_API auto aspect_ratio(f32 aspect_ratio) const -> void;
    PRIMAL_API auto view_width(f32 width) const -> void;
    PRIMAL_API auto view_height(f32 height) const -> void;
    PRIMAL_API auto range(f32 near_z, f32 far_z) const -> void;

    PRIMAL_API auto view() const -> math::m4x4;
    PRIMAL_API auto projection() const -> math::m4x4;
    PRIMAL_API auto inverse_projection() const -> math::m4x4;
    PRIMAL_API auto view_projection() const -> math::m4x4;
    PRIMAL_API auto inverse_view_projection() const -> math::m4x4;
    PRIMAL_API auto up() const -> math::v3;
    PRIMAL_API auto near_z() const -> f32;
    PRIMAL_API auto far_z() const -> f32;
    PRIMAL_API auto field_of_view() const -> f32;
    PRIMAL_API auto aspect_ratio() const -> f32;
    PRIMAL_API auto view_width() const -> f32;
    PRIMAL_API auto view_height() const -> f32;
    PRIMAL_API auto projection_type() const -> Type;
    PRIMAL_API auto entity_id() const -> id::id_type;

  private:
    CameraId _id{id::invalid_id};
};
}
