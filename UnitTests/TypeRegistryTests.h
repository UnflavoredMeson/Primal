// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "EngineAPI/Reflection.h"

#include <array>
#include <span>

namespace type_registry_test
{

struct SharedComponent
{
    u32 value{0};

    static auto primal_fields() -> std::span<const primal::reflect::FieldInfo>
    {
        static const std::array fields{primal::reflect::make_field<SharedComponent, &SharedComponent::value>("value")};
        return fields;
    }

    inline static const u8 primal_registration{
        primal::reflect::detail::register_reflected<SharedComponent, primal::reflect::TypeKind::component>(
            "TypeRegistryTestShared",
            &primal_fields)};
};

[[nodiscard]] auto registration_seen_in_other_file() -> const u8 *;
[[nodiscard]] auto registration_seen_from_another_file() -> const u8 *;

}
