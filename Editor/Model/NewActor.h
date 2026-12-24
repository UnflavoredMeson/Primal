// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Scene.h"

#include <string>
#include <string_view>

// New actors and scenes, as data with GUIDs of their own.
namespace primal::editor::model
{

// "actor::PointLightPart" is a "Point Light": what a new object of the class is called.
[[nodiscard]] auto display_name(std::string_view class_name) -> std::string;

// An actor with the parts that its class makes, at the origin. A class that isn't known gets a plain root.
[[nodiscard]] auto make_actor(std::string_view class_name) -> Actor;
// A plain actor whose root is of the part class: a light, a mesh, a camera.
[[nodiscard]] auto make_actor_of_part(std::string_view part_class) -> Actor;
// With a directional light, so that what is placed in it can be seen.
[[nodiscard]] auto make_scene(std::string name) -> Scene;

}
