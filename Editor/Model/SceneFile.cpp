// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "SceneFile.h"

#include "Core/Log.h"
#include "EngineAPI/Reflection.h"
#include "FieldValues.h"
#include "FileFormat.h"
#include "PathText.h"
#include "PrefabInstances.h"

#include <algorithm>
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

constexpr FileFormat scene_format{.name = "primal-scene", .version = 3};
constexpr FileFormat prefab_format{.name = "primal-prefab", .version = 1};
// Its actors are those of the newest scene format: a new version of that is one of this too.
constexpr FileFormat copied_format{.name = "primal-actors", .version = 1};
constexpr const char *clipboard_name{"The clipboard"};

// Reads the parts of a file. After the first failure the rest of what it returns means nothing.
class Reader
{
  public:
    explicit Reader(const std::filesystem::path &file, const std::span<const Prefab> prefabs = {})
        : _file{to_utf8(file)}
        , _prefabs{prefabs}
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

    auto read_scene(const json_value &json) -> Scene
    {
        _version = json.at("version").get<s64>(); // read_format() checked it
        Scene scene{.name = read_text(json, "name")};
        for (const json_value &actor : list(json, "actors"))
        {
            scene.actors.push_back(read_actor(actor));
        }
        if (!_has_failed)
        {
            update_instances(scene, _prefabs, _file);
        }
        finish(scene.actors);
        return scene;
    }

    auto read_copied_actors(const json_value &json) -> std::vector<CopiedActor>
    {
        std::vector<CopiedActor> copied;
        for (const json_value &value : list(json, "actors"))
        {
            CopiedActor one{.actor = read_actor(value)};
            if (const json_value *const world{find(value, "world")})
            {
                one.world = read_transform(*world);
            }
            copied.push_back(std::move(one));
        }
        if (copied.empty())
        {
            fail("it has no actors");
        }
        if (_has_failed)
        {
            return {};
        }
        std::vector<Actor> actors;
        std::set<Guid> parts;
        for (CopiedActor &one : copied)
        {
            if (const Prefab *const prefab{find_prefab(_prefabs, one.actor.prefab)})
            {
                fill_instance(*prefab, one.actor);
            }
            actors.push_back(one.actor);
            for (const Part &part : one.actor.parts)
            {
                parts.insert(part.guid);
            }
        }
        for (Actor &actor : actors) // what they hang on may be somewhere else
        {
            actor.attached_to = parts.contains(actor.attached_to) ? actor.attached_to : Guid{};
        }
        if (const std::string problem{find_problem(actors)}; !problem.empty())
        {
            fail(problem);
        }
        return copied;
    }

    auto read_only_actor(const json_value &json) -> Actor
    {
        const json_value *const value{find(json, "actor")};
        Actor actor{read_actor(value != nullptr ? *value : json_value{})};
        if (actor.prefab.is_valid())
        {
            fail("it is made of another prefab, which this editor can't do");
        }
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
        if (type == nullptr && !class_name.empty() && !_has_failed && _unknown.insert(class_name).second)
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

    auto read_transform(const json_value &json) -> Transform
    {
        constexpr math::v3 one{.x = 1.f, .y = 1.f, .z = 1.f};
        return {
            .position = read_v3(json, "position", {}),
            .rotation_degrees = read_v3(json, "rotation_degrees", {}),
            .scale = read_v3(json, "scale", one)};
    }

    auto read_part(const json_value &json) -> Part
    {
        Part part{
            .guid = read_guid(json, "guid"),
            .name = read_text(json, "name"),
            .class_name = read_class(json, "class"),
            .parent = optional_guid(json, "parent"),
            .is_enabled = read_enabled(json)};
        part.transform = read_transform(json);
        part.fields = read_fields(json, part.class_name);
        for (const json_value &component : list(json, "components"))
        {
            part.components.push_back(read_component(component));
        }
        return part;
    }

    auto read_behaviors(const json_value &json) -> std::vector<Behavior>
    {
        std::vector<Behavior> behaviors;
        for (const json_value &value : list(json, "behaviors"))
        {
            Behavior behavior{.class_name = read_class(value, "class")};
            behavior.fields = read_fields(value, behavior.class_name);
            behaviors.push_back(std::move(behavior));
        }
        return behaviors;
    }

    // As it is without its prefab: update_instances() does the rest.
    auto read_instance(const json_value &json) -> Actor
    {
        Actor actor{
            .guid = read_guid(json, "guid"),
            .name = read_text(json, "name"),
            .prefab = read_guid(json, "prefab"),
            .is_enabled = read_enabled(json),
            .attached_to = optional_guid(json, "attached_to")};
        const Prefab *const prefab{find_prefab(_prefabs, actor.prefab)};
        if (prefab == nullptr && !_has_failed)
        {
            log::error(
                log::Category::editor,
                "{}: the prefab {} of \"{}\" isn't there. The actor is kept as it is.",
                _file,
                to_text(actor.prefab),
                actor.name);
        }
        actor.fields = read_fields(json, prefab != nullptr ? prefab->actor.class_name : std::string{});
        actor.parts = {
            {.guid = instance_part_guid(actor.guid, {}),
             .name = "Root",
             .class_name = "actor::Part",
             .transform = read_transform(json)}};
        actor.has_own_rotation = find(json, "rotation_degrees") != nullptr;
        actor.has_own_scale = find(json, "scale") != nullptr;
        if (_version < 3)
        {
            // All of the transform was there, and nobody can tell what was set. What a new actor has, or the prefab,
            // wasn't.
            const Transform prefab_root{prefab != nullptr ? prefab->actor.parts.front().transform : Transform{}};
            const Transform &own{actor.parts.front().transform};
            const auto is_set{[&](math::v3 Transform::*const member)
                              {
                                  const auto differs{[&](const Transform &from)
                                                     {
                                                         Transform same{from};
                                                         same.*member = own.*member;
                                                         return same != from;
                                                     }};
                                  return differs({}) && differs(prefab_root);
                              }};
            actor.has_own_rotation = is_set(&Transform::rotation_degrees);
            actor.has_own_scale = is_set(&Transform::scale);
        }
        actor.behaviors = read_behaviors(json);
        return actor;
    }

    auto read_actor(const json_value &json) -> Actor
    {
        if (find(json, "prefab") != nullptr)
        {
            return read_instance(json);
        }
        Actor actor{
            .guid = read_guid(json, "guid"),
            .name = read_text(json, "name"),
            .class_name = read_class(json, "class"),
            .is_enabled = read_enabled(json),
            .attached_to = optional_guid(json, "attached_to")};
        actor.fields = read_fields(json, actor.class_name);
        for (const json_value &part : list(json, "parts"))
        {
            actor.parts.push_back(read_part(part));
        }
        actor.behaviors = read_behaviors(json);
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
    std::span<const Prefab> _prefabs;
    s64 _version{scene_format.version};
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
        if (actor.prefab.is_valid())
        {
            return write_instance(actor);
        }
        json_value json{{"guid", to_text(actor.guid)}, {"name", actor.name}, {"class", write_class(actor.class_name)}};
        json["enabled"] = actor.is_enabled;
        write_guid(json, "attached_to", actor.attached_to);
        write_fields(json, actor.fields);
        for (const Part &part : actor.parts)
        {
            json["parts"].push_back(write_part(part));
        }
        for (const Behavior &behavior : actor.behaviors)
        {
            json["behaviors"].push_back(write_behavior(behavior));
        }
        return json;
    }

    auto write_copied(const CopiedActor &copied) -> json_value
    {
        json_value json = write_actor(copied.actor);
        if (copied.world)
        {
            write_transform(json["world"], *copied.world);
        }
        return json;
    }

  private:
    auto write_behavior(const Behavior &behavior) -> json_value
    {
        json_value json{{"class", write_class(behavior.class_name)}};
        write_fields(json, behavior.fields);
        return json;
    }

    // Only what it has of its own.
    auto write_instance(const Actor &actor) -> json_value
    {
        json_value json{{"guid", to_text(actor.guid)}, {"name", actor.name}, {"prefab", to_text(actor.prefab)}};
        json["enabled"] = actor.is_enabled;
        write_guid(json, "attached_to", actor.attached_to);
        const Transform &root{actor.parts.front().transform};
        json["position"] = write_v3(root.position);
        if (actor.has_own_rotation)
        {
            json["rotation_degrees"] = write_v3(root.rotation_degrees);
        }
        if (actor.has_own_scale)
        {
            json["scale"] = write_v3(root.scale);
        }
        write_fields(json, actor.fields);
        // They are found again by their class and order, so one without values is written when a later one of its class
        // has some.
        for (auto behavior{actor.behaviors.begin()}; behavior != actor.behaviors.end(); ++behavior)
        {
            if (std::any_of(
                    behavior,
                    actor.behaviors.end(),
                    [&](const Behavior &later)
                    { return later.class_name == behavior->class_name && !later.fields.empty(); }))
            {
                json["behaviors"].push_back(write_behavior(*behavior));
            }
        }
        return json;
    }

    auto write_transform(json_value &json, const Transform &transform) -> void
    {
        json["position"] = write_v3(transform.position);
        json["rotation_degrees"] = write_v3(transform.rotation_degrees);
        json["scale"] = write_v3(transform.scale);
    }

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
        write_transform(json, part.transform);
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

auto load_scene(const std::filesystem::path &file, const std::span<const Prefab> prefabs)
    -> std::expected<Scene, FileError>
{
    const auto json{read_format(file, scene_format)};
    if (!json)
    {
        return std::unexpected{json.error()};
    }
    Reader reader{file, prefabs};
    Scene scene{reader.read_scene(*json)};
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
    if (prefab.actor.prefab.is_valid())
    {
        log::error(log::Category::editor, "{} can't be saved: it is made of another prefab.", to_utf8(file));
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

auto write_copied(const std::span<const CopiedActor> actors) -> std::optional<std::string>
{
    Writer writer{};
    json_value json = begin_format(copied_format);
    for (const CopiedActor &actor : actors)
    {
        json["actors"].push_back(writer.write_copied(actor));
    }
    if (!writer.problem().empty())
    {
        log::error(log::Category::editor, "The actors can't be copied: {}.", writer.problem());
        return std::nullopt;
    }
    return to_file_text(json);
}

auto read_copied(const std::string_view text, const std::span<const Prefab> prefabs)
    -> std::expected<std::vector<CopiedActor>, FileError>
{
    const json_value json = json_value::parse(text, nullptr, false);
    if (const auto checked{check_format(json, clipboard_name, copied_format)}; !checked)
    {
        return std::unexpected{checked.error()};
    }
    Reader reader{clipboard_name, prefabs};
    std::vector<CopiedActor> copied{reader.read_copied_actors(json)};
    if (reader.has_failed())
    {
        return std::unexpected{FileError::bad_data};
    }
    return copied;
}

}
