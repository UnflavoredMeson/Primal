// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12Interface.h"

#include "CommonHeaders.h"
#include "D3D12Camera.h"
#include "D3D12Content.h"
#include "D3D12Core.h"
#include "D3D12Light.h"
#include "D3D12LightCulling.h"
#include "D3D12PostProcess.h"
#include "D3D12Shaders.h"
#include "Graphics/GraphicsPlatformInterface.h"

namespace primal::graphics::d3d12
{

auto reload_shaders() -> bool
{
    if (!shaders::reload())
    {
        return false;
    }

    const bool light_culling_rebuilt{delight::recreate_pipelines()};
    const bool post_process_rebuilt{fx::recreate_pipelines()};
    const u32 rebuilt_count{content::rebuild_pipelines()};
    if (!light_culling_rebuilt || !post_process_rebuilt)
    {
        log::error(log::Category::graphics, "Shader reload succeeded, but one or more pipeline rebuilds failed");
        return false;
    }
    log::info(log::Category::graphics, "Reloaded engine shaders and rebuilt {} material pipelines", rebuilt_count);
    return true;
}

void get_platform_interface(PlatformInterface &pi)
{
    pi.initialize = core::initialize;
    pi.shutdown = core::shutdown;
    pi.reload_shaders = reload_shaders;
    pi.set_option = core::set_option;
    pi.get_option = core::get_option;

    pi.surface.create = core::create_surface;
    pi.surface.remove = core::remove_surface;
    pi.surface.resize = core::resize_surface;
    pi.surface.width = core::surface_width;
    pi.surface.height = core::surface_height;
    pi.surface.render = core::render_surface;

    pi.light.create_light_set = light::create_light_set;
    pi.light.remove_light_set = light::remove_light_set;
    pi.light.create = light::create;
    pi.light.remove = light::remove;
    pi.light.set_parameter = light::set_parameter;
    pi.light.get_parameter = light::get_parameter;

    pi.camera.create = camera::create;
    pi.camera.remove = camera::remove;
    pi.camera.set_parameter = camera::set_parameter;
    pi.camera.get_parameter = camera::get_parameter;

    pi.resources.add_mesh = content::submesh::add;
    pi.resources.remove_mesh = content::submesh::remove;
    pi.resources.add_texture = content::texture::add;
    pi.resources.remove_texture = content::texture::remove;
    pi.resources.add_material = content::material::add;
    pi.resources.remove_material = content::material::remove;
    pi.resources.add_render_item = content::render_item::add;
    pi.resources.remove_render_item = content::render_item::remove;

    pi.platform = GraphicsPlatform::direct3d12;
}

}
