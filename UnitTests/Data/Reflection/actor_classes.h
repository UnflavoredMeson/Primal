#pragma once
#include "EngineAPI/Actor.h"

#include "actor_classes.generated.h"

namespace game
{

PRIMAL_ACTOR()
class Turret final : public primal::actor::Actor, private Helper
{
    PRIMAL_GENERATED_BODY()
  public:
    using Actor::Actor;
    PRIMAL_PROPERTY(.min = 0.f)
    f32 speed{1.f};
    PRIMAL_PROPERTY()
    primal::actor::ActorRef<Turret> target;
    f32 not_reflected{0.f};
};

PRIMAL_PART(.name = "game::Lamp")
class Lamp : public primal::actor::detail::ComponentPart<std::array<unsigned int, 2>>
{
    PRIMAL_GENERATED_BODY()
};

PRIMAL_BEHAVIOR()
struct Blink : primal::actor::Behavior
{
    PRIMAL_GENERATED_BODY()
};

}
