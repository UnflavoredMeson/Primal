// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "EngineAPI/Actor.h"
#include "EngineAPI/RenderParts.h"
#include "Utilities/Math.h"

#include <cassert>
#include <string_view>
#include <utility>

// What the renderer test's scene is made of.
namespace engine_test
{

// An actor that is a single T, made with the arguments after the ActorInit.
template <class T>
class SinglePartActor : public primal::actor::Actor
{
    PRIMAL_ACTOR_CLASS(SinglePartActor, primal::actor::Actor)
  public:
    template <class... Args>
    explicit SinglePartActor(const primal::actor::ActorInit &init, Args &&...args)
        : Actor{init}
        , _part{add_part<T>("Root", {}, nullptr, std::forward<Args>(args)...)}
    {
        assert(_part != nullptr);
    }

    [[nodiscard]] auto part() const -> T &
    {
        return *_part;
    }

  private:
    T *_part;
};

// Rotation: pitch, yaw and roll in radians.
[[nodiscard]] inline auto spawn_info(
    const std::string_view name,
    const primal::math::v3 position,
    const primal::math::v3 rotation = {}) -> primal::actor::SpawnInfo
{
    return {.name = name, .transform = {.position = position, .rotation = primal::math::quat_from_euler(rotation)}};
}

}
