// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanInterface.h"

#include "Core/Log.h"
#include "Graphics/GraphicsPlatformInterface.h"
#include "VulkanContent.h"
#include "VulkanCore.h"

namespace primal::graphics::vulkan
{
namespace
{

// The Vulkan backend has no materials and no render items yet: they come with the later issues. The entries
// cannot be null: the scene releases its render items when the renderer shuts down.
auto content_not_available(const char *const what) -> void
{
    log::error(log::Category::vulkan, "The Vulkan backend has no {} yet.", what);
}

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

auto add_material(MaterialInitInfo) -> id::id_type
{
    content_not_available("materials");
    return id::invalid_id;
}

auto remove_material(id::id_type) -> void
{
    content_not_available("materials");
}

auto add_render_item(id::id_type, id::id_type, u32, const id::id_type *const) -> id::id_type
{
    content_not_available("render items");
    return id::invalid_id;
}

auto remove_render_item(id::id_type) -> void
{
    content_not_available("render items");
}

}

auto get_platform_interface(PlatformInterface &pi) -> void
{
    pi.initialize = core::initialize;
    pi.shutdown = core::shutdown;
    pi.reload_shaders = nullptr;
    pi.set_option = core::set_option;
    pi.get_option = core::get_option;

    pi.surface.create = core::create_surface;
    pi.surface.remove = core::remove_surface;
    pi.surface.resize = core::resize_surface;
    pi.surface.width = core::surface_width;
    pi.surface.height = core::surface_height;
    pi.surface.render = core::render_surface;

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
