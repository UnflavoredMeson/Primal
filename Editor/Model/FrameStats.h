// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

#include <string>
#include <vector>

namespace primal::editor::model
{

// How long the editor's last frames took. An average over half a second: a number that changes in every frame can't be
// read.
class FrameStats
{
  public:
    auto add(f32 seconds) -> void;
    [[nodiscard]] auto milliseconds() const -> f32; // 0 without frames
    // "16.7 ms  60 FPS", empty without frames.
    [[nodiscard]] auto text() const -> std::string;

  private:
    std::vector<f32> _frames; // the oldest first
    double _total{0.0};       // of them, in seconds
};

}
