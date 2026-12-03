// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "../Common/CommonDefinitions.h"
#include "../Common/PrimitiveTypes.h"
#include "../Utilities/MathTypes.h"
#include "../Utilities/Vector.h"

#include <cassert>

namespace primal::input
{

enum class Axis : u32
{
    x = 0,
    y = 1,
    z = 2,
};

struct ModifierKey
{
    // Bitmask values intentionally remain unscoped so they can be combined with bitwise operators.
    enum Key : u32
    {
        none = 0x00,
        left_shift = 0x01,
        right_shift = 0x02,
        shift = left_shift | right_shift,
        left_ctrl = 0x04,
        right_ctrl = 0x08,
        ctrl = left_ctrl | right_ctrl,
        left_alt = 0x10,
        right_alt = 0x20,
        alt = left_alt | right_alt,
    };
};

struct InputValue
{
    math::v3 previous;
    math::v3 current;
};

enum class InputCode : u32
{
    mouse_position,
    mouse_position_x,
    mouse_position_y,
    mouse_left,
    mouse_right,
    mouse_middle,
    mouse_wheel,

    key_backspace,
    key_tab,
    key_return,
    key_shift,
    key_left_shift,
    key_right_shift,
    key_control,
    key_left_control,
    key_right_control,
    key_alt,
    key_left_alt,
    key_right_alt,
    key_pause,
    key_capslock,
    key_escape,
    key_space,
    key_page_up,
    key_page_down,
    key_home,
    key_end,
    key_left,
    key_up,
    key_right,
    key_down,
    key_print_screen,
    key_insert,
    key_delete,

    key_0,
    key_1,
    key_2,
    key_3,
    key_4,
    key_5,
    key_6,
    key_7,
    key_8,
    key_9,

    key_a,
    key_b,
    key_c,
    key_d,
    key_e,
    key_f,
    key_g,
    key_h,
    key_i,
    key_j,
    key_k,
    key_l,
    key_m,
    key_n,
    key_o,
    key_p,
    key_q,
    key_r,
    key_s,
    key_t,
    key_u,
    key_v,
    key_w,
    key_x,
    key_y,
    key_z,

    key_numpad_0,
    key_numpad_1,
    key_numpad_2,
    key_numpad_3,
    key_numpad_4,
    key_numpad_5,
    key_numpad_6,
    key_numpad_7,
    key_numpad_8,
    key_numpad_9,

    key_multiply,
    key_add,
    key_subtract,
    key_decimal,
    key_divide,

    key_f1,
    key_f2,
    key_f3,
    key_f4,
    key_f5,
    key_f6,
    key_f7,
    key_f8,
    key_f9,
    key_f10,
    key_f11,
    key_f12,

    key_numlock,
    key_scrollock,
    key_colon,
    key_plus,
    key_comma,
    key_minus,
    key_period,
    key_question,
    key_bracket_open,
    key_pipe,
    key_bracket_close,
    key_quote,
    key_tilde,

    // Not an input: what the platform key maps return for a key the engine doesn't know.
    invalid = u32_invalid_id,
};

struct InputSource
{
    // Values intentionally remain unscoped because they index the per-source callback array directly.
    enum Type : u32
    {
        keyboard,
        mouse,
        controller,
        raw,

        count
    };

    u64 binding{0};
    Type source_type{};
    InputCode code{};
    f32 multiplier{0};
    bool is_discrete{true};
    input::Axis source_axis{}; // qualified: the next member is named like its type (GCC -Wchanges-meaning)
    input::Axis axis{};
    ModifierKey::Key modifier{};
};

PRIMAL_API auto get(InputSource::Type type, InputCode code, InputValue &value) -> void;
PRIMAL_API auto get(u64 binding, InputValue &value) -> void;

namespace detail
{

class InputSystemBase
{
  public:
    virtual auto on_event(InputSource::Type, InputCode, const InputValue &) -> void = 0;
    virtual auto on_event(u64, const InputValue &) -> void = 0;

  protected:
    PRIMAL_API InputSystemBase();
    PRIMAL_API ~InputSystemBase();
};
}

template <typename T>
class InputSystem final : public detail::InputSystemBase
{
  public:
    using input_callback_t = void (T::*)(InputSource::Type, InputCode, const InputValue &);
    using binding_callback_t = void (T::*)(u64, const InputValue &);

    auto add_handler(InputSource::Type type, T *instance, input_callback_t callback) -> void
    {
        assert(instance && callback && type < InputSource::count);
        auto &collection = _input_callbacks[type];
        for (const auto &func : collection)
        {
            // If handler was already added then don't add it again.
            if (func.instance == instance && func.callback == callback)
            {
                return;
            }
        }

        collection.emplace_back(InputCallback{.instance = instance, .callback = callback});
    }

    auto add_handler(u64 binding, T *instance, binding_callback_t callback) -> void
    {
        assert(instance && callback);
        for (const auto &func : _binding_callbacks)
        {
            // If handler was already added then don't add it again.
            if (func.binding == binding && func.instance == instance && func.callback == callback)
            {
                return;
            }
        }

        _binding_callbacks.emplace_back(
            BindingCallback{.binding = binding, .instance = instance, .callback = callback});
    }

    auto on_event(InputSource::Type type, InputCode code, const InputValue &value) -> void override
    {
        assert(type < InputSource::count);
        for (const auto &item : _input_callbacks[type])
        {
            (item.instance->*item.callback)(type, code, value);
        }
    }

    auto on_event(u64 binding, const InputValue &value) -> void override
    {
        for (const auto &item : _binding_callbacks)
        {
            if (item.binding == binding)
            {
                (item.instance->*item.callback)(binding, value);
            }
        }
    }

  private:
    struct InputCallback
    {
        T *instance;
        input_callback_t callback;
    };

    struct BindingCallback
    {
        u64 binding;
        T *instance;
        binding_callback_t callback;
    };

    utl::vector<InputCallback> _input_callbacks[InputSource::count];
    utl::vector<BindingCallback> _binding_callbacks;
};
}
