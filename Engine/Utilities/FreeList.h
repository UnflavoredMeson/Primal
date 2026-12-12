// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/PrimitiveTypes.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <utility>

namespace primal::utl
{

template <typename T>
class free_list
{
  public:
    free_list() = default;
    explicit free_list(const u32 count)
    {
        reserve(count);
    }
    free_list(const free_list &) = delete;
    auto operator=(const free_list &) -> free_list & = delete;
    free_list(free_list &&other) noexcept
    {
        take(other);
    }
    auto operator=(free_list &&other) noexcept -> free_list &
    {
        if (this != &other)
        {
            release();
            take(other);
        }
        return *this;
    }
    ~free_list()
    {
        assert(!_size && "A free list was destroyed with items in it.");
        release();
    }

    template <class... params>
    auto add(params &&...p) -> u32
    {
        const bool reuse{_next_free_index != u32_invalid_id};
        const u32 id{reuse ? _next_free_index : _count};
        u32 next_free{u32_invalid_id};
        if (reuse)
        {
            assert(id < _count && !is_live(id));
            std::memcpy(&next_free, slot(id), sizeof(u32));
        }
        else
        {
            if (_count == max_capacity)
            {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
                throw std::length_error{"free_list has exhausted its u32 id capacity"};
#else
                std::terminate();
#endif
            }
            reserve(_count + 1);
        }

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try
        {
#endif
            ::new (static_cast<void *>(slot(id))) T(std::forward<params>(p)...);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        }
        catch (...)
        {
            if (reuse)
            {
                std::memcpy(slot(id), &next_free, sizeof(u32));
            }
            throw;
        }
#endif

        if (reuse)
        {
            _next_free_index = next_free;
        }
        else
        {
            ++_count;
        }
        set_live(id, true);
        ++_size;
        return id;
    }

    auto remove(const u32 id) -> void
    {
        if (!contains(id)) [[unlikely]]
        {
            assert(false && "free_list::remove(): the id isn't in the list (removed twice?).");
            return;
        }
        std::destroy_at(item(id));
        set_live(id, false);
        DEBUG_OP(std::memset(slot(id), 0xcc, slot_size));
        std::memcpy(slot(id), &_next_free_index, sizeof(u32));
        _next_free_index = id;
        --_size;
    }

    auto clear() -> void
    {
        release();
    }

    [[nodiscard]] auto contains(const u32 id) const -> bool
    {
        return id < _count && is_live(id);
    }

    [[nodiscard]] auto size() const -> u32
    {
        return _size;
    }

    [[nodiscard]] auto capacity() const -> u32
    {
        return _count;
    }

    [[nodiscard]] auto empty() const -> bool
    {
        return _size == 0;
    }

    [[nodiscard]] auto operator[](const u32 id) -> T &
    {
        assert(contains(id));
        return *item(id);
    }

    [[nodiscard]] auto operator[](const u32 id) const -> const T &
    {
        assert(contains(id));
        return *item(id);
    }

  private:
    static constexpr u32 first_block_bits{3};
    static constexpr u32 max_blocks{32 - first_block_bits};
    static constexpr u32 max_capacity{u32_invalid_id - (1u << first_block_bits) + 1};
    static constexpr size_t slot_size{(std::max)(sizeof(T), sizeof(u32))};
    static constexpr size_t allocation_alignment{
        (std::max)({alignof(T), alignof(u32), static_cast<size_t>(__STDCPP_DEFAULT_NEW_ALIGNMENT__)})};
    static constexpr auto slot_alignment{static_cast<std::align_val_t>(allocation_alignment)};

    struct Location
    {
        u32 block;
        u32 offset;
    };

    [[nodiscard]] static constexpr auto locate(const u32 id) -> Location
    {
        assert(id < max_capacity);
        const u64 index{u64{id} + (u64{1} << first_block_bits)};
        const u32 block{static_cast<u32>(std::bit_width(index)) - 1 - first_block_bits};
        return {.block = block, .offset = static_cast<u32>(index - (u64{1} << (block + first_block_bits)))};
    }

    [[nodiscard]] static constexpr auto block_slots(const u32 block) -> u32
    {
        return 1u << (block + first_block_bits);
    }

    [[nodiscard]] auto slot(const u32 id) const -> std::byte *
    {
        const Location at{locate(id)};
        return _blocks[at.block] + size_t{at.offset} * slot_size;
    }

    [[nodiscard]] auto item(const u32 id) const -> T *
    {
        return std::launder(reinterpret_cast<T *>(slot(id)));
    }

    [[nodiscard]] auto is_live(const u32 id) const -> bool
    {
        const Location at{locate(id)};
        return (_live[at.block][at.offset / 64] >> (at.offset % 64)) & 1;
    }

    auto set_live(const u32 id, const bool live) -> void
    {
        const Location at{locate(id)};
        const u64 bit{u64{1} << (at.offset % 64)};
        u64 &word{_live[at.block][at.offset / 64]};
        word = live ? (word | bit) : (word & ~bit);
    }

    auto reserve(const u32 count) -> void
    {
        if (count > max_capacity)
        {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            throw std::length_error{"free_list reserve exceeds its u32 id capacity"};
#else
            std::terminate();
#endif
        }
        while (_capacity < count)
        {
            const u32 block{
                static_cast<u32>(std::countr_zero(_capacity + (1u << first_block_bits))) - first_block_bits};
            assert(block < max_blocks && !_blocks[block]);
            const u32 slots{block_slots(block)};
            const size_t max_size{(std::numeric_limits<size_t>::max)()}; // NOLINT(readability-redundant-parentheses):
                                                                         // Windows headers define max as a macro.
            if (size_t{slots} > max_size / slot_size)
            {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
                throw std::bad_array_new_length{};
#else
                std::terminate();
#endif
            }

            const size_t words{(size_t{slots} + 63) / 64};
            std::unique_ptr<u64[]> live{new u64[words]{}};
            auto *const storage{static_cast<std::byte *>(::operator new(size_t{slots} * slot_size, slot_alignment))};
            _blocks[block] = storage;
            _live[block] = live.release();
            _capacity += slots;
        }
    }

    auto release() -> void
    {
        for (u32 id{0}; id < _count; ++id)
        {
            if (is_live(id))
            {
                std::destroy_at(item(id));
            }
        }
        for (u32 block{0}; block < max_blocks; ++block)
        {
            if (_blocks[block])
            {
                ::operator delete(_blocks[block], slot_alignment);
                delete[] _live[block];
            }
        }
        _blocks = {};
        _live = {};
        _capacity = 0;
        _count = 0;
        _size = 0;
        _next_free_index = u32_invalid_id;
    }

    auto take(free_list &other) -> void
    {
        _blocks = other._blocks;
        _live = other._live;
        _capacity = other._capacity;
        _count = other._count;
        _size = other._size;
        _next_free_index = other._next_free_index;

        other._blocks = {};
        other._live = {};
        other._capacity = 0;
        other._count = 0;
        other._size = 0;
        other._next_free_index = u32_invalid_id;
    }

    std::array<std::byte *, max_blocks> _blocks{};
    std::array<u64 *, max_blocks> _live{};
    u32 _capacity{0};
    u32 _count{0};
    u32 _size{0};
    u32 _next_free_index{u32_invalid_id};
};
}
