// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PlatformDetection.h"
#include "Common/PrimitiveTypes.h"

#include <expected>
#include <memory>
#include <string_view>

#if !defined(SHIPPING) && PRIMAL_PLATFORM_WINDOWS
namespace primal::content
{
enum class LoadError : u8
{
    file_not_found,
    file_access_failed,
    empty_file,
    file_read_failed,
    invalid_data,
    no_entities,
    no_components,
    empty_script_name,
    script_not_found,
    unsupported_component,
    entity_creation_failed,
    invalid_shader_blob,
};

[[nodiscard]] constexpr auto load_error_message(const LoadError error) -> std::string_view
{
    switch (error)
    {
        case LoadError::file_not_found: return "content file was not found";
        case LoadError::file_access_failed: return "content file could not be accessed";
        case LoadError::empty_file: return "content file is empty";
        case LoadError::file_read_failed: return "content file could not be read";
        case LoadError::invalid_data: return "content data is invalid";
        case LoadError::no_entities: return "game data contains no entities";
        case LoadError::no_components: return "game entity contains no components";
        case LoadError::empty_script_name: return "script name is empty";
        case LoadError::script_not_found: return "script creator is not registered";
        case LoadError::unsupported_component: return "game data contains an unsupported component";
        case LoadError::entity_creation_failed: return "game entity could not be created";
        case LoadError::invalid_shader_blob: return "engine shader data is invalid";
    }
    return "unknown content loading error";
}

struct ContentBlob
{
    std::unique_ptr<u8[]> data;
    u64 size{0};
};

[[nodiscard]] auto load_game() -> std::expected<void, LoadError>;
auto unload_game() -> void;

[[nodiscard]] auto load_engine_shaders(const char *path) -> std::expected<ContentBlob, LoadError>;
}
#endif
