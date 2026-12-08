// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/Id.h"
#include "GeometryComponent.h"
#include "TransformComponent.h"

#include <span>

namespace primal::game_entity
{

DEFINE_TYPED_ID(EntityId);

class Entity
{
  public:
    constexpr explicit Entity(EntityId id)
        : _id{id}
    {
    }

    constexpr Entity()
        : _id{id::invalid_id}
    {
    }

    [[nodiscard]] constexpr auto get_id() const -> EntityId
    {
        return _id;
    }

    [[nodiscard]] constexpr auto is_valid() const -> bool
    {
        return id::is_valid(_id);
    }

    [[nodiscard]] PRIMAL_API auto transform() const -> transform::Component;

    [[nodiscard]] PRIMAL_API auto geometry() const -> geometry::Component;

    [[nodiscard]] PRIMAL_API auto parent() const -> Entity;
    [[nodiscard]] PRIMAL_API auto children() const -> std::span<const EntityId>;

    [[nodiscard]] auto rotation() const -> math::v4
    {
        return transform().rotation();
    }

    [[nodiscard]] auto position() const -> math::v3
    {
        return transform().position();
    }

    [[nodiscard]] auto scale() const -> math::v3
    {
        return transform().scale();
    }

    [[nodiscard]] auto local_rotation() const -> math::v4
    {
        return transform().local_rotation();
    }

    [[nodiscard]] auto local_position() const -> math::v3
    {
        return transform().local_position();
    }

    [[nodiscard]] auto local_scale() const -> math::v3
    {
        return transform().local_scale();
    }

    [[nodiscard]] auto right() const -> math::v3
    {
        return transform().right();
    }

    [[nodiscard]] auto up() const -> math::v3
    {
        return transform().up();
    }

    [[nodiscard]] auto front() const -> math::v3
    {
        return transform().front();
    }

    [[nodiscard]] auto local_frame() const -> math::m3x3
    {
        return transform().local_frame();
    }

    PRIMAL_API auto set_position(math::v3 position) const -> void;
    PRIMAL_API auto set_rotation(math::v4 rotation_quaternion) const -> void;
    PRIMAL_API auto set_scale(math::v3 scale) const -> void;
    PRIMAL_API auto set_local_position(math::v3 position) const -> void;
    PRIMAL_API auto set_local_rotation(math::v4 rotation_quaternion) const -> void;
    PRIMAL_API auto set_local_scale(math::v3 scale) const -> void;

  private:
    EntityId _id;
};

}
