// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PrimitiveTypes.h"
#include "Content/ContentToEngine.h"
#include "Graphics/Renderer.h"
#include "ShaderCompilation.h"
#include "ShaderHotReload.h"

#include <doctest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

import primal.jobs;
using namespace primal;

namespace
{

struct alignas(u64) ShaderRecord
{
    u64 size{4};
    std::array<u8, content::CompiledShader::hash_length> hash{};
    std::array<u8, 4> byte_code{};
};

auto set_record(ShaderRecord &record, const u8 byte_code, const u8 hash) -> void
{
    record.hash.fill(hash);
    record.byte_code.fill(byte_code);
}

struct TemporaryDirectory
{
    std::filesystem::path path{
        std::filesystem::current_path() /
        ("shader-hot-reload-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};

    TemporaryDirectory()
    {
        REQUIRE(std::filesystem::create_directory(path));
    }

    ~TemporaryDirectory()
    {
        std::error_code ec;
        static_cast<void>(std::filesystem::remove_all(path, ec));
    }
};

struct GroupCleanup
{
    std::vector<content::ShaderPackGroup> &groups;

    ~GroupCleanup()
    {
        shader_hot_reload::stop();
        for (const content::ShaderPackGroup &group : groups)
        {
            content::remove_shader_group(group.id);
        }
    }
};

auto write_text_file(const std::filesystem::path &path, const std::string_view text) -> bool
{
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    if (!file)
    {
        return false;
    }
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(file.flush());
}

auto make_shader_pack(
    const std::filesystem::path &manifest,
    const std::filesystem::path &pack,
    const std::filesystem::path &source) -> std::vector<content::ShaderPackGroup>
{
    REQUIRE(write_text_file(manifest, "group Reload vertex HotReload.hlsl VS\n    variant 0\n"));
    REQUIRE(write_text_file(source, "float4 VS() : SV_Position { return float4(0.25, 0.0, 0.0, 1.0); }\n"));

    constexpr graphics::GraphicsPlatform platforms[]{graphics::GraphicsPlatform::vulkan};
    REQUIRE(compile_shader_pack(manifest, pack, platforms));
    const u64 pack_size{std::filesystem::file_size(pack)};
    REQUIRE(pack_size > 0);
    std::vector<u64> aligned_pack((pack_size + sizeof(u64) - 1) / sizeof(u64));
    std::ifstream file{pack, std::ios::binary};
    REQUIRE(file.read(reinterpret_cast<char *>(aligned_pack.data()), static_cast<std::streamsize>(pack_size)));

    std::vector<content::ShaderPackGroup> groups;
    const auto loaded{content::add_shader_pack(
        {reinterpret_cast<const u8 *>(aligned_pack.data()), static_cast<std::size_t>(pack_size)},
        graphics::GraphicsPlatform::vulkan,
        groups)};
    REQUIRE(loaded);
    REQUIRE(groups.size() == 1);
    return groups;
}

auto shader_hash(const id::id_type id) -> std::array<u8, content::CompiledShader::hash_length>
{
    std::array<u8, content::CompiledShader::hash_length> hash{};
    const content::compiled_shader_ptr shader{content::get_shader(id, 0)};
    std::memcpy(hash.data(), shader->hash(), hash.size());
    return hash;
}

auto set_source_mtime_after(const std::filesystem::path &source) -> void
{
    std::error_code ec;
    const auto timestamp{std::filesystem::last_write_time(source, ec)};
    REQUIRE_FALSE(ec);
    std::filesystem::last_write_time(source, timestamp + std::chrono::seconds{5}, ec);
    REQUIRE_FALSE(ec);
}

}

TEST_SUITE_BEGIN("shader hot reload");

TEST_CASE("reload_shaders reports an unavailable renderer")
{
    CHECK(graphics::reload_shaders() == graphics::ShaderReloadResult::unavailable);
}

TEST_CASE("update_shader_group replaces the shaders and keeps the id and serial")
{
    ShaderRecord original{};
    ShaderRecord replacement{};
    set_record(original, 0x10, 0x20);
    set_record(replacement, 0x30, 0x40);
    const u8 *const original_shaders[]{reinterpret_cast<const u8 *>(&original)};
    const u8 *const replacement_shaders[]{reinterpret_cast<const u8 *>(&replacement)};
    constexpr u32 keys[]{3};

    const id::id_type id{content::add_shader_group(original_shaders, 1, keys)};
    const u64 serial{content::shader_group_serial(id)};
    REQUIRE(id::is_valid(id));
    REQUIRE(serial != 0);

    content::update_shader_group(id, replacement_shaders, 1, keys);
    CHECK(content::shader_group_serial(id) == serial);

    const content::compiled_shader_ptr shader{content::find_shader(id, serial, 3)};
    REQUIRE(shader);
    CHECK(shader->byte_code()[0] == 0x30);
    CHECK(shader->hash()[0] == 0x40);
    content::remove_shader_group(id);
}

TEST_CASE("find_shader rejects removed groups and reused ids")
{
    ShaderRecord original{};
    ShaderRecord replacement{};
    set_record(original, 0x10, 0x20);
    set_record(replacement, 0x30, 0x40);
    const u8 *const original_shaders[]{reinterpret_cast<const u8 *>(&original)};
    const u8 *const replacement_shaders[]{reinterpret_cast<const u8 *>(&replacement)};
    constexpr u32 key[]{3};

    const id::id_type id{content::add_shader_group(original_shaders, 1, key)};
    const u64 serial{content::shader_group_serial(id)};
    REQUIRE(serial != 0);
    CHECK(content::find_shader(id, serial, 3));
    CHECK_FALSE(content::find_shader(id, serial, 4));

    content::remove_shader_group(id);
    CHECK(content::shader_group_serial(id) == 0);
    CHECK_FALSE(content::find_shader(id, serial, 3));

    const id::id_type reused_id{content::add_shader_group(replacement_shaders, 1, key)};
    REQUIRE(reused_id == id);
    const u64 reused_serial{content::shader_group_serial(reused_id)};
    CHECK(reused_serial != 0);
    CHECK(reused_serial != serial);
    CHECK_FALSE(content::find_shader(reused_id, serial, 3));
    CHECK(content::find_shader(reused_id, reused_serial, 3));
    CHECK(content::shader_group_serial(id::invalid_id) == 0);
    content::remove_shader_group(reused_id);
}

TEST_CASE("a changed pack source updates its shader group")
{
    const TemporaryDirectory directory{};
    const std::filesystem::path manifest{directory.path / "HotReload.shaders"};
    const std::filesystem::path source{directory.path / "HotReload.hlsl"};
    std::vector<content::ShaderPackGroup> groups{
        make_shader_pack(manifest, directory.path / "HotReload.shaderpack", source)};
    const GroupCleanup cleanup{groups};
    const id::id_type id{groups.front().id};
    const u64 serial{content::shader_group_serial(id)};
    const auto original_hash{shader_hash(id)};

    shader_hot_reload::watch_shader_pack(manifest, groups, graphics::GraphicsPlatform::vulkan);
    REQUIRE(write_text_file(source, "float4 VS() : SV_Position { return float4(0.75, 0.0, 0.0, 1.0); }\n"));
    set_source_mtime_after(source);

    bool applied{false};
    for (u32 attempt{0}; attempt < 200 && !applied; ++attempt)
    {
        applied = shader_hot_reload::update(true);
        if (!applied)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
    }

    REQUIRE(applied);
    CHECK(content::shader_group_serial(id) == serial);
    CHECK(shader_hash(id) != original_hash);
}

TEST_CASE("a manifest edit refreshes the watched pack dependencies")
{
    const TemporaryDirectory directory{};
    const std::filesystem::path manifest{directory.path / "HotReload.shaders"};
    const std::filesystem::path source{directory.path / "HotReload.hlsl"};
    const std::filesystem::path alternate_source{directory.path / "Alternate.hlsl"};
    std::vector<content::ShaderPackGroup> groups{
        make_shader_pack(manifest, directory.path / "HotReload.shaderpack", source)};
    const GroupCleanup cleanup{groups};
    const id::id_type id{groups.front().id};
    const auto original_hash{shader_hash(id)};

    shader_hot_reload::watch_shader_pack(manifest, groups, graphics::GraphicsPlatform::vulkan);
    REQUIRE(write_text_file(manifest, "group Reload vertex Alternate.hlsl VS\n    variant 0\n"));
    REQUIRE(write_text_file(alternate_source, "float4 VS() : SV_Position { return float4(0.5, 0.0, 0.0, 1.0); }\n"));
    set_source_mtime_after(manifest);

    const auto wait_for_reload = []
    {
        for (u32 attempt{0}; attempt < 200; ++attempt)
        {
            if (shader_hot_reload::update(true))
            {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        return false;
    };

    REQUIRE(wait_for_reload());
    const auto manifest_reload_hash{shader_hash(id)};
    CHECK(manifest_reload_hash != original_hash);

    REQUIRE(write_text_file(alternate_source, "float4 VS() : SV_Position { return float4(0.9, 0.0, 0.0, 1.0); }\n"));
    set_source_mtime_after(alternate_source);
    REQUIRE(wait_for_reload());
    CHECK(shader_hash(id) != manifest_reload_hash);
}

TEST_CASE("a shader that fails to compile leaves its shader group unchanged")
{
    const TemporaryDirectory directory{};
    const std::filesystem::path manifest{directory.path / "HotReload.shaders"};
    const std::filesystem::path source{directory.path / "HotReload.hlsl"};
    std::vector<content::ShaderPackGroup> groups{
        make_shader_pack(manifest, directory.path / "HotReload.shaderpack", source)};
    const GroupCleanup cleanup{groups};
    const id::id_type id{groups.front().id};
    const auto original_hash{shader_hash(id)};

    shader_hot_reload::watch_shader_pack(manifest, groups, graphics::GraphicsPlatform::vulkan);
    REQUIRE(write_text_file(source, "float4 VS() : SV_Position { this is not valid HLSL; }\n"));
    set_source_mtime_after(source);

    for (u32 attempt{0}; attempt < 200; ++attempt)
    {
        static_cast<void>(shader_hot_reload::update(true));
        if (!shader_hot_reload::is_compiling())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
    }

    CHECK_FALSE(shader_hot_reload::is_compiling());
    CHECK(shader_hash(id) == original_hash);
}

TEST_CASE("stop waits for and discards a pending shader compile")
{
    const TemporaryDirectory directory{};
    const std::filesystem::path manifest{directory.path / "HotReload.shaders"};
    const std::filesystem::path source{directory.path / "HotReload.hlsl"};
    std::vector<content::ShaderPackGroup> groups{
        make_shader_pack(manifest, directory.path / "HotReload.shaderpack", source)};
    const GroupCleanup cleanup{groups};

    shader_hot_reload::watch_shader_pack(manifest, groups, graphics::GraphicsPlatform::vulkan);
    REQUIRE(write_text_file(source, "float4 VS() : SV_Position { return float4(0.5, 0.0, 0.0, 1.0); }\n"));
    set_source_mtime_after(source);

    const bool jobs_initialized{jobs::initialize(2)};
    if (!jobs_initialized || jobs::worker_count() <= 1)
    {
        if (jobs_initialized)
        {
            jobs::shutdown();
        }
        static_cast<void>(shader_hot_reload::update(true));
        shader_hot_reload::stop();
        CHECK_FALSE(shader_hot_reload::is_compiling());
        CHECK(content::shader_group_serial(groups.front().id) != 0);
        return;
    }

    std::atomic<bool> blocker_started{false};
    std::atomic<bool> release_blocker{false};
    jobs::Counter blocker;
    jobs::run(
        blocker,
        [&blocker_started, &release_blocker]
        {
            blocker_started.store(true, std::memory_order_release);
            while (!release_blocker.load(std::memory_order_acquire))
            {
                std::this_thread::yield();
            }
        },
        jobs::Lane::background);

    const auto deadline{std::chrono::steady_clock::now() + std::chrono::seconds{1}};
    while (!blocker_started.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    if (!blocker_started.load(std::memory_order_acquire))
    {
        release_blocker.store(true, std::memory_order_release);
        jobs::wait(blocker);
        jobs::shutdown();
        FAIL("the background worker did not start the blocker job");
    }

    static_cast<void>(shader_hot_reload::update(true));
    REQUIRE(shader_hot_reload::is_compiling());

    std::atomic<bool> stop_started{false};
    std::atomic<bool> stop_finished{false};
    std::thread stopper{[&stop_started, &stop_finished]
                        {
                            stop_started.store(true, std::memory_order_release);
                            shader_hot_reload::stop();
                            stop_finished.store(true, std::memory_order_release);
                        }};
    while (!stop_started.load(std::memory_order_acquire))
    {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds{20});
    const bool waited_for_compile{!stop_finished.load(std::memory_order_acquire)};
    release_blocker.store(true, std::memory_order_release);
    stopper.join();
    jobs::wait(blocker);
    jobs::shutdown();

    CHECK(waited_for_compile);
    CHECK(stop_finished.load(std::memory_order_acquire));
    CHECK_FALSE(shader_hot_reload::is_compiling());
    CHECK(content::shader_group_serial(groups.front().id) != 0);
}

TEST_SUITE_END();
