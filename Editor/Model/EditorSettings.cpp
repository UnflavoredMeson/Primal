// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "EditorSettings.h"

#include "Core/Log.h"
#include "EditorCamera.h"
#include "JsonFile.h"
#include "Platform/FileActions.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace primal::editor::model
{
namespace
{

// The names in the file, in ViewKind's order.
constexpr std::array<std::string_view, view_kind_count>
    kind_names{"perspective", "top", "bottom", "front", "back", "left", "right", "user"};

auto find(const json_value &object, const char *const key) -> const json_value *
{
    if (!object.is_object())
    {
        return nullptr;
    }
    const auto found{object.find(key)};
    return found != object.end() ? &*found : nullptr;
}

// What is missing or wrong keeps its default.
auto read_layout(const json_value &json) -> ViewLayout
{
    ViewLayout layout{};
    if (const json_value *const split{find(json, "split")}; split != nullptr && split->is_array() && split->size() == 2)
    {
        const auto read_share{[](const json_value &share, f32 &target)
                              {
                                  if (share.is_number() && share.get<f32>() > 0.f && share.get<f32>() < 1.f)
                                  {
                                      target = share.get<f32>();
                                  }
                              }};
        read_share((*split)[0], layout.split_x);
        read_share((*split)[1], layout.split_y);
    }
    if (const json_value *const kinds{find(json, "kinds")}; kinds != nullptr && kinds->is_array())
    {
        for (size_t i{0}; i < std::min<size_t>(kinds->size(), view_count); ++i)
        {
            const json_value &name{(*kinds)[i]};
            for (size_t kind{0}; kind < kind_names.size(); ++kind)
            {
                const ViewKind read{static_cast<ViewKind>(kind)};
                // User is never the one that was chosen.
                if (read != ViewKind::user && name.is_string() && name.get<std::string>() == kind_names[kind])
                {
                    layout.kinds[i] = read;
                }
            }
        }
    }
    if (const json_value *const view{find(json, "maximized")};
        view != nullptr && view->is_number_unsigned() && view->get<u64>() < view_count)
    {
        layout.maximized = view->get<u32>();
    }
    return layout;
}

auto write_layout(const ViewLayout &layout) -> json_value
{
    json_value json{{"split", {layout.split_x, layout.split_y}}};
    for (const ViewKind kind : layout.kinds)
    {
        json["kinds"].push_back(kind_names[std::to_underlying(kind)]);
    }
    if (layout.maximized)
    {
        json["maximized"] = *layout.maximized;
    }
    return json;
}

}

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
        for (const json_value &title : *closed)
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
    if (const json_value *const views{find(*json, "views")})
    {
        settings.layout = read_layout(*views);
    }
    return settings;
}

auto save_settings(const std::filesystem::path &file, const EditorSettings &settings) -> void
{
    if (!write_json(
            file,
            {{"closed_panels", settings.closed_panels},
             {"fly_speed", settings.fly_speed},
             {"views", write_layout(settings.layout)}}))
    {
        log::warning(log::Category::editor, "The editor's settings weren't saved.");
    }
}

}
