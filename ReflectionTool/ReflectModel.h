// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include <string>
#include <vector>

namespace primal::reflect_tool
{

enum class TypeKind
{
    component,
    game_script,
    actor,
    part,
    behavior,
};

// The classes of the actor runtime: their generated body knows the base class.
[[nodiscard]] constexpr auto is_actor_class(const TypeKind kind) -> bool
{
    return kind == TypeKind::actor || kind == TypeKind::part || kind == TypeKind::behavior;
}

struct Field
{
    std::string name;
    std::string metadata;
    int line{0};
};

struct Type
{
    TypeKind kind{};
    std::string name;
    std::string registered_name;
    bool saved{true};
    std::string base; // the first base class as it is written, for actor, part and behavior classes
    int line{0};
    int body_line{0};
    std::vector<Field> fields;
};

struct Enum
{
    std::string name;
    std::string registered_name;
    std::vector<std::string> namespaces;
    std::string underlying_type;
    std::vector<std::string> enumerators;
    int line{0};
};

struct Header
{
    std::vector<Type> types;
    std::vector<Enum> enums;
    bool includes_generated{false};

    [[nodiscard]] auto needs_generated() const -> bool
    {
        return includes_generated || !types.empty() || !enums.empty();
    }
};

struct Diagnostic
{
    int line{0};
    std::string message;
};

}
