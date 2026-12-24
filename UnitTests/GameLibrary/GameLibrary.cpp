// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "ECS/Ecs.h"
#include "EngineAPI/Actor.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/GameScript.h"

#include "GameLibrary.generated.h"

using namespace primal;

namespace game_library
{

PRIMAL_COMPONENT(.name = "GameLibraryCounter")
struct Counter
{
    PRIMAL_GENERATED_BODY()
    u32 updates{0};
    u32 begun{0};
};

class LibraryActor : public primal::actor::Actor
{
    PRIMAL_ACTOR_CLASS(LibraryActor, primal::actor::Actor)
  public:
    using Actor::Actor;
};

PRIMAL_GAME_SCRIPT(.name = "GameLibraryScript")
class LibraryScript : public primal::script::GameScript
{
    PRIMAL_GENERATED_BODY()
  public:
    auto begin_play() -> void override
    {
        primal::game_entity::world().each<Counter>([](primal::ecs::entity_id, Counter &counter) { ++counter.begun; });
        primal::actor::spawn<LibraryActor>({.name = "Library"});
    }

    auto update(f32) -> void override
    {
        primal::game_entity::world().each<Counter>([](primal::ecs::entity_id, Counter &counter) { ++counter.updates; });
    }
};

}
