// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "CommonHeaders.h"
#if PRIMAL_PLATFORM_WINDOWS

#include "Input.h"
#include "InputWin32.h"

namespace primal::input
{
namespace
{

constexpr InputCode vk_mapping[256]{
    /* 0x00 */ InputCode::invalid,
    /* 0x01 */ InputCode::mouse_left,
    /* 0x02 */ InputCode::mouse_right,
    /* 0x03 */ InputCode::invalid,
    /* 0x04 */ InputCode::mouse_middle,
    /* 0x05 */ InputCode::invalid,
    /* 0x06 */ InputCode::invalid,
    /* 0x07 */ InputCode::invalid,
    /* 0x08 */ InputCode::key_backspace,
    /* 0x09 */ InputCode::key_tab,
    /* 0x0A */ InputCode::invalid,
    /* 0x0B */ InputCode::invalid,
    /* 0x0C */ InputCode::invalid,
    /* 0x0D */ InputCode::key_return,
    /* 0x0E */ InputCode::invalid,
    /* 0x0F */ InputCode::invalid,

    /* 0x10 */ InputCode::key_shift,
    /* 0x11 */ InputCode::key_control,
    /* 0x12 */ InputCode::key_alt,
    /* 0x13 */ InputCode::key_pause,
    /* 0x14 */ InputCode::key_capslock,
    /* 0x15 */ InputCode::invalid,
    /* 0x16 */ InputCode::invalid,
    /* 0x17 */ InputCode::invalid,
    /* 0x18 */ InputCode::invalid,
    /* 0x19 */ InputCode::invalid,
    /* 0x1A */ InputCode::invalid,
    /* 0x1B */ InputCode::key_escape,
    /* 0x1C */ InputCode::invalid,
    /* 0x1D */ InputCode::invalid,
    /* 0x1E */ InputCode::invalid,
    /* 0x1F */ InputCode::invalid,

    /* 0x20 */ InputCode::key_space,
    /* 0x21 */ InputCode::key_page_up,
    /* 0x22 */ InputCode::key_page_down,
    /* 0x23 */ InputCode::key_end,
    /* 0x24 */ InputCode::key_home,
    /* 0x25 */ InputCode::key_left,
    /* 0x26 */ InputCode::key_up,
    /* 0x27 */ InputCode::key_right,
    /* 0x28 */ InputCode::key_down,
    /* 0x29 */ InputCode::invalid,
    /* 0x2A */ InputCode::invalid,
    /* 0x2B */ InputCode::invalid,
    /* 0x2C */ InputCode::key_print_screen,
    /* 0x2D */ InputCode::key_insert,
    /* 0x2E */ InputCode::key_delete,
    /* 0x2F */ InputCode::invalid,

    /* 0x30 */ InputCode::key_0,
    /* 0x31 */ InputCode::key_1,
    /* 0x32 */ InputCode::key_2,
    /* 0x33 */ InputCode::key_3,
    /* 0x34 */ InputCode::key_4,
    /* 0x35 */ InputCode::key_5,
    /* 0x36 */ InputCode::key_6,
    /* 0x37 */ InputCode::key_7,
    /* 0x38 */ InputCode::key_8,
    /* 0x39 */ InputCode::key_9,
    /* 0x3A */ InputCode::invalid,
    /* 0x3B */ InputCode::invalid,
    /* 0x3C */ InputCode::invalid,
    /* 0x3D */ InputCode::invalid,
    /* 0x3E */ InputCode::invalid,
    /* 0x3F */ InputCode::invalid,

    /* 0x40 */ InputCode::invalid,
    /* 0x41 */ InputCode::key_a,
    /* 0x42 */ InputCode::key_b,
    /* 0x43 */ InputCode::key_c,
    /* 0x44 */ InputCode::key_d,
    /* 0x45 */ InputCode::key_e,
    /* 0x46 */ InputCode::key_f,
    /* 0x47 */ InputCode::key_g,
    /* 0x48 */ InputCode::key_h,
    /* 0x49 */ InputCode::key_i,
    /* 0x4A */ InputCode::key_j,
    /* 0x4B */ InputCode::key_k,
    /* 0x4C */ InputCode::key_l,
    /* 0x4D */ InputCode::key_m,
    /* 0x4E */ InputCode::key_n,
    /* 0x4F */ InputCode::key_o,

    /* 0x50 */ InputCode::key_p,
    /* 0x51 */ InputCode::key_q,
    /* 0x52 */ InputCode::key_r,
    /* 0x53 */ InputCode::key_s,
    /* 0x54 */ InputCode::key_t,
    /* 0x55 */ InputCode::key_u,
    /* 0x56 */ InputCode::key_v,
    /* 0x57 */ InputCode::key_w,
    /* 0x58 */ InputCode::key_x,
    /* 0x59 */ InputCode::key_y,
    /* 0x5A */ InputCode::key_z,
    /* 0x5B */ InputCode::invalid,
    /* 0x5C */ InputCode::invalid,
    /* 0x5D */ InputCode::invalid,
    /* 0x5E */ InputCode::invalid,
    /* 0x5F */ InputCode::invalid,

    /* 0x60 */ InputCode::key_numpad_0,
    /* 0x61 */ InputCode::key_numpad_1,
    /* 0x62 */ InputCode::key_numpad_2,
    /* 0x63 */ InputCode::key_numpad_3,
    /* 0x64 */ InputCode::key_numpad_4,
    /* 0x65 */ InputCode::key_numpad_5,
    /* 0x66 */ InputCode::key_numpad_6,
    /* 0x67 */ InputCode::key_numpad_7,
    /* 0x68 */ InputCode::key_numpad_8,
    /* 0x69 */ InputCode::key_numpad_9,
    /* 0x6A */ InputCode::key_multiply,
    /* 0x6B */ InputCode::key_add,
    /* 0x6C */ InputCode::invalid,
    /* 0x6D */ InputCode::key_subtract,
    /* 0x6E */ InputCode::key_decimal,
    /* 0x6F */ InputCode::key_divide,

    /* 0x70 */ InputCode::key_f1,
    /* 0x71 */ InputCode::key_f2,
    /* 0x72 */ InputCode::key_f3,
    /* 0x73 */ InputCode::key_f4,
    /* 0x74 */ InputCode::key_f5,
    /* 0x75 */ InputCode::key_f6,
    /* 0x76 */ InputCode::key_f7,
    /* 0x77 */ InputCode::key_f8,
    /* 0x78 */ InputCode::key_f9,
    /* 0x79 */ InputCode::key_f10,
    /* 0x7A */ InputCode::key_f11,
    /* 0x7B */ InputCode::key_f12,
    /* 0x7C */ InputCode::invalid,
    /* 0x7D */ InputCode::invalid,
    /* 0x7E */ InputCode::invalid,
    /* 0x7F */ InputCode::invalid,

    /* 0x80 */ InputCode::invalid,
    /* 0x81 */ InputCode::invalid,
    /* 0x82 */ InputCode::invalid,
    /* 0x83 */ InputCode::invalid,
    /* 0x84 */ InputCode::invalid,
    /* 0x85 */ InputCode::invalid,
    /* 0x86 */ InputCode::invalid,
    /* 0x87 */ InputCode::invalid,
    /* 0x88 */ InputCode::invalid,
    /* 0x89 */ InputCode::invalid,
    /* 0x8A */ InputCode::invalid,
    /* 0x8B */ InputCode::invalid,
    /* 0x8C */ InputCode::invalid,
    /* 0x8D */ InputCode::invalid,
    /* 0x8E */ InputCode::invalid,
    /* 0x8F */ InputCode::invalid,

    /* 0x90 */ InputCode::key_numlock,
    /* 0x91 */ InputCode::key_scrollock,
    /* 0x92 */ InputCode::invalid,
    /* 0x93 */ InputCode::invalid,
    /* 0x94 */ InputCode::invalid,
    /* 0x95 */ InputCode::invalid,
    /* 0x96 */ InputCode::invalid,
    /* 0x97 */ InputCode::invalid,
    /* 0x98 */ InputCode::invalid,
    /* 0x99 */ InputCode::invalid,
    /* 0x9A */ InputCode::invalid,
    /* 0x9B */ InputCode::invalid,
    /* 0x9C */ InputCode::invalid,
    /* 0x9D */ InputCode::invalid,
    /* 0x9E */ InputCode::invalid,
    /* 0x9F */ InputCode::invalid,

    /* 0xA0 */ InputCode::invalid,
    /* 0xA1 */ InputCode::invalid,
    /* 0xA2 */ InputCode::invalid,
    /* 0xA3 */ InputCode::invalid,
    /* 0xA4 */ InputCode::invalid,
    /* 0xA5 */ InputCode::invalid,
    /* 0xA6 */ InputCode::invalid,
    /* 0xA7 */ InputCode::invalid,
    /* 0xA8 */ InputCode::invalid,
    /* 0xA9 */ InputCode::invalid,
    /* 0xAA */ InputCode::invalid,
    /* 0xAB */ InputCode::invalid,
    /* 0xAC */ InputCode::invalid,
    /* 0xAD */ InputCode::invalid,
    /* 0xAE */ InputCode::invalid,
    /* 0xAF */ InputCode::invalid,

    /* 0xB0 */ InputCode::invalid,
    /* 0xB1 */ InputCode::invalid,
    /* 0xB2 */ InputCode::invalid,
    /* 0xB3 */ InputCode::invalid,
    /* 0xB4 */ InputCode::invalid,
    /* 0xB5 */ InputCode::invalid,
    /* 0xB6 */ InputCode::invalid,
    /* 0xB7 */ InputCode::invalid,
    /* 0xB8 */ InputCode::invalid,
    /* 0xB9 */ InputCode::invalid,
    /* 0xBA */ InputCode::key_colon,
    /* 0xBB */ InputCode::key_plus,
    /* 0xBC */ InputCode::key_comma,
    /* 0xBD */ InputCode::key_minus,
    /* 0xBE */ InputCode::key_period,
    /* 0xBF */ InputCode::key_question,

    /* 0xC0 */ InputCode::key_tilde,
    /* 0xC1 */ InputCode::invalid,
    /* 0xC2 */ InputCode::invalid,
    /* 0xC3 */ InputCode::invalid,
    /* 0xC4 */ InputCode::invalid,
    /* 0xC5 */ InputCode::invalid,
    /* 0xC6 */ InputCode::invalid,
    /* 0xC7 */ InputCode::invalid,
    /* 0xC8 */ InputCode::invalid,
    /* 0xC9 */ InputCode::invalid,
    /* 0xCA */ InputCode::invalid,
    /* 0xCB */ InputCode::invalid,
    /* 0xCC */ InputCode::invalid,
    /* 0xCD */ InputCode::invalid,
    /* 0xCE */ InputCode::invalid,
    /* 0xCF */ InputCode::invalid,

    /* 0xD0 */ InputCode::invalid,
    /* 0xD1 */ InputCode::invalid,
    /* 0xD2 */ InputCode::invalid,
    /* 0xD3 */ InputCode::invalid,
    /* 0xD4 */ InputCode::invalid,
    /* 0xD5 */ InputCode::invalid,
    /* 0xD6 */ InputCode::invalid,
    /* 0xD7 */ InputCode::invalid,
    /* 0xD8 */ InputCode::invalid,
    /* 0xD9 */ InputCode::invalid,
    /* 0xDA */ InputCode::invalid,
    /* 0xDB */ InputCode::key_bracket_open,
    /* 0xDC */ InputCode::key_pipe,
    /* 0xDD */ InputCode::key_bracket_close,
    /* 0xDE */ InputCode::key_quote,
    /* 0xDF */ InputCode::invalid,

    /* 0xE0 */ InputCode::invalid,
    /* 0xE1 */ InputCode::invalid,
    /* 0xE2 */ InputCode::invalid,
    /* 0xE3 */ InputCode::invalid,
    /* 0xE4 */ InputCode::invalid,
    /* 0xE5 */ InputCode::invalid,
    /* 0xE6 */ InputCode::invalid,
    /* 0xE7 */ InputCode::invalid,
    /* 0xE8 */ InputCode::invalid,
    /* 0xE9 */ InputCode::invalid,
    /* 0xEA */ InputCode::invalid,
    /* 0xEB */ InputCode::invalid,
    /* 0xEC */ InputCode::invalid,
    /* 0xED */ InputCode::invalid,
    /* 0xEE */ InputCode::invalid,
    /* 0xEF */ InputCode::invalid,

    /* 0xF0 */ InputCode::invalid,
    /* 0xF1 */ InputCode::invalid,
    /* 0xF2 */ InputCode::invalid,
    /* 0xF3 */ InputCode::invalid,
    /* 0xF4 */ InputCode::invalid,
    /* 0xF5 */ InputCode::invalid,
    /* 0xF6 */ InputCode::invalid,
    /* 0xF7 */ InputCode::invalid,
    /* 0xF8 */ InputCode::invalid,
    /* 0xF9 */ InputCode::invalid,
    /* 0xFA */ InputCode::invalid,
    /* 0xFB */ InputCode::invalid,
    /* 0xFC */ InputCode::invalid,
    /* 0xFD */ InputCode::invalid,
    /* 0xFE */ InputCode::invalid,
    /* 0xFF */ InputCode::invalid,
};

struct ModifierFlags
{
    enum Flags : u8
    {
        left_shift = 0x10,
        left_control = 0x20,
        left_alt = 0x40,

        right_shift = 0x01,
        right_control = 0x02,
        right_alt = 0x04,
    };
};

u8 modifier_keys_state{0};

auto set_modifier_input(const u8 virtual_key, const InputCode code, const ModifierFlags::Flags flags) -> void
{
    if (::GetKeyState(virtual_key) < 0)
    {
        set(InputSource::keyboard, code, {1.f, 0.f, 0.f});
        modifier_keys_state |= flags;
    }
    else if (modifier_keys_state & flags)
    {
        set(InputSource::keyboard, code, {0.f, 0.f, 0.f});
        modifier_keys_state &= ~flags;
    }
}

auto set_modifier_inputs(const InputCode code) -> void
{
    if (code == InputCode::key_shift)
    {
        set_modifier_input(VK_LSHIFT, InputCode::key_left_shift, ModifierFlags::left_shift);
        set_modifier_input(VK_RSHIFT, InputCode::key_right_shift, ModifierFlags::right_shift);
    }
    else if (code == InputCode::key_control)
    {
        set_modifier_input(VK_LCONTROL, InputCode::key_left_control, ModifierFlags::left_control);
        set_modifier_input(VK_RCONTROL, InputCode::key_right_control, ModifierFlags::right_control);
    }
    else if (code == InputCode::key_alt)
    {
        set_modifier_input(VK_LMENU, InputCode::key_left_alt, ModifierFlags::left_alt);
        set_modifier_input(VK_RMENU, InputCode::key_right_alt, ModifierFlags::right_alt);
    }
}

constexpr auto get_mouse_position(const LPARAM lparam) -> math::v2
{
    return {static_cast<f32>(static_cast<s16>(lparam & 0x0000ffff)), static_cast<f32>(static_cast<s16>(lparam >> 16))};
}

}

auto map_virtual_key(const u32 virtual_key) -> InputCode
{
    return virtual_key <= 0xff ? vk_mapping[virtual_key] : InputCode::invalid;
}

auto modifier_keys() -> u32
{
    u32 keys{ModifierKey::none};
    if (::GetKeyState(VK_LSHIFT) < 0)
    {
        keys |= ModifierKey::left_shift;
    }
    if (::GetKeyState(VK_RSHIFT) < 0)
    {
        keys |= ModifierKey::right_shift;
    }
    if (::GetKeyState(VK_LCONTROL) < 0)
    {
        keys |= ModifierKey::left_ctrl;
    }
    if (::GetKeyState(VK_RCONTROL) < 0)
    {
        keys |= ModifierKey::right_ctrl;
    }
    if (::GetKeyState(VK_LMENU) < 0)
    {
        keys |= ModifierKey::left_alt;
    }
    if (::GetKeyState(VK_RMENU) < 0)
    {
        keys |= ModifierKey::right_alt;
    }
    return keys;
}

auto process_input_message(const HWND hwnd, const UINT msg, const WPARAM wparam, const LPARAM lparam) -> void
{
    switch (msg)
    {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
        {
            assert(wparam <= 0xff);
            const InputCode code{vk_mapping[wparam & 0xff]};
            if (code != InputCode::invalid)
            {
                set(InputSource::keyboard, code, {1.f, 0.f, 0.f});
                set_modifier_inputs(code);
            }
        }
        break;
        case WM_KEYUP:
        case WM_SYSKEYUP:
        {
            assert(wparam <= 0xff);
            const InputCode code{vk_mapping[wparam & 0xff]};
            if (code != InputCode::invalid)
            {
                set(InputSource::keyboard, code, {0.f, 0.f, 0.f});
                set_modifier_inputs(code);
            }
        }
        break;
        case WM_MOUSEMOVE:
        {
            const math::v2 pos{get_mouse_position(lparam)};
            set(InputSource::mouse, InputCode::mouse_position_x, {pos.x, 0.f, 0.f});
            set(InputSource::mouse, InputCode::mouse_position_y, {pos.y, 0.f, 0.f});
            set(InputSource::mouse, InputCode::mouse_position, {pos.x, pos.y, 0.f});
        }
        break;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        {
            ::SetCapture(hwnd);
            const InputCode code{
                msg == WM_LBUTTONDOWN   ? InputCode::mouse_left
                : msg == WM_RBUTTONDOWN ? InputCode::mouse_right
                                        : InputCode::mouse_middle};
            const math::v2 pos{get_mouse_position(lparam)};
            set(InputSource::mouse, code, {pos.x, pos.y, 1.f});
        }
        break;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
        {
            ::ReleaseCapture();
            const InputCode code{
                msg == WM_LBUTTONUP   ? InputCode::mouse_left
                : msg == WM_RBUTTONUP ? InputCode::mouse_right
                                      : InputCode::mouse_middle};
            const math::v2 pos{get_mouse_position(lparam)};
            set(InputSource::mouse, code, {pos.x, pos.y, 0.f});
        }
        break;
        case WM_MOUSEWHEEL:
        {
            set(InputSource::mouse,
                InputCode::mouse_wheel,
                {static_cast<f32>(GET_WHEEL_DELTA_WPARAM(wparam)), 0.f, 0.f});
        }
        break;
        default: break;
    }
}
}

#endif
