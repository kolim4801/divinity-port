#include <stdlib.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "divinity/borders.h"
#include "divinity/render.h"

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); exit(1); } } while (0)

static void rect_eq(div_rect_t r, int x, int y, int w, int h)
{
    CHECK(r.x == x && r.y == y && r.w == w && r.h == h);
}

static void test_layout_math(void)
{
    const struct { uint32_t w, h; div_aspect_mode_t aspect; int x, gw; bool visible; } cases[] = {
        {1280, 720, DIV_ASPECT_4_3_BORDERS, 160, 960, true},
        {1920, 1080, DIV_ASPECT_4_3_BORDERS, 240, 1440, true},
        {1920, 1200, DIV_ASPECT_4_3_BORDERS, 160, 1600, true},
        {1280, 720, DIV_ASPECT_WIDESCREEN, 0, 1280, false},
        {800, 600, DIV_ASPECT_4_3_BORDERS, 0, 800, false}
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        div_display_layout_t l;
        CHECK(div_display_layout_compute(cases[i].w, cases[i].h, cases[i].aspect, DIV_BORDERS_TOUCH, &l) == DIV_OK);
        rect_eq(l.game, cases[i].x, 0, cases[i].gw, (int)cases[i].h);
        CHECK(l.borders_visible == cases[i].visible);
        if (cases[i].visible) {
            rect_eq(l.left, 0, 0, cases[i].x, (int)cases[i].h);
            rect_eq(l.right, cases[i].x + cases[i].gw, 0, cases[i].x, (int)cases[i].h);
        } else CHECK(l.left.w == 0 && l.right.w == 0);
    }
}

static void check_buttons(const div_border_button_t *b, uint32_t n, int32_t w, int32_t h)
{
    for (uint32_t i = 0; i < n; ++i) {
        CHECK(b[i].x >= 0 && b[i].y >= 0 && b[i].w > 0 && b[i].h > 0);
        CHECK(b[i].x + b[i].w <= w && b[i].y + b[i].h <= h);
        for (uint32_t j = 0; j < i; ++j)
            CHECK(b[i].x + b[i].w <= b[j].x || b[j].x + b[j].w <= b[i].x ||
                   b[i].y + b[i].h <= b[j].y || b[j].y + b[j].h <= b[i].y);
    }
}

static void test_modes_and_contexts_no_overlap(void)
{
    const uint32_t widths[] = {1280, 1920}, heights[] = {720, 1080};
    for (size_t k = 0; k < 2; ++k) for (uint32_t mode = 0; mode <= DIV_BORDERS_OFF; ++mode)
        for (uint32_t ctx = 0; ctx <= DIV_BORDER_CTX_FRONTEND; ++ctx) {
            div_display_layout_t l; div_side_borders_t sb;
            div_side_borders_init(&sb);
            CHECK(div_display_layout_compute(widths[k], heights[k], DIV_ASPECT_4_3_BORDERS, mode, &l) == DIV_OK);
            CHECK(div_side_borders_update(&sb, &l, ctx) == DIV_OK);
            if (mode == DIV_BORDERS_ART || mode == DIV_BORDERS_OFF)
                CHECK(sb.left_count == 0 && sb.right_count == 0 && !sb.has_stick);
            else CHECK(sb.left_count > 0 && sb.right_count > 0);
            check_buttons(sb.left_buttons, sb.left_count, l.left.w, (int32_t)l.win_h);
            check_buttons(sb.right_buttons, sb.right_count, l.right.w, (int32_t)l.win_h);
            if (mode == DIV_BORDERS_TOUCH && ctx == DIV_BORDER_CTX_GAMEPLAY) {
                CHECK(sb.has_stick);
                for (uint32_t i = 0; i < sb.left_count; ++i)
                    CHECK(sb.left_buttons[i].y + sb.left_buttons[i].h <= sb.stick_cy - sb.stick_r ||
                           sb.left_buttons[i].y >= sb.stick_cy + sb.stick_r);
            }
            if (mode == DIV_BORDERS_CONTROLLER) {
                uint32_t focused = 0;
                for (uint32_t i = 0; i < sb.left_count; ++i) focused += sb.left_buttons[i].focused ? 1u : 0u;
                for (uint32_t i = 0; i < sb.right_count; ++i) focused += sb.right_buttons[i].focused ? 1u : 0u;
                CHECK(focused == 1);
            }
        }
}

static void setup(div_side_borders_t *sb, div_display_layout_t *l, div_border_mode_t mode)
{
    div_side_borders_init(sb);
    CHECK(div_display_layout_compute(1280, 720, DIV_ASPECT_4_3_BORDERS, mode, l) == DIV_OK);
    CHECK(div_side_borders_update(sb, l, DIV_BORDER_CTX_GAMEPLAY) == DIV_OK);
}

static const div_border_button_t *find_button(const div_side_borders_t *sb, div_border_action_t action, div_display_region_t *region)
{
    for (uint32_t side = 0; side < 2; ++side) {
        const div_border_button_t *b = side ? sb->right_buttons : sb->left_buttons;
        uint32_t n = side ? sb->right_count : sb->left_count;
        for (uint32_t i = 0; i < n; ++i) if (b[i].action == action) {
            *region = side ? DIV_REGION_RIGHT : DIV_REGION_LEFT;
            return &b[i];
        }
    }
    CHECK(false);
    return NULL;
}

static void test_multitouch_and_mouse_cancel(void)
{
    div_side_borders_t sb; div_display_layout_t l; div_border_action_t action; bool changed;
    div_display_region_t region;
    setup(&sb, &l, DIV_BORDERS_TOUCH);
    CHECK(div_side_borders_pointer_touch(&sb, 1, DIV_REGION_LEFT, (float)sb.stick_cx, (float)sb.stick_cy, 0, &action, &changed) == DIV_OK);
    CHECK(sb.stick_active && changed);
    /* Radial deadzone (<15%) yields zero drift; 50% scales smoothly; >100% clamps to 1.0. */
    CHECK(div_side_borders_pointer_touch(&sb, 1, DIV_REGION_LEFT, (float)sb.stick_cx + (float)sb.stick_r * 0.10f, (float)sb.stick_cy, 1, &action, &changed) == DIV_OK);
    CHECK(sb.stick_nx == 0.0f && sb.stick_ny == 0.0f);
    CHECK(div_side_borders_pointer_touch(&sb, 1, DIV_REGION_LEFT, (float)sb.stick_cx + (float)sb.stick_r * 0.50f, (float)sb.stick_cy, 1, &action, &changed) == DIV_OK);
    CHECK(sb.stick_nx > 0.35f && sb.stick_nx < 0.50f && sb.stick_ny == 0.0f);
    CHECK(div_side_borders_pointer_touch(&sb, 1, DIV_REGION_LEFT, (float)(sb.stick_cx + 10 * sb.stick_r), (float)(sb.stick_cy - 10 * sb.stick_r), 1, &action, &changed) == DIV_OK);
    CHECK(sb.stick_active && changed && sb.stick_nx > 0 && sb.stick_ny < 0);
    CHECK(hypotf(sb.stick_nx, sb.stick_ny) <= 1.001f);
    const div_border_button_t *b = find_button(&sb, DIV_BORDER_ACT_LOOT_ALL, &region);
    float x = (float)b->x + (float)b->w / 2, y = (float)b->y + (float)b->h / 2;
    CHECK(div_side_borders_pointer_touch(&sb, 2, region, x, y, 0, &action, &changed) == DIV_OK);
    CHECK(sb.pressed_active && sb.stick_active);
    CHECK(div_side_borders_pointer_touch(&sb, 2, region, x, y, 2, &action, &changed) == DIV_OK);
    CHECK(action == DIV_BORDER_ACT_LOOT_ALL && sb.stick_active);
    b = find_button(&sb, DIV_BORDER_ACT_TOGGLE_PAUSE, &region);
    x = (float)b->x + (float)b->w / 2; y = (float)b->y + (float)b->h / 2;
    CHECK(div_side_borders_pointer_mouse(&sb, region, x, y, true, false, &action, &changed) == DIV_OK);
    CHECK(div_side_borders_pointer_mouse(&sb, region, x, y, false, true, &action, &changed) == DIV_OK);
    CHECK(action == DIV_BORDER_ACT_TOGGLE_PAUSE && sb.stick_active);
    CHECK(div_side_borders_pointer_touch(&sb, 1, DIV_REGION_LEFT, (float)sb.stick_cx, (float)sb.stick_cy, 2, &action, &changed) == DIV_OK);
    CHECK(div_side_borders_pointer_touch(&sb, 1, DIV_REGION_LEFT, (float)sb.stick_cx, (float)sb.stick_cy, 0, &action, &changed) == DIV_OK);
    CHECK(div_side_borders_pointer_touch(&sb, 1, DIV_REGION_LEFT, (float)(sb.stick_cx + 5), (float)(sb.stick_cy - 5), 1, &action, &changed) == DIV_OK);
    CHECK(div_side_borders_pointer_touch(&sb, 2, region, x, y, 0, &action, &changed) == DIV_OK);
    CHECK(sb.stick_active && sb.pressed_active);
    div_side_borders_cancel(&sb, &changed);
    CHECK(changed && !sb.stick_active && !sb.pressed_active && sb.stick_nx == 0 && sb.stick_ny == 0);
}

static void test_controller_input(void)
{
    div_side_borders_t sb; div_display_layout_t l; div_border_action_t action;
    const uint32_t buttons[] = {DIV_PAD_BTN_X, DIV_PAD_BTN_Y, DIV_PAD_BTN_B, DIV_PAD_BTN_A, DIV_PAD_BTN_SELECT, DIV_PAD_BTN_START};
    const div_border_action_t expected[] = {DIV_BORDER_ACT_LOOT_ALL, DIV_BORDER_ACT_PYRAMID_WARP, DIV_BORDER_ACT_TOGGLE_HD2D, DIV_BORDER_ACT_TOGGLE_RADIAL, DIV_BORDER_ACT_OPEN_JOURNAL, DIV_BORDER_ACT_TOGGLE_PAUSE};
    setup(&sb, &l, DIV_BORDERS_CONTROLLER);
    for (size_t i = 0; i < 6; ++i) {
        uint32_t prev = i < 4 ? DIV_PAD_BTN_LB : 0;
        uint32_t curr = prev | buttons[i];
        CHECK(div_side_borders_controller_input(&sb, prev, curr, 0, &action) == DIV_OK && action == expected[i]);
        CHECK(div_side_borders_controller_input(&sb, curr, curr, 0, &action) == DIV_OK && action == DIV_BORDER_ACT_NONE);
    }
    CHECK(sb.focus_side == 0 && sb.focus_idx == 0);
    CHECK(div_side_borders_controller_input(&sb, 0, 0, 1, &action) == DIV_OK);
    CHECK(sb.focus_side == 0 && sb.focus_idx == 1 && sb.left_buttons[1].focused);
    CHECK(div_side_borders_controller_input(&sb, 0, 0, -1, &action) == DIV_OK);
    CHECK(sb.focus_side == 0 && sb.focus_idx == 0 && sb.left_buttons[0].focused);
    CHECK(div_side_borders_controller_input(&sb, 0, 0, -1, &action) == DIV_OK);
    CHECK(sb.focus_side == 1 && sb.focus_idx == (int32_t)sb.right_count - 1 && sb.right_buttons[sb.right_count - 1].focused);
    div_border_action_t focused = sb.right_buttons[sb.right_count - 1].action;
    CHECK(div_side_borders_controller_input(&sb, 0, DIV_PAD_BTN_A, 0, &action) == DIV_OK && action == focused);
}

static void test_window_stack_esc(void)
{
    div_ui_window_stack_t s; uint32_t closed = 0;
    div_ui_window_init(&s);
    CHECK(div_ui_window_push(&s, 10) == DIV_OK && div_ui_window_push(&s, 20) == DIV_OK && div_ui_window_push(&s, 30) == DIV_OK);
    CHECK(!div_ui_window_handle_esc(&s, false, &closed) && s.depth == 3);
    CHECK(div_ui_window_handle_esc(&s, true, &closed) && closed == 30);
    CHECK(div_ui_window_handle_esc(&s, true, &closed) && closed == 20);
    CHECK(div_ui_window_handle_esc(&s, true, &closed) && closed == 10);
    CHECK(!div_ui_window_handle_esc(&s, true, &closed) && s.depth == 0);
    for (uint32_t i = 0; i < DIV_UI_WINDOW_STACK_MAX; ++i) CHECK(div_ui_window_push(&s, i) == DIV_OK);
    CHECK(div_ui_window_push(&s, 99) == DIV_ERR_BOUNDS);
}

static void test_camera_pan_speed(void)
{
    const uint32_t pct[] = {50, 100, 300, 10, 999};
    const float expected[] = {0.5f, 1.0f, 3.0f, 0.5f, 3.0f};
    for (size_t i = 0; i < 5; ++i) {
        div_camera_t c; div_camera_init(&c, 0, 0);
        div_camera_apply_pan(&c, 2.0f, 1.0f, 0.5f, pct[i]);
        CHECK(c.x == expected[i] && c.y == expected[i] * 0.5f);
    }
    div_camera_t c; div_camera_init(&c, 2, 3);
    div_camera_apply_pan(&c, NAN, 1, 0.5f, 100); CHECK(c.x == 2 && c.y == 3);
    div_camera_apply_pan(&c, 2, INFINITY, 0.5f, 100); CHECK(c.x == 2 && c.y == 3);
    div_camera_apply_pan(&c, 2, 1, 0, 100); CHECK(c.x == 2 && c.y == 3);
    div_camera_apply_pan(&c, 2, 1, -1, 100); CHECK(c.x == 2 && c.y == 3);
    c.photo_mode = true;
    div_camera_apply_pan(&c, 2, 1, 0.5f, 100);
    CHECK(c.x == 2 && c.y == 3 && c.photo_offset_x == 1 && c.photo_offset_y == 0.5f);
}

static void test_compose_frames(void)
{
    div_framebuffer_t game, full; div_side_borders_t sb; div_display_layout_t l;
    CHECK(div_fb_init(&game, 960, 720) == DIV_OK);
    CHECK(div_fb_init(&full, 1280, 720) == DIV_OK);
    for (uint32_t y = 0; y < game.height; ++y) for (uint32_t x = 0; x < game.width; ++x) {
        uint8_t *p = game.rgba + (size_t)y * game.stride_bytes + (size_t)x * 4;
        p[0] = (uint8_t)(x ^ y); p[1] = 120; p[2] = 180; p[3] = 255;
    }
    for (uint32_t mode = DIV_BORDERS_TOUCH; mode <= DIV_BORDERS_OFF; ++mode) {
        setup(&sb, &l, mode);
        CHECK(div_side_borders_compose(&sb, &full, &game, &l) == DIV_OK);
        for (uint32_t y = 0; y < 720; ++y)
            CHECK(memcmp(full.rgba + (size_t)y * full.stride_bytes + 160u * 4u, game.rgba + (size_t)y * game.stride_bytes, 960u * 4u) == 0);
        for (uint32_t side = 0; side < 2; ++side) {
            uint32_t start = side ? 1120 : 0; bool different = false;
            const uint8_t *first = full.rgba + (size_t)start * 4;
            for (uint32_t y = 0; y < 720; ++y) for (uint32_t x = start; x < start + 160; ++x) {
                const uint8_t *p = full.rgba + (size_t)y * full.stride_bytes + (size_t)x * 4;
                if (mode == DIV_BORDERS_OFF) CHECK(p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 255);
                else if (memcmp(p, first, 3) != 0) different = true;
            }
            if (mode != DIV_BORDERS_OFF) CHECK(different);
        }
    }
    div_fb_free(&game); div_fb_free(&full);
}

int main(void)
{
    test_layout_math();
    test_modes_and_contexts_no_overlap();
    test_multitouch_and_mouse_cancel();
    test_controller_input();
    test_window_stack_esc();
    test_camera_pan_speed();
    test_compose_frames();
    puts("PASS: test_borders_qol_ui");
    return 0;
}
