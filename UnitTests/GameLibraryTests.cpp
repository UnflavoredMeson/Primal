// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "Components/Script.h"
#include "Components/Transform.h"
#include "Core/Log.h"
#include "DynamicLibrary.h"
#include "ECS/Ecs.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/GameScript.h"
#include "EngineAPI/Reflection.h"
#include "EngineAPI/RenderComponents.h"
#include "EngineAPI/RenderParts.h"

#include <doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <ostream> // doctest prints string views with it (MSVC)

import primal.frame;

using namespace primal;

TEST_SUITE_BEGIN("game library");

namespace
{

auto game_library_path() -> const char *
{
#if PRIMAL_PLATFORM_WINDOWS
    return "PrimalTestGameLibrary.dll";
#else
    return PRIMAL_TEST_GAME_LIBRARY;
#endif
}

auto load_game_library() -> std::unique_ptr<test::DynamicLibrary>
{
    reflect::begin_library_load();
    auto library{std::make_unique<test::DynamicLibrary>(game_library_path())};
    reflect::end_library_load();
    return library;
}

auto unload_game_library(std::unique_ptr<test::DynamicLibrary> &library) -> void
{
    actor::destroy_all();
    script::end_game_scripts();
    reflect::release_library_types();
    log::flush();
    library.reset();
}

auto read_field(const void *const object, const u32 offset) -> u32
{
    u32 value{0};
    std::memcpy(&value, static_cast<const std::byte *>(object) + offset, sizeof(value));
    return value;
}

}

TEST_CASE("a game library's script registers, runs, and is released")
{
    script::end_game_scripts();
    CHECK(script::game_script_count() == 0);
    const u32 errors_before{reflect::registration_errors()};
    auto library{load_game_library()};
    REQUIRE(library->is_valid());
    CHECK(reflect::registration_errors() == errors_before);

    const reflect::TypeInfo *const script_type{reflect::find_type("GameLibraryScript")};
    REQUIRE(script_type != nullptr);
    CHECK(script_type->kind == reflect::TypeKind::game_script);
    REQUIRE(script_type->create_game_script != nullptr);
    const auto registered_types{reflect::registered_types()};
    CHECK(std::find(registered_types.begin(), registered_types.end(), script_type) != registered_types.end());
    {
        const std::unique_ptr<script::GameScript> instance{script_type->create_game_script()};
        REQUIRE(instance != nullptr);
    }
    const reflect::TypeInfo *const counter_type{reflect::find_type("GameLibraryCounter")};
    REQUIRE(counter_type != nullptr);
    REQUIRE(counter_type->default_value != nullptr);
    const reflect::FieldInfo *const updates_field{reflect::find_field(*counter_type, "updates")};
    REQUIRE(updates_field != nullptr);
    const reflect::FieldInfo *const begun_field{reflect::find_field(*counter_type, "begun")};
    REQUIRE(begun_field != nullptr);
    const u32 updates_offset{updates_field->offset};
    const u32 begun_offset{begun_field->offset};

    transform::InitInfo transform_info{};
    const game_entity::Entity entity{game_entity::create({.transform = &transform_info})};
    REQUIRE(entity.is_valid());
    const u32 counter_id{ecs::find_component(counter_type->name_hash)};
    REQUIRE(counter_id != u32_invalid_id);
    game_entity::world().add(entity.get_id(), counter_id, counter_type->default_value);

    frame::run(1.f / 60.f, [] {});
    CHECK(script::game_script_count() == 3);
    REQUIRE(actor::actor_count() == 1);
    const actor::Actor *const library_actor{actor::find_actors<actor::Actor>().front()};
    CHECK(library_actor->class_name() == "GameLibraryActor");
    CHECK(library_actor->is_playing());
    CHECK(actor::owner_of(library_actor->root()->entity().get_id()) == library_actor);
    frame::run(1.f / 60.f, [] {});
    const void *const counter{game_entity::world().get(entity.get_id(), counter_id)};
    REQUIRE(counter != nullptr);
    CHECK(read_field(counter, updates_offset) == 2);
    CHECK(read_field(counter, begun_offset) == 1);

    unload_game_library(library);
    CHECK(script_type->create_game_script == nullptr);
    CHECK(reflect::find_type("GameLibraryCounter") == counter_type);
    CHECK(counter_type->fields.size() == 2);
    CHECK(script::game_script_count() == 0);
    CHECK(actor::actor_count() == 0);

    frame::run(1.f / 60.f, [] {});
    const void *const counter_after_unload{game_entity::world().get(entity.get_id(), counter_id)};
    REQUIRE(counter_after_unload != nullptr);
    CHECK(read_field(counter_after_unload, updates_offset) == 2);

    script::end_game_scripts();
    library = load_game_library();
    REQUIRE(library->is_valid());
    CHECK(reflect::find_type("GameLibraryScript") == script_type);
    CHECK(script_type->create_game_script != nullptr);
    frame::run(1.f / 60.f, [] {});
    const void *const counter_after_reload{game_entity::world().get(entity.get_id(), counter_id)};
    REQUIRE(counter_after_reload != nullptr);
    CHECK(read_field(counter_after_reload, updates_offset) == 3);
    CHECK(read_field(counter_after_reload, begun_offset) == 2);

    unload_game_library(library);
    game_entity::remove(entity.get_id());
}

TEST_CASE("a game library's actor classes are made by name until it is unloaded")
{
    script::end_game_scripts();
    actor::destroy_all();
    const auto check_made_by_name = []
    {
        actor::Actor *const made{actor::spawn_by_name("GameLibraryFastActor", {.name = "Fast"}).get()};
        REQUIRE(made != nullptr);
        CHECK(made->class_name() == "GameLibraryFastActor");
        const reflect::TypeInfo &type{*reflect::find_type("GameLibraryFastActor")};
        CHECK(reflect::base_of(type) == reflect::find_type("GameLibraryActor"));
        const reflect::FieldInfo *const speed{reflect::find_field(type, "speed")};
        REQUIRE(speed != nullptr);
        REQUIRE(speed->address != nullptr);
        CHECK(*static_cast<const f32 *>(speed->address(made)) == 3.f);

        const actor::Part *const part{made->add_part_by_type(*reflect::find_type("GameLibraryPart"), "Mesh")};
        REQUIRE(part != nullptr);
        CHECK(part->has<render::MeshRenderer>());
        CHECK(made->part<actor::MeshPart>("Mesh") == part); // the engine's class, seen from both libraries
        CHECK(made->add_behavior_by_type(*reflect::find_type("GameLibraryBehavior")) != nullptr);
    };
    const u32 errors_before{reflect::registration_errors()};
    auto library{load_game_library()};
    REQUIRE(library->is_valid());
    check_made_by_name();
    const reflect::TypeInfo *const type{reflect::find_type("GameLibraryFastActor")};

    unload_game_library(library);
    CHECK(actor::actor_count() == 0);
    CHECK(reflect::find_type("GameLibraryFastActor") == type);
    const reflect::FieldInfo *const speed{reflect::find_field(*type, "speed")};
    REQUIRE(speed != nullptr); // still known, for files
    CHECK(speed->address == nullptr);
    log::enable_console(false); // the refusals log
    CHECK_FALSE(actor::spawn_by_name("GameLibraryFastActor").is_set());
    actor::Actor *const plain{actor::spawn({.name = "Plain"}).get()};
    REQUIRE(plain != nullptr);
    CHECK(plain->add_part_by_type(*reflect::find_type("GameLibraryPart"), "Mesh") == nullptr);
    CHECK(plain->add_behavior_by_type(*reflect::find_type("GameLibraryBehavior")) == nullptr);
    log::flush();
    log::enable_console(true);
    actor::destroy_all();

    library = load_game_library();
    REQUIRE(library->is_valid());
    CHECK(reflect::find_type("GameLibraryFastActor") == type);
    check_made_by_name();
    CHECK(reflect::registration_errors() == errors_before);
    unload_game_library(library);
}

TEST_SUITE_END();
