// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/Id.h"
#include "../Common/PrimitiveTypes.h"
#include "../Utilities/MathTypes.h"

namespace primal::graphics
{

DEFINE_TYPED_ID(LightId);

class Light
{
  public:
    enum class Type : u32
    {
        directional,
        point,
        spot,
        ambient,

        count
    };

    constexpr explicit Light(LightId id, u64 light_set_key)
        : _light_set_key{light_set_key}
        , _id{id}
    {
    }
    constexpr Light() = default;
    constexpr auto get_id() const -> LightId
    {
        return _id;
    }
    constexpr auto light_set_key() const -> u64
    {
        return _light_set_key;
    }
    constexpr auto is_valid() const -> bool
    {
        return id::is_valid(_id);
    }

    PRIMAL_API auto is_enabled(bool is_enabled) const -> void;
    PRIMAL_API auto intensity(f32 intensity) const -> void;
    PRIMAL_API auto color(math::v3 color) const -> void;
    PRIMAL_API auto attenuation(math::v3 attenuation) const -> void;
    PRIMAL_API auto range(f32 range) const -> void;
    PRIMAL_API auto cone_angles(f32 umbra, f32 penumbra) const -> void;

    PRIMAL_API auto is_enabled() const -> bool;
    PRIMAL_API auto intensity() const -> f32;
    PRIMAL_API auto color() const -> math::v3;
    PRIMAL_API auto attenuation() const -> math::v3;
    PRIMAL_API auto range() const -> f32;
    PRIMAL_API auto umbra() const -> f32;
    PRIMAL_API auto penumbra() const -> f32;
    PRIMAL_API auto light_type() const -> Type;
    PRIMAL_API auto entity_id() const -> id::id_type;

  private:
    u64 _light_set_key{0};
    LightId _id{id::invalid_id};
};
}
