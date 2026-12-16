// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Test.h"

class EngineTest : public Test
{
  public:
    auto initialize() -> bool override;
    auto run(float dt) -> void override;
    auto shutdown() -> void override;
    // The test fails when the validation layer reported something.
    [[nodiscard]] auto result() const -> int override;
};
