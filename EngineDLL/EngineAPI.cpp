// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "../ContentTools/ToolsCommon.h"
#include "Common.h"
#include "CommonHeaders.h"
#include "Components/Entity.h"
#include "Components/Geometry.h"
#include "Components/Script.h"
#include "Components/Transform.h"
#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "Graphics/Renderer.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"
#include "ShaderCompilation.h"
#include "Utilities/IOStream.h"
#include "Utilities/Threading.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>

#include <cstring>
#include <mutex>
#include <string_view>
#include <vector>

using namespace primal;

namespace
{
HMODULE game_code_dll{nullptr};
using get_script_creator_function = primal::script::detail::script_creator (*)(size_t);
get_script_creator_function get_script_creator{nullptr};
using get_script_names_function = LPSAFEARRAY (*)(void);
get_script_names_function get_script_names{nullptr};

struct ViewportSurface : public graphics::RenderSurface
{
    graphics::Camera camera{};
    utl::vector<id::id_type> geometry_ids{};
};

utl::vector<ViewportSurface> surfaces;
utl::vector<u8> frame_info_buffer;

struct EngineInitError
{
    enum class ErrorCode : u32
    {
        succeeded = 0,
        unknown,
        shader_compilation,
        graphics,
    };
};

// What DrainLog() writes in front of every message. The editor reads it field by field (EngineAPI.cs).
struct LogMessageHeader
{
    u64 sequence;
    u64 time_ns;
    u32 line;
    u32 thread;
    u32 level;    // log::Level
    u32 category; // log::Category
    u32 text_size;
    u32 file_size;
};

static_assert(sizeof(LogMessageHeader) == 40);

struct ShaderData
{
    u32 type;
    u32 code_size;
    u32 byte_code_size;
    u32 errors_size;
    u32 assembly_size;
    u32 hash_size;
    u8 *code;
    u8 *byte_code_error_assembly_hash;
    const char *function_name;
    const char *extra_args;
};

struct ShaderGroupData
{
    u32 type;
    u32 count;
    u32 data_size;
    u8 *data;
};

bool tracking{false};

auto track_mouse(const HWND hwnd) -> void
{
    TRACKMOUSEEVENT tme;
    tme.cbSize = sizeof(TRACKMOUSEEVENT);
    tme.dwFlags = TME_HOVER | TME_LEAVE;
    tme.dwHoverTime = 10;
    tme.hwndTrack = hwnd;

    ::TrackMouseEvent(&tme);
}

// NOLINTNEXTLINE(modernize-use-trailing-return-type): Windows window procedure callback.
LRESULT WinProc(const HWND hwnd, const UINT msg, const WPARAM wparam, const LPARAM lparam)
{
    switch (msg)
    {
        case WM_MOUSEMOVE:
            if (!tracking)
            {
                track_mouse(hwnd);
                tracking = true;
            }
            break;
        case WM_MOUSELEAVE: tracking = false; break;
    }
    return ::DefWindowProc(hwnd, msg, wparam, lparam);
}

auto patch_material_data(u8 *const data) -> u8 *
{
    utl::BlobStreamReader blob{data};
    const u32 texture_count{blob.read<u32>()};
    if (texture_count)
    {
        id::id_type *const texture_ids{reinterpret_cast<id::id_type *>(const_cast<u8 *>(blob.position()))};
        blob.skip(sizeof(id::id_type) * texture_count);
        *reinterpret_cast<id::id_type **>(const_cast<u8 *>(blob.position())) = texture_ids;
    }

    return const_cast<u8 *>(blob.position());
}

auto calculate_thresholds(
    const game_entity::EntityId *const entity_ids,
    f32 *const thresholds,
    const u32 count,
    const u32 surface_id) -> void
{
    const game_entity::Entity camera{game_entity::EntityId{surfaces[surface_id].camera.entity_id()}};

    using namespace DirectX;
    math::v3 pos{camera.position()};
    const XMVECTOR camera_pos{XMLoadFloat3(&pos)};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(entity_ids[i]));
        pos = game_entity::Entity{entity_ids[i]}.position();
        const XMVECTOR entity_pos{XMLoadFloat3(&pos)};
        const XMVECTOR distance{XMVector3LengthEst(camera_pos - entity_pos)};
        XMStoreFloat(&thresholds[i], distance);
    }
}

auto create_one_game_entity(
    const math::v3 position,
    const math::v3 rotation,
    geometry::InitInfo *const geometry_info,
    const char *const script_name,
    const math::v3 scale = {1.f, 1.f, 1.f}) -> game_entity::Entity
{
    transform::InitInfo transform_info{};
    DirectX::XMVECTOR quat{DirectX::XMQuaternionRotationRollPitchYawFromVector(DirectX::XMLoadFloat3(&rotation))};
    math::v4a rot_quat{};
    DirectX::XMStoreFloat4A(&rot_quat, quat);
    std::memcpy(&transform_info.rotation[0], &rot_quat.x, sizeof(transform_info.rotation));
    std::memcpy(&transform_info.position[0], &position.x, sizeof(transform_info.position));
    std::memcpy(&transform_info.scale[0], &scale.x, sizeof(transform_info.scale));

    script::InitInfo script_info{};
    if (script_name)
    {
        script_info.script_creator = script::detail::get_script_creator(script::detail::string_hash()(script_name));
        assert(script_info.script_creator);
    }

    game_entity::EntityInfo entity_info{};
    entity_info.transform = &transform_info;
    entity_info.script = &script_info;
    entity_info.geometry = geometry_info;
    const game_entity::Entity ntt{game_entity::create(entity_info)};
    assert(ntt.is_valid());
    return ntt;
}

auto create_camera() -> graphics::Camera
{
    game_entity::Entity ntt{create_one_game_entity({0, 1, 10}, {0, -math::pi, 0}, nullptr, nullptr)};
    return graphics::create_camera(graphics::PerspectiveCameraInitInfo{ntt.get_id()});
}

auto remove_camera(graphics::Camera &camera) -> void
{
    const game_entity::EntityId id{camera.entity_id()};
    graphics::remove_camera(camera.get_id());
    camera = {};
    game_entity::remove(id);
}

}

extern utl::ticket_mutex mutex;

auto to_quat(math::v3 euler_angles, bool is_degrees) -> math::v4;

EDITOR_INTERFACE auto GetEngineVersion(int *const major, int *const minor, int *const revision) -> void
{
    *major = primal::version.major;
    *minor = primal::version.minor;
    *revision = primal::version.revision;
}

EDITOR_INTERFACE auto InitializeEngine() -> EngineInitError::ErrorCode
{
    log::initialize();
    while (!compile_shaders())
    {
        log::error(log::Category::tools, "Failed to compile the engine shaders.");
        // Pop up a message box allowing the user to retry compilation.
        if (::MessageBoxA(nullptr, "Failed to compile engine shaders.", "Shader Compilation Error", MB_RETRYCANCEL) !=
            IDRETRY)
        {
            return EngineInitError::ErrorCode::shader_compilation;
        }
    }

    if (!graphics::initialize(graphics::GraphicsPlatform::direct3d12))
    {
        return EngineInitError::ErrorCode::graphics;
    }

    // Create a light-set for uninitialized light-set keys in the editor
    graphics::create_light_set(0);

    return EngineInitError::ErrorCode::succeeded;
}

EDITOR_INTERFACE auto ShutdownEngine() -> void
{
    graphics::remove_light_set(0);
    graphics::shutdown();
    // The logger thread must have ended before this DLL is unloaded: a thread can't be joined while the loader
    // unloads a DLL. Messages logged from here on are written by their callers.
    log::shutdown();
}

// Copies the log messages that are newer than *cursor into 'buffer', oldest first, and sets *cursor to the last
// one copied: pass the same variable to the next call (start with 0). Returns the number of bytes written; 0 when
// there is nothing new. Each message is a LogMessageHeader followed by its text and its source file name (UTF-8,
// not terminated). A message that doesn't fit stays for the next call, so the buffer must hold at least one
// (sizeof(LogMessageHeader) + log::max_message_length + 260 bytes).
EDITOR_INTERFACE auto DrainLog(u8 *const buffer, const u32 buffer_size, u64 *const cursor) -> u32
{
    assert(buffer && cursor);
    static std::vector<log::StoredMessage> messages;
    static std::mutex drain_mutex;
    const std::scoped_lock lock{drain_mutex};

    messages.clear();
    log::read_recent(*cursor, messages);

    u32 written{0};
    for (const log::StoredMessage &message : messages)
    {
        // The file name without its folders (they are the build machine's).
        std::string_view file{message.file ? message.file : ""};
        if (const size_t separator{file.find_last_of("/\\")}; separator != std::string_view::npos)
        {
            file.remove_prefix(separator + 1);
        }
        file = file.substr(0, 260);

        const LogMessageHeader header{
            .sequence = message.sequence,
            .time_ns = message.time_ns,
            .line = message.line,
            .thread = message.thread,
            .level = static_cast<u32>(message.level),
            .category = static_cast<u32>(message.category),
            .text_size = static_cast<u32>(message.text.size()),
            .file_size = static_cast<u32>(file.size()),
        };

        const u64 size{sizeof(header) + message.text.size() + file.size()};
        if (size > buffer_size - written)
        {
            break;
        }

        u8 *at{buffer + written};
        std::memcpy(at, &header, sizeof(header));
        at += sizeof(header);
        // NOLINTBEGIN(bugprone-not-null-terminated-result): no terminators are wanted, the sizes are in the header.
        std::memcpy(at, message.text.data(), message.text.size());
        at += message.text.size();
        std::memcpy(at, file.data(), file.size());
        // NOLINTEND(bugprone-not-null-terminated-result)

        written += static_cast<u32>(size);
        *cursor = message.sequence;
    }

    return written;
}

EDITOR_INTERFACE auto LoadGameCodeDll(const char *const dll_path) -> u32
{
    if (game_code_dll)
    {
        return FALSE;
    }
    game_code_dll = ::LoadLibraryA(dll_path);
    assert(game_code_dll);

    get_script_creator =
        reinterpret_cast<get_script_creator_function>(::GetProcAddress(game_code_dll, "get_script_creator"));
    get_script_names = reinterpret_cast<get_script_names_function>(::GetProcAddress(game_code_dll, "get_script_names"));

    return (game_code_dll && get_script_creator && get_script_names) ? TRUE : FALSE;
}

EDITOR_INTERFACE auto UnloadGameCodeDll() -> u32
{
    if (!game_code_dll)
    {
        return FALSE;
    }
    assert(game_code_dll);
    [[maybe_unused]] int result{::FreeLibrary(game_code_dll)};
    assert(result);
    game_code_dll = nullptr;
    return TRUE;
}

EDITOR_INTERFACE auto GetScriptCreator(const char *const name) -> script::detail::script_creator
{
    return (game_code_dll && get_script_creator) ? get_script_creator(script::detail::string_hash()(name)) : nullptr;
}

EDITOR_INTERFACE auto GetScriptNames() -> LPSAFEARRAY
{
    return (game_code_dll && get_script_names) ? get_script_names() : nullptr;
}

EDITOR_INTERFACE auto CreateRenderSurface(const HWND host, const s32 width, const s32 height) -> u32
{
    std::lock_guard lock{mutex};

    assert(host);
    const platform::WindowInitInfo info{
        .callback = &WinProc,
        .parent = host,
        .width = width,
        .height = height,
    };
    ViewportSurface surface{};
    surface.window = platform::create_window(&info);
    surface.surface = graphics::create_surface(surface.window);
    surface.camera = create_camera();
    assert(surface.window.is_valid());
    surfaces.emplace_back(surface);
    return static_cast<u32>(surfaces.size()) - 1;
}

EDITOR_INTERFACE auto RemoveRenderSurface(const u32 id) -> void
{
    std::lock_guard lock{mutex};
    assert(id < surfaces.size());
    remove_camera(surfaces[id].camera);
    graphics::remove_surface(surfaces[id].surface.get_id());
    platform::remove_window(surfaces[id].window.get_id());
}

EDITOR_INTERFACE auto ResizeRenderSurface(const u32 id) -> void
{
    std::lock_guard lock{mutex};
    assert(id < surfaces.size());
    platform::Window &window{surfaces[id].window};
    window.resize(0, 0);
    surfaces[id].surface.resize(window.width(), window.height());
    surfaces[id].camera.aspect_ratio(static_cast<f32>(window.width()) / window.height());
}

EDITOR_INTERFACE auto GetWindowHandle(const u32 id) -> HWND
{
    std::lock_guard lock{mutex};
    assert(id < surfaces.size());
    return static_cast<HWND>(surfaces[id].window.handle());
}

EDITOR_INTERFACE auto CreateResource(u8 *const data, const content::AssetType::Type type) -> id::id_type
{
    u8 *const resource_data{type == content::AssetType::material ? patch_material_data(data) : data};

    assert(resource_data && type < content::AssetType::count);
    return content::create_resource(resource_data, type);
}

EDITOR_INTERFACE auto DestroyResource(const id::id_type id, const content::AssetType::Type type) -> void
{
    assert(id::is_valid(id) && type < content::AssetType::count);
    content::destroy_resource(id, type);
}

EDITOR_INTERFACE auto AddShaderGroup(const ShaderGroupData *const data) -> id::id_type
{
    assert(data && data->type < graphics::ShaderType::count && data->count && data->data_size && data->data);
    const u32 count{data->count};

    // data->data =
    // {
    //    u32 keys[count];
    //    struct{
    //      u64 bytecode_length;
    //      u8  hash[hash_length];
    //      u8  bytecode[bytecode_length];
    //    } blocks[count];
    // }
    //
    utl::BlobStreamReader blob{data->data};
    const u32 *const keys{reinterpret_cast<const u32 *>(blob.position())};
    blob.skip(count * sizeof(u32)); // skip keys

    const u8 **const shader_pointers{static_cast<const u8 **>(alloca(count * sizeof(u8 *)))};

    for (u32 i{0}; i < count; ++i)
    {

        // NOTE: byteCodeLength is a 64-bit value!
        const u32 block_size{
            sizeof(u64) + content::CompiledShader::hash_length + *reinterpret_cast<const u32 *>(blob.position())};
        shader_pointers[i] = blob.position();
        blob.skip(block_size);
    }

    assert(blob.position() == (data->data + data->data_size));

    return content::add_shader_group(shader_pointers, count, keys);
}

EDITOR_INTERFACE auto RemoveShaderGroup(const id::id_type id) -> void
{
    content::remove_shader_group(id);
}

EDITOR_INTERFACE auto CompileShader(ShaderData *const data) -> u32
{
    assert(data && data->code && data->code_size && data->function_name);
    ShaderFileInfo info{};
    info.function = data->function_name;
    info.type = static_cast<graphics::ShaderType::Type>(data->type);

    utl::vector<std::string> extra_args{split(data->extra_args, ';')};
    utl::vector<std::wstring> w_extra_args{};

    for (const auto &str : extra_args)
    {
        w_extra_args.emplace_back(to_wstring(str.c_str()));
    }

    const std::unique_ptr<u8[]> compiled_shader{compile_shader(info, data->code, data->code_size, w_extra_args, true)};

    if (!compiled_shader)
    {
        return FALSE;
    }

    u64 buffer_size{0};

    {
        utl::BlobStreamReader blob{compiled_shader.get()};
        data->byte_code_size = static_cast<u32>(blob.read<u64>());
        data->hash_size = content::CompiledShader::hash_length;
        blob.skip(data->hash_size + data->byte_code_size);
        data->errors_size = static_cast<u32>(blob.read<u64>());
        data->assembly_size = static_cast<u32>(blob.read<u64>());
        buffer_size = data->byte_code_size + data->hash_size + data->errors_size + data->assembly_size;
    }

    assert(buffer_size);

    data->byte_code_error_assembly_hash = static_cast<u8 *>(::CoTaskMemAlloc(buffer_size));
    assert(data->byte_code_error_assembly_hash);

    {
        utl::BlobStreamReader blob{compiled_shader.get()};
        blob.skip(sizeof(u64)); // skip the size of byte-code buffer.
        blob.read(&data->byte_code_error_assembly_hash[buffer_size - data->hash_size], data->hash_size);
        blob.read(data->byte_code_error_assembly_hash, data->byte_code_size);
        blob.skip(2 * sizeof(u64)); // skip the size of error and assembly buffers.
        blob.read(&data->byte_code_error_assembly_hash[data->byte_code_size], data->errors_size + data->assembly_size);
    }

    return TRUE;
}

EDITOR_INTERFACE auto SetGeometryIds(const u32 surface_id, const id::id_type *const geometry_ids, const u32 count)
    -> void
{
    std::lock_guard lock{mutex};
    assert(surface_id < surfaces.size());

    ViewportSurface &surface{surfaces[surface_id]};
    surface.geometry_ids.resize(count);

    if (count)
    {
        std::memcpy(surface.geometry_ids.data(), geometry_ids, count * sizeof(id::id_type));
    }
}

EDITOR_INTERFACE auto RenderFrame(const u32 surface_id, const id::id_type camera_id, const u64 light_set) -> void
{
    std::lock_guard lock{mutex};
    assert(surface_id < surfaces.size());

    const ViewportSurface &surface{surfaces[surface_id]};
    const u32 count{static_cast<u32>(surface.geometry_ids.size())};
    const u64 item_id_buffer_size{sizeof(id::id_type) * count};
    const u64 threshold_buffer_size{sizeof(f32) * count};
    const u64 entity_id_buffer_size{sizeof(game_entity::EntityId) * count};

    frame_info_buffer.resize(item_id_buffer_size + threshold_buffer_size + entity_id_buffer_size);

    id::id_type *item_ids{reinterpret_cast<id::id_type *>(frame_info_buffer.data())};
    f32 *thresholds{reinterpret_cast<f32 *>(frame_info_buffer.data() + item_id_buffer_size)};
    game_entity::EntityId *entity_ids{reinterpret_cast<game_entity::EntityId *>(
        frame_info_buffer.data() + item_id_buffer_size + threshold_buffer_size)};

    if (count)
    {
        const id::id_type *const geometry_ids{surface.geometry_ids.data()};
        geometry::get_entity_ids(geometry_ids, entity_ids, count);
        geometry::get_render_item_ids(geometry_ids, item_ids, count);
        calculate_thresholds(entity_ids, thresholds, count, surface_id);
    }

    graphics::FrameInfo info{};
    info.render_item_ids = item_ids;
    info.render_item_count = count;
    info.thresholds = thresholds;
    info.camera_id = !id::is_valid(camera_id) ? surface.camera.get_id() : graphics::CameraId{camera_id};
    info.light_set_key = light_set;

    surface.surface.render(info);
}

EDITOR_INTERFACE auto UpdateEditorCamera(
    const u32 surface_id,
    const f32 pos_x,
    const f32 pos_y,
    const f32 pos_z,
    const f32 rot_x,
    const f32 rot_y,
    const f32 rot_z) -> void
{
    std::lock_guard lock{mutex};
    assert(surface_id < surfaces.size());
    const id::id_type entity_id{surfaces[surface_id].camera.entity_id()};
    assert(id::is_valid(entity_id));
    transform::ComponentCache cache{};
    cache.position = {pos_x, pos_y, pos_z};
    cache.rotation = to_quat({rot_x, rot_y, rot_z}, false);
    cache.flags = transform::ComponentFlags::position | transform::ComponentFlags::rotation;
    cache.id = transform::TransformId{entity_id};

    transform::update(&cache, 1);
}

EDITOR_INTERFACE auto SetCameraRange(const u32 surface_id, const f32 near_z, const f32 far_z) -> void
{
    std::lock_guard lock{mutex};
    assert(near_z > 0 && far_z >= near_z);
    assert(surface_id < surfaces.size());
    surfaces[surface_id].camera.range(near_z, far_z);
}

EDITOR_INTERFACE auto SetCameraFoV(const u32 surface_id, const f32 fov) -> void
{
    std::lock_guard lock{mutex};
    assert(fov > 0);
    assert(surface_id < surfaces.size());
    const f32 field_of_view{fov * (1.f / 180.f)};
    surfaces[surface_id].camera.field_of_view(field_of_view);
}

EDITOR_INTERFACE auto CreateLightSet(const char *const light_set_key) -> u64
{
    std::lock_guard lock{mutex};
    assert(light_set_key && light_set_key[0]);
    const u64 key{std::hash<std::string>()(light_set_key)};
    graphics::create_light_set(key);
    return key;
}

EDITOR_INTERFACE auto RemoveLightSet(const u64 light_set_key) -> void
{
    std::lock_guard lock{mutex};
    graphics::remove_light_set(light_set_key);
}

// data = {
//  u32         type;
//  f32         intensity;
//  math::v3    color;
//  u32         is_enabled;
//  math::u32v3 diffuse, specular, brdf_lut; (texture ids for ambient lights)
//  f32         range; (for point and spot lights)
//  math::v3    attenuation; (for point and spot lights)
//  f32         umbra; (for spot lights)
//  f32         penumbra; (for spot lights)
// }
//
EDITOR_INTERFACE auto CreateLight(
    const id::id_type entity_id,
    const u64 light_set_key,
    const u8 *const data,
    [[maybe_unused]] const u32 data_size) -> id::id_type
{
    std::lock_guard lock{mutex};
    assert(id::is_valid(entity_id) && data && data_size);
    utl::BlobStreamReader blob{data};
    graphics::LightInitInfo info{};
    info.light_set_key = light_set_key;
    info.entity_id = entity_id;
    info.type = static_cast<graphics::Light::Type>(blob.read<id::id_type>());
    info.intensity = blob.read<f32>();
    info.color = {blob.read<f32>(), blob.read<f32>(), blob.read<f32>()};
    info.is_enabled = blob.read<u32>() != 0;

    if (info.type == graphics::Light::ambient)
    {
        info.ambient_params.diffuse_texture_id = blob.read<id::id_type>();
        info.ambient_params.specular_texture_id = blob.read<id::id_type>();
        info.ambient_params.brdf_lut_texture_id = blob.read<id::id_type>();
    }
    else if (info.type == graphics::Light::point)
    {
        info.point_params.range = blob.read<f32>();
        info.point_params.attenuation = {blob.read<f32>(), blob.read<f32>(), blob.read<f32>()};
    }
    else if (info.type == graphics::Light::spot)
    {
        info.spot_params.range = blob.read<f32>();
        info.spot_params.attenuation = {blob.read<f32>(), blob.read<f32>(), blob.read<f32>()};
        info.spot_params.umbra = blob.read<f32>() * math::to_rad;
        info.spot_params.penumbra = blob.read<f32>() * math::to_rad;
    }

    return graphics::create_light(info).get_id();
}

EDITOR_INTERFACE auto RemoveLight(const id::id_type light_id, const u64 light_set_key) -> void
{
    std::lock_guard lock{mutex};
    assert(id::is_valid(light_id));
    graphics::remove_light(graphics::LightId{light_id}, light_set_key);
}

EDITOR_INTERFACE auto GetLightIsEnabled(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    u32 *const is_enabled,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && is_enabled && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        is_enabled[i] = light.is_enabled() ? 1 : 0;
    }
}

EDITOR_INTERFACE auto GetLightIntensity(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    f32 *const intensities,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && intensities && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        intensities[i] = light.intensity();
    }
}

EDITOR_INTERFACE auto GetLightRange(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    f32 *const ranges,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && ranges && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        ranges[i] = light.range();
    }
}

EDITOR_INTERFACE auto GetLightConeAngles(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    f32 *const umbras,
    f32 *const penumbras,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && umbras && penumbras && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        umbras[i] = light.umbra() * math::to_deg;
        penumbras[i] = light.penumbra() * math::to_deg;
    }
}

EDITOR_INTERFACE auto GetLightColor(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    f32 *const r,
    f32 *const g,
    f32 *const b,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && r && g && b && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        const math::v3 color{light.color()};
        r[i] = color.x;
        g[i] = color.y;
        b[i] = color.z;
    }
}

EDITOR_INTERFACE auto GetLightAttenuation(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    f32 *const a,
    f32 *const b,
    f32 *const c,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && a && b && c && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        const math::v3 attenuation{light.attenuation()};
        a[i] = attenuation.x;
        b[i] = attenuation.y;
        c[i] = attenuation.z;
    }
}

EDITOR_INTERFACE auto SetLightIsEnabled(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    const u32 *const is_enabled,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && is_enabled && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        light.is_enabled(is_enabled[i] != 0);
    }
}

EDITOR_INTERFACE auto SetLightIntensity(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    const f32 *const intensities,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && intensities && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        light.intensity(intensities[i]);
    }
}

EDITOR_INTERFACE auto SetLightRange(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    const f32 *const ranges,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && ranges && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        light.range(ranges[i]);
    }
}

EDITOR_INTERFACE auto SetLightConeAngles(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    const f32 *const umbras,
    const f32 *const penumbras,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && umbras && penumbras && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        light.cone_angles(umbras[i] * math::to_rad, penumbras[i] * math::to_rad);
    }
}

EDITOR_INTERFACE auto SetLightColor(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    const f32 *const r,
    const f32 *const g,
    const f32 *const b,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && r && g && b && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        light.color({r[i], g[i], b[i]});
    }
}

EDITOR_INTERFACE auto SetLightAttenuation(
    const id::id_type *const ids,
    const u64 *const light_set_keys,
    const f32 *const a,
    const f32 *const b,
    const f32 *const c,
    const u32 count) -> void
{
    std::lock_guard lock{mutex};
    assert(ids && light_set_keys && a && b && c && count);

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        graphics::Light light{graphics::LightId{ids[i]}, light_set_keys[i]};
        light.attenuation({a[i], b[i], c[i]});
    }
}
