// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ShaderHotReload.h"

#include "Core/Log.h"
#include "ShaderCompilation.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

import primal.jobs;

namespace primal::shader_hot_reload
{
namespace
{

using namespace std::chrono_literals;

enum class WatchType : u8
{
    engine,
    pack,
};

struct Watch
{
    WatchType type{WatchType::engine};
    graphics::GraphicsPlatform platform{graphics::GraphicsPlatform::direct3d12};
    std::filesystem::path manifest;
    std::vector<content::ShaderPackGroup> groups;
    std::vector<std::filesystem::path> dependencies;
    std::unordered_map<std::filesystem::path, std::filesystem::file_time_type> timestamps;
    bool dirty{false};
};

struct CompileRequest
{
    WatchType type{WatchType::engine};
    graphics::GraphicsPlatform platform{graphics::GraphicsPlatform::direct3d12};
    std::filesystem::path manifest;
    std::vector<content::ShaderPackGroup> groups;
};

struct CompiledGroup
{
    std::string name;
    id::id_type id{id::invalid_id};
    std::vector<u32> keys;
    std::vector<std::unique_ptr<u8[]>> shaders;
};

struct CompileResult
{
    bool succeeded{false};
    bool engine_shaders{false};
    std::string error;
    std::filesystem::path manifest;
    std::vector<std::filesystem::path> dependencies;
    std::unordered_map<std::filesystem::path, std::filesystem::file_time_type> dependency_timestamps;
    std::vector<CompiledGroup> groups;
};

auto snapshot_dependencies(CompileResult &result) -> void;

struct State
{
    jobs::Counter counter;
    std::mutex mutex;
    std::vector<Watch> watches;
    std::unique_ptr<CompileRequest> active_request;
    std::optional<CompileResult> result;
    std::chrono::steady_clock::time_point last_poll;
    bool job_scheduled{false};
};

State state{};

auto compile_error_message(const ShaderCompileError error) -> std::string_view
{
    switch (error)
    {
        case ShaderCompileError::dxc_unavailable: return "DXC is unavailable";
        case ShaderCompileError::source_missing: return "a shader source file is missing";
        case ShaderCompileError::compile_failed: return "shader compilation failed";
        case ShaderCompileError::write_failed: return "compiled shader output could not be written";
        case ShaderCompileError::unsupported_platform: return "the shader platform is unsupported";
    }
    return "unknown shader compilation error";
}

auto collect_files(const std::filesystem::path &directory) -> std::vector<std::filesystem::path>
{
    std::vector<std::filesystem::path> files{};
    std::error_code ec;
    std::filesystem::recursive_directory_iterator entry{directory, ec};
    if (ec)
    {
        log::error(
            log::Category::tools, "Cannot watch shader source directory {}: {}", directory.string(), ec.message());
        return files;
    }

    for (const std::filesystem::recursive_directory_iterator end{}; entry != end; entry.increment(ec))
    {
        if (ec)
        {
            log::error(log::Category::tools, "Cannot enumerate shader sources: {}", ec.message());
            break;
        }
        if (entry->is_regular_file(ec) && !ec)
        {
            files.emplace_back(entry->path());
        }
        ec.clear();
    }
    std::ranges::sort(files);
    files.erase(std::ranges::unique(files).begin(), files.end());
    return files;
}

auto make_watch(
    const WatchType type,
    const graphics::GraphicsPlatform platform,
    std::vector<std::filesystem::path> dependencies) -> Watch
{
    Watch watch{.type = type, .platform = platform, .dependencies = std::move(dependencies)};
    for (const std::filesystem::path &dependency : watch.dependencies)
    {
        std::error_code ec;
        const auto timestamp{std::filesystem::last_write_time(dependency, ec)};
        if (!ec)
        {
            watch.timestamps.emplace(dependency, timestamp);
        }
    }
    return watch;
}

auto poll_watches(const bool check_now) -> void
{
    const auto now{std::chrono::steady_clock::now()};
    if (!check_now && now - state.last_poll < 250ms)
    {
        return;
    }
    state.last_poll = now;

    for (Watch &watch : state.watches)
    {
        for (const std::filesystem::path &dependency : watch.dependencies)
        {
            std::error_code ec;
            const auto timestamp{std::filesystem::last_write_time(dependency, ec)};
            const auto previous{watch.timestamps.find(dependency)};
            if (ec)
            {
                if (previous != watch.timestamps.end())
                {
                    watch.timestamps.erase(previous);
                    watch.dirty = true;
                }
                continue;
            }
            if (previous == watch.timestamps.end())
            {
                watch.timestamps.emplace(dependency, timestamp);
                watch.dirty = true;
            }
            else if (previous->second != timestamp)
            {
                previous->second = timestamp;
                watch.dirty = true;
            }
        }
    }
}

auto compile_request(const CompileRequest &request) -> CompileResult
{
    CompileResult result{.engine_shaders = request.type == WatchType::engine, .manifest = request.manifest};
    if (request.type == WatchType::engine)
    {
        const auto compiled{compile_shaders(request.platform)};
        if (!compiled)
        {
            result.error = compile_error_message(compiled.error());
            return result;
        }
        result.succeeded = true;
        return result;
    }

    result.dependencies.emplace_back(request.manifest);
    const auto manifest_groups{read_shader_manifest(request.manifest)};
    if (!manifest_groups)
    {
        result.error = "the shader pack manifest could not be read";
        snapshot_dependencies(result);
        return result;
    }

    result.dependencies = shader_pack_dependencies(request.manifest, *manifest_groups);
    snapshot_dependencies(result);

    result.groups.reserve(request.groups.size());
    for (const content::ShaderPackGroup &watched_group : request.groups)
    {
        const auto definition{std::ranges::find(*manifest_groups, watched_group.name, &ShaderManifestGroup::name)};
        if (definition == manifest_groups->end())
        {
            result.error = "shader pack manifest is missing group " + watched_group.name;
            return result;
        }

        auto compiled{compile_shader_variants(*definition, request.platform)};
        if (!compiled)
        {
            result.error = std::string{compile_error_message(compiled.error())} + " for group " + watched_group.name;
            return result;
        }

        CompiledGroup group{.name = watched_group.name, .id = watched_group.id};
        group.keys.reserve(definition->variants.size());
        for (const ShaderManifestGroup::Variant &variant : definition->variants)
        {
            group.keys.emplace_back(variant.key);
        }
        group.shaders = std::move(*compiled);
        result.groups.emplace_back(std::move(group));
    }

    result.succeeded = true;
    return result;
}

auto run_compile(State *const task_state, const CompileRequest *const request) noexcept -> void
{
    CompileResult result{};
    try
    {
        result = compile_request(*request);
    }
    catch (const std::exception &exception)
    {
        result.error = exception.what();
    }
    catch (...)
    {
        result.error = "an unexpected error interrupted shader compilation";
    }

    const std::scoped_lock lock{task_state->mutex};
    task_state->result = std::move(result);
}

auto take_completed_result() -> std::optional<CompileResult>
{
    if (!state.counter.is_done())
    {
        return std::nullopt;
    }

    const std::scoped_lock lock{state.mutex};
    if (!state.job_scheduled || !state.result)
    {
        return std::nullopt;
    }

    std::optional<CompileResult> result{std::move(state.result)};
    state.result.reset();
    state.active_request.reset();
    state.job_scheduled = false;
    return result;
}

auto snapshot_dependencies(CompileResult &result) -> void
{
    result.dependency_timestamps.clear();
    for (const std::filesystem::path &dependency : result.dependencies)
    {
        std::error_code ec;
        const auto timestamp{std::filesystem::last_write_time(dependency, ec)};
        if (!ec)
        {
            result.dependency_timestamps.emplace(dependency, timestamp);
        }
    }
}

auto refresh_pack_watch(const CompileResult &result) -> void
{
    if (result.engine_shaders || result.manifest.empty())
    {
        return;
    }

    const std::scoped_lock lock{state.mutex};
    for (Watch &watch : state.watches)
    {
        if (watch.type == WatchType::pack && watch.manifest == result.manifest)
        {
            watch.dependencies = result.dependencies;
            watch.timestamps = result.dependency_timestamps;
        }
    }
}

auto apply_result(CompileResult result) -> bool
{
    refresh_pack_watch(result);
    if (!result.succeeded)
    {
        log::error(log::Category::tools, "Shader hot reload failed: {}", result.error);
        return false;
    }

    if (!result.engine_shaders)
    {
        for (CompiledGroup &group : result.groups)
        {
            std::vector<const u8 *> shader_pointers{};
            shader_pointers.reserve(group.shaders.size());
            for (const std::unique_ptr<u8[]> &shader : group.shaders)
            {
                shader_pointers.emplace_back(shader.get());
            }
            content::update_shader_group(
                group.id, shader_pointers.data(), static_cast<u32>(shader_pointers.size()), group.keys.data());
        }
    }

    switch (graphics::reload_shaders())
    {
        case graphics::ShaderReloadResult::unavailable:
            if (result.engine_shaders)
            {
                log::error(
                    log::Category::graphics,
                    "Engine shader compilation succeeded, but the renderer could not reload shaders");
                return false;
            }
            log::warning(log::Category::graphics, "Shader groups updated without an initialized renderer");
            break;
        case graphics::ShaderReloadResult::failed:
            log::error(log::Category::graphics, "Shader groups updated, but the renderer failed to reload shaders");
            return false;
        case graphics::ShaderReloadResult::succeeded: break;
    }
    if (result.engine_shaders)
    {
        log::info(log::Category::graphics, "Engine shader hot reload succeeded");
    }
    else
    {
        log::info(log::Category::graphics, "Shader pack hot reload succeeded");
    }
    return true;
}

auto start_next_compile() -> bool
{
    const CompileRequest *request{};
    {
        const std::scoped_lock lock{state.mutex};
        if (state.job_scheduled)
        {
            return false;
        }

        const auto watch{std::ranges::find(state.watches, true, &Watch::dirty)};
        if (watch == state.watches.end())
        {
            return false;
        }

        state.active_request = std::make_unique<CompileRequest>(CompileRequest{
            .type = watch->type,
            .platform = watch->platform,
            .manifest = watch->manifest,
            .groups = watch->groups,
        });
        watch->dirty = false;
        state.result.reset();
        state.job_scheduled = true;
        request = state.active_request.get();
    }

    State *const task_state{&state};
    jobs::run(state.counter, [task_state, request] { run_compile(task_state, request); }, jobs::Lane::background);
    return true;
}

}

auto watch_engine_shaders(const graphics::GraphicsPlatform platform) -> void
{
    Watch watch{make_watch(WatchType::engine, platform, collect_files(engine_shader_source_path()))};
    const std::scoped_lock lock{state.mutex};
    std::erase_if(state.watches, [](const Watch &existing) { return existing.type == WatchType::engine; });
    state.watches.emplace_back(std::move(watch));
}

auto watch_shader_pack(
    const std::filesystem::path &manifest,
    const std::span<const content::ShaderPackGroup> groups,
    const graphics::GraphicsPlatform platform) -> void
{
    if (groups.empty())
    {
        log::error(log::Category::tools, "Cannot watch a shader pack with no loaded groups");
        return;
    }
    const auto manifest_groups{read_shader_manifest(manifest)};
    if (!manifest_groups)
    {
        log::error(log::Category::tools, "Cannot watch unreadable shader pack manifest {}", manifest.string());
        return;
    }

    Watch watch{make_watch(WatchType::pack, platform, shader_pack_dependencies(manifest, *manifest_groups))};
    watch.manifest = manifest;
    watch.groups.assign(groups.begin(), groups.end());
    const std::scoped_lock lock{state.mutex};
    state.watches.emplace_back(std::move(watch));
}

auto update(const bool check_now) -> bool
{
    bool has_job{};
    {
        const std::scoped_lock lock{state.mutex};
        poll_watches(check_now);
        has_job = state.job_scheduled;
    }

    if (has_job)
    {
        if (std::optional<CompileResult> result{take_completed_result()})
        {
            return apply_result(std::move(*result));
        }
        return false;
    }

    if (!start_next_compile())
    {
        return false;
    }
    if (std::optional<CompileResult> result{take_completed_result()})
    {
        return apply_result(std::move(*result));
    }
    return false;
}

auto is_compiling() -> bool
{
    const std::scoped_lock lock{state.mutex};
    return state.job_scheduled && !state.counter.is_done();
}

auto stop() -> void
{
    bool wait_for_job{};
    {
        const std::scoped_lock lock{state.mutex};
        wait_for_job = state.job_scheduled;
    }
    if (wait_for_job)
    {
        jobs::wait(state.counter);
    }

    const std::scoped_lock lock{state.mutex};
    state.result.reset();
    state.active_request.reset();
    state.watches.clear();
    state.job_scheduled = false;
    state.last_poll = {};
}

}
