// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "PartComponents.h"

#include "ClassFields.h"
#include "FieldValues.h"

#include <algorithm>

namespace primal::editor::model
{
namespace
{

auto set_fields(const reflect::TypeInfo &type, const std::vector<Field> &fields, void *const component) -> void
{
    for (const Field &field : fields)
    {
        const auto info{
            std::ranges::find_if(type.fields, [&](const reflect::FieldInfo &f) { return f.name == field.name; })};
        if (info != std::ranges::end(type.fields) && !is_reference(*info) && !is_content_id(type.name, field.name))
        {
            // A value that the field can't hold leaves the default, as when the file is read.
            static_cast<void>(set_field(*info, field.value, component).has_value());
        }
    }
}

}

auto made_part(const Actor &actor, const Part &part) -> const ProbedPart *
{
    if (const ProbedClass *const actor_class{probe_class(actor.class_name)})
    {
        const auto made{std::ranges::find(actor_class->parts, part.name, &ProbedPart::name)};
        if (made != actor_class->parts.end() && made->class_name == part.class_name)
        {
            return &*made;
        }
    }
    const ProbedClass *const part_class{probe_class(part.class_name)};
    return part_class != nullptr && !part_class->parts.empty() ? &part_class->parts.front() : nullptr;
}

auto made_component(const Actor &actor, const Part &part, const std::string_view type) -> const std::vector<Field> *
{
    const ProbedPart *const made{made_part(actor, part)};
    if (made == nullptr)
    {
        return nullptr;
    }
    const auto component{std::ranges::find(made->components, type, &ProbedComponent::type)};
    return component != made->components.end() ? &component->defaults : nullptr;
}

auto read_component(const Actor &actor, const Part &part, const reflect::TypeInfo &type, void *const component) -> bool
{
    const std::vector<Field> *const made{made_component(actor, part, type.name)};
    const auto stored{std::ranges::find(part.components, std::string_view{type.name}, &Component::type)};
    if (made != nullptr)
    {
        set_fields(type, *made, component);
    }
    if (stored != part.components.end())
    {
        set_fields(type, stored->fields, component);
    }
    return made != nullptr || stored != part.components.end();
}

auto asset_of(const Part &part, const std::string_view component, const std::string_view field) -> Guid
{
    const auto found{std::ranges::find(part.components, component, &Component::type)};
    if (found == part.components.end())
    {
        return {};
    }
    const auto asset{std::ranges::find(found->assets, field, &AssetField::name)};
    return asset != found->assets.end() && !asset->assets.empty() ? asset->assets.front() : Guid{};
}

auto mesh_of(const Part &part) -> Guid
{
    return asset_of(part, "render::MeshRenderer", "geometry");
}

auto is_enabled_in_scene(const Scene &scene, const Actor &actor, const Part &part) -> bool
{
    const Actor *owner{&actor};
    const Part *at{&part};
    while (at->is_enabled && owner->is_enabled)
    {
        const Guid parent{at->parent.is_valid() ? at->parent : owner->attached_to};
        if (!parent.is_valid())
        {
            return true;
        }
        if (!at->parent.is_valid())
        {
            owner = owner_of(scene, parent);
        }
        if (owner == nullptr)
        {
            return true;
        }
        const auto found{std::ranges::find(owner->parts, parent, &Part::guid)};
        if (found == owner->parts.end())
        {
            return true;
        }
        at = &*found;
    }
    return false;
}

}
