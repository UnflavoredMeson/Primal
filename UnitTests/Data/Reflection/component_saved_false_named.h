#pragma once
#include "EngineAPI/Reflection.h"

#include "component_saved_false_named.generated.h"

PRIMAL_COMPONENT(.name = "CachedDerivedData", .saved = false)
struct DerivedData
{
    PRIMAL_GENERATED_BODY()
    u64 digest{0};
};
