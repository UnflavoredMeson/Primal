// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Utilities/FreeList.h"

#include <doctest.h>

#include <array>
#include <cstdint>
#include <stdexcept>
#include <utility>

using namespace primal;

TEST_SUITE_BEGIN("utl::free_list");

namespace
{
struct SelfReferential
{
    DISABLE_COPY_AND_MOVE(SelfReferential);

    explicit SelfReferential(const u32 initial_value)
        : self{this}
        , value{initial_value}
    {
    }

    const SelfReferential *self;
    u32 value;
};

struct DestructionCounter
{
    static inline s32 destructions{0};

    u32 value{0};

    ~DestructionCounter()
    {
        ++destructions;
    }
};

struct ThrowOnDemand
{
    static inline bool should_throw{false};
    static inline s32 destructions{0};

    explicit ThrowOnDemand(const u32 initial_value)
        : value{initial_value}
    {
        if (should_throw)
        {
            throw std::runtime_error{"construction failed"};
        }
    }

    ~ThrowOnDemand()
    {
        ++destructions;
    }

    u32 value;
};

struct alignas(64) OverAligned
{
    explicit OverAligned(const u32 initial_value)
        : value{initial_value}
    {
    }

    u32 value;
    std::array<u32, 15> _padding{};
};

template <typename List>
auto contains(const List &items, const u32 id) -> bool
{
    if constexpr (requires { items.contains(id); })
    {
        return items.contains(id);
    }
    else
    {
        return false;
    }
}

template <typename List>
auto clear_if_supported(List &items) -> bool
{
    if constexpr (requires { items.clear(); })
    {
        items.clear();
        return true;
    }
    else
    {
        return false;
    }
}
}

TEST_CASE("self-referential non-movable items survive growth")
{
    utl::free_list<SelfReferential> items{};
    const u32 self_id{items.add(42)};

    for (u32 i{0}; i < 1'000; ++i)
    {
        items.add(i);
    }

    CHECK(items[self_id].self == &items[self_id]);
    CHECK(items[self_id].value == 42U);

    for (u32 id{0}; id < 1'001; ++id)
    {
        items.remove(id);
    }
}

TEST_CASE("references remain stable across 1,000 additions")
{
    utl::free_list<u32> items{};
    const u32 first_id{items.add(1234)};
    const u32 *const first_address{&items[first_id]};

    for (u32 i{0}; i < 1'000; ++i)
    {
        items.add(i);
    }

    CHECK(first_address == &items[first_id]);
    CHECK(items[first_id] == 1234U);

    for (u32 id{0}; id < 1'001; ++id)
    {
        items.remove(id);
    }
}

TEST_CASE("removed slots are reused and contains tracks live items")
{
    utl::free_list<u32> items{};
    const u32 removed_id{items.add(10)};
    const u32 live_id{items.add(20)};

    CHECK(contains(items, removed_id));
    CHECK(contains(items, live_id));

    items.remove(removed_id);
    CHECK_FALSE(contains(items, removed_id));

    const u32 reused_id{items.add(30)};
    CHECK(reused_id == removed_id);
    CHECK(contains(items, reused_id));
    CHECK(items[reused_id] == 30U);

    items.remove(live_id);
    items.remove(reused_id);
}

TEST_CASE("removing an item destroys it once and refuses repeated removal")
{
    DestructionCounter::destructions = 0;
    {
        utl::free_list<DestructionCounter> items{};
        const u32 id{items.add()};
        items.remove(id);

        CHECK(DestructionCounter::destructions == 1);
        CHECK(items.size() == 0U);

#if defined(NDEBUG)
        // Debug builds assert on invalid removals, so exercise the non-asserting contract in Release.
        items.remove(id);
        CHECK(DestructionCounter::destructions == 1);
        CHECK(items.size() == 0U);
#endif
    }
    CHECK(DestructionCounter::destructions == 1);
}

TEST_CASE("clear destroys each live item and resets the list")
{
    DestructionCounter::destructions = 0;
    {
        utl::free_list<DestructionCounter> items{};
        const u32 first_id{items.add()};
        const u32 second_id{items.add()};
        items.remove(first_id);
        const u32 reused_id{items.add()};

        const bool cleared{clear_if_supported(items)};
        CHECK(cleared);
        if (!cleared)
        {
            items.remove(second_id);
            items.remove(reused_id);
        }
        CHECK(items.empty());
        CHECK(items.size() == 0U);
        CHECK(DestructionCounter::destructions == 3);
    }
    CHECK(DestructionCounter::destructions == 3);
}

TEST_CASE("throwing construction preserves reused free slots")
{
    ThrowOnDemand::should_throw = false;
    ThrowOnDemand::destructions = 0;
    utl::free_list<ThrowOnDemand> items{};
    const u32 first_id{items.add(10)};
    const u32 second_id{items.add(20)};
    items.remove(first_id);
    items.remove(second_id);

    ThrowOnDemand::should_throw = true;
    CHECK_THROWS(items.add(30));
    ThrowOnDemand::should_throw = false;

    CHECK(items.size() == 0U);
    CHECK_FALSE(items.contains(second_id));

    const u32 reused_second_id{items.add(40)};
    const u32 reused_first_id{items.add(50)};
    CHECK(reused_second_id == second_id);
    CHECK(reused_first_id == first_id);
    CHECK(items[reused_second_id].value == 40U);
    CHECK(items[reused_first_id].value == 50U);

    items.remove(reused_second_id);
    items.remove(reused_first_id);
    CHECK(ThrowOnDemand::destructions == 4);
}

TEST_CASE("over-aligned items retain their required alignment")
{
    utl::free_list<OverAligned> items{};
    for (u32 i{0}; i < 32; ++i)
    {
        const u32 id{items.add(i)};
        CHECK(reinterpret_cast<std::uintptr_t>(&items[id]) % alignof(OverAligned) == 0U);
    }
    for (u32 id{0}; id < 32; ++id)
    {
        items.remove(id);
    }
}

TEST_CASE("reserve rejects counts outside the u32 id range")
{
    CHECK_THROWS(utl::free_list<u32>{u32_invalid_id});
}

TEST_CASE("moves transfer live items and release replaced ownership")
{
    DestructionCounter::destructions = 0;
    utl::free_list<DestructionCounter> source{};
    const u32 source_id{source.add()};
    utl::free_list<DestructionCounter> moved{std::move(source)};

    CHECK(source.empty()); // NOLINT(bugprone-use-after-move): free_list::take resets moved-from lists to empty.
    CHECK(moved.contains(source_id));

    utl::free_list<DestructionCounter> destination{};
    destination.add();
    destination = std::move(moved);

    CHECK(moved.empty()); // NOLINT(bugprone-use-after-move): free_list::take resets moved-from lists to empty.
    CHECK(destination.contains(source_id));
    CHECK(DestructionCounter::destructions == 1);

    destination.remove(source_id);
    CHECK(DestructionCounter::destructions == 2);
}

#if defined(NDEBUG)
TEST_CASE("the list destructor destroys live items")
{
    DestructionCounter::destructions = 0;
    {
        utl::free_list<DestructionCounter> items{};
        items.add();
    }
    CHECK(DestructionCounter::destructions == 1);
}
#endif

TEST_SUITE_END();
