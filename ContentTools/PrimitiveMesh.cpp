// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "PrimitiveMesh.h"

#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"

#include <cmath>
#include <iterator>
#include <utility>

namespace primal::tools
{
namespace
{

using primitive_mesh_creator = void (*)(Scene &, const PrimitiveInitInfo &);

auto create_plane(Scene &scene, const PrimitiveInitInfo &info) -> void;
auto create_cube(Scene &scene, const PrimitiveInitInfo &info) -> void;
auto create_uv_sphere(Scene &scene, const PrimitiveInitInfo &info) -> void;
auto create_ico_sphere(Scene &scene, const PrimitiveInitInfo &info) -> void;
auto create_cylinder(Scene &scene, const PrimitiveInitInfo &info) -> void;
auto create_capsule(Scene &scene, const PrimitiveInitInfo &info) -> void;

primitive_mesh_creator creators[]{
    create_plane,
    create_cube,
    create_uv_sphere,
    create_ico_sphere,
    create_cylinder,
    create_capsule,
};

static_assert(std::size(creators) == std::to_underlying(PrimitiveMeshType::count));

enum class Axis : u32
{
    x = 0,
    y = 1,
    z = 2
};

auto add_to_axis(math::v3 &position, const u32 axis, const f32 amount) -> void
{
    switch (static_cast<Axis>(axis))
    {
        case Axis::x: position.x += amount; break;
        case Axis::y: position.y += amount; break;
        case Axis::z: position.z += amount; break;
    }
}

auto create_plane(
    const PrimitiveInitInfo &info,
    const u32 horizontal_index = std::to_underlying(Axis::x),
    const u32 vertical_index = std::to_underlying(Axis::z),
    const bool flip_winding = false,
    const math::v3 offset = {.x = -0.5f, .y = 0.f, .z = -0.5f},
    const math::v2 u_range = {.x = 0.f, .y = 1.f},
    const math::v2 v_range = {.x = 0.f, .y = 1.f}) -> Mesh
{
    assert(horizontal_index < 3 && vertical_index < 3);
    assert(horizontal_index != vertical_index);

    const u32 horizontal_count{math::clamp(info.segments[horizontal_index], 1u, 10u)};
    const u32 vertical_count{math::clamp(info.segments[vertical_index], 1u, 10u)};
    const f32 horizontal_step{1.f / static_cast<f32>(horizontal_count)};
    const f32 vertical_step{1.f / static_cast<f32>(vertical_count)};
    const f32 u_step{(u_range.y - u_range.x) / static_cast<f32>(horizontal_count)};
    const f32 v_step{(v_range.y - v_range.x) / static_cast<f32>(vertical_count)};

    Mesh m{};
    utl::vector<math::v2> uvs;

    for (u32 j{0}; j <= vertical_count; ++j)
    {
        for (u32 i{0}; i <= horizontal_count; ++i)
        {
            math::v3 position{offset};
            add_to_axis(position, horizontal_index, static_cast<f32>(i) * horizontal_step);
            add_to_axis(position, vertical_index, static_cast<f32>(j) * vertical_step);
            m.positions.emplace_back(position.x * info.size.x, position.y * info.size.y, position.z * info.size.z);

            math::v2 uv{.x = u_range.x, .y = 1.f - v_range.x};
            uv.x += static_cast<f32>(i) * u_step;
            uv.y -= static_cast<f32>(j) * v_step;
            uvs.emplace_back(uv);
        }
    }

    assert(m.positions.size() == ((static_cast<u64>(horizontal_count) + 1) * (static_cast<u64>(vertical_count) + 1)));

    const u32 row_length{horizontal_count + 1}; // number of vertices in a row
    for (u32 j{0}; j < vertical_count; ++j)
    {
        for (u32 i{0}; i < horizontal_count; ++i)
        {
            const u32 index[4]{
                i + j * row_length, i + (j + 1) * row_length, (i + 1) + j * row_length, (i + 1) + (j + 1) * row_length};

            m.raw_indices.emplace_back(index[0]);
            m.raw_indices.emplace_back(index[flip_winding ? 2 : 1]);
            m.raw_indices.emplace_back(index[flip_winding ? 1 : 2]);

            m.raw_indices.emplace_back(index[2]);
            m.raw_indices.emplace_back(index[flip_winding ? 3 : 1]);
            m.raw_indices.emplace_back(index[flip_winding ? 1 : 3]);
        }
    }

    const u32 num_indices{3 * 2 * horizontal_count * vertical_count};
    assert(m.raw_indices.size() == num_indices);

    m.uv_sets.resize(1);

    for (u32 i{0}; i < num_indices; ++i)
    {
        m.uv_sets[0].emplace_back(uvs[m.raw_indices[i]]);
    }

    return m;
}

constexpr auto get_face_vertex(const u32 face, const f32 x, const f32 y) -> math::v3
{
    const math::v3 face_vertex[6]{
        {.x = -1.f, .y = -y, .z = x},  // X- Right
        {.x = 1.f, .y = -y, .z = -x},  // X+ Left
        {.x = x, .y = 1.f, .z = y},    // Y+ Bottom
        {.x = x, .y = -1.f, .z = -y},  // Y- Top
        {.x = x, .y = -y, .z = 1.f},   // Z+ Front
        {.x = -x, .y = -y, .z = -1.f}, // Z- Back
    };

    return face_vertex[face];
}

auto create_cube(const PrimitiveInitInfo &info) -> Mesh
{
    const u32 *const segments{&info.segments[0]};
    constexpr math::u32v2 axes[3]{
        {.x = std::to_underlying(Axis::z), .y = std::to_underlying(Axis::y)},
        {.x = std::to_underlying(Axis::x), .y = std::to_underlying(Axis::z)},
        {.x = std::to_underlying(Axis::x), .y = std::to_underlying(Axis::y)},
    };
    constexpr f32 u_range[6]{0.f, 0.5f, 0.25f, 0.25f, 0.25f, 0.75f};
    constexpr f32 v_range[6]{0.375f, 0.375f, 0.125f, 0.625f, 0.375f, 0.375f};
    Mesh m{};
    utl::vector<math::v2> uvs{};

    for (u32 face{0}; face < 6; ++face)
    {
        const u32 axes_index{face >> 1};
        const auto &[x_axis, y_axis]{axes[axes_index]};
        const u32 x_count{math::clamp(segments[x_axis], u32{1}, u32{10})};
        const u32 y_count{math::clamp(segments[y_axis], u32{1}, u32{10})};
        const f32 x_step{1.f / static_cast<f32>(x_count)};
        const f32 y_step{1.f / static_cast<f32>(y_count)};
        const f32 u_step{0.25f / static_cast<f32>(x_count)};
        const f32 v_step{0.25f / static_cast<f32>(y_count)};

        const u32 raw_index_offset{static_cast<u32>(m.positions.size())};

        for (u32 y{0}; y <= y_count; ++y)
        {
            for (u32 x{0}; x <= x_count; ++x)
            {
                math::v2 const pos{
                    .x = 2.f * static_cast<f32>(x) * x_step - 1.f, .y = 2.f * static_cast<f32>(y) * y_step - 1.f};
                math::v3 const position{get_face_vertex(face, pos.x, pos.y)};
                m.positions.emplace_back(position.x * info.size.x, position.y * info.size.y, position.z * info.size.z);
#if 1
                math::v2 uv{.x = u_range[face], .y = 1.f - v_range[face]};
                uv.x += static_cast<f32>(x) * u_step;
                uv.y -= static_cast<f32>(y) * v_step;
#else
                math::v2 uv{0.f, 1.f};
                uv.x += static_cast<f32>(x % 2);
                uv.y -= static_cast<f32>(y % 2);
#endif
                uvs.emplace_back(uv);
            }
        }

        const u32 row_length{x_count + 1}; // number of vertices in a row
        for (u32 y{0}; y < y_count; ++y)
        {
            for (u32 x{0}; x < x_count; ++x)
            {
                const u32 index[4]{
                    raw_index_offset + x + y * row_length,
                    raw_index_offset + x + (y + 1) * row_length,
                    raw_index_offset + (x + 1) + y * row_length,
                    raw_index_offset + (x + 1) + (y + 1) * row_length};

                m.raw_indices.emplace_back(index[0]);
                m.raw_indices.emplace_back(index[1]);
                m.raw_indices.emplace_back(index[2]);

                m.raw_indices.emplace_back(index[2]);
                m.raw_indices.emplace_back(index[1]);
                m.raw_indices.emplace_back(index[3]);
            }
        }
    }

    m.uv_sets.resize(1);
    for (u32 i{0}; i < m.raw_indices.size(); ++i)
    {
        m.uv_sets[0].emplace_back(uvs[m.raw_indices[i]]);
    }

    m.name = "cube";
    return m;
}

auto create_uv_sphere(const PrimitiveInitInfo &info) -> Mesh
{
    const u32 phi_count{math::clamp(info.segments[std::to_underlying(Axis::x)], 3u, 64u)};
    const u32 theta_count{math::clamp(info.segments[std::to_underlying(Axis::y)], 2u, 64u)};
    const f32 theta_step{math::pi / static_cast<f32>(theta_count)};
    const f32 phi_step{math::two_pi / static_cast<f32>(phi_count)};
    const u32 num_indices{2 * 3 * phi_count + 2 * 3 * phi_count * (theta_count - 2)};
    const u32 num_vertices{2 + phi_count * (theta_count - 1)};

    Mesh m{};
    m.name = "uv_sphere";
    m.positions.resize(num_vertices);

    // Add the top vertex
    u32 c{0};
    m.positions[c++] = {.x = 0.f, .y = info.size.y, .z = 0.f};

    for (u32 j{1}; j <= (theta_count - 1); ++j)
    {
        const f32 theta{static_cast<f32>(j) * theta_step};
        for (u32 i{0}; i < phi_count; ++i)
        {
            const f32 phi{static_cast<f32>(i) * phi_step};
            m.positions[c++] = {
                .x = info.size.x * math::sin(theta) * math::cos(phi),
                .y = info.size.y * math::cos(theta),
                .z = -info.size.z * math::sin(theta) * math::sin(phi)};
        }
    }

    // Add the bottom vertex
    m.positions[c++] = {.x = 0.f, .y = -info.size.y, .z = 0.f};
    assert(c == num_vertices);

    c = 0;
    m.raw_indices.resize(num_indices);
    utl::vector<math::v2> uvs(num_indices);
    const f32 inv_theta_count{1.f / static_cast<f32>(theta_count)};
    const f32 inv_phi_count{1.f / static_cast<f32>(phi_count)};

    // Indices for the top cap, connecting the north pole to the first ring
    for (u32 i{0}; i < phi_count - 1; ++i)
    {
        uvs[c] = {.x = static_cast<f32>(2 * i + 1) * 0.5f * inv_phi_count, .y = 1.f};
        m.raw_indices[c++] = 0;
        uvs[c] = {.x = static_cast<f32>(i) * inv_phi_count, .y = 1.f - inv_theta_count};
        m.raw_indices[c++] = i + 1;
        uvs[c] = {.x = static_cast<f32>(i + 1) * inv_phi_count, .y = 1.f - inv_theta_count};
        m.raw_indices[c++] = i + 2;
    }

    uvs[c] = {.x = 1.f - 0.5f * inv_phi_count, .y = 1.f};
    m.raw_indices[c++] = 0;
    uvs[c] = {.x = 1.f - inv_phi_count, .y = 1.f - inv_theta_count};
    m.raw_indices[c++] = phi_count;
    uvs[c] = {.x = 1.f, .y = 1.f - inv_theta_count};
    m.raw_indices[c++] = 1;

    // Indices for the section between the top and bottom rings
    for (u32 j{0}; j < (theta_count - 2); ++j)
    {
        for (u32 i{0}; i < (phi_count - 1); ++i)
        {
            const u32 index[4]{
                1 + i + j * phi_count,
                1 + i + (j + 1) * phi_count,
                1 + (i + 1) + (j + 1) * phi_count,
                1 + (i + 1) + j * phi_count};

            uvs[c] = {.x = static_cast<f32>(i) * inv_phi_count, .y = 1.f - static_cast<f32>(j + 1) * inv_theta_count};
            m.raw_indices[c++] = index[0];
            uvs[c] = {.x = static_cast<f32>(i) * inv_phi_count, .y = 1.f - static_cast<f32>(j + 2) * inv_theta_count};
            m.raw_indices[c++] = index[1];
            uvs[c] = {
                .x = static_cast<f32>(i + 1) * inv_phi_count, .y = 1.f - static_cast<f32>(j + 2) * inv_theta_count};
            m.raw_indices[c++] = index[2];

            uvs[c] = {.x = static_cast<f32>(i) * inv_phi_count, .y = 1.f - static_cast<f32>(j + 1) * inv_theta_count};
            m.raw_indices[c++] = index[0];
            uvs[c] = {
                .x = static_cast<f32>(i + 1) * inv_phi_count, .y = 1.f - static_cast<f32>(j + 2) * inv_theta_count};
            m.raw_indices[c++] = index[2];
            uvs[c] = {
                .x = static_cast<f32>(i + 1) * inv_phi_count, .y = 1.f - static_cast<f32>(j + 1) * inv_theta_count};
            m.raw_indices[c++] = index[3];
        }

        const u32 index[4]{
            phi_count + j * phi_count, phi_count + (j + 1) * phi_count, 1 + (j + 1) * phi_count, 1 + j * phi_count};

        uvs[c] = {.x = 1.f - inv_phi_count, .y = 1.f - static_cast<f32>(j + 1) * inv_theta_count};
        m.raw_indices[c++] = index[0];
        uvs[c] = {.x = 1.f - inv_phi_count, .y = 1.f - static_cast<f32>(j + 2) * inv_theta_count};
        m.raw_indices[c++] = index[1];
        uvs[c] = {.x = 1.f, .y = 1.f - static_cast<f32>(j + 2) * inv_theta_count};
        m.raw_indices[c++] = index[2];

        uvs[c] = {.x = 1.f - inv_phi_count, .y = 1.f - static_cast<f32>(j + 1) * inv_theta_count};
        m.raw_indices[c++] = index[0];
        uvs[c] = {.x = 1.f, .y = 1.f - static_cast<f32>(j + 2) * inv_theta_count};
        m.raw_indices[c++] = index[2];
        uvs[c] = {.x = 1.f, .y = 1.f - static_cast<f32>(j + 1) * inv_theta_count};
        m.raw_indices[c++] = index[3];
    }

    // Indices for the bottom cap, connecting the south posle to the last ring
    const u32 south_pole_index{static_cast<u32>(m.positions.size()) - 1};
    for (u32 i{0}; i < (phi_count - 1); ++i)
    {
        uvs[c] = {.x = static_cast<f32>(2 * i + 1) * 0.5f * inv_phi_count, .y = 0.f};
        m.raw_indices[c++] = south_pole_index;
        uvs[c] = {.x = static_cast<f32>(i + 1) * inv_phi_count, .y = inv_theta_count};
        m.raw_indices[c++] = south_pole_index - phi_count + i + 1;
        uvs[c] = {.x = static_cast<f32>(i) * inv_phi_count, .y = inv_theta_count};
        m.raw_indices[c++] = south_pole_index - phi_count + i;
    }

    uvs[c] = {.x = 1.f - 0.5f * inv_phi_count, .y = 0.f};
    m.raw_indices[c++] = south_pole_index;
    uvs[c] = {.x = 1.f, .y = inv_theta_count};
    m.raw_indices[c++] = south_pole_index - phi_count;
    uvs[c] = {.x = 1.f - inv_phi_count, .y = inv_theta_count};
    m.raw_indices[c++] = south_pole_index - 1;

    assert(c == num_indices);

    m.uv_sets.emplace_back(uvs);

    return m;
}

auto create_plane(Scene &scene, const PrimitiveInitInfo &info) -> void
{
    LodGroup lod{};
    lod.name = "plane";
    lod.meshes.emplace_back(create_plane(info));
    scene.lod_groups.emplace_back(lod);
}

auto create_cube(Scene &scene, const PrimitiveInitInfo &info) -> void
{
    LodGroup lod{};
    lod.name = "cube";
    lod.meshes.emplace_back(create_cube(info));
    scene.lod_groups.emplace_back(lod);
}

auto create_uv_sphere(Scene &scene, const PrimitiveInitInfo &info) -> void
{
    LodGroup lod{};
    lod.name = "uv_sphere";
    lod.meshes.emplace_back(create_uv_sphere(info));
    scene.lod_groups.emplace_back(lod);
}

auto create_ico_sphere(Scene &, const PrimitiveInitInfo &) -> void
{
}

auto create_cylinder(Scene &, const PrimitiveInitInfo &) -> void
{
}

auto create_capsule(Scene &, const PrimitiveInitInfo &) -> void
{
}

}

auto create_primitive_mesh(const PrimitiveInitInfo &info) -> std::expected<Scene, PrimitiveError>
{
    const u32 type{std::to_underlying(info.type)};
    if (type >= std::to_underlying(PrimitiveMeshType::ico_sphere))
    {
        return std::unexpected{PrimitiveError::not_implemented};
    }

    if (!(info.size.x > 0.f) || !(info.size.y > 0.f) || !(info.size.z > 0.f) || !std::isfinite(info.size.x) ||
        !std::isfinite(info.size.y) || !std::isfinite(info.size.z))
    {
        return std::unexpected{PrimitiveError::bad_size};
    }

    Scene scene{};
    creators[type](scene, info);
    return scene;
}

}
