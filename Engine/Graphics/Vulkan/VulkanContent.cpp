// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanContent.h"

#include "Content/ContentToEngine.h"
#include "Graphics/Vulkan/VulkanCore.h"
#include "Graphics/Vulkan/VulkanMemoryAllocator.h"
#include "Graphics/Vulkan/VulkanUpload.h"
#include "Utilities/FreeList.h"
#include "Utilities/IOStream.h"
#include "Utilities/Vector.h"
#include "VulkanGPass.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <numeric>
#include <shared_mutex>
#include <unordered_map>

namespace primal::graphics::vulkan::content
{
namespace
{

// The mesh data is packed at 4-byte boundaries: the asset packs every part that way.
constexpr u32 asset_alignment{4};

// The size rounded up to a multiple of the alignment. The engine's align helper needs a power of two, and the
// block size of the 12-byte formats is not one.
auto align_up_to(const u32 size, const u32 alignment) -> u32
{
    assert(alignment);
    return ((size + alignment - 1) / alignment) * alignment;
}

}

//// MESHES //////////////////////////////////////////////////////////////////////////////////////
namespace submesh
{
namespace
{

// A submesh's part: where it is in the blob, and where it goes in the buffer.
struct Part
{
    u32 source_offset{0};
    u32 destination_offset{0};
    u32 size{0};
};

// A submesh's info, as the blob has it.
struct SubmeshInfo
{
    u32 elements_size{0};
    u32 vertex_count{0};
    u32 index_count{0};
    u32 elements_type{0};
    u32 primitive_topology{0};
};

utl::free_list<VulkanBuffer> mesh_buffers{};
utl::free_list<View> submesh_views{};
std::shared_mutex mesh_mutex{};

auto vulkan_primitive_topology(const PrimitiveTopology::Type topology) -> VkPrimitiveTopology
{
    switch (topology)
    {
        case PrimitiveTopology::point_list: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
        case PrimitiveTopology::line_list: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
        case PrimitiveTopology::line_strip: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
        case PrimitiveTopology::triangle_list: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        case PrimitiveTopology::triangle_strip: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        default: break;
    }
    log::error(log::Category::vulkan, "The mesh's primitive topology {} is not known.", static_cast<u32>(topology));
    return VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
}

}

auto add(const u8 *const data, id::id_type *const ids, const u32 count) -> void
{
    assert(data && ids && count);

    // The ids are written even when the mesh cannot be made: the caller keeps them and removes them later.
    for (u32 i{0}; i < count; ++i)
    {
        ids[i] = id::invalid_id;
    }

    utl::BlobStreamReader blob{data};
    const u32 mesh_data_size{blob.read<u32>()};
    const u8 *const mesh_data{blob.position()};
    blob.skip(mesh_data_size);

    // The submesh infos come after the mesh data.
    utl::vector<SubmeshInfo> infos;
    infos.resize(count);
    for (u32 i{0}; i < count; ++i)
    {
        infos[i].elements_size = blob.read<u32>();
        infos[i].vertex_count = blob.read<u32>();
        infos[i].index_count = blob.read<u32>();
        infos[i].elements_type = blob.read<u32>();
        infos[i].primitive_topology = blob.read<u32>();
    }

    // The parts of every submesh: where they are in the blob, and where they go in the buffer. The blob packs
    // them at 4-byte boundaries, but a Vulkan storage buffer's descriptor offset must be a multiple of the
    // device's alignment, so they are repacked while they are uploaded.
    const u32 alignment{core::storage_buffer_offset_alignment()};
    utl::vector<Part> parts;
    parts.reserve(static_cast<u64>(count) * 3);
    u32 source_offset{0};
    u32 destination_offset{0};
    for (const SubmeshInfo &info : infos)
    {
        const u32 index_size{static_cast<u32>((info.vertex_count < (1 << 16)) ? sizeof(u16) : sizeof(u32))};
        const u32 sizes[]{
            static_cast<u32>(sizeof(math::v3) * info.vertex_count),
            info.elements_size * info.vertex_count,
            index_size * info.index_count};
        for (const u32 size : sizes)
        {
            Part part{};
            part.source_offset = source_offset;
            part.destination_offset = destination_offset;
            part.size = size;
            parts.push_back(part);

            source_offset += static_cast<u32>(math::align_size_up(size, asset_alignment));
            destination_offset += static_cast<u32>(math::align_size_up(size, alignment));
        }
    }
    if (source_offset != mesh_data_size)
    {
        log::error(
            log::Category::vulkan,
            "The mesh data is {} bytes, but its parts need {}: the asset packs it differently.",
            mesh_data_size,
            source_offset);
        return;
    }

    // One buffer for the whole mesh: the parts of every submesh are at their aligned offsets inside it. The
    // transfer source bit is there so the mesh can be read back (the tests do that).
    VulkanBufferInitInfo buffer_info{};
    buffer_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                        VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    buffer_info.size = destination_offset;
    buffer_info.alignment = alignment;
    VulkanBuffer buffer{buffer_info, false};
    if (!buffer.buffer())
    {
        log::error(log::Category::vulkan, "The buffer for a mesh of {} bytes could not be made.", destination_offset);
        return;
    }
    vkx::set_name(buffer.buffer(), "Mesh Buffer", buffer.size());

    // The parts are copied into the buffer at their aligned offsets: one copy per part.
    {
        upload::VulkanUploadContext context{destination_offset};
        if (!context.is_valid())
        {
            // The mesh is still registered, so its ids are valid and it can be removed: the data is missing.
            log::error(
                log::Category::vulkan,
                "The upload buffer for a mesh of {} bytes could not be made.",
                destination_offset);
        }
        else
        {
            u8 *const staging{static_cast<u8 *>(context.cpu_address())};
            utl::vector<VkBufferCopy> regions;
            regions.reserve(parts.size());
            for (const Part &part : parts)
            {
                if (!part.size)
                {
                    continue;
                }
                std::memcpy(staging + part.destination_offset, mesh_data + part.source_offset, part.size);

                VkBufferCopy region{};
                region.srcOffset = part.destination_offset;
                region.dstOffset = part.destination_offset;
                // A copy's size is a multiple of 4, so a part that is not (the indices of a triangle) is copied
                // with its padding.
                region.size = math::align_size_up(part.size, 4);
                regions.push_back(region);
            }
            if (!regions.empty())
            {
                ::vkCmdCopyBuffer(
                    context.command_buffer(),
                    context.upload_buffer(),
                    buffer.buffer(),
                    static_cast<u32>(regions.size()),
                    &regions[0]);
            }
            context.end_upload();
        }
    }

    const std::scoped_lock lock{mesh_mutex};
    const id::id_type resource_id{mesh_buffers.add(std::move(buffer))};
    for (u32 i{0}; i < count; ++i)
    {
        const Part &positions{parts[i * 3]};
        const Part &elements{parts[i * 3 + 1]};
        const Part &indices{parts[i * 3 + 2]};

        View view{};
        view.position_buffer = mesh_buffers[resource_id].range(positions.destination_offset, positions.size);
        if (elements.size)
        {
            // A position-only mesh has no element buffer.
            view.element_buffer = mesh_buffers[resource_id].range(elements.destination_offset, elements.size);
        }
        view.index_buffer = {
            .buffer = mesh_buffers[resource_id].buffer(),
            .offset = indices.destination_offset,
            .size_in_bytes = indices.size,
            .index_type = (infos[i].vertex_count < (1 << 16)) ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32};
        view.primitive_topology =
            vulkan_primitive_topology(static_cast<PrimitiveTopology::Type>(infos[i].primitive_topology));
        view.elements_type = infos[i].elements_type;
        view.resource_index = resource_id;

        ids[i] = submesh_views.add(view);
    }
}

auto remove(const id::id_type *const ids, const u32 count) -> void
{
    assert(ids && count);

    const std::scoped_lock lock{mesh_mutex};
    if (!submesh_views.contains(ids[0]))
    {
        return;
    }
    const id::id_type resource_id{submesh_views[ids[0]].resource_index};
    assert(resource_id != u32_invalid_id);

    for (u32 i{0}; i < count; ++i)
    {
        if (submesh_views.contains(ids[i]))
        {
            submesh_views.remove(ids[i]);
        }
    }

    // The buffer goes with the deferred release: a frame that is still running reads it.
    mesh_buffers.remove(resource_id);
}

auto get_views(const id::id_type *const gpu_ids, const u32 id_count, const ViewsCache &cache) -> void
{
    assert(gpu_ids && id_count);
    assert(
        cache.position_buffers && cache.element_buffers && cache.index_buffers && cache.primitive_topologies &&
        cache.elements_types);

    const std::shared_lock lock{mesh_mutex};
    for (u32 i{0}; i < id_count; ++i)
    {
        if (!submesh_views.contains(gpu_ids[i]))
        {
            // The mesh was not made: the draw has nothing to read.
            cache.position_buffers[i] = {};
            cache.element_buffers[i] = {};
            cache.index_buffers[i] = {};
            cache.primitive_topologies[i] = VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
            cache.elements_types[i] = 0;
            continue;
        }
        const View &view{submesh_views[gpu_ids[i]]};
        cache.position_buffers[i] = view.position_buffer;
        cache.element_buffers[i] = view.element_buffer;
        cache.index_buffers[i] = view.index_buffer;
        cache.primitive_topologies[i] = view.primitive_topology;
        cache.elements_types[i] = view.elements_type;
    }
}

}

//// TEXTURES /////////////////////////////////////////////////////////////////////////////////////
namespace texture
{
namespace
{

// A texture and the heap slot it took: the slot index is the descriptor index the shaders use.
struct TextureEntry
{
    VulkanTexture texture;
    u32 descriptor_index{u32_invalid_id};
};

utl::free_list<TextureEntry> textures{};
std::mutex texture_mutex{};

}

auto add(const u8 *const data) -> id::id_type
{
    assert(data);

    utl::BlobStreamReader blob{data};
    const u32 width{blob.read<u32>()};
    const u32 height{blob.read<u32>()};
    u32 array_size{blob.read<u32>()};
    const u32 flags{blob.read<u32>()};
    const u32 mip_levels{blob.read<u32>()};
    const u32 dxgi_format{blob.read<u32>()};

    const bool is_volume{(flags & primal::content::TextureFlags::is_volume_map) != 0};
    const bool is_cube{(flags & primal::content::TextureFlags::is_cube_map) != 0};

    // The content tools write DXGI formats.
    const vkx::FormatInfo format{vkx::dxgi_format_info(dxgi_format)};
    if (!format.is_valid())
    {
        log::error(
            log::Category::vulkan, "The texture's DXGI format {} is not in the Vulkan format table.", dxgi_format);
        return id::invalid_id;
    }

    // The device has to be able to sample the format and to copy into it.
    VkFormatProperties format_properties{};
    ::vkGetPhysicalDeviceFormatProperties(core::physical_device(), format.format, &format_properties);
    const VkFormatFeatureFlags features{format_properties.optimalTilingFeatures};
    if (!(features & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) || !(features & VK_FORMAT_FEATURE_TRANSFER_DST_BIT))
    {
        log::error(
            log::Category::vulkan,
            "The texture's DXGI format {} (VkFormat {}) cannot be sampled on this device.",
            dxgi_format,
            static_cast<u32>(format.format));
        return id::invalid_id;
    }
    if (!(features & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
    {
        // A warning, not a refusal: the float formats (R32_SFLOAT, R16_SFLOAT) are not filterable on many
        // desktop drivers, and the D3D12 backend takes them too. The linear and the anisotropic samplers return
        // undefined values for them.
        log::warning(
            log::Category::vulkan,
            "The texture's DXGI format {} (VkFormat {}) cannot be filtered linearly on this device: the linear and "
            "the anisotropic samplers return undefined values for it.",
            dxgi_format,
            static_cast<u32>(format.format));
    }

    if (!width || !height || !mip_levels || mip_levels > VulkanTexture::max_mips)
    {
        log::error(
            log::Category::vulkan, "The texture's size ({}x{}, {} mips) is not usable.", width, height, mip_levels);
        return id::invalid_id;
    }

    // A volume map's array size is its depth.
    u32 depth{1};
    if (is_volume)
    {
        depth = array_size;
        array_size = 1;
    }
    if (is_cube && (array_size % 6))
    {
        log::error(log::Category::vulkan, "The cube map has {} layers, which is not a multiple of 6.", array_size);
        return id::invalid_id;
    }

    // The depth of every mip of a volume map.
    utl::vector<u32> depth_per_mip;
    depth_per_mip.resize(mip_levels);
    {
        u32 mip_depth{depth};
        for (u32 mip{0}; mip < mip_levels; ++mip)
        {
            depth_per_mip[mip] = mip_depth;
            mip_depth = std::max(mip_depth >> 1, 1u);
        }
    }

    // The blob has one record per layer and mip: the row pitch, the slice pitch and the bytes.
    struct ImageRecord
    {
        u32 data_offset{0}; // in the blob
        u32 row_pitch{0};
        u32 slice_pitch{0};
        u32 staging_offset{0};
    };

    // The staging offsets are aligned to the block size (a compressed format's copies need it) and to 4 bytes.
    const u32 staging_alignment{std::lcm(format.block_size, 4u)};
    utl::vector<ImageRecord> records;
    records.reserve(static_cast<u64>(array_size) * mip_levels);
    u32 staging_size{0};
    for (u32 layer{0}; layer < array_size; ++layer)
    {
        for (u32 mip{0}; mip < mip_levels; ++mip)
        {
            ImageRecord record{};
            record.row_pitch = blob.read<u32>();
            record.slice_pitch = blob.read<u32>();
            if (!record.row_pitch || !record.slice_pitch || (record.row_pitch % format.block_size) ||
                (record.slice_pitch % record.row_pitch))
            {
                log::error(
                    log::Category::vulkan,
                    "The texture's row pitch ({}) or slice pitch ({}) does not fit its format.",
                    record.row_pitch,
                    record.slice_pitch);
                return id::invalid_id;
            }
            record.data_offset = static_cast<u32>(blob.offset());
            const u32 size{record.slice_pitch * depth_per_mip[mip]};
            blob.skip(size);

            staging_size = align_up_to(staging_size, staging_alignment);
            record.staging_offset = staging_size;
            staging_size += size;

            records.push_back(record);
        }
    }

    if (!staging_size)
    {
        log::error(log::Category::vulkan, "The texture has no data.");
        return id::invalid_id;
    }

    // The image: the mip chain, the cube map's layers, the volume map's depth.
    VkImageCreateInfo image_info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image_info.imageType = is_volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    image_info.format = format.format;
    image_info.extent = {.width = width, .height = height, .depth = depth};
    image_info.mipLevels = mip_levels;
    image_info.arrayLayers = array_size;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (is_cube)
    {
        image_info.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }

    const VulkanTextureInitInfo texture_info{
        .image_info = &image_info, .srv_view_info = nullptr, .srv_layout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL};
    VulkanTexture texture{texture_info};
    if (!texture.image() || !texture.view() || !texture.srv().is_valid())
    {
        return id::invalid_id;
    }

    // The mips go into the image through the upload path.
    {
        upload::VulkanUploadContext context{staging_size};
        if (!context.is_valid())
        {
            log::error(
                log::Category::vulkan, "The upload buffer for a texture of {} bytes could not be made.", staging_size);
            return id::invalid_id;
        }

        u8 *const staging{static_cast<u8 *>(context.cpu_address())};
        utl::vector<VkBufferImageCopy> regions;
        regions.reserve(records.size());
        for (u32 layer{0}; layer < array_size; ++layer)
        {
            for (u32 mip{0}; mip < mip_levels; ++mip)
            {
                const ImageRecord &record{records[layer * mip_levels + mip]};
                std::memcpy(
                    staging + record.staging_offset,
                    data + record.data_offset,
                    record.slice_pitch * depth_per_mip[mip]);

                VkBufferImageCopy region{};
                region.bufferOffset = record.staging_offset;
                // The rows of the blob are packed: the copy says how long a row is.
                region.bufferRowLength = (record.row_pitch / format.block_size) * format.block_width;
                region.bufferImageHeight = (record.slice_pitch / record.row_pitch) * format.block_height;
                region.imageSubresource = {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = mip, .baseArrayLayer = layer, .layerCount = 1};
                region.imageOffset = {.x = 0, .y = 0, .z = 0};
                region.imageExtent = {
                    .width = std::max(width >> mip, 1u),
                    .height = std::max(height >> mip, 1u),
                    .depth = depth_per_mip[mip]};
                regions.push_back(region);
            }
        }

        // The image starts undefined: it goes to the transfer layout for the copies, and back to the layout the
        // descriptor says.
        vkx::transition_image(
            context.command_buffer(),
            texture.image(),
            VK_IMAGE_ASPECT_COLOR_BIT,
            vkx::resource_states.undefined,
            vkx::resource_states.copy_dest);
        ::vkCmdCopyBufferToImage(
            context.command_buffer(),
            context.upload_buffer(),
            texture.image(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            static_cast<u32>(regions.size()),
            &regions[0]);
        vkx::transition_image(
            context.command_buffer(),
            texture.image(),
            VK_IMAGE_ASPECT_COLOR_BIT,
            vkx::resource_states.copy_dest,
            vkx::resource_states.all_shader_resource);
        context.end_upload();
    }

    const std::scoped_lock lock{texture_mutex};
    TextureEntry entry{};
    entry.texture = std::move(texture);
    entry.descriptor_index = entry.texture.srv().index;
    return textures.add(std::move(entry));
}

auto remove(const id::id_type id) -> void
{
    const std::scoped_lock lock{texture_mutex};
    if (textures.contains(id))
    {
        textures.remove(id);
    }
}

auto get_descriptor_indices(const id::id_type *const texture_ids, const u32 id_count, u32 *const indices) -> void
{
    assert(texture_ids && id_count && indices);

    const std::scoped_lock lock{texture_mutex};
    for (u32 i{0}; i < id_count; ++i)
    {
        assert(id::is_valid(texture_ids[i]));
        indices[i] = textures.contains(texture_ids[i]) ? textures[texture_ids[i]].descriptor_index : u32_invalid_id;
    }
}

}

//// MATERIALS ///////////////////////////////////////////////////////////////////////////////////
namespace material
{
namespace
{

// The two pipelines a material's render items draw with: the gpass one and the depth-only one.
struct PipelinePair
{
    VkPipeline gpass{VK_NULL_HANDLE};
    VkPipeline depth{VK_NULL_HANDLE};
};

// A material: the D3D12 material stream's fields (D7) and the shader modules made from the pack's SPIR-V.
struct Material
{
    MaterialType::Type type{MaterialType::opaque};
    ShaderFlags::Flags flags{ShaderFlags::none};
    MaterialSurface surface{};
    u32 texture_count{0};
    utl::vector<id::id_type> texture_ids;
    utl::vector<u32> descriptor_indices;
    // The shader group ids and the modules made from them. The vertex module's variant depends on the mesh's
    // vertex format, so it is made when a render item asks for it.
    std::array<id::id_type, ShaderType::count> shader_ids{
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id,
        id::invalid_id};
    std::array<u64, ShaderType::count> shader_serials{};
    std::array<VkShaderModule, ShaderType::count> modules{};
    std::unordered_map<u32, VkShaderModule> vertex_modules;
    // The pipelines made from the shader groups, per vertex format and topology.
    std::unordered_map<u64, PipelinePair> pipelines;
};

utl::free_list<Material> materials{};
std::shared_mutex material_mutex{};

// The SPIR-V module of a shader group. Null when the group has no such variant.
auto make_shader_module(
    const id::id_type group_id,
    const u64 serial,
    const ShaderType::Type stage,
    const u32 elements_type) -> VkShaderModule
{
    const u32 key{primal::content::shader_variant_key(stage, elements_type)};
    const primal::content::compiled_shader_ptr shader{primal::content::find_shader(group_id, serial, key)};
    if (!shader)
    {
        return VK_NULL_HANDLE;
    }

    const vkx::ShaderBytecode bytecode{
        .code = reinterpret_cast<const u32 *>(shader->byte_code()),
        .size = shader->byte_code_size(),
        .entry_point = vkx::spirv_entry_point};
    return vkx::create_shader_module(core::device(), bytecode);
}

// The modules go with the deferred release: a frame that is still running reads them.
auto destroy_modules(Material &material) -> void
{
    for (VkShaderModule &module : material.modules)
    {
        if (module != VK_NULL_HANDLE)
        {
            core::deferred_release(module);
            module = VK_NULL_HANDLE;
        }
    }
    for (auto &[elements_type, module] : material.vertex_modules)
    {
        core::deferred_release(module);
    }
    material.vertex_modules.clear();

    for (auto &[key, pipelines] : material.pipelines)
    {
        core::deferred_release(pipelines.gpass);
        core::deferred_release(pipelines.depth);
    }
    material.pipelines.clear();
}

// The SPIR-V of a shader group variant, as the pipeline creation wants it.
auto to_bytecode(const primal::content::compiled_shader_ptr shader) -> vkx::ShaderBytecode
{
    assert(shader);
    return {
        .code = reinterpret_cast<const u32 *>(shader->byte_code()),
        .size = shader->byte_code_size(),
        .entry_point = vkx::spirv_entry_point};
}

// The gpass pipeline of a material: the vertex shader of the mesh's vertex format and the material's pixel shader.
// The depth-only pipeline: the position-only vertex shader (the variant with the key 0) and no pixel shader.
auto create_pipeline(
    const Material &material,
    const u32 elements_type,
    const VkPrimitiveTopology topology,
    const bool is_depth) -> VkPipeline
{
    const vkx::RootSignature *const signature{vkx::root_signature(material.type, material.flags)};
    if (!signature)
    {
        return VK_NULL_HANDLE;
    }

    // The depth prepass draws the position-only vertex variant (the key 0).
    const u32 vertex_elements{is_depth ? 0 : elements_type};
    const primal::content::compiled_shader_ptr vs{primal::content::find_shader(
        material.shader_ids[ShaderType::vertex],
        material.shader_serials[ShaderType::vertex],
        primal::content::shader_variant_key(ShaderType::vertex, vertex_elements))};
    if (!vs)
    {
        return VK_NULL_HANDLE;
    }

    primal::content::compiled_shader_ptr ps{nullptr};
    if (!is_depth && (material.flags & (1u << ShaderType::pixel)))
    {
        ps = primal::content::find_shader(
            material.shader_ids[ShaderType::pixel],
            material.shader_serials[ShaderType::pixel],
            primal::content::shader_variant_key(ShaderType::pixel, elements_type));
        if (!ps)
        {
            return VK_NULL_HANDLE;
        }
    }

    vkx::GraphicsPipelineDesc desc{};
    desc.layout = signature->layout;
    desc.topology = topology;
    desc.rasterizer = vkx::rasterizer_state.backface_cull;
    desc.blend = vkx::blend_state.disabled;
    desc.depth_format = gpass::depth_buffer_format;
    desc.vs = to_bytecode(vs);
    if (ps)
    {
        desc.ps = to_bytecode(ps);
    }

    if (is_depth)
    {
        // The depth prepass has no color attachment (dynamic rendering): the depth state writes.
        desc.depth_stencil = vkx::depth_state.reversed;
    }
    else
    {
        desc.render_target_formats[0] = gpass::main_buffer_format;
        desc.render_target_count = 1;
        desc.depth_stencil = vkx::depth_state.reversed_readonly;
    }

    return vkx::create_graphics_pipeline(desc, is_depth ? "Depth-only Pipeline" : "GPass Pipeline");
}

}

auto add(const MaterialInitInfo &info) -> id::id_type
{
    Material material{};
    material.type = info.type;
    material.surface = info.surface;
    material.texture_count = info.texture_count;

    // The shader flags: the stages the material has.
    for (u32 i{0}; i < ShaderType::count; ++i)
    {
        if (id::is_valid(info.shader_ids[i]))
        {
            material.flags = static_cast<ShaderFlags::Flags>(material.flags | (1u << i));
            material.shader_ids[i] = info.shader_ids[i];
            material.shader_serials[i] = primal::content::shader_group_serial(info.shader_ids[i]);
        }
    }
    if (!material.flags)
    {
        log::error(log::Category::vulkan, "The material has no shaders.");
        return id::invalid_id;
    }

    // The pipeline layout: the set-0 layout of the material type and the heap's set 1.
    if (!vkx::root_signature(info.type, material.flags))
    {
        log::error(log::Category::vulkan, "The material's pipeline layout could not be made.");
        return id::invalid_id;
    }

    // The modules of the stages whose variant does not depend on the mesh's vertex format. The vertex stage is
    // left out: its variant is the vertex format.
    for (u32 i{0}; i < ShaderType::count; ++i)
    {
        if (material.shader_ids[i] == id::invalid_id || i == ShaderType::vertex)
        {
            continue;
        }
        material.modules[i] =
            make_shader_module(material.shader_ids[i], material.shader_serials[i], static_cast<ShaderType::Type>(i), 0);
        if (material.modules[i] == VK_NULL_HANDLE)
        {
            log::error(log::Category::vulkan, "The material's shader {} is missing from its group.", i);
            destroy_modules(material);
            return id::invalid_id;
        }
    }

    // The textures and their descriptor indices: the index is the texture's slot in the bindless heap.
    if (info.texture_count)
    {
        material.texture_ids.resize(info.texture_count);
        material.descriptor_indices.resize(info.texture_count);
        for (u32 i{0}; i < info.texture_count; ++i)
        {
            material.texture_ids[i] = info.texture_ids[i];
        }
        texture::get_descriptor_indices(&material.texture_ids[0], info.texture_count, &material.descriptor_indices[0]);
    }

    const std::scoped_lock lock{material_mutex};
    return materials.add(std::move(material));
}

auto remove(const id::id_type id) -> void
{
    const std::scoped_lock lock{material_mutex};
    if (!materials.contains(id))
    {
        return;
    }
    destroy_modules(materials[id]);
    materials.remove(id);
}

auto get_materials(
    const id::id_type *const material_ids,
    const u32 material_count,
    const MaterialsCache &cache,
    u32 &descriptor_index_count) -> void
{
    assert(material_ids && material_count);
    assert(
        cache.root_signatures && cache.material_types && cache.descriptor_indices && cache.texture_count &&
        cache.material_surfaces);

    const std::shared_lock lock{material_mutex};
    u32 total_index_count{0};
    for (u32 i{0}; i < material_count; ++i)
    {
        const Material &material{materials[material_ids[i]]};
        cache.root_signatures[i] = vkx::root_signature(material.type, material.flags);
        cache.material_types[i] = material.type;
        cache.descriptor_indices[i] = material.descriptor_indices.data();
        cache.texture_count[i] = material.texture_count;
        cache.material_surfaces[i] = &material.surface;
        total_index_count += material.texture_count;
    }
    descriptor_index_count = total_index_count;
}

auto vertex_module(const id::id_type material_id, const u32 elements_type) -> VkShaderModule
{
    const std::scoped_lock lock{material_mutex};
    if (!materials.contains(material_id))
    {
        return VK_NULL_HANDLE;
    }
    Material &material{materials[material_id]};

    const auto found{material.vertex_modules.find(elements_type)};
    if (found != material.vertex_modules.end())
    {
        return found->second;
    }

    if (material.shader_ids[ShaderType::vertex] == id::invalid_id)
    {
        return VK_NULL_HANDLE;
    }
    const VkShaderModule module{make_shader_module(
        material.shader_ids[ShaderType::vertex],
        material.shader_serials[ShaderType::vertex],
        ShaderType::vertex,
        elements_type)};
    if (module == VK_NULL_HANDLE)
    {
        return VK_NULL_HANDLE;
    }
    material.vertex_modules.emplace(elements_type, module);
    return module;
}

auto pipeline_pair(Material &material, const u32 elements_type, const VkPrimitiveTopology topology) -> PipelinePair
{
    const u64 key{static_cast<u64>(elements_type) | (static_cast<u64>(topology) << 32)};
    const auto found{material.pipelines.find(key)};
    if (found != material.pipelines.end())
    {
        return found->second;
    }

    PipelinePair pair{
        .gpass = create_pipeline(material, elements_type, topology, false),
        .depth = create_pipeline(material, elements_type, topology, true)};
    if (pair.gpass == VK_NULL_HANDLE || pair.depth == VK_NULL_HANDLE)
    {
        core::deferred_release(pair.gpass);
        core::deferred_release(pair.depth);
        return {};
    }

    material.pipelines.emplace(key, pair);
    return pair;
}

auto gpass_pipeline(const id::id_type material_id, const u32 elements_type, const VkPrimitiveTopology topology)
    -> VkPipeline
{
    const std::scoped_lock lock{material_mutex};
    if (!materials.contains(material_id))
    {
        return VK_NULL_HANDLE;
    }
    return pipeline_pair(materials[material_id], elements_type, topology).gpass;
}

auto depth_pipeline(const id::id_type material_id, const u32 elements_type, const VkPrimitiveTopology topology)
    -> VkPipeline
{
    const std::scoped_lock lock{material_mutex};
    if (!materials.contains(material_id))
    {
        return VK_NULL_HANDLE;
    }
    return pipeline_pair(materials[material_id], elements_type, topology).depth;
}

}

//// RENDER ITEMS ////////////////////////////////////////////////////////////////////////////////
namespace render_item
{
namespace
{

// A render item: the entity, the submesh, the material and the pipelines it draws with.
struct Item
{
    id::id_type entity_id{id::invalid_id};
    id::id_type submesh_gpu_id{id::invalid_id};
    id::id_type material_id{id::invalid_id};
    VkPipeline gpass_pipeline{VK_NULL_HANDLE};
    VkPipeline depth_pipeline{VK_NULL_HANDLE};
    u32 elements_type{0};
    VkPrimitiveTopology primitive_topology{VK_PRIMITIVE_TOPOLOGY_MAX_ENUM};
};

utl::free_list<Item> render_items{};
// The id list of an entity: the geometry id, the render item ids and an invalid id at the end.
utl::free_list<utl::vector<id::id_type>> render_item_id_lists{};
std::shared_mutex render_item_mutex{};

// The LOD selection's scratch buffers: per thread, because the surfaces collect their render items in parallel.
thread_local struct
{
    utl::vector<primal::content::LodOffset> lod_offsets;
    utl::vector<id::id_type> geometry_ids;
} frame_cache;

}

auto add(
    const id::id_type entity_id,
    const id::id_type geometry_content_id,
    const u32 material_count,
    const id::id_type *const material_ids) -> id::id_type
{
    assert(id::is_valid(entity_id) && id::is_valid(geometry_content_id));
    assert(material_count && material_ids);

    // The submeshes of the geometry.
    utl::vector<id::id_type> gpu_ids(material_count);
    primal::content::get_submesh_gpu_ids(geometry_content_id, material_count, &gpu_ids[0]);

    // The views: the topology and the vertex format come with them.
    utl::vector<vkx::BufferRange> position_buffers(material_count);
    utl::vector<vkx::BufferRange> element_buffers(material_count);
    utl::vector<submesh::IndexBufferView> index_buffers(material_count);
    utl::vector<VkPrimitiveTopology> primitive_topologies(material_count);
    utl::vector<u32> elements_types(material_count);
    const submesh::ViewsCache views_cache{
        .position_buffers = &position_buffers[0],
        .element_buffers = &element_buffers[0],
        .index_buffers = &index_buffers[0],
        .primitive_topologies = &primitive_topologies[0],
        .elements_types = &elements_types[0]};
    submesh::get_views(&gpu_ids[0], material_count, views_cache);

    // One render item per submesh and material.
    utl::vector<Item> items(material_count);
    for (u32 i{0}; i < material_count; ++i)
    {
        Item &item{items[i]};
        item.entity_id = entity_id;
        item.submesh_gpu_id = gpu_ids[i];
        item.material_id = material_ids[i];
        item.elements_type = elements_types[i];
        item.primitive_topology = primitive_topologies[i];
        item.gpass_pipeline = material::gpass_pipeline(material_ids[i], elements_types[i], item.primitive_topology);
        item.depth_pipeline = material::depth_pipeline(material_ids[i], elements_types[i], item.primitive_topology);
        if (item.gpass_pipeline == VK_NULL_HANDLE || item.depth_pipeline == VK_NULL_HANDLE)
        {
            log::error(log::Category::vulkan, "The material's pipelines could not be made.");
            return id::invalid_id;
        }
    }

    utl::vector<id::id_type> item_ids;
    item_ids.reserve(material_count + 2);
    item_ids.push_back(geometry_content_id);

    const std::scoped_lock lock{render_item_mutex};
    for (u32 i{0}; i < material_count; ++i)
    {
        item_ids.push_back(render_items.add(items[i]));
    }
    item_ids.push_back(id::invalid_id);

    return render_item_id_lists.add(std::move(item_ids));
}

auto remove(const id::id_type id) -> void
{
    const std::scoped_lock lock{render_item_mutex};
    if (!render_item_id_lists.contains(id))
    {
        return;
    }

    const utl::vector<id::id_type> &item_ids{render_item_id_lists[id]};
    for (u32 i{1}; item_ids[i] != id::invalid_id; ++i)
    {
        render_items.remove(item_ids[i]);
    }
    render_item_id_lists.remove(id);
}

auto get_render_item_ids(const FrameInfo &info, utl::vector<id::id_type> &render_item_ids) -> void
{
    assert(info.render_item_ids && info.thresholds && info.render_item_count);
    assert(render_item_ids.empty());

    frame_cache.lod_offsets.clear();
    frame_cache.geometry_ids.clear();
    const u32 count{info.render_item_count};

    const std::shared_lock lock{render_item_mutex};
    for (u32 i{0}; i < count; ++i)
    {
        frame_cache.geometry_ids.push_back(render_item_id_lists[info.render_item_ids[i]][0]);
    }

    primal::content::get_lod_offsets(&frame_cache.geometry_ids[0], info.thresholds, count, frame_cache.lod_offsets);
    assert(frame_cache.lod_offsets.size() == count);

    u32 item_count{0};
    for (u32 i{0}; i < count; ++i)
    {
        item_count += frame_cache.lod_offsets[i].count;
    }
    assert(item_count);

    render_item_ids.resize(item_count);
    u32 item_index{0};
    for (u32 i{0}; i < count; ++i)
    {
        const utl::vector<id::id_type> &item_ids{render_item_id_lists[info.render_item_ids[i]]};
        const primal::content::LodOffset &lod_offset{frame_cache.lod_offsets[i]};
        for (u32 j{0}; j < lod_offset.count; ++j)
        {
            render_item_ids[item_index + j] = item_ids[1 + lod_offset.offset + j];
        }
        item_index += lod_offset.count;
    }
    assert(item_index == item_count);
}

auto get_items(const id::id_type *const render_item_ids, const u32 id_count, const ItemsCache &cache) -> void
{
    assert(render_item_ids && id_count);
    assert(
        cache.entity_ids && cache.submesh_gpu_ids && cache.material_ids && cache.gpass_pipelines &&
        cache.depth_pipelines && cache.elements_types && cache.primitive_topologies);

    const std::shared_lock lock{render_item_mutex};
    for (u32 i{0}; i < id_count; ++i)
    {
        const Item &item{render_items[render_item_ids[i]]};
        cache.entity_ids[i] = item.entity_id;
        cache.submesh_gpu_ids[i] = item.submesh_gpu_id;
        cache.material_ids[i] = item.material_id;
        cache.gpass_pipelines[i] = item.gpass_pipeline;
        cache.depth_pipelines[i] = item.depth_pipeline;
        cache.elements_types[i] = item.elements_type;
        cache.primitive_topologies[i] = item.primitive_topology;
    }
}

}

//// TEST SEAM ///////////////////////////////////////////////////////////////////////////////////
// The unit tests link the engine's shared library, whose Vulkan internals are hidden from them, so the content
// layer exports the few functions the tests need.

auto sample_texture(const id::id_type texture_id, const std::span<const u8> spirv, const math::v2 uv)
    -> std::expected<math::v4, ContentError>
{
    // The texture's slot in the bindless heap.
    u32 descriptor_index{u32_invalid_id};
    {
        const std::scoped_lock lock{texture::texture_mutex};
        if (!texture::textures.contains(texture_id))
        {
            return std::unexpected{ContentError::no_such_texture};
        }
        descriptor_index = texture::textures[texture_id].descriptor_index;
    }
    if (descriptor_index == u32_invalid_id)
    {
        return std::unexpected{ContentError::no_such_texture};
    }

    const VkDevice device{core::device()};
    if (!device || spirv.empty() || (spirv.size() % 4))
    {
        return std::unexpected{ContentError::the_device_refused};
    }

    // The set 0 layout: the texture index (t0), the uv (t1), the result (u0) and the point sampler (s0).
    const VkSampler sampler{core::static_sampler(vkx::StaticSampler::point)};
    VkDescriptorSetLayoutBinding bindings[4]{};
    bindings[0] = {
        .binding = vkx::srv_binding_shift + 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    bindings[1] = {
        .binding = vkx::srv_binding_shift + 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    bindings[2] = {
        .binding = vkx::uav_binding_shift + 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    bindings[3] = {
        .binding = vkx::sampler_binding_shift + 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .pImmutableSamplers = &sampler};

    VkDescriptorSetLayoutCreateInfo set_info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    set_info.bindingCount = 4;
    set_info.pBindings = &bindings[0];
    VkDescriptorSetLayout set_layout{VK_NULL_HANDLE};
    if (!VK_CALL(::vkCreateDescriptorSetLayout(device, &set_info, nullptr, &set_layout)))
    {
        return std::unexpected{ContentError::the_device_refused};
    }

    // The pipeline layout: the set 0 and the heap's set 1.
    const VkDescriptorSetLayout set_layouts[]{set_layout, core::srv_heap().set_layout()};
    VkPipelineLayoutCreateInfo layout_info{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout_info.setLayoutCount = 2;
    layout_info.pSetLayouts = &set_layouts[0];
    VkPipelineLayout layout{VK_NULL_HANDLE};
    if (!VK_CALL(::vkCreatePipelineLayout(device, &layout_info, nullptr, &layout)))
    {
        core::deferred_release(set_layout);
        return std::unexpected{ContentError::the_device_refused};
    }

    // The pipeline from the SPIR-V the caller supplies.
    const vkx::ShaderBytecode bytecode{
        .code = reinterpret_cast<const u32 *>(spirv.data()),
        .size = spirv.size(),
        .entry_point = vkx::spirv_entry_point};
    const VkPipeline pipeline{vkx::create_compute_pipeline(layout, bytecode, "Sample Texture")};
    if (!pipeline)
    {
        core::deferred_release(layout);
        core::deferred_release(set_layout);
        return std::unexpected{ContentError::the_shader_failed};
    }

    // The buffers: the texture index, the uv and the result.
    VulkanBufferInitInfo index_info{};
    index_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    index_info.size = sizeof(u32);
    index_info.alignment = 256;
    const VulkanBuffer index_buffer{index_info, true};
    if (!index_buffer.buffer() || !index_buffer.cpu_address())
    {
        ::vkDestroyPipeline(device, pipeline, nullptr);
        core::deferred_release(layout);
        core::deferred_release(set_layout);
        return std::unexpected{ContentError::the_device_refused};
    }
    *reinterpret_cast<u32 *>(index_buffer.cpu_address()) = descriptor_index;
    memory::flush_buffer(index_buffer.buffer());

    VulkanBufferInitInfo uv_info{};
    uv_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    uv_info.size = sizeof(math::v2);
    uv_info.alignment = 256;
    const VulkanBuffer uv_buffer{uv_info, true};
    if (!uv_buffer.buffer() || !uv_buffer.cpu_address())
    {
        ::vkDestroyPipeline(device, pipeline, nullptr);
        core::deferred_release(layout);
        core::deferred_release(set_layout);
        return std::unexpected{ContentError::the_device_refused};
    }
    std::memcpy(uv_buffer.cpu_address(), &uv, sizeof(uv));
    memory::flush_buffer(uv_buffer.buffer());

    VulkanBufferInitInfo result_info{};
    result_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    result_info.size = sizeof(math::v4);
    result_info.alignment = 256;
    const VulkanBuffer result_buffer{result_info, true};
    if (!result_buffer.buffer() || !result_buffer.cpu_address())
    {
        ::vkDestroyPipeline(device, pipeline, nullptr);
        core::deferred_release(layout);
        core::deferred_release(set_layout);
        return std::unexpected{ContentError::the_device_refused};
    }

    // The dispatch: the heap's set 1 is bound, the set 0 is pushed.
    const vkx::RootSignature signature{.layout = layout, .root_set_layout = set_layout};
    vkx::RootDescriptors descriptors{};
    descriptors.srv(0, index_buffer.range());
    descriptors.srv(1, uv_buffer.range());
    descriptors.uav(0, result_buffer.range());

    math::v4 result{};
    {
        upload::VulkanUploadContext context{sizeof(math::v4)};
        if (!context.is_valid())
        {
            ::vkDestroyPipeline(device, pipeline, nullptr);
            core::deferred_release(layout);
            core::deferred_release(set_layout);
            return std::unexpected{ContentError::the_device_refused};
        }

        const VkDescriptorSet set{core::srv_heap().set()};
        ::vkCmdBindDescriptorSets(
            context.command_buffer(),
            VK_PIPELINE_BIND_POINT_COMPUTE,
            layout,
            vkx::resource_heap_set,
            1,
            &set,
            0,
            nullptr);
        ::vkCmdBindPipeline(context.command_buffer(), VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        descriptors.push(context.command_buffer(), VK_PIPELINE_BIND_POINT_COMPUTE, signature);
        ::vkCmdDispatch(context.command_buffer(), 1, 1, 1);
        context.end_upload();

        memory::invalidate_buffer(result_buffer.buffer());
        std::memcpy(&result, result_buffer.cpu_address(), sizeof(result));
    }

    ::vkDestroyPipeline(device, pipeline, nullptr);
    core::deferred_release(layout);
    core::deferred_release(set_layout);
    return result;
}

auto add_material(const MaterialInitInfo &info) -> id::id_type
{
    return material::add(info);
}

auto material_descriptor_index(const id::id_type material_id, const u32 texture_index)
    -> std::expected<u32, ContentError>
{
    const std::shared_lock lock{material::material_mutex};
    if (!material::materials.contains(material_id))
    {
        return std::unexpected{ContentError::no_such_material};
    }
    const material::Material &material{material::materials[material_id]};
    if (texture_index >= material.descriptor_indices.size())
    {
        return std::unexpected{ContentError::no_such_texture};
    }
    return material.descriptor_indices[texture_index];
}

auto shutdown() -> void
{
    // The meshes and the textures the user did not remove are released here: the device goes with the backend.
    {
        const std::scoped_lock lock{submesh::mesh_mutex};
        submesh::submesh_views.clear();
        submesh::mesh_buffers.clear();
    }
    {
        const std::scoped_lock lock{texture::texture_mutex};
        texture::textures.clear();
    }
    {
        const std::scoped_lock lock{material::material_mutex};
        for (u32 i{0}; i < material::materials.size(); ++i)
        {
            if (material::materials.contains(i))
            {
                material::destroy_modules(material::materials[i]);
            }
        }
        material::materials.clear();
    }
    {
        const std::scoped_lock lock{render_item::render_item_mutex};
        render_item::render_items.clear();
        render_item::render_item_id_lists.clear();
    }
}

//// SELF TEST ////////////////////////////////////////////////////////////////////////////////////
namespace
{

auto append_bytes(utl::vector<u8> &blob, const void *const data, const u32 size) -> void
{
    const u8 *const bytes{static_cast<const u8 *>(data)};
    for (u32 i{0}; i < size; ++i)
    {
        blob.push_back(bytes[i]);
    }
}

auto append_u32(utl::vector<u8> &blob, const u32 value) -> void
{
    append_bytes(blob, &value, sizeof(value));
}

// Reads a texture's first mip back and compares the bytes with the pattern.
auto texture_comes_back(
    const id::id_type texture_id,
    const u8 *const pixels,
    const u32 slice_pitch,
    const u32 width,
    const u32 height) -> bool
{
    const VkImage image{texture::textures[texture_id].texture.image()};
    if (!image)
    {
        log::error(log::Category::vulkan, "The self test's texture has no image.");
        return false;
    }

    VulkanBufferInitInfo read_info{};
    read_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    read_info.size = slice_pitch;
    read_info.alignment = 256;
    const VulkanBuffer read_back{read_info, true};
    if (!read_back.buffer() || !read_back.cpu_address())
    {
        return false;
    }

    {
        upload::VulkanUploadContext context{slice_pitch};
        if (!context.is_valid())
        {
            return false;
        }
        // The image goes to the transfer layout for the copy, and back to the layout the descriptor says.
        vkx::transition_image(
            context.command_buffer(),
            image,
            VK_IMAGE_ASPECT_COLOR_BIT,
            vkx::resource_states.all_shader_resource,
            vkx::resource_states.copy_source);
        const VkBufferImageCopy region{
            .bufferRowLength = width,
            .bufferImageHeight = height,
            .imageSubresource =
                {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1},
            .imageExtent = {.width = width, .height = height, .depth = 1}};
        ::vkCmdCopyImageToBuffer(
            context.command_buffer(), image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, read_back.buffer(), 1, &region);
        vkx::transition_image(
            context.command_buffer(),
            image,
            VK_IMAGE_ASPECT_COLOR_BIT,
            vkx::resource_states.copy_source,
            vkx::resource_states.all_shader_resource);
        context.end_upload();
    }

    memory::invalidate_buffer(read_back.buffer());
    if (std::memcmp(read_back.cpu_address(), pixels, slice_pitch) != 0)
    {
        log::error(log::Category::vulkan, "The self test's texture did not come back unchanged.");
        return false;
    }
    return true;
}

// The float at the index. A float has no unique object representation, so the bytes are not compared.
auto read_f32(const u8 *const bytes, const u32 index) -> f32
{
    f32 value{};
    std::memcpy(&value, bytes + index * sizeof(f32), sizeof(f32));
    return value;
}

auto position_matches(const u8 *const bytes, const math::v3 &position) -> bool
{
    return read_f32(bytes, 0) == position.x && read_f32(bytes, 1) == position.y && read_f32(bytes, 2) == position.z;
}

}

auto content_self_test() -> bool
{
    // The set-0 layout matches the binding contract (Graphics/Shaders/ShaderBindings.h): the two uniform
    // buffers, the seven storage buffers and the three samplers. The pipeline layout has the set 0 and the
    // heap's set 1.
    {
        constexpr ShaderFlags::Flags flags{static_cast<ShaderFlags::Flags>(ShaderFlags::vertex | ShaderFlags::pixel)};
        const auto parameters{vkx::opaque_root_parameters(flags)};
        using params = vkx::OpaqueRootParameter;

        bool matches{true};
        for (u32 i{0}; i < 2; ++i)
        {
            const vkx::RootParameter &parameter{parameters[i]};
            matches = matches && parameter.binding == vkx::cbv_binding_shift + i &&
                      parameter.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        }
        for (u32 i{0}; i < 7; ++i)
        {
            const vkx::RootParameter &parameter{parameters[static_cast<u32>(params::position_buffer) + i]};
            matches = matches && parameter.binding == vkx::srv_binding_shift + i &&
                      parameter.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        }
        for (u32 i{0}; i < 3; ++i)
        {
            const vkx::RootParameter &parameter{parameters[static_cast<u32>(params::count) + i]};
            matches = matches && parameter.binding == vkx::sampler_binding_shift + i &&
                      parameter.type == VK_DESCRIPTOR_TYPE_SAMPLER;
        }
        if (!matches)
        {
            log::error(log::Category::vulkan, "The set-0 layout does not match the binding contract.");
            return false;
        }

        const vkx::RootSignature *const signature{vkx::root_signature(MaterialType::opaque, flags)};
        if (!signature || !signature->is_valid())
        {
            log::error(log::Category::vulkan, "The opaque material's pipeline layout could not be made.");
            return false;
        }
    }

    // The mesh: three vertices with positions and elements, and three indices.
    constexpr u32 vertex_count{3};
    constexpr u32 elements_size{8};
    constexpr u32 index_count{3};

    math::v3 positions[vertex_count]{
        math::v3{.x = 0.f, .y = 0.f, .z = 0.f},
        math::v3{.x = 1.f, .y = 0.f, .z = 0.f},
        math::v3{.x = 0.f, .y = 1.f, .z = 0.f}};
    f32 elements[vertex_count * 2]{0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
    u16 indices[index_count]{0, 1, 2};

    const u32 position_bytes{static_cast<u32>(sizeof(math::v3) * vertex_count)};
    const u32 element_bytes{elements_size * vertex_count};
    const u32 index_bytes{static_cast<u32>(sizeof(u16) * index_count)};
    // The asset packs every part at a multiple of 4 bytes, the last one too.
    const u32 mesh_data_size{position_bytes + element_bytes + static_cast<u32>(math::align_size_up(index_bytes, 4))};

    utl::vector<u8> mesh_blob;
    mesh_blob.reserve(sizeof(u32) + mesh_data_size + 5 * sizeof(u32));
    append_u32(mesh_blob, mesh_data_size);
    append_bytes(mesh_blob, &positions[0], position_bytes);
    append_bytes(mesh_blob, &elements[0], element_bytes);
    append_bytes(mesh_blob, &indices[0], index_bytes);
    for (u32 i{index_bytes}; i < math::align_size_up(index_bytes, 4); ++i)
    {
        mesh_blob.push_back(0);
    }
    append_u32(mesh_blob, elements_size);
    append_u32(mesh_blob, vertex_count);
    append_u32(mesh_blob, index_count);
    append_u32(mesh_blob, 0); // the elements type
    append_u32(mesh_blob, PrimitiveTopology::triangle_list);

    id::id_type gpu_id{id::invalid_id};
    submesh::add(&mesh_blob[0], &gpu_id, 1);
    if (gpu_id == id::invalid_id)
    {
        log::error(log::Category::vulkan, "The self test's mesh was not made.");
        return false;
    }

    // The mesh's parts come back unchanged.
    {
        const submesh::View &view{submesh::submesh_views[gpu_id]};
        if (!view.position_buffer.buffer)
        {
            log::error(log::Category::vulkan, "The self test's mesh has no buffer.");
            return false;
        }

        // The copy takes the whole buffer: the parts are at their aligned offsets inside it.
        const u64 end{std::max(
            {view.position_buffer.offset + view.position_buffer.size,
             view.element_buffer.offset + view.element_buffer.size,
             view.index_buffer.offset + view.index_buffer.size_in_bytes})};
        const u32 copy_size{static_cast<u32>(math::align_size_up(end, 4))};

        VulkanBufferInitInfo read_info{};
        read_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        read_info.size = copy_size;
        read_info.alignment = 256;
        const VulkanBuffer read_back{read_info, true};
        if (!read_back.buffer() || !read_back.cpu_address())
        {
            return false;
        }

        {
            upload::VulkanUploadContext context{copy_size};
            if (!context.is_valid())
            {
                return false;
            }
            const VkBufferCopy region{.srcOffset = 0, .dstOffset = 0, .size = copy_size};
            ::vkCmdCopyBuffer(context.command_buffer(), view.position_buffer.buffer, read_back.buffer(), 1, &region);
            context.end_upload();
        }

        memory::invalidate_buffer(read_back.buffer());
        const u8 *const bytes{read_back.cpu_address()};
        const u8 *const read_positions{bytes + view.position_buffer.offset};
        const u8 *const read_elements{bytes + view.element_buffer.offset};
        bool positions_match{true};
        for (u32 i{0}; i < vertex_count; ++i)
        {
            positions_match = positions_match && position_matches(read_positions + i * sizeof(math::v3), positions[i]);
        }
        bool elements_match{true};
        for (u32 i{0}; i < vertex_count * 2; ++i)
        {
            elements_match = elements_match && read_f32(read_elements, i) == elements[i];
        }
        if (!positions_match || !elements_match ||
            std::memcmp(bytes + view.index_buffer.offset, &indices[0], index_bytes) != 0)
        {
            log::error(log::Category::vulkan, "The self test's mesh did not come back unchanged.");
            return false;
        }
    }

    // The texture: a 4x4 image with a known pattern.
    constexpr u32 texture_width{4};
    constexpr u32 texture_height{4};
    constexpr u32 texture_format{28}; // R8G8B8A8_UNORM
    constexpr u32 row_pitch{texture_width * 4};
    constexpr u32 slice_pitch{row_pitch * texture_height};

    u8 texture_data[slice_pitch]{};
    for (u32 i{0}; i < slice_pitch; ++i)
    {
        texture_data[i] = static_cast<u8>(i);
    }

    utl::vector<u8> texture_blob;
    texture_blob.reserve(6 * sizeof(u32) + slice_pitch);
    append_u32(texture_blob, texture_width);
    append_u32(texture_blob, texture_height);
    append_u32(texture_blob, 1); // the array size
    append_u32(texture_blob, 0); // the flags
    append_u32(texture_blob, 1); // the mip levels
    append_u32(texture_blob, texture_format);
    append_u32(texture_blob, row_pitch);
    append_u32(texture_blob, slice_pitch);
    append_bytes(texture_blob, &texture_data[0], slice_pitch);

    const id::id_type texture_id{texture::add(&texture_blob[0])};
    if (texture_id == id::invalid_id)
    {
        log::error(log::Category::vulkan, "The self test's texture was not made.");
        return false;
    }

    // The texture's bytes come back unchanged, and its heap slot is a real one.
    {
        if (!texture_comes_back(texture_id, &texture_data[0], slice_pitch, texture_width, texture_height))
        {
            return false;
        }
    }

    // A texture with a 12-byte texel block (R32G32B32_FLOAT) and two layers: the second record's staging offset
    // is not a multiple of 16, so the alignment has to be the block size itself. The device has to be able to
    // sample it: the desktop AMD drivers cannot (they have no shaderFloat32).
    {
        VkFormatProperties float_properties{};
        ::vkGetPhysicalDeviceFormatProperties(core::physical_device(), VK_FORMAT_R32G32B32_SFLOAT, &float_properties);
        if (!(float_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))
        {
            log::info(
                log::Category::vulkan,
                "The device cannot sample R32G32B32_SFLOAT: the 12-byte block alignment is not tested.");
        }
        else
        {
            constexpr u32 float_width{3};
            constexpr u32 float_height{3};
            constexpr u32 float_row_pitch{float_width * 12};
            constexpr u32 float_slice_pitch{float_row_pitch * float_height};

            u8 float_data[float_slice_pitch * 2]{};
            for (u32 i{0}; i < float_slice_pitch * 2; ++i)
            {
                float_data[i] = static_cast<u8>(i);
            }

            utl::vector<u8> float_blob;
            float_blob.reserve(6 * sizeof(u32) + 2 * (2 * sizeof(u32) + float_slice_pitch));
            append_u32(float_blob, float_width);
            append_u32(float_blob, float_height);
            append_u32(float_blob, 2); // the layers
            append_u32(float_blob, 0); // the flags
            append_u32(float_blob, 1); // the mip levels
            append_u32(float_blob, 6); // R32G32B32_FLOAT
            for (u32 layer{0}; layer < 2; ++layer)
            {
                append_u32(float_blob, float_row_pitch);
                append_u32(float_blob, float_slice_pitch);
                append_bytes(float_blob, &float_data[layer * float_slice_pitch], float_slice_pitch);
            }

            const id::id_type float_id{texture::add(&float_blob[0])};
            if (float_id == id::invalid_id)
            {
                log::error(log::Category::vulkan, "The self test's float texture was not made.");
                return false;
            }
            if (!texture_comes_back(float_id, &float_data[0], float_slice_pitch, float_width, float_height))
            {
                return false;
            }
            texture::remove(float_id);
        }
    }

    // A position-only mesh: no element buffer, and the topology comes from the blob.
    {
        constexpr u32 position_only_elements_type{7};
        const u32 position_only_size{position_bytes + static_cast<u32>(math::align_size_up(index_bytes, 4))};

        utl::vector<u8> blob;
        blob.reserve(sizeof(u32) + position_only_size + 5 * sizeof(u32));
        append_u32(blob, position_only_size);
        append_bytes(blob, &positions[0], position_bytes);
        append_bytes(blob, &indices[0], index_bytes);
        for (u32 i{index_bytes}; i < math::align_size_up(index_bytes, 4); ++i)
        {
            blob.push_back(0);
        }
        append_u32(blob, 0); // the element size: a position-only mesh has none
        append_u32(blob, vertex_count);
        append_u32(blob, index_count);
        append_u32(blob, position_only_elements_type);
        append_u32(blob, PrimitiveTopology::line_list);

        id::id_type position_only_id{id::invalid_id};
        submesh::add(&blob[0], &position_only_id, 1);
        if (position_only_id == id::invalid_id)
        {
            log::error(log::Category::vulkan, "The self test's position-only mesh was not made.");
            return false;
        }

        const submesh::View &view{submesh::submesh_views[position_only_id]};
        if (view.element_buffer.buffer || view.elements_type != position_only_elements_type ||
            view.primitive_topology != VK_PRIMITIVE_TOPOLOGY_LINE_LIST)
        {
            log::error(log::Category::vulkan, "The self test's position-only mesh is not what it should be.");
            return false;
        }
        submesh::remove(&position_only_id, 1);
    }

    // A cube map (six layers) and a volume map (the depth is the array size).
    {
        utl::vector<u8> cube_blob;
        cube_blob.reserve(6 * sizeof(u32) + 6 * (2 * sizeof(u32) + slice_pitch));
        append_u32(cube_blob, texture_width);
        append_u32(cube_blob, texture_height);
        append_u32(cube_blob, 6); // the layers
        append_u32(cube_blob, primal::content::TextureFlags::is_cube_map);
        append_u32(cube_blob, 1); // the mip levels
        append_u32(cube_blob, texture_format);
        for (u32 layer{0}; layer < 6; ++layer)
        {
            append_u32(cube_blob, row_pitch);
            append_u32(cube_blob, slice_pitch);
            append_bytes(cube_blob, &texture_data[0], slice_pitch);
        }
        const id::id_type cube_id{texture::add(&cube_blob[0])};
        if (cube_id == id::invalid_id)
        {
            log::error(log::Category::vulkan, "The self test's cube map was not made.");
            return false;
        }
        texture::remove(cube_id);

        constexpr u32 volume_depth{4};
        utl::vector<u8> volume_blob;
        volume_blob.reserve(6 * sizeof(u32) + 2 * sizeof(u32) + slice_pitch * volume_depth);
        append_u32(volume_blob, texture_width);
        append_u32(volume_blob, texture_height);
        append_u32(volume_blob, volume_depth);
        append_u32(volume_blob, primal::content::TextureFlags::is_volume_map);
        append_u32(volume_blob, 1); // the mip levels
        append_u32(volume_blob, texture_format);
        append_u32(volume_blob, row_pitch);
        append_u32(volume_blob, slice_pitch);
        for (u32 slice{0}; slice < volume_depth; ++slice)
        {
            append_bytes(volume_blob, &texture_data[0], slice_pitch);
        }
        const id::id_type volume_id{texture::add(&volume_blob[0])};
        if (volume_id == id::invalid_id)
        {
            log::error(log::Category::vulkan, "The self test's volume map was not made.");
            return false;
        }
        texture::remove(volume_id);
    }

    u32 descriptor_index{u32_invalid_id};
    texture::get_descriptor_indices(&texture_id, 1, &descriptor_index);
    if (descriptor_index == u32_invalid_id)
    {
        log::error(log::Category::vulkan, "The self test's texture has no heap slot.");
        return false;
    }

    texture::remove(texture_id);
    submesh::remove(&gpu_id, 1);
    return true;
}

}
