// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "Components/Script.h"
#include "Components/Transform.h"
#include "ContentLoader.h"
#include "Utilities/MathSimd.h"

#if !defined(SHIPPING) && PRIMAL_PLATFORM_WINDOWS

#include <Windows.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace primal::content
{
namespace
{

utl::vector<game_entity::Entity> entities;
transform::InitInfo transform_info{};
script::InitInfo script_info{};

auto read_transform(const u8 *&data, const u8 *const end, game_entity::EntityInfo &info)
    -> std::expected<void, LoadError>
{
    constexpr u64 required_size{sizeof(transform_info.position) + sizeof(f32) * 3 + sizeof(transform_info.scale)};
    if (static_cast<u64>(end - data) < required_size)
    {
        return std::unexpected{LoadError::invalid_data};
    }

    f32 rotation[3];

    assert(!info.transform);
    std::memcpy(&transform_info.position[0], data, sizeof(transform_info.position));
    data += sizeof(transform_info.position);
    std::memcpy(&rotation[0], data, sizeof(rotation));
    data += sizeof(rotation);
    std::memcpy(&transform_info.scale[0], data, sizeof(transform_info.scale));
    data += sizeof(transform_info.scale);

    const math::v3 euler{.x = rotation[0], .y = rotation[1], .z = rotation[2]};
    const math::v4 rot_quat{math::to_v4(math::quat_from_euler(math::load(euler)))};
    std::memcpy(&transform_info.rotation[0], &rot_quat.x, sizeof(transform_info.rotation));

    info.transform = &transform_info;

    return {};
}

auto read_script(const u8 *&data, const u8 *const end, game_entity::EntityInfo &info) -> std::expected<void, LoadError>
{
    assert(!info.script);
    if (static_cast<u64>(end - data) < sizeof(u32))
    {
        return std::unexpected{LoadError::invalid_data};
    }

    const u32 name_length{*data};
    data += sizeof(u32);
    if (!name_length)
    {
        return std::unexpected{LoadError::empty_script_name};
    }
    if (name_length >= 256 || static_cast<u64>(end - data) < name_length)
    {
        return std::unexpected{LoadError::invalid_data};
    }

    char script_name[256]{};
    std::memcpy(&script_name[0], data, name_length);
    data += name_length;
    // make the name a zero-terminated c-string.
    script_name[name_length] = 0;
    script_info.script_creator = script::detail::get_script_creator(script::detail::string_hash()(script_name));
    info.script = &script_info;
    if (!script_info.script_creator)
    {
        return std::unexpected{LoadError::script_not_found};
    }
    return {};
}

auto read_geometry(const u8 *&, const u8 *, game_entity::EntityInfo &) -> std::expected<void, LoadError>
{
    return std::unexpected{LoadError::unsupported_component};
}

using component_reader = std::expected<void, LoadError> (*)(const u8 *&, const u8 *, game_entity::EntityInfo &);
component_reader component_readers[]{
    read_transform,
    read_script,
    read_geometry,
};
static_assert(_countof(component_readers) == std::to_underlying(ComponentType::Type::count));

[[nodiscard]] auto read_file(const std::filesystem::path &path) -> std::expected<ContentBlob, LoadError>
{
    std::error_code file_error{};
    const bool file_exists{std::filesystem::exists(path, file_error)};
    if (file_error)
    {
        return std::unexpected{LoadError::file_access_failed};
    }
    if (!file_exists)
    {
        return std::unexpected{LoadError::file_not_found};
    }

    const u64 size{static_cast<u64>(std::filesystem::file_size(path, file_error))};
    if (file_error)
    {
        return std::unexpected{LoadError::file_access_failed};
    }
    if (!size)
    {
        return std::unexpected{LoadError::empty_file};
    }

    std::unique_ptr<u8[]> data{std::make_unique<u8[]>(size)};
    std::ifstream file{path, std::ios::in | std::ios::binary};
    if (!file || !file.read(reinterpret_cast<char *>(data.get()), static_cast<std::streamsize>(size)))
    {
        return std::unexpected{LoadError::file_read_failed};
    }

    return ContentBlob{.data = std::move(data), .size = size};
}

}

auto load_game() -> std::expected<void, LoadError>
{
    // read game.bin and create the entities.
    auto game_data_result{read_file("game.bin")};
    if (!game_data_result)
    {
        return std::unexpected{game_data_result.error()};
    }
    const ContentBlob game_data{std::move(*game_data_result)};
    const u8 *at{game_data.data.get()};
    const u8 *const end{at + game_data.size};
    constexpr u32 su32{sizeof(u32)};
    if (static_cast<u64>(end - at) < su32)
    {
        return std::unexpected{LoadError::invalid_data};
    }
    const u32 num_entities{*at};
    at += su32;
    if (!num_entities)
    {
        return std::unexpected{LoadError::no_entities};
    }

    for (u32 entity_index{0}; entity_index < num_entities; ++entity_index)
    {
        if (static_cast<u64>(end - at) < 2 * su32)
        {
            return std::unexpected{LoadError::invalid_data};
        }
        game_entity::EntityInfo info{};
        // const u32 entity_type{ *at };
        //  skip over entity type (for now):
        at += su32;
        const u32 num_components{*at};
        at += su32;
        if (!num_components)
        {
            return std::unexpected{LoadError::no_components};
        }

        for (u32 component_index{0}; component_index < num_components; ++component_index)
        {
            if (static_cast<u64>(end - at) < su32)
            {
                return std::unexpected{LoadError::invalid_data};
            }
            const u32 component_type{*at};
            at += su32;
            if (component_type >= _countof(component_readers))
            {
                return std::unexpected{LoadError::unsupported_component};
            }
            const auto result{component_readers[component_type](at, end, info)};
            if (!result)
            {
                return std::unexpected{result.error()};
            }
        }

        if (!info.transform)
        {
            return std::unexpected{LoadError::invalid_data};
        }
        const game_entity::Entity entity{game_entity::create(info)};
        if (!entity.is_valid())
        {
            return std::unexpected{LoadError::entity_creation_failed};
        }
        entities.emplace_back(entity);
    }

    if (at != end)
    {
        return std::unexpected{LoadError::invalid_data};
    }
    return {};
}

auto unload_game() -> void
{
    for (const auto &entity : entities)
    {
        game_entity::remove(entity.get_id());
    }
    // NOTE: without this, the next unload_game() would remove the same entities again.
    entities.clear();
}

auto load_engine_shaders(const char *const path) -> std::expected<ContentBlob, LoadError>
{
    if (!path)
    {
        return std::unexpected{LoadError::invalid_data};
    }
    return read_file(std::filesystem::path{path});
}

}
#endif
