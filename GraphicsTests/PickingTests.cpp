// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Components/Entity.h"
#include "EngineAPI/GameEntity.h"
#include "EngineAPI/RenderComponents.h"
#include "Graphics/FramesInFlight.h"
#include "Graphics/Picking.h"
#include "Graphics/Readback.h"
#include "Graphics/Renderer.h"
#include "Graphics/Scene.h"
#include "Model/EditorContent.h"
#include "TestMeshes.h"
#include "TestSession.h"
#include "Utilities/Math.h"
#include "Utilities/MathSimd.h"
#include "Utilities/MathTypes.h"

#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

using namespace primal;
using namespace primal::editor;

// Which mesh is under a pixel, and the outline around chosen ones. A camera at (0, 0, -5) looks along +z at boxes that
// are a meter wide; +x is to the left.

namespace
{

constexpr f32 camera_distance{5.f};
constexpr f32 field_of_view{0.25f};
constexpr f32 view_width{6.f};
constexpr math::v4 outline_color{.x = 1.f, .y = 0.f, .z = 1.f, .w = 1.f};

struct Picture
{
    u32 width{0};
    u32 height{0};
    std::vector<u8> rgba;
    f32 alpha{0.f}; // the largest

    [[nodiscard]] auto at(const u32 x, const u32 y) const -> std::span<const u8>
    {
        return std::span{rgba}.subspan((size_t{y} * width + x) * 4, 4);
    }
};

struct Stage
{
    explicit Stage(const render::Projection projection, const math::u32v2 size)
        : is_orthographic{projection == render::Projection::orthographic}
    {
        REQUIRE(editor_content.load("shaders/EditorDefault.shaderpack", graphics_test::platform()).has_value());
        cube = graphics_test::create_cube();
        surface = graphics::create_offscreen_surface(size.x, size.y);
        REQUIRE(surface.is_valid());
        camera = graphics_test::create_entity({.x = 0.f, .y = 0.f, .z = -camera_distance}).get_id();
        game_entity::world().add(
            camera, render::Camera{.projection = projection, .field_of_view = field_of_view, .view_width = view_width});
        light = graphics_test::create_entity({}, {.x = 0.5f, .y = 0.4f}).get_id();
        game_entity::world().add(light, render::DirectionalLight{.intensity = 3.f});
        update_camera();
    }
    Stage(const Stage &) = delete;
    auto operator=(const Stage &) -> Stage & = delete;
    Stage(Stage &&) = delete;
    auto operator=(Stage &&) -> Stage & = delete;
    ~Stage()
    {
        for (const game_entity::EntityId box : boxes)
        {
            game_entity::remove(box);
        }
        game_entity::remove(light);
        game_entity::remove(camera);
        graphics::scene::prepare();
        content::destroy_resource(cube, content::AssetType::mesh);
        editor_content.unload();
        graphics::remove_surface(surface.get_id());
    }

    auto update_camera() const -> void
    {
        render::Camera *const component{game_entity::world().write<render::Camera>(camera)};
        REQUIRE(component != nullptr);
        component->aspect_ratio = static_cast<f32>(surface.width()) / static_cast<f32>(surface.height());
        component->view_height = view_width / component->aspect_ratio;
    }

    auto add_box(const math::v3 position) -> game_entity::EntityId
    {
        const game_entity::EntityId box{graphics_test::create_entity(position).get_id()};
        render::MeshRenderer mesh{.geometry = cube};
        mesh.materials.front() = editor_content.default_material();
        mesh.material_count = 1;
        game_entity::world().add(box, mesh);
        boxes.push_back(box);
        return box;
    }

    static auto show(const game_entity::EntityId box, const bool is_visible) -> void
    {
        game_entity::world().write<render::MeshRenderer>(box)->visible = is_visible;
    }

    // The pixel that shows a point of the world.
    [[nodiscard]] auto pixel_of(const math::v3 point) const -> math::u32v2
    {
        const f32 width{static_cast<f32>(surface.width())};
        const f32 height{static_cast<f32>(surface.height())};
        const f32 half_height{
            is_orthographic ? view_width * height / width * 0.5f
                            : (point.z + camera_distance) * std::tan(field_of_view * math::pi * 0.5f)};
        const f32 scale{height * 0.5f / half_height};
        return {
            .x = static_cast<u32>(width * 0.5f - point.x * scale),
            .y = static_cast<u32>(height * 0.5f - point.y * scale)};
    }

    auto render(const std::span<const id::id_type> outlined = {}) const -> void
    {
        for (u32 i{0}; i < graphics::frame_buffer_count + 1; ++i)
        {
            graphics_test::pump_events();
            graphics::scene::prepare();
            const graphics::SurfaceFrame frame{
                .surface = surface,
                .info = {.camera_entity = id::id_type{camera}},
                .outline = {.entities = outlined, .color = outline_color}};
            graphics::render_frame({&frame, 1});
        }
    }

    [[nodiscard]] auto pick(const math::u32v2 pixel) const -> id::id_type
    {
        std::vector<id::id_type> answers;
        REQUIRE(
            graphics::request_pick(
                surface.get_id(), pixel.x, pixel.y, [&](const id::id_type e) { answers.push_back(e); }));
        render();
        REQUIRE(answers.size() == 1);
        return answers.front();
    }

    [[nodiscard]] auto take_picture(const std::span<const id::id_type> outlined = {}) const -> Picture
    {
        Picture picture{};
        REQUIRE(
            graphics::request_readback(
                surface.get_id(),
                [&](const graphics::ReadbackImage &image)
                {
                    picture = {.width = image.width, .height = image.height, .rgba = graphics::to_rgba8_srgb(image)};
                    for (size_t i{3}; i < image.pixels.size(); i += 4)
                    {
                        picture.alpha = std::max(picture.alpha, math::half_to_float(image.pixels[i]));
                    }
                }));
        render(outlined);
        REQUIRE(picture.width == surface.width());
        return picture;
    }

    model::EditorContent editor_content;
    id::id_type cube{id::invalid_id};
    graphics::Surface surface;
    game_entity::EntityId camera;
    game_entity::EntityId light;
    std::vector<game_entity::EntityId> boxes;
    bool is_orthographic{false};
};

auto is_same(const std::span<const u8> a, const std::span<const u8> b) -> bool
{
    return std::ranges::equal(a, b);
}

// What the outline changed: all of the pixels next to the shape, none in it, and none further away than its width.
// The shape is where the boxes alone differ from an empty picture.
auto check_outline(const Picture &empty, const Picture &alone, const Picture &plain, const Picture &outlined) -> void
{
    const auto is_shape{[&](const u32 x, const u32 y) { return !is_same(empty.at(x, y), alone.at(x, y)); }};
    constexpr s32 reach{4};
    u32 shape{0};
    u32 line{0};
    u32 missing{0};
    u32 too_far{0};
    u32 inside{0};
    for (u32 y{0}; y < plain.height; ++y)
    {
        for (u32 x{0}; x < plain.width; ++x)
        {
            const bool is_changed{!is_same(plain.at(x, y), outlined.at(x, y))};
            if (is_shape(x, y))
            {
                ++shape;
                inside += is_changed ? 1 : 0;
                continue;
            }
            f32 distance{static_cast<f32>(reach)};
            for (s32 dy{-reach}; dy <= reach; ++dy)
            {
                for (s32 dx{-reach}; dx <= reach; ++dx)
                {
                    const s32 other_x{static_cast<s32>(x) + dx};
                    const s32 other_y{static_cast<s32>(y) + dy};
                    if (other_x >= 0 && other_y >= 0 && other_x < static_cast<s32>(plain.width) &&
                        other_y < static_cast<s32>(plain.height) &&
                        is_shape(static_cast<u32>(other_x), static_cast<u32>(other_y)))
                    {
                        distance = std::min(distance, std::hypot(static_cast<f32>(dx), static_cast<f32>(dy)));
                    }
                }
            }
            if (distance < 1.5f)
            {
                const std::span<const u8> pixel{outlined.at(x, y)};
                ++line;
                // Opaque too, also where the picture is empty: the UI blends it by its alpha.
                missing += pixel[0] == 255 && pixel[1] == 0 && pixel[2] == 255 && pixel[3] == 255 ? 0 : 1;
            }
            too_far += distance >= 2.6f && is_changed ? 1 : 0;
        }
    }
    CHECK(shape > 50);
    CHECK(line > 20);
    CHECK(missing == 0);
    CHECK(too_far == 0);
    CHECK(inside == 0);
    CHECK(outlined.alpha == 1.f);
}

auto check_picks(const render::Projection projection) -> void
{
    CAPTURE(static_cast<u32>(projection));
    Stage stage{projection, {.x = 240, .y = 160}};
    const Picture empty{stage.take_picture()};
    CHECK_FALSE(id::is_valid(stage.pick({.x = 120, .y = 80})));

    // The second one stands behind the first and is drawn later.
    const game_entity::EntityId front{stage.add_box({.x = 0.f, .y = 0.f, .z = 0.f})};
    const game_entity::EntityId behind{stage.add_box({.x = 0.7f, .y = 0.3f, .z = 2.f})};
    CHECK(stage.pick(stage.pixel_of({.x = 0.f, .y = 0.f, .z = -0.5f})) == front);
    CHECK(stage.pick(stage.pixel_of({.x = 0.42f, .y = 0.3f, .z = -0.5f})) == front);
    CHECK(stage.pick(stage.pixel_of({.x = 1.1f, .y = 0.7f, .z = 1.5f})) == behind);
    CHECK_FALSE(id::is_valid(stage.pick(stage.pixel_of({.x = 1.1f, .y = -0.7f, .z = 1.5f}))));
    // Outside of the surface, as after it was made smaller.
    CHECK_FALSE(id::is_valid(stage.pick({.x = 5000, .y = 80})));
    CHECK_FALSE(id::is_valid(stage.pick({.x = 240, .y = 80})));

    // A row and a column in one frame each. They agree with the picture to the pixel.
    const Picture picture{stage.take_picture()};
    for (const bool is_row : {true, false})
    {
        CAPTURE(is_row);
        const auto pixel{
            [&](const u32 along) -> math::u32v2
            { return is_row ? math::u32v2{.x = along, .y = 70} : math::u32v2{.x = 110, .y = along}; }};
        std::vector<id::id_type> answers(is_row ? picture.width : picture.height, 0);
        for (u32 i{0}; i < answers.size(); ++i)
        {
            REQUIRE(
                graphics::request_pick(
                    stage.surface.get_id(),
                    pixel(i).x,
                    pixel(i).y,
                    [&answers, i](const id::id_type entity) { answers[i] = entity; }));
        }
        stage.render();
        u32 wrong{0};
        for (u32 i{0}; i < answers.size(); ++i)
        {
            const auto [x, y]{pixel(i)};
            wrong += id::is_valid(answers[i]) == is_same(picture.at(x, y), empty.at(x, y)) ? 1 : 0;
        }
        CHECK(wrong == 0);
        CHECK(std::ranges::count(answers, id::id_type{front}) > 20);
        CHECK((!is_row || std::ranges::count(answers, id::id_type{behind}) > 10));
    }

    // What isn't drawn isn't found.
    Stage::show(front, false);
    CHECK_FALSE(id::is_valid(stage.pick(stage.pixel_of({.x = -0.4f, .y = 0.f, .z = -0.5f}))));
}

auto check_outlines(const render::Projection projection) -> void
{
    CAPTURE(static_cast<u32>(projection));
    Stage stage{projection, {.x = 240, .y = 160}};
    const Picture empty{stage.take_picture()};
    const game_entity::EntityId front{stage.add_box({.x = 0.f, .y = 0.f, .z = 0.f})};
    const game_entity::EntityId behind{stage.add_box({.x = 0.7f, .y = 0.3f, .z = 2.f})};
    const Picture both{stage.take_picture()};
    Stage::show(front, false);
    const Picture behind_alone{stage.take_picture()};
    Stage::show(front, true);

    // Through the one in front.
    const std::vector<id::id_type> one{id::id_type{behind}};
    check_outline(empty, behind_alone, both, stage.take_picture(one));
    // Both as one shape, whatever their order.
    const std::vector<id::id_type> two{id::id_type{behind}, id::id_type{front}};
    check_outline(empty, both, both, stage.take_picture(two));
    // The next frames have none, and an entity without a mesh gets none.
    CHECK(stage.take_picture().rgba == both.rgba);
    const std::vector<id::id_type> without_mesh{id::id_type{stage.camera}};
    CHECK(stage.take_picture(without_mesh).rgba == both.rgba);
    const Picture outlined{stage.take_picture(one)};
    Stage::show(behind, false);
    const Picture hidden{stage.take_picture()};
    CHECK(stage.take_picture(one).rgba == hidden.rgba);
    Stage::show(behind, true);
    CHECK(stage.take_picture(one).rgba == outlined.rgba);
}

}

TEST_SUITE_BEGIN("picking");

TEST_CASE("a pick finds the nearest mesh under the pixel")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    check_picks(render::Projection::perspective);
    check_picks(render::Projection::orthographic);
    session.shutdown_and_check();
}

TEST_CASE("an outline goes around the chosen meshes, also behind others")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    check_outlines(render::Projection::perspective);
    check_outlines(render::Projection::orthographic);
    session.shutdown_and_check();
}

TEST_CASE("an outline ends at the edge of a surface that became smaller")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    {
        Stage stage{render::Projection::orthographic, {.x = 240, .y = 160}};
        const game_entity::EntityId box{stage.add_box({.x = 2.9f, .y = 0.f, .z = 0.f})};
        const std::vector<id::id_type> outlined{id::id_type{box}};
        static_cast<void>(stage.take_picture(outlined));
        for (const math::u32v2 size :
             {math::u32v2{.x = 180, .y = 120}, {.x = 330, .y = 150}, {.x = 200, .y = 220}, {.x = 110, .y = 90}})
        {
            stage.surface.resize(size.x, size.y);
            stage.update_camera();
            const Picture plain{stage.take_picture()};
            const Picture picture{stage.take_picture(outlined)};
            Stage::show(box, false);
            const Picture empty{stage.take_picture()};
            Stage::show(box, true);
            check_outline(empty, plain, plain, picture);
        }
    }
    session.shutdown_and_check();
}

TEST_CASE("each surface of a frame has its own picks and outline")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    {
        Stage stage{render::Projection::orthographic, {.x = 120, .y = 80}};
        const game_entity::EntityId left{stage.add_box({.x = -1.f, .y = 0.f, .z = 0.f})};
        const game_entity::EntityId right{stage.add_box({.x = 1.f, .y = 0.f, .z = 0.f})};
        const graphics::Surface other{graphics::create_offscreen_surface(120, 80)};
        REQUIRE(other.is_valid());
        // The same picture, twice as large: its pixel is another one, or none, in the others.
        const graphics::Surface large{graphics::create_offscreen_surface(240, 160)};
        REQUIRE(large.is_valid());
        const Picture plain{stage.take_picture()};
        const std::vector<id::id_type> left_only{id::id_type{left}};
        const std::vector<id::id_type> right_only{id::id_type{right}};
        const Picture left_outlined{stage.take_picture(left_only)};
        const Picture right_outlined{stage.take_picture(right_only)};
        CHECK(left_outlined.rgba != right_outlined.rgba);

        std::vector<id::id_type> answers(3, 0);
        std::vector<std::vector<u8>> pictures(2);
        const std::vector<graphics::Surface> surfaces{stage.surface, other, large};
        const math::u32v2 left_pixel{stage.pixel_of({.x = -1.f, .y = 0.f, .z = 0.f})};
        const math::u32v2 right_pixel{stage.pixel_of({.x = 1.f, .y = 0.f, .z = 0.f})};
        const std::vector<math::u32v2> pixels{
            left_pixel, right_pixel, {.x = right_pixel.x * 2, .y = right_pixel.y * 2}};
        for (size_t i{0}; i < 3; ++i)
        {
            REQUIRE(
                graphics::request_pick(
                    surfaces[i].get_id(),
                    pixels[i].x,
                    pixels[i].y,
                    [&answers, i](const id::id_type entity) { answers[i] = entity; }));
        }
        for (size_t i{0}; i < 2; ++i)
        {
            REQUIRE(
                graphics::request_readback(
                    surfaces[i].get_id(),
                    [&pictures, i](const graphics::ReadbackImage &image)
                    { pictures[i] = graphics::to_rgba8_srgb(image); }));
        }
        for (u32 i{0}; i < graphics::frame_buffer_count + 1; ++i)
        {
            graphics_test::pump_events();
            graphics::scene::prepare();
            const graphics::FrameInfo info{.camera_entity = id::id_type{stage.camera}};
            const graphics::SurfaceFrame frames[]{
                {.surface = stage.surface, .info = info, .outline = {.entities = left_only, .color = outline_color}},
                {.surface = other, .info = info, .outline = {.entities = right_only, .color = outline_color}},
                {.surface = large, .info = info}};
            graphics::render_frame(frames);
        }
        CHECK(answers[0] == left);
        CHECK(answers[1] == right);
        CHECK(answers[2] == right);
        CHECK(pictures[0] == left_outlined.rgba);
        CHECK(pictures[1] == right_outlined.rgba);
        graphics::remove_surface(other.get_id());
        graphics::remove_surface(large.get_id());
    }
    session.shutdown_and_check();
}

TEST_CASE("a pick is dropped with its surface")
{
    graphics_test::Session session{};
    if (!session.is_running())
    {
        return;
    }
    {
        const Stage stage{render::Projection::perspective, {.x = 64, .y = 64}};
        u32 calls{0};
        const auto count{[&](id::id_type) { ++calls; }};
        const graphics::Surface removed{graphics::create_offscreen_surface(64, 64)};
        REQUIRE(graphics::request_pick(removed.get_id(), 1, 1, count));
        graphics::remove_surface(removed.get_id());
        CHECK_FALSE(graphics::request_pick(removed.get_id(), 1, 1, count));

        // And one that was drawn, before its answer came.
        const graphics::Surface second{graphics::create_offscreen_surface(64, 64)};
        REQUIRE(graphics::request_pick(second.get_id(), 1, 1, count));
        const graphics::SurfaceFrame frame{.surface = second};
        graphics::render_frame({&frame, 1});
        graphics::remove_surface(second.get_id());
        stage.render();
        CHECK(calls == 0);

        // A surface that shows nothing answers too, once.
        const graphics::Surface third{graphics::create_offscreen_surface(64, 64)};
        id::id_type answer{0};
        REQUIRE(
            graphics::request_pick(
                third.get_id(),
                1,
                1,
                [&](const id::id_type entity)
                {
                    ++calls;
                    answer = entity;
                }));
        for (u32 i{0}; i < 2 * graphics::frame_buffer_count; ++i)
        {
            const graphics::SurfaceFrame empty_frame{.surface = third};
            graphics::render_frame({&empty_frame, 1});
        }
        CHECK(calls == 1);
        CHECK_FALSE(id::is_valid(answer));
        graphics::remove_surface(third.get_id());
    }
    session.shutdown_and_check();
}

TEST_SUITE_END();
