// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PrimitiveTypes.h"

namespace ecs_tests
{

struct SharedComponent
{
    f32 value[3];
};

struct Health
{
    s32 value;
};

}
