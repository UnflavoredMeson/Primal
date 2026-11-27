// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "CommonHeaders.h"

namespace primal::platform
{

DEFINE_TYPED_ID(WindowId);

class Window
{
  public:
    constexpr explicit Window(WindowId id)
        : _id{id}
    {
    }
    constexpr Window() = default;
    constexpr auto get_id() const -> WindowId
    {
        return _id;
    }
    constexpr auto is_valid() const -> bool
    {
        return id::is_valid(_id);
    }

    void set_fullscreen(bool is_fullscreen) const;
    auto is_fullscreen() const -> bool;
    auto handle() const -> void *;
    void set_caption(const wchar_t *caption) const;
    auto size() const -> math::u32v4;
    void resize(u32 width, u32 height) const;
    auto width() const -> u32;
    auto height() const -> u32;
    auto is_closed() const -> bool;

  private:
    WindowId _id{id::invalid_id};
};
}
