// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/Id.h"
#include "../Common/PrimitiveTypes.h"
#include "../Utilities/MathTypes.h"

namespace primal::transform
{

enum class Space : u32
{
    absolute,
    local,
    world,
};

DEFINE_TYPED_ID(TransformId);

class Component final
{
  public:
    constexpr explicit Component(TransformId id)
        : _id{id}
    {
    }
    constexpr Component()
        : _id{id::invalid_id}
    {
    }
    constexpr auto get_id() const -> TransformId
    {
        return _id;
    }
    constexpr auto is_valid() const -> bool
    {
        return id::is_valid(_id);
    }

    // TODO: we might want to add a parameter to rotation and position
    //       to get them with respect to the local frame or world space.
    PRIMAL_API auto rotation() const -> math::v4;
    PRIMAL_API auto position() const -> math::v3;
    PRIMAL_API auto scale() const -> math::v3;
    PRIMAL_API auto right() const -> math::v3;
    PRIMAL_API auto up() const -> math::v3;
    PRIMAL_API auto front() const -> math::v3;
    PRIMAL_API auto local_frame() const -> math::m3x3;

    PRIMAL_API auto calculate_local_position(const math::v3 delta) const -> math::v3;
    PRIMAL_API auto calculate_absolute_rotation(const math::v3 rotation) const -> math::v4;
    PRIMAL_API auto calculate_local_rotation(const math::v3 delta) const -> math::v4;
    PRIMAL_API auto calculate_world_rotation(const math::v3 delta) const -> math::v4;

  private:
    TransformId _id;
};

}
