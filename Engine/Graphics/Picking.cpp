// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Picking.h"

#include <algorithm>
#include <vector>

namespace primal::graphics
{

auto find_outlined_items(
    const std::span<const id::id_type> item_entities,
    const std::span<const id::id_type> outlined,
    utl::vector<u32> &items) -> void
{
    items.clear();
    if (outlined.empty())
    {
        return;
    }
    std::vector<id::id_type> sorted(outlined.begin(), outlined.end());
    std::ranges::sort(sorted);
    for (size_t i{0}; i < item_entities.size(); ++i)
    {
        if (std::ranges::binary_search(sorted, item_entities[i]))
        {
            items.push_back(static_cast<u32>(i));
        }
    }
}

}
