#pragma once
#include "EngineAPI/Reflection.h"

#include "enum_in_nested_namespace.generated.h"

namespace a::b
{
PRIMAL_ENUM(.name = "Directions")
enum class Direction : u8
{
    left,
    right,
};
}
