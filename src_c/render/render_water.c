// SPDX-License-Identifier: GPL-3.0-or-later
#include "divinity/render.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

static float limit(float v, float lo, float hi)
{
    return !isfinite(v) ? lo : v < lo ? lo : v > hi ? hi : v;
}

static uint32_t color(float r, float g, float b)
{
    return ((uint32_t)limit(r, 0, 255) << 24) |
           ((uint32_t)limit(g, 0, 255) << 16) |
           ((uint32_t)limit(b, 0, 255) << 8) | 255u;
}

uint32_t div_water_sample_classic(float x, float y, float anim_time)
{
    x = limit(x, -1000000, 1000000); y = limit(y, -1000000, 1000000);
    anim_time = limit(anim_time, -1000000, 1000000);
    float qx = floorf(x / 4.0f), qy = floorf(y / 3.0f);
    float wobble = sinf(qx * 0.43f + anim_time * 1.1f) +
                   cosf(qy * 0.61f - anim_time * 0.8f);
    float band = sinf(qy * 0.8f + wobble * 0.5f + anim_time * 0.5f);
    return color(12 + 3 * wobble + 3 * band, 64 + 6 * wobble + 5 * band,
                 91 + 7 * wobble + 6 * band);
}

uint32_t div_water_sample_hd2d(float x, float y, const div_weather_state_t *weather)
{
    x = limit(x, -1000000, 1000000); y = limit(y, -1000000, 1000000);
    float t = weather ? limit(weather->anim_time, -1000000, 1000000) : 0;
    float wind = weather ? limit(weather->wind_x, -100, 100) : 0;
    float day = weather ? limit(weather->time_of_day, 0, 1) : 0.5f;
    float flash = weather ? limit(weather->lightning_flash, 0, 1) : 0;
    float u = x * 0.08f - wind * t * 0.12f;
    float ripple = sinf(u + y * 0.16f + t) * 0.55f +
                   sinf(u * 2.1f - y * 0.29f - t * 1.4f) * 0.3f +
                   cosf(u * 4.0f + y * 0.43f + t * 1.7f) * 0.15f;
    float glint = powf(fmaxf(0, sinf(y * 0.24f + ripple * 2 + t * 1.3f) *
                                      cosf(u * 0.7f - t * 0.5f)), 12) * 95;
    float sky = 0.35f + 0.65f * sinf(day * 3.14159265f);
    return color  (18 + 14 * ripple + 35 * sky + glint + 125 * flash,
                   74 + 18 * ripple + 48 * sky + glint + 125 * flash,
                  105 + 20 * ripple + 58 * sky + glint + 125 * flash);
}

static bool water_at(const div_render_scene_t *scene, int x, int y)
{
    return x >= 0 && y >= 0 && x < DIV_RENDER_MAP_W && y < DIV_RENDER_MAP_H &&
           scene->tiles[y * DIV_RENDER_MAP_W + x] == DIV_TILE_WATER;
}

static bool water_light_blocked(const div_render_scene_t *scene, const div_light_emitter_t *l,
                                int tx, int ty)
{
    int x = (int)roundf(limit(l->x, 0, DIV_RENDER_MAP_W - 1));
    int y = (int)roundf(limit(l->y, 0, DIV_RENDER_MAP_H - 1));
    int dx = abs(tx - x), dy = -abs(ty - y), error = dx + dy;
    while (x != tx || y != ty) {
        int step = 2 * error;
        if (step >= dy) { error += dy; x += x < tx ? 1 : -1; }
        if (step <= dx) { error += dx; y += y < ty ? 1 : -1; }
        if (x != tx || y != ty) {
            div_tile_kind_t tile = scene->tiles[y * DIV_RENDER_MAP_W + x];
            if (tile == DIV_TILE_STONE_WALL || tile == DIV_TILE_DOOR_CLOSED) return true;
        }
    }
    return false;
}

/* Composites animated water and mirrored reflections sampled from the current fb onto water tiles. */
void div_water_apply_reflection_pass(const div_renderer_t *renderer, div_framebuffer_t *fb)
{
    if (!renderer || !fb || !fb->rgba || !fb->width || !fb->height ||
        (uint64_t)fb->width * 4 > fb->stride_bytes ||
        (uint64_t)fb->width * 4 > fb->capacity_bytes ||
        fb->height - 1 > (fb->capacity_bytes - (size_t)fb->width * 4) / fb->stride_bytes)
        return;
    div_camera_t camera = renderer->camera;
    camera.interp_alpha = fminf(1.0f, fmaxf(0.0f, camera.interp_alpha));
    float cx, cy;
    div_camera_get_interpolated(&camera, &cx, &cy);
    float zoom = camera.zoom;
    if (!isfinite(zoom) || zoom <= 0 || zoom > DIV_RENDER_ZOOM_MAX ||
        !isfinite(camera.prev_x) || !isfinite(camera.prev_y) ||
        !isfinite(cx) || !isfinite(cy)) return;
    if (fb->height > 360u) {
        float resolution_scale = limit((float)fb->height / 360.0f, 1.0f, DIV_RENDER_ZOOM_MAX);
        if (zoom * resolution_scale > DIV_RENDER_ZOOM_MAX) resolution_scale = DIV_RENDER_ZOOM_MAX / zoom;
        cx *= resolution_scale; cy *= resolution_scale; zoom *= resolution_scale;
    }
    if (!isfinite(cx) || !isfinite(cy)) return;
    double origin_x = fb->width * 0.5 - cx, origin_y = fb->height * 0.5 - cy;
    double hw = DIV_RENDER_TILE_W * 0.5 * zoom, hh = DIV_RENDER_TILE_H * 0.5 * zoom;
    bool visible = false;
    for (int ty = 0; ty < DIV_RENDER_MAP_H && !visible; ++ty) for (int tx = 0; tx < DIV_RENDER_MAP_W; ++tx) {
        if (!water_at(&renderer->scene, tx, ty)) continue;
        double sx = (tx - ty) * hw + origin_x;
        double sy = (tx + ty) * hh + origin_y;
        if (sx + hw >= 0 && sy + hh >= 0 && sx - hw < fb->width && sy - hh < fb->height) {
            visible = true;
            break;
        }
    }
    if (!visible) return;
    enum { RW = 256, RH = 144 };
    uint8_t reflection[RW * RH * 4];
    uint32_t rw = fb->width < RW ? fb->width : RW;
    uint32_t rh = fb->height < RH ? fb->height : RH;
    if (renderer->config.profile == DIV_RENDER_PROFILE_VIM1S_LOW) {
        if (rw > RW / 2) rw = RW / 2;
        if (rh > RH / 2) rh = RH / 2;
    }
    for (uint32_t y = 0; y < rh; ++y)
        for (uint32_t x = 0; x < rw; ++x) {
            size_t src = (size_t)((uint64_t)y * fb->height / rh) * fb->stride_bytes +
                         (size_t)((uint64_t)x * fb->width / rw) * 4;
            size_t dst = ((size_t)y * rw + x) * 4;
            for (int c = 0; c < 4; ++c) reflection[dst + c] = fb->rgba[src + c];
        }
    float time = limit(renderer->weather.anim_time, -1000000, 1000000);
    bool hd = renderer->config.mode == DIV_RENDER_MODE_HD2D_ULTRA;
    if ((size_t)fb->width > SIZE_MAX / fb->height / sizeof(uint32_t)) return;
    uint32_t *shore = calloc((size_t)fb->width * fb->height, sizeof(*shore));
    if (shore) {
        for (int ty = 0; ty < DIV_RENDER_MAP_H; ++ty) for (int tx = 0; tx < DIV_RENDER_MAP_W; ++tx) {
            if (!water_at(&renderer->scene, tx, ty)) continue;
            double sx = (tx - ty) * hw + origin_x;
            double sy = (tx + ty) * hh + origin_y;
            if (sx + hw < 0 || sy + hh < 0 || sx - hw >= fb->width || sy - hh >= fb->height) continue;
            uint32_t x0 = (uint32_t)fmax(0, floor(sx - hw));
            uint32_t y0 = (uint32_t)fmax(0, floor(sy - hh));
            uint32_t x1 = (uint32_t)fmin(fb->width - 1.0, ceil(sx + hw));
            uint32_t y1 = (uint32_t)fmin(fb->height - 1.0, ceil(sy + hh));
            for (uint32_t py = y0; py <= y1; ++py) for (uint32_t px = x0; px <= x1; ++px) {
                float dx = (float)((px + 0.5 - sx) / hw), dy = (float)((py + 0.5 - sy) / hh);
                if (fabsf(dx) + fabsf(dy) <= 1) shore[(size_t)py * fb->width + px] = 1;
            }
        }
        for (uint32_t px = 0; px < fb->width; ++px) {
            uint32_t top = 0;
            for (uint32_t py = 0; py < fb->height; ++py) {
                uint32_t *pixel = &shore[(size_t)py * fb->width + px];
                if (*pixel) {
                    if (!top) top = py + 1;
                    *pixel = top;
                } else top = 0;
            }
        }
    }
    uint32_t cap = renderer->config.profile == DIV_RENDER_PROFILE_VIM1S_LOW ?
                   DIV_RENDER_MAX_LIGHTS_PER_TILE_VIM1S : DIV_RENDER_MAX_LIGHTS_PER_TILE_DESKTOP;
    uint32_t total = renderer->scene.emitter_count < DIV_RENDER_MAX_LIGHTS ?
                     renderer->scene.emitter_count : DIV_RENDER_MAX_LIGHTS;
    for (int ty = 0; ty < DIV_RENDER_MAP_H; ++ty) for (int tx = 0; tx < DIV_RENDER_MAP_W; ++tx) {
        if (!water_at(&renderer->scene, tx, ty)) continue;
        double sx = (tx - ty) * hw + origin_x;
        double sy = (tx + ty) * hh + origin_y;
        if (sx + hw < 0 || sy + hh < 0 || sx - hw >= fb->width || sy - hh >= fb->height) continue;
        uint32_t x0 = (uint32_t)fmax(0, floor(sx - hw));
        uint32_t y0 = (uint32_t)fmax(0, floor(sy - hh));
        uint32_t x1 = (uint32_t)fmin(fb->width - 1.0, ceil(sx + hw));
        uint32_t y1 = (uint32_t)fmin(fb->height - 1.0, ceil(sy + hh));
        bool n = !water_at(&renderer->scene, tx, ty - 1);
        bool s = !water_at(&renderer->scene, tx, ty + 1);
        bool e = !water_at(&renderer->scene, tx + 1, ty);
        bool w = !water_at(&renderer->scene, tx - 1, ty);
        bool blocked[DIV_RENDER_MAX_LIGHTS];
        for (uint32_t i = 0; i < total; ++i) {
            const div_light_emitter_t *l = &renderer->scene.emitters[i];
            blocked[i] = !l->enabled || (l->kind != DIV_LIGHT_TORCH && l->kind != DIV_LIGHT_SPELL &&
                                        l->kind != DIV_LIGHT_CAMPFIRE) || !isfinite(l->x) || !isfinite(l->y) ||
                         !isfinite(l->radius) || l->radius <= 0 || !isfinite(l->intensity) || l->intensity <= 0.0f ||
                         water_light_blocked(&renderer->scene, l, tx, ty);
        }
        for (uint32_t py = y0; py <= y1; ++py) for (uint32_t px = x0; px <= x1; ++px) {
            float dx = (float)((px + 0.5 - sx) / hw), dy = (float)((py + 0.5 - sy) / hh);
            if (fabsf(dx) + fabsf(dy) > 1) continue;
            float wobble = hd ? sinf(py * 0.15f + time * 1.3f) * 2.5f :
                                sinf(floorf(py / 3.0f) * 0.6f + time) * 2;
            double rx = fmax(0, fmin(fb->width - 1.0, px + wobble));
            uint32_t pool_top_y = shore ? shore[(size_t)py * fb->width + px] - 1 : 0;
            double mirrored_y = 2.0 * (double)pool_top_y - 1.0 - (double)py;
            bool mirror_row = pool_top_y != 0 && mirrored_y >= 0.0 &&
                              mirrored_y < (double)pool_top_y;
            double ry = fmax(0.0, fmin(fb->height - 1.0, mirrored_y));
            uint32_t bx = (uint32_t)(rx * rw / fb->width), by = (uint32_t)(ry * rh / fb->height);
            const uint8_t *ref = mirror_row ? reflection + ((size_t)by * rw + bx) * 4 : NULL;
            uint8_t *out = fb->rgba + (size_t)py * fb->stride_bytes + (size_t)px * 4;
            float sample_x = (tx + (dx + dy) * 0.5f) * 32.0f;
            float sample_y = (ty + (dy - dx) * 0.5f) * 16.0f;
            uint32_t sample = hd ? div_water_sample_hd2d(sample_x, sample_y, &renderer->weather) :
                                   div_water_sample_classic(sample_x, sample_y, time);
            float foam = hd && ((n && dx - dy > 0.75f) || (s && dy - dx > 0.75f) ||
                                (e && dx + dy > 0.75f) || (w && -dx - dy > 0.75f)) ? 28 : 0;
            float light[3] = {0, 0, 0};
            uint32_t count = 0;
            for (uint32_t i = 0; i < total && count < cap; ++i) {
                if (blocked[i]) continue;
                const div_light_emitter_t *l = &renderer->scene.emitters[i];
                float dist = hypotf(tx + (dx + dy) * 0.5f - l->x, ty + (dy - dx) * 0.5f - l->y);
                if (dist >= l->radius) continue;
                ++count;
                float strength = (1 - dist / l->radius) * limit(l->intensity, 0, 4) *
                                 (0.5f + 0.5f * sinf(py * 0.55f + time * 3 + limit(l->flicker_phase, -1000, 1000))) * 45;
                light[0] += strength * limit(l->r, 0, 1);
                light[1] += strength * limit(l->g, 0, 1);
                light[2] += strength * limit(l->b, 0, 1);
            }
            for (int c = 0; c < 3; ++c) {
                float base = (float)((sample >> (24 - c * 8)) & 255u);
                float reflected = mirror_row ? ref[c] : base;
                out[c] = (uint8_t)limit(base * 0.68f + reflected * 0.32f + foam + light[c], 0, 255);
            }
            out[3] = 255;
        }
    }
    free(shore);
}
