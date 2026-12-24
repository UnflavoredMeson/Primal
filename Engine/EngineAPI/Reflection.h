// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "../Common/CommonDefinitions.h"
#include "../Common/PrimitiveTypes.h"
#include "../Utilities/MathTypes.h"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace primal::game_entity
{
class Entity;
}

namespace primal::script
{
class GameScript;
}

namespace primal::actor
{
class Actor;
class Part;
class Behavior;
class PrefabRef;
struct SpawnInfo;
struct Transform;
namespace detail
{
struct BuildStep;
}
}

namespace primal::reflect
{

enum class FieldType : u8
{
    boolean,
    s32,
    u32,
    s64,
    u64,
    f32,
    v2,
    v3,
    v4,
    m4x4,
    entity,
    actor_ref, // actor::ActorRef<T>
    part_ref,  // actor::PartRef<T>
    prefab_ref,
    enumeration,
    array,
    list,
    string,
};

enum class TypeKind : u8
{
    component,
    game_script,
    actor,
    part,
    behavior,
};

struct FieldMeta
{
    f32 min{std::numeric_limits<f32>::lowest()};
    // NOLINTNEXTLINE(readability-redundant-parentheses): protects the Windows max macro.
    f32 max{(std::numeric_limits<f32>::max)()};
    const char *tooltip{nullptr};
    bool read_only{false};
};

struct EnumEntry
{
    const char *name;
    s64 value;
};

struct EnumInfo
{
    const char *name{nullptr};
    u64 name_hash{0};
    u32 size{0};
    bool is_signed{false};
    std::span<const EnumEntry> entries;
};

// For a field of an actor, part or behavior class, `object` is its actor::Actor, actor::Part or actor::Behavior, so
// that it also works for the fields a class inherits.
using field_address = auto (*)(void *object) -> void *;

struct ListOps
{
    auto (*size)(const void *list) -> u32;
    auto (*resize)(void *list, u32 size) -> void;
    auto (*data)(void *list) -> void *;
};

struct FieldInfo
{
    const char *name{nullptr};
    u64 name_hash{0};
    FieldType type{};
    u32 offset{u32_invalid_id};
    field_address address{nullptr};
    FieldMeta meta{};
    const EnumInfo *enum_info{nullptr};
    FieldType element_type{};
    u32 element_size{0};
    u32 count{0};
    const ListOps *list{nullptr};
    // For actor_ref and part_ref, also as elements: the class_identity of the class that is referred to.
    u64 referenced_class{0};
};

// Where the field's value is. `object` is as for a field_address.
[[nodiscard]] inline auto value_address(const FieldInfo &field, void *const object) -> void *
{
    return field.offset != u32_invalid_id ? static_cast<std::byte *>(object) + field.offset : field.address(object);
}

using game_script_creator = auto (*)() -> std::unique_ptr<script::GameScript>;
// Behind actor::spawn_by_type(), Actor::add_part_by_type() and Actor::add_behavior_by_type(). The first one returns an
// actor::ActorId, and may be given a step that finishes the actor.
using actor_spawner = auto (*)(const actor::SpawnInfo &info, actor::detail::BuildStep *step) -> u32;
using part_adder =
    auto (*)(actor::Actor &owner, std::string_view name, const actor::Transform &local, actor::Part *parent)
        -> actor::Part *;
using behavior_adder = auto (*)(actor::Actor &owner) -> actor::Behavior *;

struct TypeInfo
{
    const char *name{nullptr};
    u64 name_hash{0};
    TypeKind kind{};
    u32 size{0};
    u32 alignment{0};
    std::span<const FieldInfo> fields;
    game_script_creator create_game_script{nullptr};
    // The one of the class's kind. Null when its constructor needs more than the engine gives it.
    actor_spawner spawn_actor{nullptr};
    part_adder add_part{nullptr};
    behavior_adder add_behavior{nullptr};
    // Actor, part and behavior classes: what is_a() asks for, and the same of the nearest marked base class.
    u64 class_identity{0};
    u64 base_class{0};
    const void *default_value{nullptr};
    bool saved{true};
    u64 identity{0};
};

[[nodiscard]] constexpr auto name_hash(const std::string_view name) -> u64
{
    u64 hash{0xcbf29ce484222325ull};
    for (const char character : name)
    {
        hash ^= static_cast<u8>(character);
        hash *= 0x100000001b3ull;
    }
    return hash;
}

namespace detail
{

template <class T>
consteval auto type_identity() -> u64
{
#if defined(_MSC_VER) && !defined(__clang__)
    constexpr std::string_view signature{__FUNCSIG__};
    constexpr std::string_view anonymous{"`anonymous namespace'"};
#else
    constexpr std::string_view signature{__PRETTY_FUNCTION__};
    constexpr std::string_view anonymous{"(anonymous namespace)"};
#endif
    return signature.find(anonymous) == std::string_view::npos ? name_hash(signature) : 0;
}

}

PRIMAL_API auto register_type(const TypeInfo &info) -> u32;
[[nodiscard]] PRIMAL_API auto find_type(u64 name_hash) -> const TypeInfo *;
[[nodiscard]] PRIMAL_API auto find_type(std::string_view name) -> const TypeInfo *;
[[nodiscard]] PRIMAL_API auto type_at(u32 index) -> const TypeInfo *;
[[nodiscard]] PRIMAL_API auto type_count() -> u32;
[[nodiscard]] PRIMAL_API auto registered_types() -> std::span<const TypeInfo *const>;
[[nodiscard]] PRIMAL_API auto registration_errors() -> u32;
PRIMAL_API auto begin_library_load() -> void;
PRIMAL_API auto end_library_load() -> void;
PRIMAL_API auto release_library_types() -> void;
// The type that an actor, part or behavior class inherits fields from, or null.
[[nodiscard]] PRIMAL_API auto base_of(const TypeInfo &type) -> const TypeInfo *;
// Looks in the base classes too. TypeInfo::fields has only the class's own.
[[nodiscard]] PRIMAL_API auto find_field(const TypeInfo &type, std::string_view name) -> const FieldInfo *;
[[nodiscard]] PRIMAL_API auto find_field(const TypeInfo &type, u64 name_hash) -> const FieldInfo *;

template <class T>
struct field_type_of;

template <>
struct field_type_of<bool> : std::integral_constant<FieldType, FieldType::boolean>
{
};
template <>
struct field_type_of<s32> : std::integral_constant<FieldType, FieldType::s32>
{
};
template <>
struct field_type_of<u32> : std::integral_constant<FieldType, FieldType::u32>
{
};
template <>
struct field_type_of<s64> : std::integral_constant<FieldType, FieldType::s64>
{
};
template <>
struct field_type_of<u64> : std::integral_constant<FieldType, FieldType::u64>
{
};
template <>
struct field_type_of<f32> : std::integral_constant<FieldType, FieldType::f32>
{
};
template <>
struct field_type_of<math::v2> : std::integral_constant<FieldType, FieldType::v2>
{
};
template <>
struct field_type_of<math::v3> : std::integral_constant<FieldType, FieldType::v3>
{
};
template <>
struct field_type_of<math::v4> : std::integral_constant<FieldType, FieldType::v4>
{
};
template <>
struct field_type_of<math::m4x4> : std::integral_constant<FieldType, FieldType::m4x4>
{
};
template <>
struct field_type_of<game_entity::Entity> : std::integral_constant<FieldType, FieldType::entity>
{
};

// actor::ActorRef<T> and actor::PartRef<T>.
template <class T>
concept ReferenceValue = requires {
    { T::reference_type } -> std::same_as<const FieldType &>;
    { T::referenced_class() } -> std::same_as<u64>;
} && sizeof(T) == sizeof(u32) && std::is_trivially_copyable_v<T>;

template <ReferenceValue T>
struct field_type_of<T> : std::integral_constant<FieldType, T::reference_type>
{
};

template <>
struct field_type_of<actor::PrefabRef> : std::integral_constant<FieldType, FieldType::prefab_ref>
{
};

template <class E>
concept ReflectedEnum = std::is_enum_v<E> && requires(E value) {
    { primal_enum_info(value) } -> std::same_as<const EnumInfo &>;
};

template <class T>
concept SingleValue = requires { field_type_of<std::remove_cv_t<T>>::value; } || ReflectedEnum<std::remove_cv_t<T>>;

namespace detail
{

template <class T>
struct StdArray : std::false_type
{
};

template <class T, std::size_t count>
struct StdArray<std::array<T, count>> : std::true_type
{
    using element = T;
    static constexpr std::size_t size{count};
};

}

template <class T>
concept ArrayValue = detail::StdArray<T>::value && SingleValue<typename detail::StdArray<T>::element>;

template <class T>
concept ListValue = !std::same_as<T, std::string> && requires(T list, const T const_list, u32 size) {
    { const_list.size() } -> std::convertible_to<std::size_t>;
    list.resize(size);
    { list.data() } -> std::convertible_to<const void *>;
} && SingleValue<std::remove_cvref_t<decltype(*std::declval<T &>().data())>>;

template <class T>
concept FieldValue = SingleValue<T> || ArrayValue<std::remove_cv_t<T>> || ListValue<std::remove_cv_t<T>> ||
                     std::same_as<std::remove_cv_t<T>, std::string>;

template <class T>
concept PlainData = std::is_trivially_copyable_v<T> && std::is_standard_layout_v<T>;

namespace detail
{

template <class M>
struct member_pointer_traits;

template <class C, class V>
struct member_pointer_traits<V C::*>
{
    using value_type = V;
};

template <class Self, auto member>
auto address_of(void *const object) -> void *
{
    if constexpr (requires { typename Self::primal_root; })
    {
        return &(static_cast<Self *>(static_cast<Self::primal_root *>(object))->*member);
    }
    else
    {
        return &(static_cast<Self *>(object)->*member);
    }
}

template <class T>
auto describe_single(FieldInfo &field) -> void
{
    if constexpr (ReflectedEnum<T>)
    {
        field.element_type = FieldType::enumeration;
        field.enum_info = &primal_enum_info(T{});
    }
    else
    {
        field.element_type = field_type_of<T>::value;
        if constexpr (ReferenceValue<T>)
        {
            field.referenced_class = T::referenced_class();
        }
    }
}

template <class List>
inline constexpr ListOps list_ops{
    .size = [](const void *const list) -> u32 { return static_cast<u32>(static_cast<const List *>(list)->size()); },
    .resize = [](void *const list, const u32 size) -> void { static_cast<List *>(list)->resize(size); },
    .data = [](void *const list) -> void * { return static_cast<List *>(list)->data(); }};

template <class Self, auto member>
auto offset_of() -> u32
{
    if constexpr (PlainData<Self> && std::is_default_constructible_v<Self>)
    {
        const Self object{};
        const auto base{reinterpret_cast<std::uintptr_t>(&object)};
        const auto field{reinterpret_cast<std::uintptr_t>(&(object.*member))};
        return static_cast<u32>(field - base);
    }
    else
    {
        return u32_invalid_id;
    }
}

template <class Self>
inline u32 type_index{u32_invalid_id};

template <class Self>
auto create_game_script() -> std::unique_ptr<script::GameScript>
{
    return std::make_unique<Self>();
}

template <class Self, TypeKind kind>
constexpr auto game_creator_of() -> game_script_creator
{
    if constexpr (kind == TypeKind::game_script)
    {
        return &create_game_script<Self>;
    }
    else
    {
        return nullptr;
    }
}

template <class Self, TypeKind kind>
auto default_value_of() -> const void *
{
    if constexpr (kind == TypeKind::component && std::is_default_constructible_v<Self>)
    {
        static const Self value{};
        return &value;
    }
    else
    {
        return nullptr;
    }
}

}

template <class Self, auto member>
[[nodiscard]] auto make_field(const char *const name, const FieldMeta meta = {}) -> FieldInfo
{
    using value_type = std::remove_cv_t<typename detail::member_pointer_traits<decltype(member)>::value_type>;
    static_assert(
        FieldValue<value_type>,
        "A reflected field must be bool, s32, u32, s64, u64, f32, math::v2/v3/v4/m4x4, game_entity::Entity, "
        "actor::ActorRef<T>, actor::PartRef<T>, actor::PrefabRef, an enum declared with PRIMAL_ENUM(), a std::array of "
        "one of those, a std::vector or utl::vector of one of those, or a std::string. Not a C array: use std::array.");

    FieldInfo field{
        .name = name,
        .name_hash = name_hash(name),
        .offset = detail::offset_of<Self, member>(),
        .address = &detail::address_of<Self, member>,
        .meta = meta};
    if constexpr (SingleValue<value_type>)
    {
        detail::describe_single<value_type>(field);
        field.type = field.element_type;
        field.element_type = {};
        field.element_size = sizeof(value_type);
        field.count = 1;
    }
    else if constexpr (ArrayValue<value_type>)
    {
        using element = detail::StdArray<value_type>::element;
        detail::describe_single<element>(field);
        field.type = FieldType::array;
        field.element_size = sizeof(element);
        field.count = static_cast<u32>(detail::StdArray<value_type>::size);
    }
    else if constexpr (ListValue<value_type>)
    {
        using element = std::remove_cvref_t<decltype(*std::declval<value_type &>().data())>;
        detail::describe_single<element>(field);
        field.type = FieldType::list;
        field.element_size = sizeof(element);
        field.list = &detail::list_ops<value_type>;
    }
    else
    {
        field.type = FieldType::string;
    }
    return field;
}

namespace detail
{

template <class Self, TypeKind kind>
auto register_reflected(
    const char *const name,
    auto (*const fields)()->std::span<const FieldInfo>,
    const bool saved = true) -> u8
{
    if constexpr (kind == TypeKind::component)
    {
        static_assert(PlainData<Self>, "A PRIMAL_COMPONENT() is plain data: trivially copyable and standard-layout");
    }
    else
    {
        static_assert(kind == TypeKind::game_script, "Actor classes register with actor::detail::register_class()");
        static_assert(
            std::is_base_of_v<script::GameScript, Self>, "A PRIMAL_GAME_SCRIPT() derives from script::GameScript");
    }

    static const TypeInfo info{
        .name = name,
        .name_hash = name_hash(name),
        .kind = kind,
        .size = static_cast<u32>(sizeof(Self)),
        .alignment = static_cast<u32>(alignof(Self)),
        .fields = fields(),
        .create_game_script = game_creator_of<Self, kind>(),
        .default_value = default_value_of<Self, kind>(),
        .saved = saved,
        .identity = type_identity<Self>()};
    const u32 index{register_type(info)};
    if (index == u32_invalid_id)
    {
        return 0;
    }
    type_index<Self> = index;
    return 1;
}

}

}

#define PRIMAL_COMPONENT(...)
#define PRIMAL_GAME_SCRIPT(...)
#define PRIMAL_ACTOR(...)
#define PRIMAL_PART(...)
#define PRIMAL_BEHAVIOR(...)
#define PRIMAL_ENUM(...)
#define PRIMAL_PROPERTY(...)
#define PRIMAL_REFLECT_JOIN_IMPL(a, b) a##b
#define PRIMAL_REFLECT_JOIN(a, b) PRIMAL_REFLECT_JOIN_IMPL(a, b)
#define PRIMAL_REFLECT_JOIN3_IMPL(a, b, c) a##b##c
#define PRIMAL_REFLECT_JOIN3(a, b, c) PRIMAL_REFLECT_JOIN3_IMPL(a, b, c)
#define PRIMAL_GENERATED_BODY() PRIMAL_REFLECT_JOIN3(PRIMAL_FILE_ID, _, PRIMAL_REFLECT_JOIN3(__LINE__, _, BODY))
