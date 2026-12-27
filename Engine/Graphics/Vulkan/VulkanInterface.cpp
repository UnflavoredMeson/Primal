// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanInterface.h"

#include "Core/Log.h"
#include "Graphics/GraphicsPlatformInterface.h"
#include "VulkanContent.h"
#include "VulkanCore.h"
#include "VulkanEntityPass.h"
#include "VulkanLightCulling.h"
#include "VulkanPostProcess.h"
#include "VulkanShaders.h"
#include "VulkanUiPass.h"

namespace primal::graphics::vulkan
{
namespace
{

auto add_mesh(const u8 *const data, id::id_type *const ids, const u32 count) -> void
{
    content::submesh::add(data, ids, count);
}

auto remove_mesh(const id::id_type *const ids, const u32 count) -> void
{
    content::submesh::remove(ids, count);
}

auto add_texture(const u8 *const data) -> id::id_type
{
    return content::texture::add(data);
}

auto remove_texture(const id::id_type id) -> void
{
    content::texture::remove(id);
}

auto add_material(const MaterialInitInfo info) -> id::id_type
{
    return content::material::add(info);
}

auto remove_material(const id::id_type id) -> void
{
    content::material::remove(id);
}

auto add_render_item(
    const id::id_type entity_id,
    const id::id_type geometry_content_id,
    const u32 material_count,
    const id::id_type *const material_ids) -> id::id_type
{
    return content::render_item::add(entity_id, geometry_content_id, material_count, material_ids);
}

auto remove_render_item(const id::id_type id) -> void
{
    content::render_item::remove(id);
}

auto reload_shaders() -> bool
{
    // The engine shaders (the SPIR-V), and the pipelines made from them.
    if (!shaders::reload())
    {
        return false;
    }
    if (!delight::recreate_pipelines())
    {
        return false;
    }
    if (!post_process::reload())
    {
        return false;
    }
    if (!ui_pass::reload())
    {
        return false;
    }
    return entity_pass::reload();
}

}

auto get_platform_interface(PlatformInterface &pi) -> void
{
    pi.initialize = core::initialize;
    pi.shutdown = core::shutdown;
    pi.reload_shaders = reload_shaders;
    pi.render_frame = core::render_frame;
    pi.set_option = core::set_option;
    pi.get_option = core::get_option;

    pi.surface.create = core::create_surface;
    pi.surface.create_offscreen = core::create_offscreen_surface;
    pi.surface.is_offscreen = core::is_offscreen_surface;
    pi.surface.remove = core::remove_surface;
    pi.surface.resize = core::resize_surface;
    pi.surface.width = core::surface_width;
    pi.surface.height = core::surface_height;
    pi.request_readback = core::request_readback;
    pi.request_pick = core::request_pick;

    pi.resources.add_mesh = add_mesh;
    pi.resources.remove_mesh = remove_mesh;
    pi.resources.add_texture = add_texture;
    pi.resources.remove_texture = remove_texture;
    pi.resources.add_material = add_material;
    pi.resources.remove_material = remove_material;
    pi.resources.add_render_item = add_render_item;
    pi.resources.remove_render_item = remove_render_item;

    pi.platform = GraphicsPlatform::vulkan;
}

}
