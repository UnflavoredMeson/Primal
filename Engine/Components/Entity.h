// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "ComponentsCommon.h"

namespace primal
{

struct ComponentType
{
    enum class Type : u32
    {
        transform,
        script,
        geometry,

        count
    };
};

#define INIT_INFO(component)                                                                                           \
    namespace component                                                                                                \
    {                                                                                                                  \
    struct InitInfo;                                                                                                   \
    }

INIT_INFO(transform);
INIT_INFO(script);
INIT_INFO(geometry);

#undef INIT_INFO

namespace game_entity
{
struct EntityInfo
{
    transform::InitInfo *transform{nullptr};
    script::InitInfo *script{nullptr};
    geometry::InitInfo *geometry{nullptr};
};

PRIMAL_API auto create(const EntityInfo info) -> Entity;
PRIMAL_API auto remove(const EntityId id) -> void;
PRIMAL_API auto update_component(const EntityId id, const EntityInfo info, const ComponentType::Type type) -> bool;
PRIMAL_API auto is_alive(const EntityId id) -> bool;
}
}
