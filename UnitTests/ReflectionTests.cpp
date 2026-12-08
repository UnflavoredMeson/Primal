// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Transform.h"
#include "ECS/Ecs.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/Reflection.h"
#include "TypeRegistryTests.h"

#include <doctest.h>

#include <array>
#include <cstddef>
#include <cstring>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace primal;

TEST_SUITE_BEGIN("reflection");

namespace reflection_test
{

auto test_field_address(void *object) -> void *
{
    return object;
}

auto test_list_size(const void *) -> u32
{
    return 0;
}

auto test_list_resize(void *, u32) -> void
{
}

auto test_list_data(void *) -> void *
{
    return nullptr;
}

inline const reflect::ListOps test_list_ops{&test_list_size, &test_list_resize, &test_list_data};
inline constexpr std::array library_enum_entries{reflect::EnumEntry{"first", 0}, reflect::EnumEntry{"second", 1}};
inline const reflect::EnumInfo library_enum_info{
    .name = "ReflectionLibraryEnum",
    .name_hash = reflect::name_hash("ReflectionLibraryEnum"),
    .size = sizeof(u32),
    .is_signed = false,
    .entries = library_enum_entries};

auto library_type(
    const char *const name,
    const u32 size,
    const char *const field_name,
    const reflect::TypeKind kind = reflect::TypeKind::component) -> reflect::TypeInfo
{
    static reflect::FieldInfo field{};
    field = reflect::FieldInfo{
        .name = field_name,
        .name_hash = reflect::name_hash(field_name),
        .type = reflect::FieldType::enumeration,
        .offset = 0,
        .address = &test_field_address,
        .meta = {.tooltip = "library tooltip"},
        .enum_info = &library_enum_info,
        .list = &test_list_ops};
    static u32 default_value{42};
    return reflect::TypeInfo{
        .name = name,
        .name_hash = reflect::name_hash(name),
        .kind = kind,
        .size = size,
        .alignment = alignof(u32),
        .fields = {&field, 1},
        .default_value =
            kind == reflect::TypeKind::component && size == sizeof(default_value) ? &default_value : nullptr,
        .identity = 0x7f'0000'0000'0001ull};
}

enum class Direction : u8
{
    left,
    right,
};

inline constexpr std::array enum_entries{
    reflect::EnumEntry{"left", std::to_underlying(Direction::left)},
    reflect::EnumEntry{"right", std::to_underlying(Direction::right)}};

inline auto primal_enum_info(Direction) -> const reflect::EnumInfo &
{
    static const reflect::EnumInfo info{
        .name = "reflection_test::Direction",
        .name_hash = reflect::name_hash("reflection_test::Direction"),
        .size = sizeof(Direction),
        .is_signed = false,
        .entries = enum_entries};
    return info;
}

struct Component
{
    f32 scalar{0.f};
    math::v3 vector{};
    u64 bits{0};
    std::array<u32, 4> values{};
    game_entity::Entity target{};
    Direction direction{Direction::left};

    static auto primal_fields() -> std::span<const reflect::FieldInfo>
    {
        static const std::array fields{
            reflect::make_field<Component, &Component::scalar>("scalar"),
            reflect::make_field<Component, &Component::vector>("vector"),
            reflect::make_field<Component, &Component::bits>("bits"),
            reflect::make_field<Component, &Component::values>("values"),
            reflect::make_field<Component, &Component::target>("target"),
            reflect::make_field<Component, &Component::direction>("direction")};
        return fields;
    }

    inline static const u8 primal_registration{
        reflect::detail::register_reflected<Component, reflect::TypeKind::component>(
            "ReflectionTestComponent",
            &primal_fields)};
};

struct ComponentWithDuplicateName
{
    u32 value{0};

    static auto primal_fields() -> std::span<const reflect::FieldInfo>
    {
        static const std::array fields{
            reflect::make_field<ComponentWithDuplicateName, &ComponentWithDuplicateName::value>("value")};
        return fields;
    }
};

struct NameOnlyComponent
{
    u32 value{0};

    static auto primal_fields() -> std::span<const reflect::FieldInfo>
    {
        static const std::array fields{reflect::make_field<NameOnlyComponent, &NameOnlyComponent::value>("value")};
        return fields;
    }

    inline static const u8 primal_registration{
        reflect::detail::register_reflected<NameOnlyComponent, reflect::TypeKind::component>(
            "ReflectionTestNameOnlyComponent",
            &primal_fields)};
};

struct UnreflectedComponent
{
    u32 value{0};
};

struct InvalidLayoutZero
{
};

struct InvalidLayoutOverAligned
{
};

struct Collections
{
    std::vector<f32> values;
    std::string name;

    static auto primal_fields() -> std::span<const reflect::FieldInfo>
    {
        static const std::array fields{
            reflect::make_field<Collections, &Collections::values>("values"),
            reflect::make_field<Collections, &Collections::name>("name")};
        return fields;
    }
};

auto register_collections() -> u32
{
    static const reflect::TypeInfo info{
        .name = "ReflectionTestCollections",
        .name_hash = reflect::name_hash("ReflectionTestCollections"),
        .kind = reflect::TypeKind::game_script,
        .size = sizeof(Collections),
        .alignment = alignof(Collections),
        .fields = Collections::primal_fields(),
        .identity = reflect::detail::type_identity<Collections>()};
    return reflect::register_type(info);
}

}

TEST_CASE("names hash with FNV-1a")
{
    CHECK(reflect::name_hash("") == 0xcbf29ce484222325ull);
    CHECK(reflect::name_hash("a") == 0xaf63dc4c8601ec8cull);
}

TEST_CASE("a component registers every field with its offset")
{
    const reflect::TypeInfo *const type{reflect::find_type("ReflectionTestComponent")};
    REQUIRE(type != nullptr);
    CHECK(type->kind == reflect::TypeKind::component);
    REQUIRE(type->fields.size() == 6);

    const std::array<std::string_view, 6> names{"scalar", "vector", "bits", "values", "target", "direction"};
    const std::array types{
        reflect::FieldType::f32,
        reflect::FieldType::v3,
        reflect::FieldType::u64,
        reflect::FieldType::array,
        reflect::FieldType::entity,
        reflect::FieldType::enumeration};
    const std::array offsets{
        offsetof(reflection_test::Component, scalar),
        offsetof(reflection_test::Component, vector),
        offsetof(reflection_test::Component, bits),
        offsetof(reflection_test::Component, values),
        offsetof(reflection_test::Component, target),
        offsetof(reflection_test::Component, direction)};
    for (std::size_t index{0}; index < type->fields.size(); ++index)
    {
        CHECK(std::string_view{type->fields[index].name} == names[index]);
        CHECK(type->fields[index].type == types[index]);
        CHECK(type->fields[index].offset == offsets[index]);
    }
    CHECK(type->fields[3].element_type == reflect::FieldType::u32);
    CHECK(type->fields[3].count == 4);
    CHECK(type->fields[3].element_size == sizeof(u32));
    REQUIRE(type->fields[5].enum_info != nullptr);
    CHECK(type->fields[5].enum_info->entries.size() == 2);
}

TEST_CASE("types are found by name, hash, and index")
{
    const reflect::TypeInfo *const type{reflect::find_type("ReflectionTestComponent")};
    REQUIRE(type != nullptr);
    CHECK(reflect::find_type(type->name_hash) == type);
    CHECK(reflect::find_type(std::string_view{"ReflectionTestComponent"}) == type);
    CHECK(reflect::find_type("ReflectionTestComponen") == nullptr);
    CHECK(reflect::type_at(reflect::detail::type_index<reflection_test::Component>) == type);
    CHECK(reflect::type_at(u32_invalid_id) == nullptr);
    CHECK(reflect::registered_types().size() == reflect::type_count());
    bool registered{false};
    for (const reflect::TypeInfo *const candidate : reflect::registered_types())
    {
        registered |= candidate == type;
    }
    CHECK(registered);
    CHECK(reflect::find_field(*type, "bits") == &type->fields[2]);
    CHECK(reflect::find_field(*type, reflect::name_hash("bits")) == &type->fields[2]);
    CHECK(reflect::find_field(*type, "bit") == nullptr);
}

TEST_CASE("a second type with a taken name is refused")
{
    const reflect::TypeInfo *const first{reflect::find_type("ReflectionTestComponent")};
    REQUIRE(first != nullptr);
    const u32 errors_before{reflect::registration_errors()};
    const reflect::TypeInfo duplicate{
        .name = "ReflectionTestComponent",
        .name_hash = reflect::name_hash("ReflectionTestComponent"),
        .kind = reflect::TypeKind::component,
        .size = sizeof(reflection_test::ComponentWithDuplicateName),
        .alignment = alignof(reflection_test::ComponentWithDuplicateName),
        .fields = reflection_test::ComponentWithDuplicateName::primal_fields(),
        .identity = reflect::detail::type_identity<reflection_test::ComponentWithDuplicateName>()};
    CHECK(reflect::register_type(duplicate) == u32_invalid_id);
    CHECK(reflect::registration_errors() == errors_before + 1);
    CHECK(reflect::find_type("ReflectionTestComponent") == first);
}

TEST_CASE("a type in a header included by two files is registered once")
{
    const u32 errors_before{reflect::registration_errors()};
    CHECK(
        type_registry_test::registration_seen_in_other_file() ==
        type_registry_test::registration_seen_from_another_file());
    CHECK(reflect::registration_errors() == errors_before);
    CHECK(reflect::find_type("TypeRegistryTestShared") != nullptr);
}

TEST_CASE("64-bit fields keep every bit")
{
    const reflect::TypeInfo *const type{reflect::find_type("ReflectionTestComponent")};
    REQUIRE(type != nullptr);
    const reflect::FieldInfo *const field{reflect::find_field(*type, "bits")};
    REQUIRE(field != nullptr);
    CHECK(field->type == reflect::FieldType::u64);
    reflection_test::Component value{.bits = 0xffff'ffff'ffff'ffffull};
    u64 read_value{0};
    std::memcpy(&read_value, reinterpret_cast<const std::byte *>(&value) + field->offset, sizeof(read_value));
    CHECK(read_value == 0xffff'ffff'ffff'ffffull);
}

TEST_CASE("a class's list and string fields have no offset and an address")
{
    const u32 index{reflection_test::register_collections()};
    REQUIRE(index != u32_invalid_id);
    const reflect::TypeInfo *const type{reflect::type_at(index)};
    REQUIRE(type != nullptr);
    REQUIRE(type->fields.size() == 2);
    CHECK(type->fields[0].type == reflect::FieldType::list);
    CHECK(type->fields[0].offset == u32_invalid_id);
    CHECK(type->fields[0].address != nullptr);
    CHECK(type->fields[0].element_type == reflect::FieldType::f32);
    reflection_test::Collections collections{};
    CHECK(type->fields[0].address(&collections) == &collections.values);
    const reflect::ListOps *const list{type->fields[0].list};
    REQUIRE(list != nullptr);
    list->resize(&collections.values, 2);
    CHECK(list->size(&collections.values) == 2);
    CHECK(list->data(&collections.values) == collections.values.data());
    CHECK(type->fields[1].type == reflect::FieldType::string);
    CHECK(type->fields[1].offset == u32_invalid_id);
    CHECK(type->fields[1].address != nullptr);
    CHECK(type->fields[1].address(&collections) == &collections.name);
}

TEST_CASE("the transform components are reflected under qualified names")
{
    const reflect::TypeInfo *const position{reflect::find_type("transform::Position")};
    REQUIRE(position != nullptr);
    const reflect::FieldInfo *const value{reflect::find_field(*position, "value")};
    REQUIRE(value != nullptr);
    CHECK(value->type == reflect::FieldType::v3);
    CHECK(value->offset == 0);

    const reflect::TypeInfo *const local_to_world{reflect::find_type("transform::LocalToWorld")};
    REQUIRE(local_to_world != nullptr);
    CHECK(local_to_world->saved == false);
    const reflect::FieldInfo *const matrix{reflect::find_field(*local_to_world, "value")};
    REQUIRE(matrix != nullptr);
    CHECK(matrix->type == reflect::FieldType::m4x4);
    CHECK(reflect::find_type("transform::WorldToLocal") != nullptr);
    CHECK(reflect::find_type("transform::LocalFrame") != nullptr);
    CHECK(reflect::find_type("transform::HierarchyDepth") == nullptr);
}

TEST_CASE("a reflected component has one ECS id by type and by name")
{
    const reflect::TypeInfo *const type{reflect::find_type("transform::Position")};
    REQUIRE(type != nullptr);
    const u32 by_name{ecs::find_component(type->name_hash)};
    REQUIRE(by_name != u32_invalid_id);
    CHECK(ecs::component_id<transform::Position>() == by_name);
    CHECK(ecs::component_type(by_name) == type);
}

TEST_CASE("a component known only by name registers from its reflection")
{
    const reflect::TypeInfo *const type{reflect::find_type("ReflectionTestNameOnlyComponent")};
    REQUIRE(type != nullptr);
    const u32 id{ecs::find_component(type->name_hash)};
    REQUIRE(id != u32_invalid_id);
    CHECK(ecs::component_type(id) == type);
    CHECK(ecs::component_id<reflection_test::NameOnlyComponent>() == id);
}

TEST_CASE("only reflected components are found by name")
{
    const u32 id{ecs::component_id<reflection_test::UnreflectedComponent>()};
    REQUIRE(id != u32_invalid_id);
    CHECK(ecs::component_type(id) == nullptr);
    CHECK(
        ecs::find_component(reflect::detail::type_identity<reflection_test::UnreflectedComponent>()) == u32_invalid_id);
    CHECK(ecs::find_component(reflect::name_hash("ReflectionTestCollections")) == u32_invalid_id);
    CHECK(ecs::find_component(reflect::name_hash("NoSuchComponent")) == u32_invalid_id);
}

TEST_CASE("name lookup rejects invalid reflected component layouts")
{
    static const reflect::TypeInfo zero_size{
        .name = "ReflectionTestZeroSize",
        .name_hash = reflect::name_hash("ReflectionTestZeroSize"),
        .kind = reflect::TypeKind::component,
        .alignment = alignof(u32),
        .identity = reflect::detail::type_identity<reflection_test::InvalidLayoutZero>()};
    static const reflect::TypeInfo over_aligned{
        .name = "ReflectionTestOverAligned",
        .name_hash = reflect::name_hash("ReflectionTestOverAligned"),
        .kind = reflect::TypeKind::component,
        .size = sizeof(u32),
        .alignment = ecs::max_component_alignment * 2,
        .identity = reflect::detail::type_identity<reflection_test::InvalidLayoutOverAligned>()};
    REQUIRE(reflect::register_type(zero_size) != u32_invalid_id);
    REQUIRE(reflect::register_type(over_aligned) != u32_invalid_id);
    CHECK(ecs::find_component(zero_size.name_hash) == u32_invalid_id);
    CHECK(ecs::find_component(over_aligned.name_hash) == u32_invalid_id);
}

TEST_CASE("Parent is a reflected component with an entity field")
{
    const reflect::TypeInfo *const parent{reflect::find_type("transform::Parent")};
    REQUIRE(parent != nullptr);
    const reflect::FieldInfo *const entity{reflect::find_field(*parent, "entity")};
    REQUIRE(entity != nullptr);
    CHECK(entity->type == reflect::FieldType::entity);
    CHECK(parent->saved == false);
}

TEST_CASE("a type registered during a library load is an owned copy")
{
    const std::string name{"ReflectionLibraryCopy"};
    const std::string field_name{"value"};
    const reflect::TypeInfo source{reflection_test::library_type(name.c_str(), sizeof(u32), field_name.c_str())};

    reflect::begin_library_load();
    const u32 index{reflect::register_type(source)};
    reflect::end_library_load();

    REQUIRE(index != u32_invalid_id);
    const reflect::TypeInfo *const copy{reflect::type_at(index)};
    REQUIRE(copy != nullptr);
    CHECK(copy != &source);
    CHECK(copy->name != source.name);
    CHECK(std::string_view{copy->name} == name);
    REQUIRE(copy->fields.size() == 1);
    CHECK(copy->fields[0].name != source.fields[0].name);
    CHECK(std::string_view{copy->fields[0].name} == field_name);
    CHECK(copy->fields[0].meta.tooltip != source.fields[0].meta.tooltip);
    CHECK(std::string_view{copy->fields[0].meta.tooltip} == "library tooltip");
    REQUIRE(copy->fields[0].enum_info != nullptr);
    CHECK(copy->fields[0].enum_info != source.fields[0].enum_info);
    CHECK(copy->fields[0].enum_info->name != source.fields[0].enum_info->name);
    CHECK(std::string_view{copy->fields[0].enum_info->name} == "ReflectionLibraryEnum");
    REQUIRE(copy->fields[0].enum_info->entries.size() == 2);
    CHECK(copy->fields[0].enum_info->entries[0].name != source.fields[0].enum_info->entries[0].name);
    CHECK(std::string_view{copy->fields[0].enum_info->entries[1].name} == "second");
    REQUIRE(copy->default_value != nullptr);
    CHECK(copy->default_value != source.default_value);
    CHECK(*static_cast<const u32 *>(copy->default_value) == 42);
    CHECK(copy->fields[0].address == nullptr);
    CHECK(copy->fields[0].list != nullptr);

    reflect::release_library_types();
    CHECK(copy->fields[0].address == nullptr);
    CHECK(copy->fields[0].list == nullptr);
}

TEST_CASE("release clears a library script's field callbacks")
{
    const std::string name{"ReflectionLibraryScriptCallbacks"};
    const reflect::TypeInfo source{
        reflection_test::library_type(name.c_str(), sizeof(u32), "value", reflect::TypeKind::game_script)};

    reflect::begin_library_load();
    const u32 index{reflect::register_type(source)};
    reflect::end_library_load();

    REQUIRE(index != u32_invalid_id);
    const reflect::TypeInfo *const copy{reflect::type_at(index)};
    REQUIRE(copy != nullptr);
    REQUIRE(copy->fields.size() == 1);
    CHECK(copy->fields[0].address != nullptr);
    CHECK(copy->fields[0].list != nullptr);

    reflect::release_library_types();
    CHECK(copy->fields[0].address == nullptr);
    CHECK(copy->fields[0].list == nullptr);
}

TEST_CASE("a second library load refreshes its type copy in place")
{
    const std::string name{"ReflectionLibraryRefresh"};
    const reflect::TypeInfo first{reflection_test::library_type(name.c_str(), sizeof(u32), "before")};
    reflect::begin_library_load();
    const u32 index{reflect::register_type(first)};
    reflect::end_library_load();
    REQUIRE(index != u32_invalid_id);
    const reflect::TypeInfo *const copy{reflect::type_at(index)};
    REQUIRE(copy != nullptr);
    reflect::release_library_types();
    CHECK(copy->fields[0].address == nullptr);
    CHECK(copy->fields[0].list == nullptr);

    const reflect::TypeInfo second{reflection_test::library_type(name.c_str(), sizeof(u32), "after")};
    reflect::begin_library_load();
    CHECK(reflect::register_type(second) == index);
    reflect::end_library_load();

    CHECK(reflect::type_at(index) == copy);
    REQUIRE(copy->fields.size() == 1);
    CHECK(std::string_view{copy->fields[0].name} == "after");
    CHECK(copy->fields[0].address == nullptr);
    CHECK(copy->fields[0].list != nullptr);
    reflect::release_library_types();
}

TEST_CASE("a changed library component layout keeps its old type copy")
{
    const std::string name{"ReflectionLibrarySizeChange"};
    const reflect::TypeInfo first{reflection_test::library_type(name.c_str(), sizeof(u32), "value")};
    reflect::begin_library_load();
    const u32 index{reflect::register_type(first)};
    reflect::end_library_load();
    REQUIRE(index != u32_invalid_id);
    const reflect::TypeInfo *const copy{reflect::type_at(index)};
    REQUIRE(copy != nullptr);
    const u32 errors_before{reflect::registration_errors()};

    const reflect::TypeInfo changed{reflection_test::library_type(name.c_str(), sizeof(u64), "value")};
    reflect::begin_library_load();
    CHECK(reflect::register_type(changed) == index);
    reflect::end_library_load();

    CHECK(reflect::registration_errors() == errors_before + 1);
    CHECK(reflect::type_at(index) == copy);
    CHECK(copy->size == sizeof(u32));
    reflect::release_library_types();
}

TEST_SUITE_END();
