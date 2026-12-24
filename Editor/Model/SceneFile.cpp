// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "SceneFile.h"

#include "Core/Log.h"
#include "EngineAPI/Reflection.h"
#include "FieldValues.h"
#include "FileFormat.h"
#include "PathText.h"

#include <cmath>
#include <format>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace primal::editor::model
{
namespace
{

constexpr FileFormat scene_format{.name = "primal-scene", .version = 1};
constexpr FileFormat prefab_format{.name = "primal-prefab", .version = 1};

// Reads the parts of a file. After the first failure the rest of what it returns means nothing.
class Reader
{
  public:
    explicit Reader(const std::filesystem::path &file)
        : _file{to_utf8(file)}
    {
    }

    [[nodiscard]] auto has_failed() const -> bool
    {
        return _has_failed;
    }

    auto fail(const std::string_view reason) -> void
    {
        if (!_has_failed)
        {
            log::error(log::Category::editor, "{} can't be opened: {}.", _file, reason);
        }
        _has_failed = true;
    }

    auto read_text(const json_value &object, const char *const key) -> std::string
    {
        const json_value *const value{find(object, key)};
        if (value == nullptr || !value->is_string())
        {
            fail(std::format("a \"{}\" is missing or isn't text", key));
            return {};
        }
        return value->get<std::string>();
    }

    auto read_guid(const json_value &object, const char *const key) -> Guid
    {
        const auto guid{guid_from_text(read_text(object, key))};
        if (!guid)
        {
            fail(std::format("a \"{}\" isn't a GUID", key));
        }
        return guid.value_or(Guid{});
    }

    auto read_actors(const json_value &json) -> std::vector<Actor>
    {
        std::vector<Actor> actors;
        for (const json_value &actor : list(json, "actors"))
        {
            actors.push_back(read_actor(actor));
        }
        finish(actors);
        return actors;
    }

    auto read_only_actor(const json_value &json) -> Actor
    {
        const json_value *const value{find(json, "actor")};
        Actor actor{read_actor(value != nullptr ? *value : json_value{})};
        finish({&actor, 1});
        return actor;
    }

  private:
    static auto find(const json_value &object, const char *const key) -> const json_value *
    {
        const auto value{object.is_object() ? object.find(key) : object.end()};
        return value == object.end() ? nullptr : &*value;
    }

    // An empty one when it isn't there.
    auto list(const json_value &object, const char *const key) -> const json_value &
    {
        static const json_value empty = json_value::array();
        const json_value *const value{find(object, key)};
        if (value != nullptr && !value->is_array())
        {
            fail(std::format("\"{}\" isn't a list", key));
        }
        return value != nullptr && value->is_array() ? *value : empty;
    }

    auto optional_guid(const json_value &object, const char *const key) -> Guid
    {
        return find(object, key) != nullptr ? read_guid(object, key) : Guid{};
    }

    auto read_enabled(const json_value &object) -> bool
    {
        const json_value *const value{find(object, "enabled")};
        if (value != nullptr && !value->is_boolean())
        {
            fail("an \"enabled\" isn't true or false");
            return true;
        }
        return value == nullptr || value->get<bool>();
    }

    auto read_v3(const json_value &object, const char *const key, const math::v3 &otherwise) -> math::v3
    {
        const json_value *const value{find(object, key)};
        if (value == nullptr)
        {
            return otherwise;
        }
        if (value->is_array() && value->size() == 3)
        {
            const auto x{to_f32((*value)[0])};
            const auto y{to_f32((*value)[1])};
            const auto z{to_f32((*value)[2])};
            if (x && y && z)
            {
                return {.x = *x, .y = *y, .z = *z};
            }
        }
        fail(std::format("a \"{}\" isn't three numbers", key));
        return otherwise;
    }

    auto read_fields(const json_value &object, const std::string &class_name) -> std::vector<Field>
    {
        const json_value *const values{find(object, "fields")};
        if (values == nullptr)
        {
            return {};
        }
        if (!values->is_object())
        {
            fail("\"fields\" isn't an object");
            return {};
        }
        const reflect::TypeInfo *const type{reflect::find_type(class_name)};
        if (type == nullptr && !_has_failed && _unknown.insert(class_name).second)
        {
            log::warning(
                log::Category::editor, "{}: the class {} isn't known. Its values are kept.", _file, class_name);
        }
        std::vector<Field> fields;
        for (const auto &[name, value] : values->items())
        {
            Field field{.name = name, .value = to_compact_text(value)};
            const reflect::FieldInfo *const info{type != nullptr ? reflect::find_field(*type, name) : nullptr};
            if (type != nullptr && info == nullptr && _unknown.insert(std::format("{}.{}", class_name, name)).second)
            {
                log::warning(
                    log::Category::editor, "{}: {} has no field {}. Its value is kept.", _file, class_name, name);
            }
            if (info != nullptr && !check_field(*info, field.value))
            {
                log::warning(
                    log::Category::editor,
                    "{}: {}.{} can't be {}. It gets its default.",
                    _file,
                    class_name,
                    name,
                    field.value);
                continue;
            }
            fields.push_back(std::move(field));
        }
        return fields;
    }

    auto read_component(const json_value &json) -> Component
    {
        Component component{.type = read_class(json, "type")};
        component.fields = read_fields(json, component.type);
        const json_value *const assets{find(json, "assets")};
        if (assets == nullptr)
        {
            return component;
        }
        if (!assets->is_object())
        {
            fail("\"assets\" isn't an object");
            return component;
        }
        for (const auto &[name, guids] : assets->items())
        {
            AssetField field{.name = name};
            for (const json_value &text : list(*assets, name.c_str()))
            {
                const auto guid{guid_from_text(text.is_string() ? text.get<std::string>() : std::string{})};
                if (!guid)
                {
                    fail(std::format("the asset \"{}\" of a {} isn't a GUID", name, component.type));
                }
                field.assets.push_back(guid.value_or(Guid{}));
            }
            component.assets.push_back(std::move(field));
        }
        return component;
    }

    auto read_class(const json_value &object, const char *const key) -> std::string
    {
        std::string name{read_text(object, key)};
        if (name.empty())
        {
            fail(std::format("a \"{}\" is empty", key));
        }
        return name;
    }

    auto read_part(const json_value &json) -> Part
    {
        Part part{
            .guid = read_guid(json, "guid"),
            .name = read_text(json, "name"),
            .class_name = read_class(json, "class"),
            .parent = optional_guid(json, "parent"),
            .is_enabled = read_enabled(json)};
        const math::v3 one{.x = 1.f, .y = 1.f, .z = 1.f};
        part.transform = {
            .position = read_v3(json, "position", {}),
            .rotation_degrees = read_v3(json, "rotation_degrees", {}),
            .scale = read_v3(json, "scale", one)};
        part.fields = read_fields(json, part.class_name);
        for (const json_value &component : list(json, "components"))
        {
            part.components.push_back(read_component(component));
        }
        return part;
    }

    auto read_actor(const json_value &json) -> Actor
    {
        Actor actor{
            .guid = read_guid(json, "guid"),
            .name = read_text(json, "name"),
            .class_name = read_class(json, "class"),
            .prefab = optional_guid(json, "prefab"),
            .is_enabled = read_enabled(json),
            .attached_to = optional_guid(json, "attached_to")};
        actor.fields = read_fields(json, actor.class_name);
        for (const json_value &part : list(json, "parts"))
        {
            actor.parts.push_back(read_part(part));
        }
        for (const json_value &value : list(json, "behaviors"))
        {
            Behavior behavior{.class_name = read_class(value, "class")};
            behavior.fields = read_fields(value, behavior.class_name);
            actor.behaviors.push_back(std::move(behavior));
        }
        return actor;
    }

    auto finish(const std::span<Actor> actors) -> void
    {
        if (_has_failed)
        {
            return;
        }
        if (const std::string problem{find_problem(actors)}; !problem.empty())
        {
            fail(problem);
            return;
        }
        drop_dead_references(actors, _file);
    }

    std::string _file;
    std::set<std::string> _unknown; // warned about once
    bool _has_failed{false};
};

// Makes the JSON of actors. A value that isn't JSON text is a mistake of the editor's own.
class Writer
{
  public:
    [[nodiscard]] auto problem() const -> const std::string &
    {
        return _problem;
    }

    auto write_actor(const Actor &actor) -> json_value
    {
        json_value json{{"guid", to_text(actor.guid)}, {"name", actor.name}, {"class", write_class(actor.class_name)}};
        write_guid(json, "prefab", actor.prefab);
        json["enabled"] = actor.is_enabled;
        write_guid(json, "attached_to", actor.attached_to);
        write_fields(json, actor.fields);
        for (const Part &part : actor.parts)
        {
            json["parts"].push_back(write_part(part));
        }
        for (const Behavior &behavior : actor.behaviors)
        {
            json_value value{{"class", write_class(behavior.class_name)}};
            write_fields(value, behavior.fields);
            json["behaviors"].push_back(std::move(value));
        }
        return json;
    }

  private:
    auto write_class(const std::string &name) -> std::string
    {
        if (name.empty())
        {
            _problem = "a class has no name";
        }
        return name;
    }

    static auto write_guid(json_value &json, const char *const key, const Guid &guid) -> void
    {
        if (guid.is_valid())
        {
            json[key] = to_text(guid);
        }
    }

    auto write_v3(const math::v3 &value) -> json_value
    {
        json_value json = json_value::array();
        for (const f32 number : {value.x, value.y, value.z})
        {
            if (!std::isfinite(number))
            {
                _problem = "a transform isn't finite";
            }
            json.push_back(to_json(number));
        }
        return json;
    }

    auto write_fields(json_value &json, const std::vector<Field> &fields) -> void
    {
        for (const Field &field : fields)
        {
            json_value value = json_value::parse(field.value, nullptr, false);
            if (value.is_discarded())
            {
                _problem = std::format("the value of the field \"{}\" isn't JSON", field.name);
                continue;
            }
            json["fields"][field.name] = std::move(value);
        }
    }

    auto write_part(const Part &part) -> json_value
    {
        json_value json{{"guid", to_text(part.guid)}, {"name", part.name}, {"class", write_class(part.class_name)}};
        write_guid(json, "parent", part.parent);
        json["enabled"] = part.is_enabled;
        json["position"] = write_v3(part.transform.position);
        json["rotation_degrees"] = write_v3(part.transform.rotation_degrees);
        json["scale"] = write_v3(part.transform.scale);
        write_fields(json, part.fields);
        for (const Component &component : part.components)
        {
            json_value value{{"type", write_class(component.type)}};
            write_fields(value, component.fields);
            for (const AssetField &field : component.assets)
            {
                json_value guids = json_value::array();
                for (const Guid &guid : field.assets)
                {
                    guids.push_back(to_text(guid));
                }
                value["assets"][field.name] = std::move(guids);
            }
            json["components"].push_back(std::move(value));
        }
        return json;
    }

    std::string _problem;
};

// The file's JSON, or nothing when it can't be saved.
auto finished(
    const std::filesystem::path &file,
    json_value json,
    const Writer &writer,
    const std::span<const Actor> actors) -> std::optional<json_value>
{
    const std::string problem{writer.problem().empty() ? find_problem(actors) : writer.problem()};
    if (problem.empty())
    {
        return json;
    }
    log::error(log::Category::editor, "{} can't be saved: {}.", to_utf8(file), problem);
    return std::nullopt;
}

auto make_json(const std::filesystem::path &file, const Scene &scene) -> std::optional<json_value>
{
    Writer writer{};
    json_value json = begin_format(scene_format);
    json["name"] = scene.name;
    json["actors"] = json_value::array();
    for (const Actor &actor : scene.actors)
    {
        json["actors"].push_back(writer.write_actor(actor));
    }
    return finished(file, std::move(json), writer, scene.actors);
}

auto write(const std::filesystem::path &file, const std::optional<json_value> &json) -> std::expected<void, FileError>
{
    if (!json)
    {
        return std::unexpected{FileError::bad_data};
    }
    if (!write_json(file, *json))
    {
        return std::unexpected{FileError::cannot_write};
    }
    return {};
}

}

auto load_scene(const std::filesystem::path &file) -> std::expected<Scene, FileError>
{
    const auto json{read_format(file, scene_format)};
    if (!json)
    {
        return std::unexpected{json.error()};
    }
    Reader reader{file};
    Scene scene{.name = reader.read_text(*json, "name"), .actors = reader.read_actors(*json)};
    if (reader.has_failed())
    {
        return std::unexpected{FileError::bad_data};
    }
    return scene;
}

auto load_prefab(const std::filesystem::path &file) -> std::expected<Prefab, FileError>
{
    const auto json{read_format(file, prefab_format)};
    if (!json)
    {
        return std::unexpected{json.error()};
    }
    Reader reader{file};
    Prefab prefab{
        .guid = reader.read_guid(*json, "guid"),
        .name = reader.read_text(*json, "name"),
        .actor = reader.read_only_actor(*json)};
    if (!prefab.guid.is_valid())
    {
        reader.fail("the prefab has no GUID");
    }
    if (reader.has_failed())
    {
        return std::unexpected{FileError::bad_data};
    }
    return prefab;
}

auto save_scene(const std::filesystem::path &file, const Scene &scene) -> std::expected<void, FileError>
{
    return write(file, make_json(file, scene));
}

auto save_prefab(const std::filesystem::path &file, const Prefab &prefab) -> std::expected<void, FileError>
{
    if (!prefab.guid.is_valid())
    {
        log::error(log::Category::editor, "{} can't be saved: the prefab has no GUID.", to_utf8(file));
        return std::unexpected{FileError::bad_data};
    }
    Writer writer{};
    json_value json = begin_format(prefab_format);
    json["guid"] = to_text(prefab.guid);
    json["name"] = prefab.name;
    json["actor"] = writer.write_actor(prefab.actor);
    return write(file, finished(file, std::move(json), writer, {&prefab.actor, 1}));
}

auto can_save(const std::filesystem::path &file, const Scene &scene) -> bool
{
    return make_json(file, scene).has_value();
}

}
