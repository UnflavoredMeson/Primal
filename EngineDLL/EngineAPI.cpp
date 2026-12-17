// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "../ContentTools/ToolsCommon.h"
#include "Common.h"
#include "CommonHeaders.h"
#include "Components/Entity.h"
#include "Components/Script.h"
#include "Components/Transform.h"
#include "Content/ContentToEngine.h"
#include "Core/Log.h"
#include "EngineAPI/Reflection.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "Platform/Platform.h"
#include "Platform/PlatformTypes.h"
#include "ShaderCompilation.h"
#include "Utilities/IOStream.h"
#include "Utilities/MathSimd.h"
#include "Utilities/Threading.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>
#include <objbase.h>

#include <cstring>
#include <mutex>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using namespace primal;

namespace
{
HMODULE game_code_dll{nullptr};

struct ViewportSurface : public graphics::RenderSurface
{
    id::id_type camera_entity{id::invalid_id};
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
    const game_entity::Entity camera{game_entity::EntityId{surfaces[surface_id].camera_entity}};

    math::v3 pos{camera.position()};
    const math::vec camera_pos{math::load(pos)};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(entity_ids[i]));
        pos = game_entity::Entity{entity_ids[i]}.position();
        const math::vec entity_pos{math::load(pos)};
        const math::vec distance{math::length_est3(math::subtract(camera_pos, entity_pos))};
        math::store(thresholds[i], distance);
    }
}

auto get_entity_ids(const id::id_type *const geometry_ids, game_entity::EntityId *const entity_ids, const u32 count)
    -> void
{
    assert(geometry_ids && entity_ids && count);
    for (u32 i{0}; i < count; ++i)
    {
        entity_ids[i] = game_entity::EntityId{id::invalid_id};
    }
    game_entity::world().each<const render::MeshRenderer>(
        [geometry_ids, entity_ids, count](const ecs::entity_id entity, const render::MeshRenderer &mesh)
        {
            for (u32 i{0}; i < count; ++i)
            {
                if (mesh.geometry == geometry_ids[i])
                {
                    entity_ids[i] = game_entity::EntityId{entity};
                }
            }
        });
}

auto get_render_item_ids(const id::id_type *const geometry_ids, id::id_type *const item_ids, const u32 count) -> void
{
    assert(geometry_ids && item_ids && count);
    utl::vector<game_entity::EntityId> entity_ids;
    entity_ids.resize(count);
    get_entity_ids(geometry_ids, entity_ids.data(), count);
    for (u32 i{0}; i < count; ++i)
    {
        item_ids[i] = id::is_valid(entity_ids[i]) ? graphics::scene::render_item_of(entity_ids[i]) : id::invalid_id;
    }
}

auto create_one_game_entity(
    const math::v3 position,
    const math::v3 rotation,
    const math::v3 scale = {.x = 1.f, .y = 1.f, .z = 1.f}) -> game_entity::Entity
{
    transform::InitInfo transform_info{};
    const math::v4 rot_quat{math::to_v4(math::quat_from_euler(math::load(rotation)))};
    std::memcpy(&transform_info.rotation[0], &rot_quat.x, sizeof(transform_info.rotation));
    std::memcpy(&transform_info.position[0], &position.x, sizeof(transform_info.position));
    std::memcpy(&transform_info.scale[0], &scale.x, sizeof(transform_info.scale));

    game_entity::EntityInfo entity_info{};
    entity_info.transform = &transform_info;
    const game_entity::Entity ntt{game_entity::create(entity_info)};
    assert(ntt.is_valid());
    return ntt;
}

auto create_camera() -> id::id_type
{
    game_entity::Entity const ntt{create_one_game_entity({.x = 0, .y = 1, .z = 10}, {.x = 0, .y = -math::pi, .z = 0})};
    game_entity::world().add(ntt.get_id(), render::Camera{});
    return ntt.get_id();
}

auto remove_camera(id::id_type &camera_entity) -> void
{
    game_entity::remove(game_entity::EntityId{camera_entity});
    camera_entity = id::invalid_id;
}

enum class LightType : u32
{
    directional,
    point,
    spot,
    ambient,
};

template <class F>
auto read_light(const ecs::World &world, const id::id_type entity, F &&function) -> void
{
    if (const auto *directional{world.get<render::DirectionalLight>(entity)})
    {
        function(*directional);
        return;
    }
    if (const auto *point{world.get<render::PointLight>(entity)})
    {
        function(*point);
        return;
    }
    if (const auto *spot{world.get<render::SpotLight>(entity)})
    {
        function(*spot);
        return;
    }
    if (const auto *ambient{world.get<render::AmbientLight>(entity)})
    {
        function(*ambient);
    }
}

template <class F>
auto write_light(ecs::World &world, const id::id_type entity, F &&function) -> void
{
    if (auto *directional{world.write<render::DirectionalLight>(entity)})
    {
        function(*directional);
        return;
    }
    if (auto *point{world.write<render::PointLight>(entity)})
    {
        function(*point);
        return;
    }
    if (auto *spot{world.write<render::SpotLight>(entity)})
    {
        function(*spot);
        return;
    }
    if (auto *ambient{world.write<render::AmbientLight>(entity)})
    {
        function(*ambient);
    }
}

}

extern utl::ticket_mutex mutex;

auto to_quat(const math::v3 euler_angles, const bool is_degrees) -> math::v4;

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

    return EngineInitError::ErrorCode::succeeded;
}

EDITOR_INTERFACE auto ShutdownEngine() -> void
{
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
            .level = std::to_underlying(message.level),
            .category = std::to_underlying(message.category),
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
    reflect::begin_library_load();
    game_code_dll = ::LoadLibraryA(dll_path);
    reflect::end_library_load();
    return game_code_dll ? TRUE : FALSE;
}

EDITOR_INTERFACE auto UnloadGameCodeDll() -> u32
{
    if (!game_code_dll)
    {
        return FALSE;
    }
    assert(game_code_dll);
    script::end_game_scripts();
    reflect::release_library_types();
    log::flush();
    [[maybe_unused]] int const result{::FreeLibrary(game_code_dll)};
    assert(result);
    game_code_dll = nullptr;
    return TRUE;
}

EDITOR_INTERFACE auto CreateRenderSurface(const HWND host, const s32 width, const s32 height) -> u32
{
    const std::scoped_lock lock{mutex};

    assert(host);
    const platform::NativeWindowHandle parent_handle{
        .kind = platform::NativeWindowHandle::Kind::win32,
        .display = reinterpret_cast<void *>(::GetModuleHandleW(nullptr)),
        .window = reinterpret_cast<u64>(host)};
    const platform::WindowInitInfo info{
        .parent = &parent_handle,
        .width = width,
        .height = height,
    };
    ViewportSurface surface{};
    surface.window = platform::create_window(&info);
    surface.surface = graphics::create_surface(surface.window);
    surface.camera_entity = create_camera();
    assert(surface.window.is_valid());
    surfaces.emplace_back(surface);
    return static_cast<u32>(surfaces.size()) - 1;
}

EDITOR_INTERFACE auto RemoveRenderSurface(const u32 id) -> void
{
    const std::scoped_lock lock{mutex};
    assert(id < surfaces.size());
    remove_camera(surfaces[id].camera_entity);
    graphics::remove_surface(surfaces[id].surface.get_id());
    platform::remove_window(surfaces[id].window.get_id());
}

EDITOR_INTERFACE auto ResizeRenderSurface(const u32 id) -> void
{
    const std::scoped_lock lock{mutex};
    assert(id < surfaces.size());
    platform::Window const &window{surfaces[id].window};
    window.resize(0, 0);
    surfaces[id].surface.resize(window.width(), window.height());
    if (render::Camera *const camera{game_entity::world().write<render::Camera>(surfaces[id].camera_entity)})
    {
        camera->aspect_ratio = static_cast<f32>(window.width()) / window.height();
    }
}

EDITOR_INTERFACE auto GetWindowHandle(const u32 id) -> HWND
{
    const std::scoped_lock lock{mutex};
    assert(id < surfaces.size());
    const platform::NativeWindowHandle *const handle{surfaces[id].window.handle()};
    assert(handle->kind == platform::NativeWindowHandle::Kind::win32);
    return reinterpret_cast<HWND>(handle->window);
}

EDITOR_INTERFACE auto CreateResource(u8 *const data, const content::AssetType type) -> id::id_type
{
    u8 *const resource_data{type == content::AssetType::material ? patch_material_data(data) : data};

    assert(resource_data && type < content::AssetType::count);
    return content::create_resource(resource_data, type);
}

EDITOR_INTERFACE auto DestroyResource(const id::id_type id, const content::AssetType type) -> void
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

    utl::vector<std::string> const extra_args{split(data->extra_args, ';')};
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
    const std::scoped_lock lock{mutex};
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
    const std::scoped_lock lock{mutex};
    assert(surface_id < surfaces.size());

    graphics::scene::prepare();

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
        get_entity_ids(geometry_ids, entity_ids, count);
        get_render_item_ids(geometry_ids, item_ids, count);
        calculate_thresholds(entity_ids, thresholds, count, surface_id);
    }

    graphics::FrameInfo info{};
    info.render_item_ids = item_ids;
    info.render_item_count = count;
    info.thresholds = thresholds;
    info.camera_entity = !id::is_valid(camera_id) ? surface.camera_entity : camera_id;
    info.light_set_key = light_set;

    graphics::SurfaceFrame frame{};
    frame.surface = surface.surface;
    frame.info = info;
    graphics::render_frame(std::span<const graphics::SurfaceFrame>{&frame, 1});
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
    const std::scoped_lock lock{mutex};
    assert(surface_id < surfaces.size());
    const id::id_type entity_id{surfaces[surface_id].camera_entity};
    assert(id::is_valid(entity_id));
    const game_entity::Entity camera{game_entity::EntityId{entity_id}};
    camera.set_position({pos_x, pos_y, pos_z});
    camera.set_rotation(to_quat({.x = rot_x, .y = rot_y, .z = rot_z}, false));
}

EDITOR_INTERFACE auto SetCameraRange(const u32 surface_id, const f32 near_z, const f32 far_z) -> void
{
    const std::scoped_lock lock{mutex};
    assert(near_z > 0 && far_z >= near_z);
    assert(surface_id < surfaces.size());
    render::Camera *const camera{game_entity::world().write<render::Camera>(surfaces[surface_id].camera_entity)};
    assert(camera);
    if (camera)
    {
        camera->near_z = near_z;
        camera->far_z = far_z;
    }
}

EDITOR_INTERFACE auto SetCameraFoV(const u32 surface_id, const f32 fov) -> void
{
    const std::scoped_lock lock{mutex};
    assert(fov > 0);
    assert(surface_id < surfaces.size());
    const f32 field_of_view{fov * (1.f / 180.f)};
    render::Camera *const camera{game_entity::world().write<render::Camera>(surfaces[surface_id].camera_entity)};
    assert(camera);
    if (camera)
    {
        camera->field_of_view = field_of_view;
    }
}

EDITOR_INTERFACE auto CreateLightSet(const char *const light_set_key) -> u64
{
    const std::scoped_lock lock{mutex};
    assert(light_set_key && light_set_key[0]);
    const u64 key{std::hash<std::string>()(light_set_key)};
    return key;
}

EDITOR_INTERFACE auto RemoveLightSet([[maybe_unused]] const u64 light_set_key) -> void
{
    // A light set exists while a light names it.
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
    const std::scoped_lock lock{mutex};
    assert(id::is_valid(entity_id) && data && data_size);
    utl::BlobStreamReader blob{data};
    const auto type{static_cast<LightType>(blob.read<id::id_type>())};
    const f32 intensity{blob.read<f32>()};
    const math::v3 color{.x = blob.read<f32>(), .y = blob.read<f32>(), .z = blob.read<f32>()};
    const bool enabled{blob.read<u32>() != 0};

    ecs::World &world{game_entity::world()};
    switch (type)
    {
        case LightType::directional:
        {
            world.add(
                entity_id,
                render::DirectionalLight{
                    .color = color, .intensity = intensity, .light_set = light_set_key, .enabled = enabled});
            break;
        }
        case LightType::point:
        {
            const f32 range{blob.read<f32>()};
            const math::v3 attenuation{.x = blob.read<f32>(), .y = blob.read<f32>(), .z = blob.read<f32>()};
            world.add(
                entity_id,
                render::PointLight{
                    .color = color,
                    .intensity = intensity,
                    .attenuation = attenuation,
                    .range = range,
                    .light_set = light_set_key,
                    .enabled = enabled});
            break;
        }
        case LightType::spot:
        {
            const f32 range{blob.read<f32>()};
            const math::v3 attenuation{.x = blob.read<f32>(), .y = blob.read<f32>(), .z = blob.read<f32>()};
            const f32 umbra{blob.read<f32>() * math::to_rad};
            const f32 penumbra{blob.read<f32>() * math::to_rad};
            world.add(
                entity_id,
                render::SpotLight{
                    .color = color,
                    .intensity = intensity,
                    .attenuation = attenuation,
                    .range = range,
                    .umbra = umbra,
                    .penumbra = penumbra,
                    .light_set = light_set_key,
                    .enabled = enabled});
            break;
        }
        case LightType::ambient:
        {
            const id::id_type diffuse_texture{blob.read<id::id_type>()};
            const id::id_type specular_texture{blob.read<id::id_type>()};
            const id::id_type brdf_lut_texture{blob.read<id::id_type>()};
            world.add(
                entity_id,
                render::AmbientLight{
                    .color = color,
                    .intensity = intensity,
                    .diffuse_texture = diffuse_texture,
                    .specular_texture = specular_texture,
                    .brdf_lut_texture = brdf_lut_texture,
                    .light_set = light_set_key,
                    .enabled = enabled});
            break;
        }
        default: break;
    }

    return entity_id;
}

EDITOR_INTERFACE auto RemoveLight(const id::id_type light_id, [[maybe_unused]] const u64 light_set_key) -> void
{
    const std::scoped_lock lock{mutex};
    assert(id::is_valid(light_id));
    ecs::World &world{game_entity::world()};
    world.remove<render::DirectionalLight>(light_id);
    world.remove<render::PointLight>(light_id);
    world.remove<render::SpotLight>(light_id);
    world.remove<render::AmbientLight>(light_id);
}

EDITOR_INTERFACE auto GetLightIsEnabled(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    u32 *const is_enabled,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && is_enabled && count);
    const ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        bool enabled{false};
        read_light(world, ids[i], [&enabled](const auto &light) { enabled = light.enabled; });
        is_enabled[i] = enabled ? 1 : 0;
    }
}

EDITOR_INTERFACE auto GetLightIntensity(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    f32 *const intensities,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && intensities && count);
    const ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        f32 intensity{0.f};
        read_light(world, ids[i], [&intensity](const auto &light) { intensity = light.intensity; });
        intensities[i] = intensity;
    }
}

EDITOR_INTERFACE auto GetLightRange(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    f32 *const ranges,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && ranges && count);
    const ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        f32 range{0.f};
        read_light(
            world,
            ids[i],
            [&range](const auto &light)
            {
                if constexpr (requires { light.range; })
                {
                    range = light.range;
                }
            });
        ranges[i] = range;
    }
}

EDITOR_INTERFACE auto GetLightConeAngles(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    f32 *const umbras,
    f32 *const penumbras,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && umbras && penumbras && count);
    const ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        f32 umbra{0.f};
        f32 penumbra{0.f};
        read_light(
            world,
            ids[i],
            [&umbra, &penumbra](const auto &light)
            {
                if constexpr (requires { light.umbra; })
                {
                    umbra = light.umbra;
                    penumbra = light.penumbra;
                }
            });
        umbras[i] = umbra * math::to_deg;
        penumbras[i] = penumbra * math::to_deg;
    }
}

EDITOR_INTERFACE auto GetLightColor(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    f32 *const r,
    f32 *const g,
    f32 *const b,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && r && g && b && count);
    const ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        math::v3 color{};
        read_light(world, ids[i], [&color](const auto &light) { color = light.color; });
        r[i] = color.x;
        g[i] = color.y;
        b[i] = color.z;
    }
}

EDITOR_INTERFACE auto GetLightAttenuation(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    f32 *const a,
    f32 *const b,
    f32 *const c,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && a && b && c && count);
    const ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        math::v3 attenuation{};
        read_light(
            world,
            ids[i],
            [&attenuation](const auto &light)
            {
                if constexpr (requires { light.attenuation; })
                {
                    attenuation = light.attenuation;
                }
            });
        a[i] = attenuation.x;
        b[i] = attenuation.y;
        c[i] = attenuation.z;
    }
}

EDITOR_INTERFACE auto SetLightIsEnabled(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    const u32 *const is_enabled,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && is_enabled && count);
    ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const bool enabled{is_enabled[i] != 0};
        write_light(world, ids[i], [enabled](auto &light) { light.enabled = enabled; });
    }
}

EDITOR_INTERFACE auto SetLightIntensity(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    const f32 *const intensities,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && intensities && count);
    ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const f32 intensity{intensities[i]};
        write_light(world, ids[i], [intensity](auto &light) { light.intensity = intensity; });
    }
}

EDITOR_INTERFACE auto SetLightRange(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    const f32 *const ranges,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && ranges && count);
    ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const f32 range{ranges[i]};
        write_light(
            world,
            ids[i],
            [range](auto &light)
            {
                if constexpr (requires { light.range; })
                {
                    light.range = range;
                }
            });
    }
}

EDITOR_INTERFACE auto SetLightConeAngles(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    const f32 *const umbras,
    const f32 *const penumbras,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && umbras && penumbras && count);
    ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const f32 umbra{umbras[i] * math::to_rad};
        const f32 penumbra{penumbras[i] * math::to_rad};
        write_light(
            world,
            ids[i],
            [umbra, penumbra](auto &light)
            {
                if constexpr (requires { light.umbra; })
                {
                    light.umbra = umbra;
                    light.penumbra = penumbra;
                }
            });
    }
}

EDITOR_INTERFACE auto SetLightColor(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    const f32 *const r,
    const f32 *const g,
    const f32 *const b,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && r && g && b && count);
    ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const math::v3 color{.x = r[i], .y = g[i], .z = b[i]};
        write_light(world, ids[i], [color](auto &light) { light.color = color; });
    }
}

EDITOR_INTERFACE auto SetLightAttenuation(
    const id::id_type *const ids,
    [[maybe_unused]] const u64 *const light_set_keys,
    const f32 *const a,
    const f32 *const b,
    const f32 *const c,
    const u32 count) -> void
{
    const std::scoped_lock lock{mutex};
    assert(ids && light_set_keys && a && b && c && count);
    ecs::World &world{game_entity::world()};

    for (u32 i{0}; i < count; ++i)
    {
        assert(id::is_valid(ids[i]));
        const math::v3 attenuation{.x = a[i], .y = b[i], .z = c[i]};
        write_light(
            world,
            ids[i],
            [attenuation](auto &light)
            {
                if constexpr (requires { light.attenuation; })
                {
                    light.attenuation = attenuation;
                }
            });
    }
}
