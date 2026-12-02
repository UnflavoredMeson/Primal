// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"
#include "EngineAPI/Input.h"

namespace primal::input
{

PRIMAL_API auto bind(InputSource source) -> void;
PRIMAL_API auto unbind(InputSource::Type type, InputCode code) -> void;
PRIMAL_API auto unbind(u64 binding) -> void;
PRIMAL_API auto set(InputSource::Type type, InputCode code, math::v3 value) -> void;
}
