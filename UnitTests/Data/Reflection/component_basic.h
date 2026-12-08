#pragma once
#include "EngineAPI/Reflection.h"

#include "component_basic.generated.h"

PRIMAL_COMPONENT()
struct Spinner
{
    PRIMAL_GENERATED_BODY()
    math::v3 axis{0.f, 1.f, 0.f};
    f32 speed{90.f};
    u32 flags{0};
    bool enabled{true};
    std::array<f32, 3> weights{};
    static constexpr u32 version{2};
    auto speed_in_radians() const -> f32
    {
        return speed * 0.01745f;
    }
};
