// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "FrameStats.h"

#include <format>

namespace primal::editor::model
{

auto FrameStats::add(const f32 seconds) -> void
{
    constexpr double averaged_seconds{0.5};
    _frames.push_back(seconds);
    _total += seconds;
    // The oldest ones go while the others still fill the time.
    auto first{_frames.begin()};
    while (_frames.end() - first > 1 && _total - *first >= averaged_seconds)
    {
        _total -= *first;
        ++first;
    }
    _frames.erase(_frames.begin(), first);
}

auto FrameStats::milliseconds() const -> f32
{
    return _frames.empty() ? 0.f : static_cast<f32>(_total * 1000.0 / static_cast<double>(_frames.size()));
}

auto FrameStats::text() const -> std::string
{
    const f32 average{milliseconds()};
    return average > 0.f ? std::format("{:.1f} ms  {:.0f} FPS", average, 1000.f / average) : std::string{};
}

}
