#pragma once
#include "EngineAPI/Reflection.h"

#include "game_script_properties.generated.h"

PRIMAL_GAME_SCRIPT(.name = "Fan")
class FanScript : public primal::script::GameScript
{
    PRIMAL_GENERATED_BODY()
  public:
    FanScript()
        : _angle{0.f}
    {
    }
    auto update(f32 dt) -> void;
    f32 not_reflected{0.f};
    PRIMAL_PROPERTY(.min = 0.f)
    f32 speed{45.f};

  private:
    PRIMAL_PROPERTY()
    game_entity::Entity target;
    f32 _angle;
};
