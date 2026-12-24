// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "../Core/Log.h"
#include "Reflection.h"

#include <format>
#include <source_location>
#include <string_view>
#include <type_traits>
#include <utility>

namespace primal::script
{

class GameScript;

namespace detail
{

PRIMAL_API auto set_script_type(GameScript &script, u32 type) -> void;
PRIMAL_API auto register_game_script(const char *name, reflect::game_script_creator creator) -> u32;
[[nodiscard]] PRIMAL_API auto script_type_name(u32 index) -> const char *;

}

class ScriptBase
{
  protected:
    [[nodiscard]] PRIMAL_API auto script_name() const -> std::string_view;

    template <typename... Args>
    auto log_debug(log::detail::Format<std::type_identity_t<Args>...> format, Args &&...args) const -> void
    {
        if (log::Level::debug >= log::compiled_level)
        {
            log_message(log::Level::debug, format.location, std::format(format.format, std::forward<Args>(args)...));
        }
    }

    template <typename... Args>
    auto log_info(log::detail::Format<std::type_identity_t<Args>...> format, Args &&...args) const -> void
    {
        if (log::Level::info >= log::compiled_level)
        {
            log_message(log::Level::info, format.location, std::format(format.format, std::forward<Args>(args)...));
        }
    }

    template <typename... Args>
    auto log_warning(log::detail::Format<std::type_identity_t<Args>...> format, Args &&...args) const -> void
    {
        log_message(log::Level::warning, format.location, std::format(format.format, std::forward<Args>(args)...));
    }

    template <typename... Args>
    auto log_error(log::detail::Format<std::type_identity_t<Args>...> format, Args &&...args) const -> void
    {
        log_message(log::Level::error, format.location, std::format(format.format, std::forward<Args>(args)...));
    }

  private:
    friend auto detail::set_script_type(GameScript &, u32) -> void;

    PRIMAL_API auto log_message(log::Level level, const std::source_location &location, std::string_view text) const
        -> void;

    u32 _script_type{u32_invalid_id};
};

class GameScript : public ScriptBase
{
  public:
    virtual ~GameScript() = default;

    virtual auto begin_play() -> void
    {
    }

    virtual auto update(f32) -> void
    {
    }

    // After the update() of every script, actor and system, before the transforms are computed.
    virtual auto late_update(f32) -> void
    {
    }

    virtual auto end_play() -> void
    {
    }
};

}
