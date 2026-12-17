// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "VulkanResources.h"

#include "VulkanCore.h"
#include "VulkanMemoryAllocator.h"
#include "VulkanUpload.h"

#include <array>

namespace primal::graphics::vulkan
{
//// DESCRIPTOR HEAP //////////////////////////////////////////////////////////////////////////////
namespace
{

// The descriptor types a resource heap slot can hold (everything DXC can make of ResourceDescriptorHeap[]
// in the current shaders: textures, RW textures, ConstantBuffer<T>, (RW)StructuredBuffer<T>).
constexpr VkDescriptorType heap_descriptor_types[]{
    VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
    VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
};

}

auto DescriptorHeap::initialize(u32 capacity) -> bool
{
    const std::scoped_lock lock{_mutex};
    assert(capacity);
    assert(!_pool && !_size);

    const VkDevice device{core::device()};
    assert(device);

    const VkMutableDescriptorTypeListEXT type_list{
        .descriptorTypeCount = static_cast<u32>(std::size(heap_descriptor_types)),
        .pDescriptorTypes = &heap_descriptor_types[0]};
    VkMutableDescriptorTypeCreateInfoEXT mutable_info{
        .sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT};
    mutable_info.mutableDescriptorTypeListCount = 1;
    mutable_info.pMutableDescriptorTypeLists = &type_list;

    // Set layout: ResourceDescriptorHeap[capacity] (Graphics/Shaders/ShaderBindings.h).
    VkDescriptorSetLayoutBinding binding{};
    binding.binding = shader_bindings::resource_heap_binding;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_EXT;
    binding.descriptorCount = capacity;
    binding.stageFlags = VK_SHADER_STAGE_ALL;

    // Like a D3D12 descriptor heap: slots may be unwritten (partially bound) and can be written while
    // command buffers using the set are recorded or pending (update after bind / unused while pending).
    constexpr VkDescriptorBindingFlags binding_flags{
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
        VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT};
    VkDescriptorSetLayoutBindingFlagsCreateInfo flags_info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
    flags_info.pNext = &mutable_info;
    flags_info.bindingCount = 1;
    flags_info.pBindingFlags = &binding_flags;

    VkDescriptorSetLayoutCreateInfo layout_info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout_info.pNext = &flags_info;
    layout_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    layout_info.bindingCount = 1;
    layout_info.pBindings = &binding;

    VkDescriptorSetLayoutSupport support{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT};
    ::vkGetDescriptorSetLayoutSupport(device, &layout_info, &support);
    if (!support.supported)
    {
        log::error(log::Category::vulkan, "A resource heap with {} mutable descriptors isn't supported.", capacity);
        return false;
    }

    if (!VK_CALL(::vkCreateDescriptorSetLayout(device, &layout_info, nullptr, &_set_layout)))
    {
        return false;
    }
    vkx::set_name(_set_layout, "Resource Heap Layout");

    const VkDescriptorPoolSize pool_size{.type = VK_DESCRIPTOR_TYPE_MUTABLE_EXT, .descriptorCount = capacity};
    VkDescriptorPoolCreateInfo pool_info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool_info.pNext = &mutable_info; // the pool's mutable descriptors can hold the same types
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    pool_info.maxSets = 1;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    if (!VK_CALL(::vkCreateDescriptorPool(device, &pool_info, nullptr, &_pool)))
    {
        // The layout goes with it.
        ::vkDestroyDescriptorSetLayout(device, _set_layout, nullptr);
        _set_layout = VK_NULL_HANDLE;
        return false;
    }
    vkx::set_name(_pool, "Resource Heap Pool");

    VkDescriptorSetAllocateInfo set_info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    set_info.descriptorPool = _pool;
    set_info.descriptorSetCount = 1;
    set_info.pSetLayouts = &_set_layout;
    if (!VK_CALL(::vkAllocateDescriptorSets(device, &set_info, &_set)))
    {
        // The pool goes with it, and the pool frees the set.
        ::vkDestroyDescriptorPool(device, _pool, nullptr);
        ::vkDestroyDescriptorSetLayout(device, _set_layout, nullptr);
        _pool = VK_NULL_HANDLE;
        _set_layout = VK_NULL_HANDLE;
        return false;
    }
    vkx::set_name(_set, "Resource Heap");

    _free_handles = std::make_unique<u32[]>(capacity);
    _allocated_slots = std::make_unique<u8[]>(capacity);
    _capacity = capacity;
    _size = 0;

    for (u32 i{0}; i < capacity; ++i)
    {
        _free_handles[i] = i;
    }
    std::memset(_allocated_slots.get(), 0, capacity);
    DEBUG_OP(for (u32 i{0}; i < frame_buffer_count; ++i) { assert(_deferred_free_indices[i].empty()); });

    return true;
}

auto DescriptorHeap::release() -> void
{
    assert(!_size);
    // The set is freed with its pool.
    core::deferred_release(_pool);
    core::deferred_release(_set_layout);
    _pool = VK_NULL_HANDLE;
    _set_layout = VK_NULL_HANDLE;
    _set = VK_NULL_HANDLE;
    _capacity = 0;
    _size = 0;
    _free_handles.reset();
    _allocated_slots.reset();
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        _deferred_free_indices[i].clear();
    }
}

auto DescriptorHeap::process_deferred_free(u32 frame_idx) -> void
{
    const std::scoped_lock lock{_mutex};
    assert(frame_idx < frame_buffer_count);

    utl::vector<u32> &indices{_deferred_free_indices[frame_idx]};
    if (!indices.empty())
    {
        for (const auto index : indices)
        {
            if (!_allocated_slots[index])
            {
                assert(false && "Descriptor slot is already free. Double free detected.");
                continue;
            }
            --_size;
            _free_handles[_size] = index;
            _allocated_slots[index] = 0;
        }
        indices.clear();
    }
}

auto DescriptorHeap::allocate() -> DescriptorHandle
{
    const std::scoped_lock lock{_mutex};
    assert(_set);
    if (_size >= _capacity)
    {
        // The heap is full: the caller reports it, and no slot is read past the free list.
        log::error(log::Category::vulkan, "The bindless resource heap is full ({} slots).", _capacity);
        return {};
    }

    const u32 index{_free_handles[_size]};

    assert(!_allocated_slots[index]);
    _allocated_slots[index] = 1;
    ++_size;

    DescriptorHandle handle;
    handle.index = index;
    DEBUG_OP(handle._container = this);
    return handle;
}

auto DescriptorHeap::free(DescriptorHandle &handle) -> void
{
    if (!handle.is_valid())
    {
        return;
    }
    if (!_set)
    {
        // The heap is gone: the slot went with it.
        handle = {};
        return;
    }
    const u32 frame_idx{core::current_frame_index()};
    {
        const std::scoped_lock lock{_mutex};
        assert(_set && _size);
        assert(handle._container == this);
        assert(handle.index < _capacity);

        _deferred_free_indices[frame_idx].push_back(handle.index);
    }
    // Not under _mutex: process_deferred_releases() holds the deferred-release mutex while it takes _mutex, so taking
    // them the other way round here could deadlock.
    core::set_deferred_releases_flag(frame_idx);
    handle = {};
}

auto DescriptorHeap::write(
    const DescriptorHandle &handle,
    VkDescriptorType type,
    const VkDescriptorImageInfo *image,
    const VkDescriptorBufferInfo *buffer) const -> void
{
    if (!_set || !handle.is_valid() || handle.index >= _capacity)
    {
        // The heap is gone or the slot was never allocated: there is nothing to write.
        return;
    }
    assert(handle._container == this);
    VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = _set;
    write.dstBinding = shader_bindings::resource_heap_binding;
    write.dstArrayElement = handle.index;
    write.descriptorCount = 1;
    write.descriptorType = type; // a concrete type: the slot becomes a descriptor of that type
    write.pImageInfo = image;
    write.pBufferInfo = buffer;
    // Host access to the set must be externally synchronized, and textures are created on several
    // threads (D3D12's CreateShaderResourceView is free-threaded).
    const std::scoped_lock lock{_mutex};
    ::vkUpdateDescriptorSets(core::device(), 1, &write, 0, nullptr);
}

auto DescriptorHeap::write_sampled_image(const DescriptorHandle &handle, VkImageView view, VkImageLayout layout) const
    -> void
{
    assert(view);
    const VkDescriptorImageInfo image{.sampler = VK_NULL_HANDLE, .imageView = view, .imageLayout = layout};
    write(handle, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &image, nullptr);
}

auto DescriptorHeap::write_storage_image(const DescriptorHandle &handle, VkImageView view) const -> void
{
    assert(view);
    const VkDescriptorImageInfo image{
        .sampler = VK_NULL_HANDLE, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    write(handle, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &image, nullptr);
}

auto DescriptorHeap::write_storage_buffer(const DescriptorHandle &handle, const vkx::BufferRange &range) const -> void
{
    assert(range.is_valid());
    const VkDescriptorBufferInfo buffer{.buffer = range.buffer, .offset = range.offset, .range = range.size};
    write(handle, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffer);
}

auto DescriptorHeap::write_uniform_buffer(const DescriptorHandle &handle, const vkx::BufferRange &range) const -> void
{
    assert(range.is_valid());
    const VkDescriptorBufferInfo buffer{.buffer = range.buffer, .offset = range.offset, .range = range.size};
    write(handle, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &buffer);
}

//// SELF TEST ////////////////////////////////////////////////////////////////////////////////////
auto resource_self_test() -> bool
{
    // A GPU-only buffer: the data goes through the upload path.
    std::array<u8, 256> data{};
    for (u32 i{0}; i < static_cast<u32>(data.size()); ++i)
    {
        data[i] = static_cast<u8>(i);
    }

    VulkanBufferInitInfo buffer_info{};
    buffer_info.data = data.data();
    // The upload copies into it, and the read-back copies out of it.
    buffer_info.usage =
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    buffer_info.size = static_cast<u32>(data.size());
    buffer_info.alignment = 256;
    const VulkanBuffer buffer{buffer_info, false};
    if (!buffer.buffer())
    {
        return false;
    }

    // A CPU-accessible buffer: the CPU writes into it.
    VulkanBufferInitInfo host_info{};
    host_info.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    host_info.size = static_cast<u32>(data.size());
    host_info.alignment = 256;
    const VulkanBuffer host_buffer{host_info, true};
    if (!host_buffer.buffer() || !host_buffer.cpu_address())
    {
        return false;
    }

    // The buffer's bytes are read back into a host-visible buffer: they have to be the ones that went in.
    VulkanBufferInitInfo read_info{};
    read_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    read_info.size = static_cast<u32>(data.size());
    read_info.alignment = 256;
    const VulkanBuffer read_back{read_info, true};
    if (!read_back.buffer() || !read_back.cpu_address())
    {
        return false;
    }
    {
        upload::VulkanUploadContext context{4};
        if (!context.is_valid())
        {
            return false;
        }
        const VkBufferCopy region{.srcOffset = 0, .dstOffset = 0, .size = static_cast<u32>(data.size())};
        ::vkCmdCopyBuffer(context.command_buffer(), buffer.buffer(), read_back.buffer(), 1, &region);
        context.end_upload();
    }
    // The device's writes to the read-back buffer are brought back to the host.
    memory::invalidate_buffer(read_back.buffer());
    if (std::memcmp(read_back.cpu_address(), data.data(), data.size()) != 0)
    {
        log::error(log::Category::vulkan, "The buffer's bytes did not come back unchanged.");
        return false;
    }

    // An image with a view and a heap slot. The texture takes the slot when it is made.
    VkImageCreateInfo image_info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    image_info.extent = {.width = 4, .height = 4, .depth = 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    // The test copies into the image and reads it back, so it needs both transfer usages.
    image_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    const VulkanTextureInitInfo texture_info{
        .image_info = &image_info, .srv_view_info = nullptr, .srv_layout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL};
    const VulkanTexture texture{texture_info};
    if (!texture.image() || !texture.view() || !texture.srv().is_valid())
    {
        return false;
    }

    // Fill the image and put it in the layout the descriptor says it is in.
    {
        upload::VulkanUploadContext context{4 * 4 * 4};
        if (!context.is_valid())
        {
            return false;
        }
        std::memset(context.cpu_address(), 0x40, 4 * 4 * 4);

        // The image starts undefined: it goes to the transfer layout for the copy.
        vkx::transition_image(
            context.command_buffer(),
            texture.image(),
            VK_IMAGE_ASPECT_COLOR_BIT,
            vkx::resource_states.undefined,
            vkx::resource_states.copy_dest);

        VkBufferImageCopy region{};
        region.imageSubresource = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1};
        region.imageExtent = {.width = 4, .height = 4, .depth = 1};
        region.bufferRowLength = 4;
        region.bufferImageHeight = 4;
        ::vkCmdCopyBufferToImage(
            context.command_buffer(),
            context.upload_buffer(),
            texture.image(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1,
            &region);
        vkx::transition_image(
            context.command_buffer(),
            texture.image(),
            VK_IMAGE_ASPECT_COLOR_BIT,
            vkx::resource_states.copy_dest,
            // Every shader stage: a compute shader samples the texture too.
            vkx::resource_states.all_shader_resource);
        context.end_upload();
    }

    // The image's bytes are read back: the upload path has to put them in the image.
    {
        VulkanBufferInitInfo image_read_info{};
        image_read_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        image_read_info.size = 4 * 4 * 4;
        image_read_info.alignment = 256;
        const VulkanBuffer image_read_back{image_read_info, true};
        if (!image_read_back.buffer() || !image_read_back.cpu_address())
        {
            return false;
        }

        upload::VulkanUploadContext context{4};
        if (!context.is_valid())
        {
            return false;
        }
        // The image goes to the transfer layout for the copy, and back to the layout the descriptor says.
        vkx::transition_image(
            context.command_buffer(),
            texture.image(),
            VK_IMAGE_ASPECT_COLOR_BIT,
            vkx::resource_states.all_shader_resource,
            vkx::resource_states.copy_source);
        VkBufferImageCopy region{};
        region.imageSubresource = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1};
        region.imageExtent = {.width = 4, .height = 4, .depth = 1};
        region.bufferRowLength = 4;
        region.bufferImageHeight = 4;
        ::vkCmdCopyImageToBuffer(
            context.command_buffer(),
            texture.image(),
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            image_read_back.buffer(),
            1,
            &region);
        vkx::transition_image(
            context.command_buffer(),
            texture.image(),
            VK_IMAGE_ASPECT_COLOR_BIT,
            vkx::resource_states.copy_source,
            vkx::resource_states.all_shader_resource);
        context.end_upload();

        memory::invalidate_buffer(image_read_back.buffer());
        for (u32 i{0}; i < 4 * 4 * 4; ++i)
        {
            if (image_read_back.cpu_address()[i] != 0x40)
            {
                log::error(log::Category::vulkan, "The image's bytes did not come back unchanged.");
                return false;
            }
        }
    }

    // Four uploads can be in flight at once: one frame each.
    {
        std::array<upload::VulkanUploadContext, 4> contexts{
            upload::VulkanUploadContext{4},
            upload::VulkanUploadContext{4},
            upload::VulkanUploadContext{4},
            upload::VulkanUploadContext{4}};
        for (const upload::VulkanUploadContext &context : contexts)
        {
            if (!context.is_valid())
            {
                return false;
            }
        }
        for (upload::VulkanUploadContext &context : contexts)
        {
            context.end_upload();
        }
    }

    // Everything goes away with the scope: the slot, the view and the image.
    return true;
}

//// VULKAN BUFFER ////////////////////////////////////////////////////////////////////////////////
VulkanBuffer::VulkanBuffer(const VulkanBufferInitInfo &info, bool is_cpu_accessible)
{
    assert(!_buffer && info.size && info.alignment && info.usage);
    _size = static_cast<u32>(math::align_size_up(info.size, info.alignment));

    // GPU-only buffers with initial data are filled by a copy from an upload buffer.
    VkBufferUsageFlags usage{info.usage};
    if (info.data && !is_cpu_accessible)
    {
        usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    }

    const memory::BufferCreateInfo buffer_info{
        .usage = usage,
        .size = _size,
        .alignment = info.alignment,
        // Upload heap: host-visible, write-combined, mapped for the buffer's lifetime.
        .host_visible = is_cpu_accessible,
        .persistently_mapped = is_cpu_accessible,
    };

    VkBuffer buffer{VK_NULL_HANDLE};
    if (!memory::create_buffer(buffer_info, buffer))
    {
        reset();
        return;
    }
    _buffer = buffer;
    _cpu_address = static_cast<u8 *>(memory::mapped_address(_buffer));
    assert(!is_cpu_accessible || _cpu_address);
    vkx::set_name(_buffer, "Vulkan Buffer", _size);

    if (info.data)
    {
        // Same rule as d3dx::create_buffer(): data the CPU will change later goes into a CPU-accessible
        // buffer; data uploaded once into a GPU-only buffer goes through an upload context.
        if (is_cpu_accessible)
        {
            std::memcpy(_cpu_address, info.data, info.size);
            // The device may read the buffer: the memory is not coherent unless it is asked for.
            memory::flush_buffer(_buffer);
        }
        else
        {
            upload::VulkanUploadContext context{_size};
            if (!context.is_valid())
            {
                log::error(
                    log::Category::vulkan, "The staging buffer for a buffer of {} bytes could not be made.", _size);
                return;
            }
            std::memcpy(context.cpu_address(), info.data, info.size);
            const VkBufferCopy region{.srcOffset = 0, .dstOffset = 0, .size = info.size};
            ::vkCmdCopyBuffer(context.command_buffer(), context.upload_buffer(), _buffer, 1, &region);
            context.end_upload();
        }
    }
}

auto VulkanBuffer::release() -> void
{
    core::deferred_release(_buffer);
    _buffer = VK_NULL_HANDLE;
    _cpu_address = nullptr;
    _size = 0;
}

//// CONSTANT BUFFER //////////////////////////////////////////////////////////////////////////////
ConstantBuffer::ConstantBuffer(const VulkanBufferInitInfo &info)
    : _buffer{info, true}
{
    assert(info.alignment % alignment == 0);
    vkx::set_name(buffer(), "Constant Buffer", size());
}

auto ConstantBuffer::reserve(u64 bytes) -> void
{
    assert(_cpu_offset.load(std::memory_order_relaxed) == 0 && "reserve() before the frame's first allocation");
    if (bytes <= _buffer.size())
    {
        return;
    }

    u64 new_size{_buffer.size() ? _buffer.size() : alignment};
    while (new_size < bytes)
    {
        new_size *= 2;
    }
    assert(new_size <= u32_invalid_id);
    log::debug(log::Category::vulkan, "Constant buffer grown from {} to {} bytes", _buffer.size(), new_size);

    // The old buffer goes through deferred release: a frame still in flight may use it.
    _buffer = VulkanBuffer{get_default_init_info(static_cast<u32>(new_size)), true};
    vkx::set_name(buffer(), "Constant Buffer", size());
}

auto ConstantBuffer::allocate(u32 size) -> u8 *
{
    if (!_buffer.cpu_address())
    {
        return nullptr;
    }
    const u32 aligned_size{static_cast<u32>(math::align_size_up<alignment>(size))};
    u32 offset{_cpu_offset.load(std::memory_order_relaxed)};
    do
    {
        // The buffer's size is the limit: the comparison can't wrap.
        if (aligned_size > _buffer.size() || offset > _buffer.size() - aligned_size)
        {
            log::error(
                log::Category::vulkan,
                "The frame's constant buffer is full: reserve() more at the start of the frame.");
            return nullptr;
        }
    } while (!_cpu_offset.compare_exchange_weak(offset, offset + aligned_size, std::memory_order_relaxed));

    return _buffer.cpu_address() + offset;
}

//// UAV CLEARABLE BUFFER /////////////////////////////////////////////////////////////////////////
UavClearableBuffer::UavClearableBuffer(const VulkanBufferInitInfo &info)
    : _buffer{info, false}
{
    assert(info.size && info.alignment);
    assert((info.usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) && (info.usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT));
    vkx::set_name(buffer(), "UAV Clearable Buffer", info.size);
}

//// VULKAN TEXTURE ///////////////////////////////////////////////////////////////////////////////
namespace
{

auto default_view_type(const VkImageCreateInfo &info) -> VkImageViewType
{
    switch (info.imageType)
    {
        case VK_IMAGE_TYPE_1D: return info.arrayLayers > 1 ? VK_IMAGE_VIEW_TYPE_1D_ARRAY : VK_IMAGE_VIEW_TYPE_1D;
        case VK_IMAGE_TYPE_3D: return VK_IMAGE_VIEW_TYPE_3D;
        default: break;
    }

    if ((info.flags & VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) && info.arrayLayers % 6 == 0)
    {
        return info.arrayLayers > 6 ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_CUBE;
    }
    return info.arrayLayers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
}

}

VulkanTexture::VulkanTexture(const VulkanTextureInitInfo &info)
{
    assert(info.image_info);
    const VkDevice device{core::device()};
    assert(device);

    VkImageCreateInfo image_info{*info.image_info};
    assert(image_info.sType == VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    assert(image_info.mipLevels && image_info.mipLevels <= max_mips);
    image_info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    // Render targets and depth buffers get their own memory block (D3D12 committed resource).
    const bool dedicated{
        (image_info.usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) != 0};
    const memory::ImageCreateInfo alloc_info{
        .image_info = &image_info,
        .prefer_device = true,
        .dedicated = dedicated,
    };

    VkImage image{VK_NULL_HANDLE};
    if (!memory::create_image(alloc_info, image))
    {
        reset();
        return;
    }
    _image = image;

    _format = image_info.format;
    _aspect = vkx::aspect_flags(_format);
    _mip_count = image_info.mipLevels;

    VkImageViewCreateInfo view_info{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    if (info.srv_view_info)
    {
        view_info = *info.srv_view_info;
    }
    else
    {
        view_info.viewType = default_view_type(image_info);
        view_info.format = _format;
        // Depth/stencil formats: shaders sample the depth aspect.
        view_info.subresourceRange = {
            .aspectMask = _aspect & VK_IMAGE_ASPECT_STENCIL_BIT
                              ? static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_DEPTH_BIT)
                              : _aspect,
            .baseMipLevel = 0,
            .levelCount = VK_REMAINING_MIP_LEVELS,
            .baseArrayLayer = 0,
            .layerCount = VK_REMAINING_ARRAY_LAYERS};
    }
    view_info.image = _image;
    if (!VK_CALL(::vkCreateImageView(device, &view_info, nullptr, &_view)))
    {
        release();
        return;
    }

    _srv = core::srv_heap().allocate();
    if (!_srv.is_valid())
    {
        // The heap is full (or the backend is not up): the texture is not usable.
        log::error(log::Category::vulkan, "The bindless resource heap is full: the texture was not made.");
        release();
        return;
    }
    core::srv_heap().write_sampled_image(_srv, _view, info.srv_layout);
}

auto VulkanTexture::release() -> void
{
    core::srv_heap().free(_srv);
    _srv = {};
    core::deferred_release(_view);
    _view = VK_NULL_HANDLE;
    core::deferred_release(_image);
    _image = VK_NULL_HANDLE;
    _format = VK_FORMAT_UNDEFINED;
    _aspect = 0;
    _mip_count = 0;
}

//// RENDER TEXTURE ///////////////////////////////////////////////////////////////////////////////
VulkanRenderTexture::VulkanRenderTexture(const VulkanTextureInitInfo &info)
{
    assert(info.image_info);
    VkImageCreateInfo image_info{*info.image_info};
    image_info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VulkanTextureInitInfo texture_info{info};
    texture_info.image_info = &image_info;
    _texture = VulkanTexture{texture_info};
    if (!image())
    {
        return;
    }

    const VkDevice device{core::device()};
    VkImageViewCreateInfo view_info{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view_info.image = image();
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = format();
    view_info.subresourceRange = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1};

    const u32 mips{std::min(mip_count(), VulkanTexture::max_mips)};
    for (u32 i{0}; i < mips; ++i)
    {
        view_info.subresourceRange.baseMipLevel = i;
        if (!VK_CALL(::vkCreateImageView(device, &view_info, nullptr, &_rtv[i])))
        {
            log::error(log::Category::vulkan, "The render target's view for mip {} could not be created.", i);
            release();
            return;
        }
    }
}

auto VulkanRenderTexture::release() -> void
{
    for (u32 i{0}; i < VulkanTexture::max_mips; ++i)
    {
        core::deferred_release(_rtv[i]);
        _rtv[i] = VK_NULL_HANDLE;
    }
    _texture.release();
}

//// DEPTH BUFFER /////////////////////////////////////////////////////////////////////////////////
VulkanDepthBuffer::VulkanDepthBuffer(const VulkanTextureInitInfo &info)
{
    assert(info.image_info && !info.srv_view_info);
    assert(vkx::aspect_flags(info.image_info->format) == VK_IMAGE_ASPECT_DEPTH_BIT);
    assert(info.image_info->mipLevels == 1);
    VkImageCreateInfo image_info{*info.image_info};
    image_info.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    VulkanTextureInitInfo texture_info{info};
    texture_info.image_info = &image_info;
    _texture = VulkanTexture{texture_info};
}

}
