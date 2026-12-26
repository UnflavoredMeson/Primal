// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "ActorCopies.h"
#include "FileError.h"
#include "Scene.h"

#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Scene and prefab files. Of an instance the scene has only what is its own, see PrefabInstances.h. What the registry
// doesn't know, such as a class of game code that isn't built, is kept as it is. A value that a known field can't have
// is left out, so the field gets its default. Both are logged.
namespace primal::editor::model
{

// The prefabs fill its instances. One whose prefab isn't there is kept as it is, see is_prefab_missing().
[[nodiscard]] auto load_scene(const std::filesystem::path &file, std::span<const Prefab> prefabs = {})
    -> std::expected<Scene, FileError>;
[[nodiscard]] auto load_prefab(const std::filesystem::path &file) -> std::expected<Prefab, FileError>;
// Nothing is written when load would refuse it (bad_data).
[[nodiscard]] auto save_scene(const std::filesystem::path &file, const Scene &scene) -> std::expected<void, FileError>;
[[nodiscard]] auto save_prefab(const std::filesystem::path &file, const Prefab &prefab)
    -> std::expected<void, FileError>;
// Whether save_scene() would write it. The reason is logged.
[[nodiscard]] auto can_save(const std::filesystem::path &file, const Scene &scene) -> bool;

// Copied actors as text for the clipboard, in the form of a scene file, so that another editor can read them. Nothing
// when one has a value that can't be written, which is logged.
[[nodiscard]] auto write_copied(std::span<const CopiedActor> actors) -> std::optional<std::string>;
// They can hang on and refer to what isn't among them.
[[nodiscard]] auto read_copied(std::string_view text, std::span<const Prefab> prefabs)
    -> std::expected<std::vector<CopiedActor>, FileError>;

}
