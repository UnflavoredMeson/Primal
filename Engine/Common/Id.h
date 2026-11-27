// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "PrimitiveTypes.h"

#include <cassert>
#include <type_traits>

namespace primal::id
{

using id_type = u32;

namespace detail
{

constexpr u32 generation_bits{8};
constexpr u32 index_bits{sizeof(id_type) * 8 - generation_bits};
constexpr id_type index_mask{(id_type{1} << index_bits) - 1};
constexpr id_type generation_mask{(id_type{1} << generation_bits) - 1};
} // detail namespace

constexpr id_type invalid_id{static_cast<id_type>(-1)};
constexpr u32 min_deleted_elements{1024};

using generation_type =
    std::conditional_t<detail::generation_bits <= 16, std::conditional_t<detail::generation_bits <= 8, u8, u16>, u32>;
static_assert(sizeof(generation_type) * 8 >= detail::generation_bits);
static_assert((sizeof(id_type) - sizeof(generation_type)) > 0);

constexpr generation_type max_generation{
    static_cast<generation_type>(detail::generation_mask - 1)}; // e.g. 254 for 8-bit generations.

constexpr auto is_valid(id_type id) -> bool
{
    return id != invalid_id;
}

constexpr auto index(id_type id) -> id_type
{
    const id_type index{id & detail::index_mask};
    assert(index != detail::index_mask);
    return index;
}

constexpr auto generation(id_type id) -> id_type
{
    return (id >> detail::index_bits) & detail::generation_mask;
}

constexpr auto new_generation(id_type id) -> id_type
{
    const id_type generation{id::generation(id) + 1};
    assert(generation < ((u64{1} << detail::generation_bits) - 1));
    return index(id) | (generation << detail::index_bits);
}

#if _DEBUG
namespace detail
{
struct IdBase
{
    constexpr explicit IdBase(id_type id)
        : _id{id}
    {
    }
    constexpr operator id_type() const
    {
        return _id;
    }

  private:
    id_type _id;
};
} // detail namespace

#define DEFINE_TYPED_ID(name)                                                                                          \
    struct name final : id::detail::IdBase                                                                             \
    {                                                                                                                  \
        constexpr explicit name(id::id_type id)                                                                        \
            : IdBase{id}                                                                                               \
        {                                                                                                              \
        }                                                                                                              \
        constexpr name()                                                                                               \
            : IdBase{0}                                                                                                \
        {                                                                                                              \
        }                                                                                                              \
    };
#else
#define DEFINE_TYPED_ID(name) using name = id::id_type;
#endif

}
