#pragma once
#include "EngineAPI/Reflection.h"

#include "nested_templates.generated.h"

PRIMAL_GAME_SCRIPT()
class PairList : public primal::script::GameScript
{
    PRIMAL_GENERATED_BODY()
    PRIMAL_PROPERTY()
    std::vector<std::array<u32, 2>> pairs;
};

PRIMAL_COMPONENT()
struct IndexList
{
    PRIMAL_GENERATED_BODY()
    std::array<u32, 4> indices{};
};
