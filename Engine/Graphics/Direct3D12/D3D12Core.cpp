// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#define INITGUID

#include "D3D12Core.h"

#include "D3D12Content.h"
#include "D3D12EntityPass.h"
#include "D3D12GPass.h"
#include "D3D12Helpers.h"
#include "D3D12Light.h"
#include "D3D12LightCulling.h"
#include "D3D12PostProcess.h"
#include "D3D12Shaders.h"
#include "D3D12Surface.h"
#include "D3D12UiPass.h"
#include "D3D12Upload.h"
#include "Graphics/FrameTimings.h"
#include "Graphics/Shaders/SharedTypes.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

import primal.jobs;

using namespace Microsoft::WRL;

namespace primal::graphics::d3d12::core
{

namespace
{

u32 initialized_module_count{0};

class D3D12Command
{
  public:
    D3D12Command() = default;

    DISABLE_COPY_AND_MOVE(D3D12Command);

    explicit D3D12Command(id3d12_device *const device, const D3D12_COMMAND_LIST_TYPE type)
    {
        _device = device;
        _type = type;
        HRESULT hr{S_OK};
        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        desc.NodeMask = 0;
        desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        desc.Type = type;

        DXCall(hr = device->CreateCommandQueue(&desc, IID_PPV_ARGS(&_cmd_queue)));
        if (FAILED(hr))
        {
            goto _error;
        }
        d3dx::set_name(
            _cmd_queue,
            type == D3D12_COMMAND_LIST_TYPE_DIRECT    ? L"GFX Command Queue"
            : type == D3D12_COMMAND_LIST_TYPE_COMPUTE ? L"Compute Command Queue"
                                                      : L"Command Queue");

        for (u32 i{0}; i < frame_buffer_count; ++i)
        {
            CommandFrame &frame{_cmd_frames[i]};
            DXCall(hr = device->CreateCommandAllocator(type, IID_PPV_ARGS(&frame.cmd_allocator)));
            if (FAILED(hr))
            {
                goto _error;
            }
            d3dx::set_name(
                frame.cmd_allocator,
                type == D3D12_COMMAND_LIST_TYPE_DIRECT    ? L"GFX Command Allocator"
                : type == D3D12_COMMAND_LIST_TYPE_COMPUTE ? L"Compute Command Allocator"
                                                          : L"Command Allocator",
                i);
        }

        DXCall(
            hr = device->CreateCommandList(0, type, _cmd_frames[0].cmd_allocator, nullptr, IID_PPV_ARGS(&_cmd_list)));
        if (FAILED(hr))
        {
            goto _error;
        }
        DXCall(_cmd_list->Close());
        d3dx::set_name(
            _cmd_list,
            type == D3D12_COMMAND_LIST_TYPE_DIRECT    ? L"GFX Command List"
            : type == D3D12_COMMAND_LIST_TYPE_COMPUTE ? L"Compute Command List"
                                                      : L"Command List");
        _lists.push_back(_cmd_list);

        DXCall(hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&_fence)));
        if (FAILED(hr))
        {
            goto _error;
        }
        d3dx::set_name(_fence, L"D3D12 Fence");

        return;

    _error:
        release();
    }

    ~D3D12Command()
    {
        assert(!_cmd_queue && !_cmd_list && !_fence);
    }

    // Wait for the current frame to be signaled and reset the command list/allocator.
    auto begin_frame() -> void
    {
        CommandFrame const &frame{_cmd_frames[_frame_index]};
        frame.wait(_fence);
        DXCall(frame.cmd_allocator->Reset());
        _queued.clear();
        _list_index = 0;
        _cmd_list = _lists[0];
        DXCall(_cmd_list->Reset(frame.cmd_allocator, nullptr));
    }

    // Closes the command list being recorded, queues it and then 'lists' (the closed command lists the jobs
    // recorded), and continues the frame in another of this frame's command lists. A new list starts with no state set.
    auto queue_and_continue(id3d12_graphics_command_list *const *const lists, const u32 count) -> void
    {
        DXCall(_cmd_list->Close());
        _queued.push_back(_cmd_list);
        for (u32 i{0}; i < count; ++i)
        {
            _queued.push_back(lists[i]);
        }

        ID3D12CommandAllocator *const allocator{_cmd_frames[_frame_index].cmd_allocator};
        if (++_list_index == _lists.size())
        {
            id3d12_graphics_command_list *list{nullptr};
            DXCall(_device->CreateCommandList(0, _type, allocator, nullptr, IID_PPV_ARGS(&list)));
            d3dx::set_name(list, L"GFX Command List", _list_index);
            _lists.push_back(list);
        }
        else
        {
            DXCall(_lists[_list_index]->Reset(allocator, nullptr));
        }
        _cmd_list = _lists[_list_index];
    }

    // Executes the frame's command lists in one call, presents every surface of 'surfaces', and signals the fence
    // with the new fence value.
    auto end_frame(const std::span<const D3D12Surface *> surfaces) -> void
    {
        DXCall(_cmd_list->Close());
        _queued.push_back(_cmd_list);
        _cmd_queue->ExecuteCommandLists(static_cast<u32>(_queued.size()), _queued.data());

        // Presenting swap chain buffers happens in lockstep with frame buffers.
        for (const D3D12Surface *const surface : surfaces)
        {
            surface->present();
        }

        const u64 fence_value{++_fence_value};
        CommandFrame &frame{_cmd_frames[_frame_index]};
        frame.fence_value = fence_value;
        DXCall(_cmd_queue->Signal(_fence, fence_value));

        _frame_index = (_frame_index + 1) % frame_buffer_count;
    }

    auto flush() -> void
    {
        for (u32 i{0}; i < frame_buffer_count; ++i)
        {
            _cmd_frames[i].wait(_fence);
        }
        _frame_index = 0;
    }

    auto release() -> void
    {
        if (_fence)
        {
            flush();
        }
        core::release(_fence);
        _fence_value = 0;

        core::release(_cmd_queue);
        // The frame's command lists: the one being recorded and the ones the frame continued in.
        for (id3d12_graphics_command_list *&list : _lists)
        {
            core::release(list);
        }
        _lists.clear();
        _cmd_list = nullptr;

        for (u32 i{0}; i < frame_buffer_count; ++i)
        {
            _cmd_frames[i].release();
        }
    }

    [[nodiscard]] constexpr auto command_queue() const -> ID3D12CommandQueue *
    {
        return _cmd_queue;
    }

    [[nodiscard]] constexpr auto command_list() const -> id3d12_graphics_command_list *
    {
        return _cmd_list;
    }

    [[nodiscard]] constexpr auto frame_index() const -> u32
    {
        return _frame_index;
    }

  private:
    struct CommandFrame
    {
        ID3D12CommandAllocator *cmd_allocator{nullptr};
        u64 fence_value{0};

        auto wait(ID3D12Fence1 *const fence) const -> void
        {
            assert(fence);
            // If the current fence value is still less than "fence_value"
            // then we know the GPU has not finished executing the command lists
            // since it has not reached the "_cmd_queue->Signal()" command
            if (fence->GetCompletedValue() < fence_value)
            {
                // We have the fence create an event which is signaled once the fence's current value equals
                // "fence_value" Wait until the fence has triggered the event that its current value has reached
                // "fence_value" indicating that command queue has finished executing.
                DXCall(fence->SetEventOnCompletion(fence_value, nullptr));
            }
        }

        auto release() -> void
        {
            core::release(cmd_allocator);
            fence_value = 0;
        }
    };

    ID3D12CommandQueue *_cmd_queue{nullptr};
    id3d12_graphics_command_list *_cmd_list{nullptr};
    ID3D12Fence1 *_fence{nullptr};
    id3d12_device *_device{nullptr};
    D3D12_COMMAND_LIST_TYPE _type{D3D12_COMMAND_LIST_TYPE_DIRECT};
    u64 _fence_value{0};
    CommandFrame _cmd_frames[frame_buffer_count]{};

    // The frame's command lists: the one being recorded (_cmd_list) and the ones the jobs recorded. They are all
    // from the frame's allocator, and they are executed in the order they were queued.
    std::vector<id3d12_graphics_command_list *> _lists{};
    std::vector<ID3D12CommandList *> _queued{};
    size_t _list_index{0};
    u32 _frame_index{0};
};

constexpr UINT d3d12_sdk_version{D3D12_SDK_VERSION};
constexpr const char *d3d12_sdk_path{".\\D3D12\\"};
constexpr D3D_FEATURE_LEVEL minimum_feature_level{D3D_FEATURE_LEVEL_11_0};

using surface_collection = utl::free_list<D3D12Surface>;

ID3D12SDKConfiguration1 *d3d12_sdk_config{nullptr};
ID3D12DeviceFactory *d3d12_device_factory{nullptr};
id3d12_device *main_device{nullptr};
IDXGIFactory7 *dxgi_factory{nullptr};
D3D12Command gfx_command;
surface_collection surfaces;

// The command lists of the threads that record the batches: one list per thread and per frame, so the threads never
// touch the same list.
struct ThreadCommandLists
{
    ID3D12CommandAllocator *allocators[frame_buffer_count]{};
    utl::vector<id3d12_graphics_command_list *> lists[frame_buffer_count];
    u32 used[frame_buffer_count]{};
};

utl::vector<std::unique_ptr<ThreadCommandLists>> thread_command_lists;

// The surface being recorded: its viewport and its scissor. The frame thread sets them, and every command list of
// the frame (the batches' too) sets them again.
D3D12_VIEWPORT current_viewport{};
D3D12_RECT current_scissor_rect{};
d3dx::D3D12ResourceBarrier resource_barriers{};
ConstantBuffer constant_buffers[frame_buffer_count];

// Offscreen surfaces whose texture was made since the last frame: it was created in the render-target state (cleared
// at creation), and is moved to the readable state before any surface samples it.
std::vector<id::id_type> new_offscreen_surfaces;

// request_readback(): a copy of an offscreen surface's picture. The next frame that renders the surface records the
// copy; the callback runs when that frame's index comes round again (its fence has passed, so the copy is done).
struct Readback
{
    id::id_type surface_id{id::invalid_id};
    readback_callback callback;
    ID3D12Resource *buffer{nullptr};
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    u64 size{0};
    u32 width{0};
    u32 height{0};
    u32 frame_index{u32_invalid_id}; // the frame that copies it; u32_invalid_id until one does
    bool failed{false};              // an earlier buffer creation failed
};
std::vector<Readback> readbacks;
std::vector<Readback> finished_readbacks;
std::vector<u16> readback_pixels;

// The room the frame's constant buffer reserves for everything but the render items (the global data, the light
// culling, the post-process).
constexpr u64 other_constant_bytes{256 * 1024};

DescriptorHeap rtv_desc_heap{D3D12_DESCRIPTOR_HEAP_TYPE_RTV};
DescriptorHeap dsv_desc_heap{D3D12_DESCRIPTOR_HEAP_TYPE_DSV};
DescriptorHeap srv_desc_heap{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV};
DescriptorHeap uav_desc_heap{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV};

utl::vector<IUnknown *> deferred_releases[frame_buffer_count]{};
utl::vector<u8 *> deferred_frees[frame_buffer_count]{};
u32 deferred_releases_flag[frame_buffer_count]{};
std::mutex deferred_releases_mutex{};

// VSync can only be disabled if DXGI supports tearing.
b32 tearing_is_supported{0};

struct Options
{
    bool enable_vsync{true}; // enable/disable vsync
    bool enable_dxr{false};  // enable/disable DXR (ray tracing)
    u32 msaa_samples{1};     // MSAA samples (1, 2, 4, 8)
} options;

// The parallel recording: the draws of a surface with many items are recorded in jobs.
// PRIMAL_D3D12_PARALLEL_RECORDING=0 turns it off (for the measurements).
bool parallel_recording{true};

auto failed_init() -> bool
{
    shutdown();
    return false;
}

// Get the first most performing adapter that supports the minimum feature level.
// NOTE: this function can be expanded in functionality with, for example, checking if any
//       output devices (i.e. screens) are attached, enumerate the supported resolutions, provide
//       a means for the user to choose which adapter to use in a multi-adapter setting, etc.
auto determine_main_adapter() -> IDXGIAdapter4 *
{
    IDXGIAdapter4 *adapter{nullptr};

    // get adapters in descending order of performance
    for (u32 i{0};
         dxgi_factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) !=
         DXGI_ERROR_NOT_FOUND;
         ++i)
    {
        // pick the first adapter that supports the minimum feature level.
        if (SUCCEEDED(
                d3d12_device_factory->CreateDevice(adapter, minimum_feature_level, __uuidof(ID3D12Device), nullptr)))
        {
            return adapter;
        }
        release(adapter);
    }

    return nullptr;
}

auto get_max_feature_level(IDXGIAdapter4 *const adapter) -> D3D_FEATURE_LEVEL
{
    constexpr D3D_FEATURE_LEVEL feature_levels[4]{
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_12_1,
    };

    D3D12_FEATURE_DATA_FEATURE_LEVELS feature_level_info{};
    feature_level_info.NumFeatureLevels = _countof(feature_levels);
    feature_level_info.pFeatureLevelsRequested = feature_levels;

    ComPtr<ID3D12Device> device;
    DXCall(d3d12_device_factory->CreateDevice(adapter, minimum_feature_level, IID_PPV_ARGS(&device)));
    DXCall(device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &feature_level_info, sizeof(feature_level_info)));
    return feature_level_info.MaxSupportedFeatureLevel;
}

PRIMAL_NOINLINE auto process_deferred_releases(const u32 frame_idx, const bool force_release = false) -> void
{
    const std::scoped_lock lock{deferred_releases_mutex};

    // NOTE: The resources could still be in use in previous frames. So we wait
    //       another round before releasing the resources.
    //      force_release is used during shutdown, where we don't have to wait.
    if (!force_release && ++deferred_releases_flag[frame_idx] < frame_buffer_count)
    {
        return;
    }

    deferred_releases_flag[frame_idx] = 0;

    rtv_desc_heap.process_deferred_free(frame_idx);
    dsv_desc_heap.process_deferred_free(frame_idx);
    srv_desc_heap.process_deferred_free(frame_idx);
    uav_desc_heap.process_deferred_free(frame_idx);

    utl::vector<IUnknown *> &resources{deferred_releases[frame_idx]};
    if (!resources.empty())
    {
        for (auto &resource : resources)
        {
            release(resource);
        }
        resources.clear();
    }

    utl::vector<u8 *> &allocations{deferred_frees[frame_idx]};
    if (!allocations.empty())
    {
        for (u8 *&allocation : allocations)
        {
            delete[] allocation;
            allocation = nullptr;
        }
        allocations.clear();
    }
}

auto get_d3d12_frame_info(
    const FrameInfo &info,
    const camera::RenderCamera &camera,
    ConstantBuffer &cbuffer,
    const D3D12Surface &surface,
    const SurfaceId surface_id,
    const u32 frame_idx) -> D3D12FrameInfo
{
    hlsl::GlobalShaderData data{};

    math::store(data.View, camera.view());
    math::store(data.Projection, camera.projection());
    math::store(data.InvProjection, camera.inverse_projection());
    math::store(data.ViewProjection, camera.view_projection());
    math::store(data.InvViewProjection, camera.inverse_view_projection());
    math::store(data.CameraPosition, camera.position());
    math::store(data.CameraDirection, camera.direction());
    data.ViewWidth = surface.viewport().Width;
    data.ViewHeight = surface.viewport().Height;
    data.NumDirectionalLights = light::non_cullable_light_count(info.light_set_key);
    data.DeltaTime = info.average_frame_time;
    data.AmbientLight = light::ambient_light(info.light_set_key);

    // NOTE: be careful not to read from this buffer. Reads are really really slow.
    hlsl::GlobalShaderData *const shader_data{cbuffer.allocate<hlsl::GlobalShaderData>()};
    // TODO: handle the case when cbuffer is full.
    std::memcpy(shader_data, &data, sizeof(hlsl::GlobalShaderData));

    const D3D12FrameInfo d3d12_info{
        .info = &info,
        .camera = &camera,
        .global_shader_data = cbuffer.gpu_address(shader_data),
        .surface_width = surface.width(),
        .surface_height = surface.height(),
        .surface_id = surface_id,
        .light_culling_id = surface.light_culling_id(),
        .frame_index = frame_idx,
    };

    return d3d12_info;
}

#ifdef _DEBUG
// The debug layer's messages reach the log and the shared validation counters through this callback. It runs on the
// thread that made the D3D call.
ID3D12InfoQueue1 *validation_info_queue{nullptr};
DWORD validation_callback_cookie{0};

// NOLINTNEXTLINE(modernize-use-trailing-return-type): a D3D12 callback with a calling convention.
void CALLBACK validation_message(
    D3D12_MESSAGE_CATEGORY /*category*/,
    const D3D12_MESSAGE_SEVERITY severity,
    D3D12_MESSAGE_ID /*id*/,
    LPCSTR description,
    void * /*context*/)
{
    const std::string_view message{description ? description : ""};
    switch (severity)
    {
        case D3D12_MESSAGE_SEVERITY_CORRUPTION:
        case D3D12_MESSAGE_SEVERITY_ERROR:
            graphics::report_validation_message(true);
            log::error(log::Category::d3d12, "D3D12 validation: {}", message);
            break;
        case D3D12_MESSAGE_SEVERITY_WARNING:
            graphics::report_validation_message(false);
            log::warning(log::Category::d3d12, "D3D12 validation: {}", message);
            break;
        case D3D12_MESSAGE_SEVERITY_INFO:
        case D3D12_MESSAGE_SEVERITY_MESSAGE:
        default: break;
    }
}

// Needs ID3D12InfoQueue1 (Windows 11, or the Agility SDK's debug layer); without it the layer stays uncounted.
auto start_validation_logging(ID3D12InfoQueue *const info_queue) -> void
{
    ComPtr<ID3D12InfoQueue1> info_queue1;
    if (FAILED(info_queue->QueryInterface(IID_PPV_ARGS(&info_queue1))))
    {
        log::debug(log::Category::d3d12, "ID3D12InfoQueue1 is not available: validation messages are not counted.");
        return;
    }

    if (FAILED(info_queue1->RegisterMessageCallback(
            &validation_message, D3D12_MESSAGE_CALLBACK_FLAG_NONE, nullptr, &validation_callback_cookie)))
    {
        log::warning(log::Category::d3d12, "Could not register the validation message callback.");
        return;
    }

    validation_info_queue = info_queue1.Detach();
    graphics::reset_validation_stats(true);
}

// Before the device is released: the layer reports the leaks at the device's destruction.
auto stop_validation_logging() -> void
{
    if (validation_info_queue)
    {
        validation_info_queue->UnregisterMessageCallback(validation_callback_cookie);
        validation_callback_cookie = 0;
        release(validation_info_queue);
    }
}
#endif

}

namespace detail
{
auto deferred_release(IUnknown *const resource) -> void
{
    const std::scoped_lock lock{deferred_releases_mutex};
    const u32 frame_idx{current_frame_index()};
    deferred_releases[frame_idx].push_back(resource);
    deferred_releases_flag[frame_idx] = 1;
}
} // detail namespace

auto deferred_free(std::unique_ptr<u8[]> &resource) -> void
{
    if (!resource)
    {
        return;
    }

    const std::scoped_lock lock{deferred_releases_mutex};
    const u32 frame_idx{current_frame_index()};
    deferred_frees[frame_idx].push_back(resource.get());
    static_cast<void>(resource.release());
    deferred_releases_flag[frame_idx] = 1;
}

auto initialize() -> bool
{
    parallel_recording = graphics::env_flag("PRIMAL_D3D12_PARALLEL_RECORDING", true);
    log::info(
        log::Category::d3d12,
        "The parallel recording is {}.",
        parallel_recording ? "on (PRIMAL_D3D12_PARALLEL_RECORDING=0 turns it off)" : "off");
    // determine what is the maximum feature level that is supported
    // create a ID3D12Device (this a virtual adapter).

    if (main_device)
    {
        shutdown();
    }

    HRESULT hr{S_OK};

    DXCall(hr = ::D3D12GetInterface(CLSID_D3D12SDKConfiguration, IID_PPV_ARGS(&d3d12_sdk_config)));
    if (FAILED(hr))
    {
        return failed_init();
    }

    DXCall(
        hr = d3d12_sdk_config->CreateDeviceFactory(
            d3d12_sdk_version, d3d12_sdk_path, IID_PPV_ARGS(&d3d12_device_factory)));
    if (FAILED(hr))
    {
        return failed_init();
    }

    u32 dxgi_factory_flags{0};
#ifdef _DEBUG
    // Enable debugging layer. Requires "Graphics Tools" optional feature
    {
        ComPtr<ID3D12Debug6> debug_interface;
        if (SUCCEEDED(
                d3d12_device_factory->GetConfigurationInterface(CLSID_D3D12Debug, IID_PPV_ARGS(&debug_interface))))
        {
            debug_interface->EnableDebugLayer();
#if 0
#pragma message("WARNING: GPU-based validation is enabled. This will considerably slow down the renderer!")
            debug_interface->SetEnableGPUBasedValidation(1);
#endif
        }
        else
        {
            log::warning(
                log::Category::d3d12,
                "The debug interface is not available. Verify that the Graphics Tools optional feature is installed "
                "on this system.");
        }

        dxgi_factory_flags |= DXGI_CREATE_FACTORY_DEBUG;
    }
#endif

    DXCall(hr = ::CreateDXGIFactory2(dxgi_factory_flags, IID_PPV_ARGS(&dxgi_factory)));
    if (FAILED(hr))
    {
        return failed_init();
    }

    tearing_is_supported = 0;

#if 1
    DXCall(dxgi_factory->CheckFeatureSupport(
        DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing_is_supported, sizeof(tearing_is_supported)));
#else
#pragma message("TEARING SUPPORT HAS BEEN DISABLED IN D3D12CORE::INITIALIZE()!")
#endif

    // determine which adapter (i.e. graphics card) to use, if any
    ComPtr<IDXGIAdapter4> main_adapter;
    main_adapter.Attach(determine_main_adapter());
    if (!main_adapter)
    {
        return failed_init();
    }

    const D3D_FEATURE_LEVEL max_feature_level{get_max_feature_level(main_adapter.Get())};
    assert(max_feature_level >= minimum_feature_level);
    if (max_feature_level < minimum_feature_level)
    {
        return failed_init();
    }

    DXCall(hr = d3d12_device_factory->CreateDevice(main_adapter.Get(), max_feature_level, IID_PPV_ARGS(&main_device)));
    if (FAILED(hr))
    {
        return failed_init();
    }

#ifdef _DEBUG
    {
        ComPtr<ID3D12InfoQueue> info_queue;
        DXCall(main_device->QueryInterface(IID_PPV_ARGS(&info_queue)));

        D3D12_MESSAGE_ID disabled_messages[]{
            // TODO: this will happen when using execute indirect. We might want to switch to a method
            //       that doesn't require the index buffer view being set in the command buffer.
            //       Maybe use mesh shaders?
            D3D12_MESSAGE_ID_GPU_BASED_VALIDATION_RESOURCE_STATE_IMPRECISE,
        };

        D3D12_INFO_QUEUE_FILTER filter{};
        filter.DenyList.NumIDs = _countof(disabled_messages);
        filter.DenyList.pIDList = disabled_messages;
        info_queue->AddStorageFilterEntries(&filter);

        // Only in a debugger: without one, the break ends the program, and a program that counts the messages would
        // never see the rest.
        if (::IsDebuggerPresent())
        {
            info_queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, true);
            info_queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_WARNING, true);
            info_queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, true);
        }

        start_validation_logging(info_queue.Get());
    }
#endif

    bool result{true};
    result &= rtv_desc_heap.initialize(512, false);
    result &= dsv_desc_heap.initialize(512, false);
    result &= srv_desc_heap.initialize(4096, true);
    result &= uav_desc_heap.initialize(512, false);
    if (!result)
    {
        return failed_init();
    }

    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        new (&constant_buffers[i]) ConstantBuffer{ConstantBuffer::get_default_init_info(1024 * 1024)};
        d3dx::set_name(constant_buffers[i].buffer(), L"Global Constant Buffer", i);
        if (!constant_buffers[i].buffer())
        {
            return failed_init();
        }
    }

    new (&gfx_command) D3D12Command(main_device, D3D12_COMMAND_LIST_TYPE_DIRECT);
    if (!gfx_command.command_queue())
    {
        return failed_init();
    }

    // initialize modules
    if (!shaders::initialize())
    {
        return failed_init();
    }
    ++initialized_module_count;
    if (!gpass::initialize())
    {
        return failed_init();
    }
    ++initialized_module_count;
    if (!fx::initialize())
    {
        return failed_init();
    }
    ++initialized_module_count;
    if (!upload::initialize())
    {
        return failed_init();
    }
    ++initialized_module_count;
    if (!content::initialize())
    {
        return failed_init();
    }
    ++initialized_module_count;
    if (!delight::initialize())
    {
        return failed_init();
    }
    ++initialized_module_count;
    if (!ui_pass::initialize())
    {
        return failed_init();
    }
    ++initialized_module_count;
    if (!entity_pass::initialize())
    {
        entity_pass::shutdown();
        return failed_init();
    }
    ++initialized_module_count;

    d3dx::set_name(main_device, L"Main D3D12 Device");
    d3dx::set_name(rtv_desc_heap.heap(), L"RTV Descriptor Heap");
    d3dx::set_name(dsv_desc_heap.heap(), L"DSV Descriptor Heap");
    d3dx::set_name(srv_desc_heap.heap(), L"SRV Descriptor Heap");
    d3dx::set_name(uav_desc_heap.heap(), L"UAV Descriptor Heap");

    return true;
}

auto shutdown() -> void
{
    // The GPU first: the thread command lists and their allocators may still be in use.
    gfx_command.release();
    release_thread_command_lists();

    // NOTE: we don't call process_deferred_releases at the end because
    //       some resources (such as swap chains) can't be released before
    //       their depending resources are released.
    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        process_deferred_releases(i, true);
    }

    // Shutdown only modules that completed initialization.
    if (initialized_module_count >= 8)
    {
        entity_pass::shutdown();
    }
    if (initialized_module_count >= 7)
    {
        ui_pass::shutdown();
    }
    if (initialized_module_count >= 6)
    {
        delight::shutdown();
    }
    if (initialized_module_count >= 5)
    {
        content::shutdown();
    }
    if (initialized_module_count >= 4)
    {
        upload::shutdown();
    }
    if (initialized_module_count >= 3)
    {
        fx::shutdown();
    }
    if (initialized_module_count >= 2)
    {
        gpass::shutdown();
    }
    if (initialized_module_count >= 1)
    {
        shaders::shutdown();
    }
    initialized_module_count = 0;

    for (Readback &readback : readbacks)
    {
        release(readback.buffer);
    }
    readbacks.clear();
    for (Readback &readback : finished_readbacks)
    {
        release(readback.buffer);
    }
    finished_readbacks.clear();
    new_offscreen_surfaces.clear();

    release(dxgi_factory);

    for (u32 i{0}; i < frame_buffer_count; ++i)
    {
        constant_buffers[i].release();
    }

    // NOTE: some modules free their descriptors when they shutdown.
    //       We process those by calling process_deferred_free once more.
    rtv_desc_heap.process_deferred_free(0);
    dsv_desc_heap.process_deferred_free(0);
    srv_desc_heap.process_deferred_free(0);
    uav_desc_heap.process_deferred_free(0);

    rtv_desc_heap.release();
    dsv_desc_heap.release();
    srv_desc_heap.release();
    uav_desc_heap.release();

    // NOTE: some types only use deferred release for their resources during
    //       shutdown/reset/clear. To finally release these resources we call
    //       process_deferred_releases once more.
    process_deferred_releases(0, true);

#ifdef _DEBUG
    if (main_device)
    {
        {
            ComPtr<ID3D12InfoQueue> info_queue;
            DXCall(main_device->QueryInterface(IID_PPV_ARGS(&info_queue)));
            info_queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, false);
            info_queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_WARNING, false);
            info_queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, false);
        }

        stop_validation_logging();
        const ValidationStats stats{graphics::validation_stats()};
        log::info(
            log::Category::d3d12, "D3D12 validation: {} errors, {} warnings", stats.error_count, stats.warning_count);

        ComPtr<ID3D12DebugDevice2> debug_device;
        DXCall(main_device->QueryInterface(IID_PPV_ARGS(&debug_device)));
        release(main_device);
        DXCall(
            debug_device->ReportLiveDeviceObjects(D3D12_RLDO_SUMMARY | D3D12_RLDO_DETAIL | D3D12_RLDO_IGNORE_INTERNAL));
    }
#endif

    release(main_device);
    release(d3d12_device_factory);
    release(d3d12_sdk_config);
}

auto set_option(const RendererOption option, const void *const parameter, [[maybe_unused]] const u32 parameter_size)
    -> void
{
    assert(option < RendererOption::count);
    assert(parameter && parameter_size);

    switch (option)
    {
        case RendererOption::vsync:
        {
            assert(parameter_size == sizeof(bool));
            const bool enable{*static_cast<const bool *>(parameter)};
            options.enable_vsync = enable || !tearing_is_supported;
        }
        break;
        case RendererOption::raytracing:
        {
            assert(parameter_size == sizeof(bool));
            const bool enable{*static_cast<const bool *>(parameter)};
            options.enable_dxr = enable;
        }
        break;
        case RendererOption::msaa:
        {
            assert(parameter_size == sizeof(u32));
            const u32 msaa_samples{*static_cast<const u32 *>(parameter)};
            if (msaa_samples == 1 || msaa_samples == 2 || msaa_samples == 4 || msaa_samples == 8)
            {
                options.msaa_samples = msaa_samples;
            }
        }
        break;
        default: break;
    }
}

auto get_option(const RendererOption option, void *const parameter, [[maybe_unused]] const u32 parameter_size) -> void
{
    assert(option < RendererOption::count);
    assert(parameter && parameter_size);
    switch (option)
    {
        case RendererOption::vsync:
        {
            assert(parameter_size == sizeof(bool));
            *static_cast<bool *>(parameter) = options.enable_vsync;
        }
        break;
        case RendererOption::raytracing:
        {
            assert(parameter_size == sizeof(bool));
            *static_cast<bool *>(parameter) = options.enable_dxr;
        }
        break;
        case RendererOption::msaa:
        {
            assert(parameter_size == sizeof(u32));
            *static_cast<u32 *>(parameter) = options.msaa_samples;
        }
        break;
        default: break;
    }
}

auto device() -> id3d12_device *
{
    return main_device;
}

auto rtv_heap() -> DescriptorHeap &
{
    return rtv_desc_heap;
}

auto dsv_heap() -> DescriptorHeap &
{
    return dsv_desc_heap;
}

auto srv_heap() -> DescriptorHeap &
{
    return srv_desc_heap;
}

auto uav_heap() -> DescriptorHeap &
{
    return uav_desc_heap;
}

auto cbuffer() -> ConstantBuffer &
{
    return constant_buffers[current_frame_index()];
}

auto current_frame_index() -> u32
{
    return gfx_command.frame_index();
}

auto set_deferred_releases_flag(const u32 frame_idx) -> void
{
    const std::scoped_lock lock{deferred_releases_mutex};
    deferred_releases_flag[frame_idx] = 1;
}

auto allow_tearing() -> bool
{
    return tearing_is_supported;
}

auto vsync_enabled() -> bool
{
    return options.enable_vsync;
}

auto parallel_recording_enabled() -> bool
{
    return parallel_recording;
}

namespace
{

auto mark_new_offscreen_surface(const id::id_type id) -> void
{
    if (std::find(new_offscreen_surfaces.begin(), new_offscreen_surfaces.end(), id) == new_offscreen_surfaces.end())
    {
        new_offscreen_surfaces.push_back(id);
    }
}

// Drops the surface's readbacks without calling them. The GPU must be done with them.
auto drop_readbacks(const id::id_type surface_id) -> void
{
    std::erase_if(
        readbacks,
        [surface_id](Readback &readback)
        {
            if (readback.surface_id != surface_id)
            {
                return false;
            }
            release(readback.buffer);
            return true;
        });
}

// Records the copies of the surface's pending readbacks. Its texture is a render target before, and a copy source
// after if this returns true.
auto record_readbacks(
    id3d12_graphics_command_list *const cmd_list,
    const D3D12Surface &surface,
    const D3D12FrameInfo &info) -> bool
{
    bool copied{false};
    ID3D12Resource *const texture{surface.back_buffer()};
    for (Readback &readback : readbacks)
    {
        if (readback.surface_id != info.surface_id || readback.frame_index != u32_invalid_id)
        {
            continue;
        }

        const D3D12_RESOURCE_DESC texture_desc{texture->GetDesc()};
        main_device->GetCopyableFootprints(
            &texture_desc, 0, 1, 0, &readback.footprint, nullptr, nullptr, &readback.size);
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = readback.size;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc = {1, 0};
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        const HRESULT hr{main_device->CreateCommittedResource(
            &d3dx::heap_properties.readback_heap,
            D3D12_HEAP_FLAG_NONE,
            &desc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,
            IID_PPV_ARGS(&readback.buffer))};
        if (FAILED(hr))
        {
            readback.buffer = nullptr;
            if (readback.failed)
            {
                log::error(
                    log::Category::d3d12,
                    "Creating the readback buffer for surface {} failed: 0x{:08x}",
                    info.surface_id,
                    static_cast<u32>(hr));
            }
            readback.failed = true;
            // Tried again by the next frame that renders the surface.
            continue;
        }
        d3dx::set_name(readback.buffer, L"Readback Buffer");

        if (!copied)
        {
            d3dx::transition_resource(
                cmd_list, texture, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            copied = true;
        }
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = readback.buffer;
        destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        destination.PlacedFootprint = readback.footprint;
        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = texture;
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        source.SubresourceIndex = 0;
        cmd_list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        readback.width = surface.width();
        readback.height = surface.height();
        readback.frame_index = info.frame_index;
    }
    return copied;
}

// Takes the readbacks that the frame of frame_idx copied (its fence passed); call_finished_readbacks() calls them.
auto collect_finished_readbacks(const u32 frame_idx) -> void
{
    assert(finished_readbacks.empty());
    for (Readback &readback : readbacks)
    {
        if (readback.frame_index == frame_idx)
        {
            finished_readbacks.push_back(std::move(readback));
        }
    }
    std::erase_if(readbacks, [frame_idx](const Readback &readback) { return readback.frame_index == frame_idx; });
}

// Calls the collected readbacks after the frame's submit: a callback may request another readback, or remove or
// resize surfaces (a flush), so the pending readbacks and the frame's state may change meanwhile.
auto call_finished_readbacks() -> void
{
    for (Readback &readback : finished_readbacks)
    {
        const size_t row_values{static_cast<size_t>(readback.width) * 4};
        readback_pixels.resize(row_values * readback.height);
        const D3D12_RANGE read_range{0, static_cast<SIZE_T>(readback.size)};
        void *data{nullptr};
        if (SUCCEEDED(readback.buffer->Map(0, &read_range, &data)))
        {
            // The rows are D3D12_TEXTURE_DATA_PITCH_ALIGNMENT apart in the buffer, tightly packed in the image.
            const auto *const bytes{static_cast<const u8 *>(data) + readback.footprint.Offset};
            for (u32 row{0}; row < readback.height; ++row)
            {
                std::memcpy(
                    readback_pixels.data() + row * row_values,
                    bytes + static_cast<size_t>(row) * readback.footprint.Footprint.RowPitch,
                    row_values * sizeof(u16));
            }
            const D3D12_RANGE written{0, 0};
            readback.buffer->Unmap(0, &written);
            readback.callback({.width = readback.width, .height = readback.height, .pixels = readback_pixels});
        }
        release(readback.buffer);
    }
    finished_readbacks.clear();
}

// Moves the offscreen surfaces made or resized since the last frame to the readable state, before any surface
// samples them (their texture was cleared when it was created).
auto make_new_offscreen_surfaces_readable(id3d12_graphics_command_list *const cmd_list) -> void
{
    for (const id::id_type id : new_offscreen_surfaces)
    {
        if (!surfaces.contains(id) || !surfaces[id].back_buffer())
        {
            continue;
        }
        d3dx::transition_resource(
            cmd_list,
            surfaces[id].back_buffer(),
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    new_offscreen_surfaces.clear();
}

} // namespace

auto create_surface(const platform::Window window) -> Surface
{
    const SurfaceId id{surfaces.add(window)};
    if (!surfaces[id].create_swap_chain(dxgi_factory, gfx_command.command_queue()))
    {
        log::error(
            log::Category::d3d12,
            "The D3D12 surface of window {} could not be created.",
            static_cast<id::id_type>(window.get_id()));
        surfaces.remove(id);
        return Surface{};
    }
    return Surface{id};
}

auto create_offscreen_surface(const u32 width, const u32 height) -> Surface
{
    const SurfaceId id{surfaces.add(width, height)};
    if (!surfaces[id].create_offscreen())
    {
        log::error(log::Category::d3d12, "The offscreen surface {}x{} could not be created.", width, height);
        surfaces.remove(id);
        return Surface{};
    }
    mark_new_offscreen_surface(id);
    return Surface{id};
}

auto is_offscreen_surface(const SurfaceId id) -> bool
{
    return surfaces.contains(id) && surfaces[id].is_offscreen();
}

auto offscreen_surface_srv(const SurfaceId id) -> u32
{
    return d3d12::core::is_offscreen_surface(id) ? surfaces[id].offscreen_srv().index : u32_invalid_id;
}

auto request_readback(const SurfaceId id, readback_callback callback) -> bool
{
    if (!d3d12::core::is_offscreen_surface(id))
    {
        return false;
    }
    readbacks.push_back({.surface_id = id, .callback = std::move(callback)});
    return true;
}

auto request_pick(const SurfaceId id, const u32 x, const u32 y, pick_callback callback) -> bool
{
    if (!surfaces.contains(id))
    {
        return false;
    }
    entity_pass::request_pick(id, x, y, std::move(callback));
    return true;
}

auto remove_surface(const SurfaceId id) -> void
{
    gfx_command.flush();
    drop_readbacks(id);
    std::erase(new_offscreen_surfaces, static_cast<id::id_type>(id));
    entity_pass::remove_surface(id);
    gpass::remove_surface(id);
    surfaces.remove(id);
}

auto resize_surface(const SurfaceId id, const u32 width, const u32 height) -> void
{
    // An offscreen surface's old texture is released once the frames that use it are done: no flush.
    if (surfaces[id].is_offscreen())
    {
        if (surfaces[id].resize_offscreen(width, height))
        {
            mark_new_offscreen_surface(id);
        }
        return;
    }
    gfx_command.flush();
    surfaces[id].resize();
}

auto surface_width(const SurfaceId id) -> u32
{
    return surfaces[id].width();
}

auto surface_height(const SurfaceId id) -> u32
{
    return surfaces[id].height();
}

// The frame's state: the descriptor heap, the viewport and the scissor. A command list inherits nothing, so every
// list of the frame sets them.
auto set_frame_state(id3d12_graphics_command_list *const cmd_list) -> void
{
    ID3D12DescriptorHeap *const heaps[]{srv_desc_heap.heap()};
    cmd_list->SetDescriptorHeaps(1, &heaps[0]);
    cmd_list->RSSetViewports(1, &current_viewport);
    cmd_list->RSSetScissorRects(1, &current_scissor_rect);
}

// The command lists of the threads that record the batches:
// - prepare_thread_command_lists(): called by the recording thread before it starts the jobs; creates the lists for
//   the workers and the frame thread.
// - begin_thread_command_list(): called from a job; returns the calling thread's command list for the current frame,
//   with the frame's state set. The caller closes it.
// - execute_thread_command_lists(): called by the recording thread; queues the lists and continues the frame in
//   another of its command lists.
auto prepare_thread_command_lists() -> void
{
    const u32 slots{jobs::worker_count() + 1};
    while (thread_command_lists.size() < slots)
    {
        auto lists{std::make_unique<ThreadCommandLists>()};
        for (u32 i{0}; i < frame_buffer_count; ++i)
        {
            DXCall(main_device->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&lists->allocators[i])));
            d3dx::set_name(
                lists->allocators[i],
                L"Thread Command Allocator",
                thread_command_lists.size() * frame_buffer_count + i);
        }
        thread_command_lists.emplace_back(std::move(lists));
    }
}

auto reset_thread_command_lists(const u32 frame_idx) -> void
{
    for (const std::unique_ptr<ThreadCommandLists> &lists : thread_command_lists)
    {
        DXCall(lists->allocators[frame_idx]->Reset());
        lists->used[frame_idx] = 0;
    }
}

auto release_thread_command_lists() -> void
{
    for (const std::unique_ptr<ThreadCommandLists> &lists : thread_command_lists)
    {
        for (u32 i{0}; i < frame_buffer_count; ++i)
        {
            for (id3d12_graphics_command_list *&list : lists->lists[i])
            {
                release(list);
            }
            release(lists->allocators[i]);
        }
    }
    thread_command_lists.clear();
}

auto begin_thread_command_list(const u32 surface_width, const u32 surface_height) -> id3d12_graphics_command_list *
{
    const u32 worker{jobs::worker_index()};
    const u32 slot{worker == u32_invalid_id ? jobs::worker_count() : worker};
    assert(slot < thread_command_lists.size() && "Call prepare_thread_command_lists() before recording in jobs.");
    ThreadCommandLists &lists{*thread_command_lists[slot]};
    const u32 frame_idx{gfx_command.frame_index()};
    ID3D12CommandAllocator *const allocator{lists.allocators[frame_idx]};

    utl::vector<id3d12_graphics_command_list *> &frame_lists{lists.lists[frame_idx]};
    const u32 index{lists.used[frame_idx]++};
    if (index == frame_lists.size())
    {
        // A new list is created recording.
        id3d12_graphics_command_list *list{nullptr};
        const HRESULT hr{
            main_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, IID_PPV_ARGS(&list))};
        if (FAILED(hr) || list == nullptr)
        {
            log::error(log::Category::d3d12, "CreateCommandList failed: 0x{:08x}", static_cast<u32>(hr));
            return nullptr;
        }
        d3dx::set_name(list, L"Thread Command List", slot * frame_buffer_count + index);
        frame_lists.push_back(list);
    }
    else
    {
        DXCall(frame_lists[index]->Reset(allocator, nullptr));
    }

    id3d12_graphics_command_list *const cmd_list{frame_lists[index]};
    // The surface's viewport: the jobs of several surfaces record at the same time.
    const D3D12_VIEWPORT viewport{
        .TopLeftX = 0.f,
        .TopLeftY = 0.f,
        .Width = static_cast<f32>(surface_width),
        .Height = static_cast<f32>(surface_height),
        .MinDepth = 0.f,
        .MaxDepth = 1.f};
    const D3D12_RECT scissor_rect{0, 0, static_cast<s32>(surface_width), static_cast<s32>(surface_height)};
    ID3D12DescriptorHeap *const heaps[]{srv_desc_heap.heap()};
    cmd_list->SetDescriptorHeaps(1, &heaps[0]);
    cmd_list->RSSetViewports(1, &viewport);
    cmd_list->RSSetScissorRects(1, &scissor_rect);
    return cmd_list;
}

auto execute_thread_command_lists(id3d12_graphics_command_list *const *const lists, const u32 count) -> void
{
    gfx_command.queue_and_continue(lists, count);
    set_frame_state(gfx_command.command_list());
}

namespace
{

// A surface being rendered in this frame: its surface, its frame info and its UI.
struct SurfaceRecording
{
    const D3D12Surface *surface{nullptr};
    D3D12FrameInfo info{};
    const UiDrawData *ui{nullptr};
    Outline outline{};
    // The surface's jobs in the frame's job list.
    u32 first_job{0};
    u32 job_count{0};
};

// Kept between frames (no allocation).
utl::vector<SurfaceRecording> recordings;
// The surfaces to present at the end of the frame.
utl::vector<const D3D12Surface *> presented_surfaces;

// The surface's commands in the frame's command list.
auto record_surface(const SurfaceRecording &recording) -> void
{
    const D3D12Surface &surface{*recording.surface};
    const D3D12FrameInfo &d3d12_info{recording.info};
    ID3D12Resource *const current_back_buffer{surface.back_buffer()};
    // NOTE: the gpass passes may continue the frame in another command list (the parallel recording): the list is
    // taken again after them.
    id3d12_graphics_command_list *cmd_list{gfx_command.command_list()};

    d3dx::D3D12ResourceBarrier &barriers{resource_barriers};

    // Record commands
    current_viewport = surface.viewport();
    current_scissor_rect = surface.scissor_rect();
    ID3D12DescriptorHeap *const heaps[]{srv_desc_heap.heap()};
    cmd_list->SetDescriptorHeaps(1, &heaps[0]);

    cmd_list->RSSetViewports(1, &current_viewport);
    cmd_list->RSSetScissorRects(1, &current_scissor_rect);

    // An offscreen surface's texture is readable by shaders between its frames.
    const D3D12_RESOURCE_STATES idle_state{
        surface.is_offscreen() ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_PRESENT};

    // Depth prepass
    barriers.add(
        current_back_buffer, idle_state, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY);
    gpass::add_transitions_for_depth_prepass(barriers, d3d12_info);
    barriers.apply(cmd_list);
    gpass::set_render_targets_for_depth_prepass(cmd_list, d3d12_info);
    gpass::depth_prepass(cmd_list, d3d12_info);
    cmd_list = gfx_command.command_list();

    // Geometry and lighting pass
    gpass::add_transitions_for_gpass(barriers, d3d12_info);
    {
        const d3dx::ScopedMarker marker{cmd_list, L"Light culling"};
        delight::cull_lights(cmd_list, d3d12_info, barriers);
    }
    barriers.apply(cmd_list);
    gpass::set_render_targets_for_gpass(cmd_list, d3d12_info);
    gpass::render(cmd_list, d3d12_info);
    cmd_list = gfx_command.command_list();
    entity_pass::record_picks(cmd_list, d3d12_info);
    cmd_list->RSSetViewports(1, &current_viewport);
    cmd_list->RSSetScissorRects(1, &current_scissor_rect);

    // Post-process
    gpass::add_transitions_for_post_process(barriers, d3d12_info);
    barriers.add(
        current_back_buffer, idle_state, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_BARRIER_FLAG_END_ONLY);
    barriers.apply(cmd_list);
    // Will write to the current back buffer, so back buffer is a render target
    {
        const d3dx::ScopedMarker marker{cmd_list, L"Post-process"};
        fx::post_process(cmd_list, d3d12_info, surface.rtv());
    }
    entity_pass::record_outline(cmd_list, d3d12_info, recording.outline, surface.rtv());
    if (recording.ui)
    {
        const d3dx::ScopedMarker marker{cmd_list, L"UI"};
        ui_pass::record(cmd_list, *recording.ui, d3d12_info, surface.rtv());
        // The UI pass sets its own viewport and scissor rectangles.
        cmd_list->RSSetViewports(1, &current_viewport);
        cmd_list->RSSetScissorRects(1, &current_scissor_rect);
    }
    // After the post-process and the UI. An offscreen surface goes back to the readable state; a readback's copy
    // leaves it in the copy-source state until the transition below.
    if (surface.is_offscreen())
    {
        const bool copied{!readbacks.empty() && record_readbacks(cmd_list, surface, d3d12_info)};
        d3dx::transition_resource(
            cmd_list,
            current_back_buffer,
            copied ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        return;
    }
    d3dx::transition_resource(
        cmd_list, current_back_buffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
}

} // namespace

auto render_frame(const std::span<const SurfaceFrame> frames) -> void
{
    // Wait for the GPU to finish with the command allocator and
    // reset the allocator once the GPU is done with it.
    // This frees the memory that was used to store commands.
    gfx_command.begin_frame();

    const u32 frame_idx{current_frame_index()};

    // Reset (clear) the global constant buffer for the current frame.
    ConstantBuffer &cbuffer{constant_buffers[frame_idx]};
    cbuffer.clear();

    if (deferred_releases_flag[frame_idx])
    {
        process_deferred_releases(frame_idx);
    }

    // The readbacks copied by the frame that used this frame index before: its fence passed in begin_frame().
    if (!readbacks.empty())
    {
        collect_finished_readbacks(frame_idx);
    }
    entity_pass::collect_finished_picks(frame_idx);

    // The frame's batch command lists aren't in use anymore.
    reset_thread_command_lists(frame_idx);

    // The surfaces' caches: the collection fills them.
    for (const SurfaceFrame &frame : frames)
    {
        gpass::add_surface(frame.surface.get_id());
    }

    // The collection: the surfaces gather their render items' content in jobs.
    const frame_clock::time_point collect_start{frame_clock::now()};
    utl::vector<u64> collected_bytes(frames.size());
    jobs::parallel_for(
        static_cast<u32>(frames.size()),
        1,
        [&frames, &collected_bytes](const u32 begin, const u32 end)
        {
            for (u32 i{begin}; i < end; ++i)
            {
                collected_bytes[i] = gpass::collect_render_items(frames[i].info, frames[i].surface.get_id());
            }
        });

    // The frame's constant buffer: the surfaces' items, the UI and the rest of the frame (the global data, the
    // culling, the post-process).
    u64 constant_bytes{other_constant_bytes};
    for (const u64 bytes : collected_bytes)
    {
        constant_bytes += bytes;
    }
    for (const SurfaceFrame &frame : frames)
    {
        constant_bytes += ui_pass::frame_bytes(frame.ui);
    }
    cbuffer.reserve(constant_bytes);

    // Preparation, one surface after another: the camera, the frame info, the render targets and the frame data.
    u32 render_items{0};
    u32 job_count{0};
    recordings.clear();
    recordings.resize(frames.size());
    presented_surfaces.clear();
    for (u32 i{0}; i < frames.size(); ++i)
    {
        const SurfaceId surface_id{frames[i].surface.get_id()};
        const D3D12Surface &surface{surfaces[surface_id]};
        SurfaceRecording &recording{recordings[i]};
        recording.surface = &surface;
        recording.ui = frames[i].ui;
        recording.outline = frames[i].outline;

        camera::RenderCamera frame_camera{
            render::Camera{},
            {.x = 0.f, .y = 0.f, .z = 0.f},
            {.x = 0.f, .y = 0.f, .z = 1.f},
            {.x = 0.f, .y = 1.f, .z = 0.f}};
        if (const std::optional<camera::RenderCamera> found_camera{camera::camera_of(frames[i].info.camera_entity)})
        {
            frame_camera = *found_camera;
        }

        recording.info = get_d3d12_frame_info(frames[i].info, frame_camera, cbuffer, surface, surface_id, frame_idx);

        gpass::set_size(recording.info);
        entity_pass::prepare(recording.info, recording.outline);
        gpass::prepare_render_frame(recording.info);
        render_items += gpass::item_count(recording.info);
        light::update_light_buffers(recording.info);
        // The culling's buffers are resized before the frame is recorded.
        delight::prepare(recording.info);
        if (!surface.is_offscreen())
        {
            presented_surfaces.push_back(&surface);
        }

        recording.first_job = job_count;
        recording.job_count = gpass::plan_jobs(recording.info);
        job_count += recording.job_count;
    }

    // The job pass: every surface's frame data (the objects' and the materials' data) and the recording's batches,
    // in one parallel pass. It is timed on its own: the recording it does belongs to no other phase.
    const frame_clock::time_point jobs_start{frame_clock::now()};
    if (job_count)
    {
        // The jobs that record the batches need a command list of their own.
        prepare_thread_command_lists();
        jobs::parallel_for(
            job_count,
            1,
            [](const u32 begin, const u32 end)
            {
                u32 r{0};
                for (u32 job{begin}; job < end; ++job)
                {
                    while (job >= recordings[r].first_job + recordings[r].job_count)
                    {
                        ++r;
                    }
                    gpass::run_job(recordings[r].info, job - recordings[r].first_job);
                }
            });
    }
    const f32 collect_ms{ms_since(collect_start)};
    const f32 jobs_ms{ms_since(jobs_start)};

    // The surfaces' passes, one surface after another. New offscreen surfaces are made readable before any surface
    // samples them.
    const frame_clock::time_point record_start{frame_clock::now()};
    if (!new_offscreen_surfaces.empty())
    {
        make_new_offscreen_surfaces_readable(gfx_command.command_list());
    }
    for (const SurfaceRecording &recording : recordings)
    {
        record_surface(recording);
    }
    const f32 record_ms{ms_since(record_start)};

    // Done recording commands. Now execute commands, present every surface and
    // signal and increment the fence value for next frame.
    const frame_clock::time_point submit_start{frame_clock::now()};
    gfx_command.end_frame(std::span<const D3D12Surface *>{presented_surfaces.data(), presented_surfaces.size()});
    if (!finished_readbacks.empty())
    {
        call_finished_readbacks();
    }
    entity_pass::call_finished_picks();
    graphics::report_frame_timings(collect_ms, jobs_ms, record_ms, ms_since(submit_start), render_items);
}
}
