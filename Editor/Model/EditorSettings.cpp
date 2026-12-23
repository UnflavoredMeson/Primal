// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EditorSettings.h"

#include "Core/Log.h"
#include "EditorCamera.h"
#include "JsonFile.h"
#include "Platform/FileActions.h"

#include <algorithm>

namespace primal::editor::model
{

auto editor_settings_folder() -> std::filesystem::path
{
    return platform::user_config_folder() / "PrimalEditor";
}

auto load_settings(const std::filesystem::path &file) -> EditorSettings
{
    EditorSettings settings{};
    const auto json{read_json(file)};
    if (!json)
    {
        if (json.error() == JsonError::bad_format)
        {
            keep_bad_file(file);
        }
        return settings;
    }
    if (!json->is_object())
    {
        keep_bad_file(file);
        return settings;
    }
    if (const auto closed{json->find("closed_panels")}; closed != json->end() && closed->is_array())
    {
        for (const nlohmann::json &title : *closed)
        {
            if (title.is_string())
            {
                settings.closed_panels.push_back(title.get<std::string>());
            }
        }
    }
    if (const auto speed{json->find("fly_speed")}; speed != json->end() && speed->is_number())
    {
        settings.fly_speed = std::clamp(speed->get<f32>(), EditorCamera::min_fly_speed, EditorCamera::max_fly_speed);
    }
    return settings;
}

auto save_settings(const std::filesystem::path &file, const EditorSettings &settings) -> void
{
    if (!write_json(file, {{"closed_panels", settings.closed_panels}, {"fly_speed", settings.fly_speed}}))
    {
        log::warning(log::Category::editor, "The editor's settings weren't saved.");
    }
}

}
