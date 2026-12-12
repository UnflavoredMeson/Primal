// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
// Ported from the FBX SDK importer to ufbx by Charles Smith (2026).
#pragma once
#include "Geometry.h"

#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace primal::tools
{

enum class FbxImportError : u32
{
    file_not_found,
    bad_file,
    no_meshes,
};

struct LodGroupSummary
{
    std::string name;
    u32 mesh_count;
    u32 vertex_count;
    u32 index_count;
};

[[nodiscard]] auto load_fbx(
    const std::filesystem::path &file,
    const GeometryImportSettings &settings,
    Progression *progress) -> std::expected<Scene, FbxImportError>;

[[nodiscard]] auto summarize(const Scene &scene) -> std::vector<LodGroupSummary>;

}
