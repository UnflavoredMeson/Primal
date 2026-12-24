// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

#include <compare>
#include <optional>
#include <string>
#include <string_view>

// The identity of something in the editor's files: it stays the same when the thing is renamed or moved.
namespace primal::editor::model
{

struct Guid
{
    u64 high{0};
    u64 low{0};

    [[nodiscard]] auto operator<=>(const Guid &) const = default;
    // Whether it names something. The empty one means "none".
    [[nodiscard]] constexpr auto is_valid() const -> bool
    {
        return high != 0 || low != 0;
    }
};

[[nodiscard]] auto new_guid() -> Guid;
// "01234567-89ab-4def-8123-456789abcdef"
[[nodiscard]] auto to_text(const Guid &guid) -> std::string;
[[nodiscard]] auto guid_from_text(std::string_view text) -> std::optional<Guid>;

}
