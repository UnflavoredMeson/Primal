// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "D3D12CommonHeaders.h"

namespace primal::graphics::d3d12
{
struct d3d12_frame_info;

namespace hlsl
{
struct AmbientLightParameters;
}
}

namespace primal::graphics::d3d12::light
{

bool initialize();
void shutdown();

void create_light_set(u64 light_set_key);
void remove_light_set(u64 light_set_key);
graphics::Light create(LightInitInfo info);
void remove(LightId id, u64 light_set_key);
void set_parameter(
    LightId id,
    u64 light_set_key,
    LightParameter::Parameter parameter,
    const void *const data,
    u32 data_size);
void get_parameter(
    LightId id,
    u64 light_set_key,
    LightParameter::Parameter parameter,
    void *const data,
    u32 data_size);

void update_light_buffers(const d3d12_frame_info &d3d12_info);
D3D12_GPU_VIRTUAL_ADDRESS non_cullable_light_buffer(u32 frame_index);
D3D12_GPU_VIRTUAL_ADDRESS cullable_light_buffer(u32 frame_index);
D3D12_GPU_VIRTUAL_ADDRESS culling_info_buffer(u32 frame_index);
D3D12_GPU_VIRTUAL_ADDRESS bounding_spheres_buffer(u32 frame_index);
hlsl::AmbientLightParameters ambient_light(u64 light_set_key);
u32 non_cullable_light_count(u64 light_set_key);
u32 cullable_light_count(u64 light_set_key);
}
