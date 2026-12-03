// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/Id.h"
#include "../Common/PrimitiveTypes.h"
#include "../Utilities/MathTypes.h"
#include "GeometryComponent.h"
#include "ScriptComponent.h"
#include "TransformComponent.h"

#include <cassert>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>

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
    [[nodiscard]] PRIMAL_API auto script() const -> script::Component;
    [[nodiscard]] PRIMAL_API auto geometry() const -> geometry::Component;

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

  private:
    EntityId _id;
};
}

namespace primal::script
{
class EntityScript : public game_entity::Entity
{
  public:
    virtual ~EntityScript() = default;
    virtual void begin_play()
    {
    }
    virtual void update(f32)
    {
    }

  protected:
    constexpr explicit EntityScript(game_entity::Entity entity)
        : game_entity::Entity{entity.get_id()}
    {
    }

    auto set_rotation(const math::v4 rotation_quaternion) const -> void
    {
        set_rotation(this, rotation_quaternion);
    }
    auto set_position(const math::v3 position) const -> void
    {
        set_position(this, position);
    }
    auto set_scale(const math::v3 scale) const -> void
    {
        set_scale(this, scale);
    }

    PRIMAL_API static auto set_rotation(const game_entity::Entity *const entity, const math::v4 rotation_quaternion)
        -> void;
    PRIMAL_API static auto set_position(const game_entity::Entity *const entity, const math::v3 position) -> void;
    PRIMAL_API static auto set_scale(const game_entity::Entity *const entity, const math::v3 scale) -> void;
};

namespace detail
{
using script_ptr = std::unique_ptr<EntityScript>;
using script_creator = script_ptr (*)(game_entity::Entity entity);
using string_hash = std::hash<std::string>;

PRIMAL_API auto register_script(size_t, script_creator) -> u8;
#ifdef USE_WITH_EDITOR
#if defined(PRIMAL_ENGINE_IMPORTS) || defined(PRIMAL_ENGINE_EXPORTS)
extern "C" PRIMAL_API
#else
extern "C"
#if defined(_MSC_VER)
    __declspec(dllexport)
#else
    __attribute__((visibility("default")))
#endif
#endif
    auto get_script_creator(size_t tag) -> script_creator;
#else
PRIMAL_API auto get_script_creator(size_t tag) -> script_creator;
#endif

template <class script_class>
auto create_script(game_entity::Entity entity) -> script_ptr
{
    assert(entity.is_valid());
    return std::make_unique<script_class>(entity);
}

#ifdef USE_WITH_EDITOR
PRIMAL_API u8 add_script_name(const char *name);

#define REGISTER_SCRIPT(TYPE)                                                                                          \
    namespace                                                                                                          \
    {                                                                                                                  \
    const u8 _reg_##TYPE{primal::script::detail::register_script(                                                      \
        primal::script::detail::string_hash()(#TYPE),                                                                  \
        &primal::script::detail::create_script<TYPE>)};                                                                \
    const u8 _name_##TYPE{primal::script::detail::add_script_name(#TYPE)};                                             \
    }

#else
#define REGISTER_SCRIPT(TYPE)                                                                                          \
    namespace                                                                                                          \
    {                                                                                                                  \
    const u8 _reg_##TYPE{primal::script::detail::register_script(                                                      \
        primal::script::detail::string_hash()(#TYPE),                                                                  \
        &primal::script::detail::create_script<TYPE>)};                                                                \
    }

#endif
}
}
