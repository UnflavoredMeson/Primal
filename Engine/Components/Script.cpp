// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Script.h"

#include "../Core/Log.h"
#include "../ECS/Ecs.h"
#include "../EngineAPI/GameEntity.h"
#include "../EngineAPI/GameScript.h"
#include "../EngineAPI/Reflection.h"
#include "Entity.h"

#include <deque>
#include <memory>
#include <string>
#include <utility>

namespace primal::script
{
namespace
{

struct RuntimeGameScriptType
{
    std::string name;
    reflect::TypeInfo info{};
};

utl::vector<std::unique_ptr<GameScript>> game_scripts;
std::deque<RuntimeGameScriptType> runtime_game_script_types;
bool game_scripts_running{false};

}

namespace detail
{

auto register_game_script(const char *const name, const reflect::game_script_creator creator) -> u32
{
    if (name == nullptr || creator == nullptr)
    {
        return u32_invalid_id;
    }

    RuntimeGameScriptType &type{runtime_game_script_types.emplace_back()};
    type.name = name;
    type.info = reflect::TypeInfo{
        .name = type.name.c_str(),
        .name_hash = reflect::name_hash(type.name),
        .kind = reflect::TypeKind::game_script,
        .create_game_script = creator,
        .identity = reflect::name_hash(type.name)};
    return reflect::register_type(type.info);
}

auto script_type_name(const u32 index) -> const char *
{
    const reflect::TypeInfo *const type{reflect::type_at(index)};
    return type == nullptr ? nullptr : type->name;
}

auto set_script_type(GameScript &script, const u32 type) -> void
{
    script._script_type = type;
}

}

auto begin_play_new_scripts() -> void
{
    start_game_scripts();
}

auto update_scripts(const f32 dt) -> void
{
    for (const auto &instance : game_scripts)
    {
        instance->update(dt);
    }
}

auto late_update_scripts(const f32 dt) -> void
{
    for (const auto &instance : game_scripts)
    {
        instance->late_update(dt);
    }
}

auto start_game_scripts() -> void
{
    if (game_scripts_running)
    {
        return;
    }
    game_scripts_running = true;

    const std::span<const reflect::TypeInfo *const> types{reflect::registered_types()};
    for (u32 index{0}; index < types.size(); ++index)
    {
        const reflect::TypeInfo *const type{types[index]};
        if (type->kind != reflect::TypeKind::game_script || type->create_game_script == nullptr)
        {
            continue;
        }
        std::unique_ptr<GameScript> instance{type->create_game_script()};
        if (instance == nullptr)
        {
            continue;
        }
        detail::set_script_type(*instance, index);
        game_scripts.emplace_back(std::move(instance));
    }

    for (const auto &instance : game_scripts)
    {
        instance->begin_play();
    }
}

auto end_game_scripts() -> void
{
    if (!game_scripts_running)
    {
        return;
    }
    for (u32 index{static_cast<u32>(game_scripts.size())}; index > 0; --index)
    {
        game_scripts[index - 1]->end_play();
    }
    for (u32 index{static_cast<u32>(game_scripts.size())}; index > 0; --index)
    {
        game_scripts[index - 1].reset();
    }
    game_scripts.clear();
    game_scripts_running = false;
}

auto game_script_count() -> u32
{
    return static_cast<u32>(game_scripts.size());
}

auto ScriptBase::script_name() const -> std::string_view
{
    const char *const name{detail::script_type_name(_script_type)};
    return name == nullptr ? "script" : name;
}

auto ScriptBase::log_message(const log::Level level, const std::source_location &location, const std::string_view text)
    const -> void
{
    const std::string_view name{script_name()};
    log::detail::write(level, log::Category::script, location, "{}: {}", std::make_format_args(name, text));
}

auto update(const f32 dt) -> void
{
    begin_play_new_scripts();
    update_scripts(dt);
    game_entity::world().run_systems(std::to_underlying(game_entity::SystemGroup::game_update));
    late_update_scripts(dt);
}

}
