// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ClassFields.h"

#include "JsonFile.h"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace primal::editor::model
{
namespace
{

using reflect::FieldType;

// Whether the class is `base` or comes from it.
auto is_class(const std::string_view class_name, const u64 base) -> bool
{
    const reflect::TypeInfo *type{reflect::find_type(class_name)};
    while (type != nullptr && type->class_identity != base)
    {
        type = reflect::base_of(*type);
    }
    return type != nullptr;
}

auto add_fields(const reflect::TypeInfo &type, std::vector<const reflect::FieldInfo *> &fields) -> void
{
    if (const reflect::TypeInfo *const base{reflect::base_of(type)})
    {
        add_fields(*base, fields);
    }
    for (const reflect::FieldInfo &field : type.fields)
    {
        fields.push_back(&field);
    }
}

}

auto class_fields(const std::string_view class_name) -> std::vector<const reflect::FieldInfo *>
{
    std::vector<const reflect::FieldInfo *> fields;
    if (const reflect::TypeInfo *const type{reflect::find_type(class_name)})
    {
        add_fields(*type, fields);
    }
    return fields;
}

auto is_content_id(const std::string_view component, const std::string_view field) -> bool
{
    constexpr std::array<std::pair<std::string_view, std::string_view>, 6> ids{
        {{"render::MeshRenderer", "geometry"},
         {"render::MeshRenderer", "materials"},
         {"render::MeshRenderer", "material_count"},
         {"render::AmbientLight", "diffuse_texture"},
         {"render::AmbientLight", "specular_texture"},
         {"render::AmbientLight", "brdf_lut_texture"}}};
    return std::ranges::contains(ids, std::pair{component, field});
}

auto asset_kind_of(const std::string_view component, const std::string_view field) -> std::optional<AssetKind>
{
    return component == "render::MeshRenderer" && field == "geometry" ? std::optional{AssetKind::mesh} : std::nullopt;
}

auto is_color(const reflect::FieldInfo &field, const reflect::FieldType type) -> bool
{
    return type == reflect::FieldType::v3 && std::string_view{field.name}.ends_with("color");
}

auto find_value(const std::vector<Field> &fields, const std::string_view name) -> const std::string *
{
    const auto found{std::ranges::find(fields, name, &Field::name)};
    return found == fields.end() ? nullptr : &found->value;
}

auto new_element(const reflect::FieldInfo &field) -> std::string
{
    // As close to 0 as the limits allow.
    const f32 number{std::clamp(0.f, field.meta.min, field.meta.max)};
    const auto zeros{[](const u32 count) { return to_compact_text(json_value(std::vector<u32>(count))); }};
    switch (field.element_type)
    {
        case FieldType::boolean: return "false";
        case FieldType::s32:
        case FieldType::u32: return std::to_string(static_cast<s64>(number));
        case FieldType::s64:
        case FieldType::u64: return std::format(R"("{}")", static_cast<s64>(number));
        case FieldType::f32: return to_compact_text(to_json(number));
        case FieldType::v2: return zeros(2);
        case FieldType::v3: return zeros(3);
        case FieldType::v4: return zeros(4);
        case FieldType::m4x4: return "[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]]";
        case FieldType::enumeration:
            return field.enum_info != nullptr && !field.enum_info->entries.empty()
                       ? to_compact_text(json_value(field.enum_info->entries.front().name))
                       : R"("")";
        case FieldType::entity:
        case FieldType::actor_ref:
        case FieldType::part_ref:
        case FieldType::prefab_ref:
        case FieldType::array:
        case FieldType::list:
        case FieldType::string: return R"("")";
    }
    return R"("")";
}

auto can_refer_to(const Scene &scene, const reflect::FieldInfo &field, const FieldType type, const Guid &guid) -> bool
{
    const Actor *const actor{find_actor(scene, guid)};
    if (type == FieldType::actor_ref)
    {
        return actor != nullptr && is_class(actor->class_name, field.referenced_class);
    }
    const Actor *const owner{owner_of(scene, guid)};
    if (type == FieldType::entity)
    {
        return actor != nullptr || owner != nullptr;
    }
    return owner != nullptr &&
           is_class(std::ranges::find(owner->parts, guid, &Part::guid)->class_name, field.referenced_class);
}

auto reference_targets(const Scene &scene, const reflect::FieldInfo &field, const FieldType type)
    -> std::vector<ReferenceTarget>
{
    std::vector<ReferenceTarget> targets;
    for (const Actor &actor : scene.actors)
    {
        if (type != FieldType::part_ref && can_refer_to(scene, field, type, actor.guid))
        {
            targets.push_back({.guid = actor.guid, .name = actor.name});
        }
        if (type == FieldType::actor_ref)
        {
            continue;
        }
        for (const Part &part : actor.parts)
        {
            if (can_refer_to(scene, field, type, part.guid))
            {
                targets.push_back({.guid = part.guid, .name = std::format("{} / {}", actor.name, part.name)});
            }
        }
    }
    return targets;
}

auto field_label(const std::string_view name) -> std::string
{
    std::string label{name};
    std::ranges::replace(label, '_', ' ');
    if (!label.empty() && label.front() >= 'a' && label.front() <= 'z')
    {
        label.front() = static_cast<char>(label.front() - 'a' + 'A');
    }
    return label;
}

}
