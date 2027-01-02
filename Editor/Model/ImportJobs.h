// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "BackgroundJob.h"
#include "Geometry.h"
#include "Import.h"

#include <atomic>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// The parts of an import that run in jobs. They have copies of all they need, so that the window and the project can
// change meanwhile.
namespace primal::editor::model
{

[[nodiscard]] auto geometry_settings(const MeshImportSettings &settings) -> tools::GeometryImportSettings;

// Reads the names of the LOD groups in an FBX file.
struct ImportScan
{
    u64 row{0};
    std::filesystem::path source;
    MeshImportSettings settings;
    std::expected<std::vector<std::string>, tools::AssetImportError> groups;
    BackgroundJob job; // the last member: it uses the others
};
auto run(ImportScan &scan) -> void;

// Makes the assets of a row.
struct ImportJob
{
    ImportRow row;
    std::vector<ImportTarget> targets;
    std::filesystem::path project; // its file
    std::filesystem::path content; // its folder
    ImportTools tools;
    std::optional<std::filesystem::path> half_to_trash; // of a light that becomes a plain texture

    std::atomic<f32> fraction{-1.f}; // less than 0: not known
    std::string problem;             // empty when all went well
    BackgroundJob job;               // the last member: it uses the others
};
auto run(ImportJob &job) -> void;

}
