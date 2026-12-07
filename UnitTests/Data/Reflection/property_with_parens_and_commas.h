#pragma once
#include "EngineAPI/Reflection.h"

#include "property_with_parens_and_commas.generated.h"

PRIMAL_GAME_SCRIPT()
class TooltipScript : public primal::script::GameScript
{
    PRIMAL_GENERATED_BODY()
    // clang-format off
    PRIMAL_PROPERTY( .min = -1.f, .tooltip = "a, (b) \"c\"" )
    // clang-format on
    f32 value{0.f};
};
