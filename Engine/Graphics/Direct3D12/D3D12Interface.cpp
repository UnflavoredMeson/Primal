// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "D3D12Interface.h"

#include "CommonHeaders.h"
#include "D3D12Content.h"
#include "D3D12Core.h"
#include "D3D12EntityPass.h"
#include "D3D12LightCulling.h"
#include "D3D12PostProcess.h"
#include "D3D12Shaders.h"
#include "D3D12UiPass.h"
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
    const bool ui_pass_rebuilt{ui_pass::recreate_pipelines()};
    const bool entity_pass_rebuilt{entity_pass::recreate_pipelines()};
    const u32 rebuilt_count{content::rebuild_pipelines()};
    if (!light_culling_rebuilt || !post_process_rebuilt || !ui_pass_rebuilt || !entity_pass_rebuilt)
    {
        log::error(log::Category::graphics, "Shader reload succeeded, but one or more pipeline rebuilds failed");
        return false;
    }
    log::info(log::Category::graphics, "Reloaded engine shaders and rebuilt {} material pipelines", rebuilt_count);
    return true;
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
