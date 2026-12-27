// SPDX-License-Identifier: GPL-3.0-or-later
#include "divinity/render.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { W = DIV_RENDER_MAP_W, H = DIV_RENDER_MAP_H, CELLS = W * H };

static float clamp(float x, float lo, float hi)
{
    return isnan(x) || x < lo ? lo : x > hi ? hi : x;
}

static bool valid_fb(const div_framebuffer_t *fb)
{
    if (!fb || !fb->rgba || !fb->width || !fb->height || (uint64_t)fb->width * 4 > SIZE_MAX)
        return false;
    size_t row = (size_t)fb->width * 4;
    return row <= fb->stride_bytes && row <= fb->capacity_bytes &&
           fb->height - 1 <= (fb->capacity_bytes - row) / fb->stride_bytes;
}

div_status_t div_fb_init(div_framebuffer_t *fb, uint32_t width, uint32_t height)
{
    if (!fb || !width || !height) return DIV_ERR_INVALID;
    if ((uint64_t)width * 4 > SIZE_MAX || height > SIZE_MAX / ((size_t)width * 4))
        return DIV_ERR_BOUNDS;
    size_t stride = (size_t)width * 4, size = stride * height;
    uint8_t *rgba = malloc(size);
    if (!rgba) return DIV_ERR_INTERNAL;
    *fb = (div_framebuffer_t){width, height, stride, rgba, size, true};
    return DIV_OK;
}

void div_fb_free(div_framebuffer_t *fb)
{
    if (!fb) return;
    if (fb->owns_buffer) free(fb->rgba);
    *fb = (div_framebuffer_t){0};
}

void div_fb_clear(div_framebuffer_t *fb, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    if (!valid_fb(fb)) return;
    const uint8_t rgba[] = {r, g, b, a};
    for (uint32_t y = 0; y < fb->height; ++y)
        for (uint32_t x = 0; x < fb->width; ++x)
            memcpy(fb->rgba + (size_t)y * fb->stride_bytes + (size_t)x * 4, rgba, 4);
}

void div_camera_init(div_camera_t *c, float x, float y)
{
    if (c) *c = (div_camera_t){.x = x, .y = y, .prev_x = x, .prev_y = y,
                              .zoom = 1, .interp_alpha = 1};
}

void div_camera_set_zoom(div_camera_t *c, float zoom)
{
    if (c) c->zoom = clamp(zoom, DIV_RENDER_ZOOM_MIN, DIV_RENDER_ZOOM_MAX);
}

void div_camera_set_photo_mode(div_camera_t *c, bool enabled)
{
    if (!c) return;
    c->photo_mode = enabled;
    if (!enabled) c->photo_offset_x = c->photo_offset_y = 0;
}

void div_camera_get_interpolated(const div_camera_t *c, float *x, float *y)
{
    if (!c) return;
    float a = clamp(c->interp_alpha, 0, 1);
    if (x) *x = (1 - a) * c->prev_x + a * c->x + (c->photo_mode ? c->photo_offset_x : 0);
    if (y) *y = (1 - a) * c->prev_y + a * c->y + (c->photo_mode ? c->photo_offset_y : 0);
}

div_status_t div_renderer_init(div_renderer_t *r, const div_render_config_t *config)
{
    if (!r) return DIV_ERR_INVALID;
    div_render_config_t settings = config ? *config : (div_render_config_t){
        .mode = DIV_RENDER_MODE_HD2D_ULTRA, .profile = DIV_RENDER_PROFILE_DESKTOP,
        .bloom_enabled = true, .bloom_intensity = 0.65f, .show_hud = true};
    *r = (div_renderer_t){.config = settings, .light_grid = {.width = W, .height = H}};
    r->last_profile = r->config.profile;
    memset(r->light_grid.dirty, 1, sizeof r->light_grid.dirty);
    div_camera_init(&r->camera, 0, 0);
    div_status_t result = div_upscale_cache_init(&r->upscale_cache, DIV_RENDER_MAX_CACHE_ENTRIES,
                                                  DIV_RENDER_MAX_CACHE_BYTES);
    r->initialized = result == DIV_OK;
    return result;
}

void div_renderer_shutdown(div_renderer_t *r)
{
    if (!r) return;
    div_upscale_cache_free(&r->upscale_cache);
    r->initialized = false;
}

void div_renderer_request_mode_toggle(div_renderer_t *r)
{
    if (!r) return;
    r->mode_toggle_pending = true;
    r->pending_mode = r->config.mode == DIV_RENDER_MODE_CLASSIC ?
                      DIV_RENDER_MODE_HD2D_ULTRA : DIV_RENDER_MODE_CLASSIC;
}

static bool in_radius(const div_light_emitter_t *l, int x, int y)
{
    return l->enabled && isfinite(l->radius) && l->radius > 0 &&
           hypotf(x - l->x, y - l->y) < l->radius;
}

static void dirty_light(div_light_grid_t *grid, const div_light_emitter_t *l)
{
    for (int i = 0; i < CELLS; ++i)
        if (in_radius(l, i % W, i / W)) grid->dirty[i] = 1;
}

div_status_t div_renderer_set_door_state(div_renderer_t *r, uint32_t index, bool open)
{
    if (!r) return DIV_ERR_INVALID;
    if (index >= 32) return DIV_ERR_BOUNDS;
    for (int i = 0, door = 0; i < CELLS; ++i) {
        div_tile_kind_t tile = r->scene.tiles[i];
        if (tile != DIV_TILE_DOOR_CLOSED && tile != DIV_TILE_DOOR_OPEN) continue;
        if ((uint32_t)door++ != index) continue;
        if ((tile == DIV_TILE_DOOR_OPEN) == open) return DIV_OK;
        uint32_t bit = UINT32_C(1) << index;
        r->scene.tiles[i] = open ? DIV_TILE_DOOR_OPEN : DIV_TILE_DOOR_CLOSED;
        r->scene.door_open_mask = open ? r->scene.door_open_mask | bit : r->scene.door_open_mask & ~bit;
        r->light_grid.occluders[i] = !open;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
            if (abs(x - i % W) <= 1 && abs(y - i / W) <= 1) r->light_grid.dirty[y * W + x] = 1;
        for (uint32_t j = 0; j < r->scene.emitter_count && j < DIV_RENDER_MAX_LIGHTS; ++j) {
            const div_light_emitter_t *l = &r->scene.emitters[j];
            if (in_radius(l, i % W, i / W)) dirty_light(&r->light_grid, l);
        }
        ++r->light_grid.version;
        return DIV_OK;
    }
    return DIV_ERR_BOUNDS;
}

div_status_t div_renderer_set_light(div_renderer_t *r, const div_light_emitter_t *l)
{
    if (!r || !l || !isfinite(l->x) || !isfinite(l->y) || !isfinite(l->radius) ||
        l->radius < 0 || (l->enabled && l->radius == 0)) return DIV_ERR_INVALID;
    uint32_t i = 0;
    while (i < r->scene.emitter_count && i < DIV_RENDER_MAX_LIGHTS &&
           r->scene.emitters[i].id != l->id) ++i;
    if (i == DIV_RENDER_MAX_LIGHTS) return DIV_ERR_BOUNDS;
    if (i == r->scene.emitter_count) ++r->scene.emitter_count;
    else dirty_light(&r->light_grid, &r->scene.emitters[i]);
    r->scene.emitters[i] = *l;
    dirty_light(&r->light_grid, l);
    return DIV_OK;
}

static bool blocked(const div_light_grid_t *grid, const div_light_emitter_t *l, int tx, int ty)
{
    int x = (int)roundf(clamp(l->x, 0, W - 1)), y = (int)roundf(clamp(l->y, 0, H - 1));
    int dx = abs(tx - x), dy = -abs(ty - y), error = dx + dy;
    while (x != tx || y != ty) {
        int step = 2 * error;
        if (step >= dy) { error += dy; x += x < tx ? 1 : -1; }
        if (step <= dx) { error += dx; y += y < ty ? 1 : -1; }
        if ((x != tx || y != ty) && grid->occluders[y * W + x]) return true;
    }
    return false;
}

void div_renderer_update_light_grid(div_renderer_t *r)
{
    if (!r) return;
    div_light_grid_t *g = &r->light_grid;
    if (r->last_profile != r->config.profile) {
        memset(g->dirty, 1, sizeof g->dirty);
        r->last_profile = r->config.profile;
    }
    uint32_t cap = r->config.profile == DIV_RENDER_PROFILE_VIM1S_LOW ?
                   DIV_RENDER_MAX_LIGHTS_PER_TILE_VIM1S : DIV_RENDER_MAX_LIGHTS_PER_TILE_DESKTOP;
    uint32_t rebuilt = 0;
    for (int i = 0; i < CELLS; ++i) {
        if (!g->dirty[i]) continue;
        int x = i % W, y = i / W;
        g->r[i] = g->g[i] = g->b[i] = 0;
        for (uint32_t j = 0, used = 0; j < r->scene.emitter_count &&
             j < DIV_RENDER_MAX_LIGHTS && used < cap; ++j) {
            const div_light_emitter_t *l = &r->scene.emitters[j];
            if (!in_radius(l, x, y) || !(l->intensity > 0) || blocked(g, l, x, y)) continue;
            float d = hypotf(x - l->x, y - l->y) / l->radius, edge = 1 - d * d;
            float light = clamp(l->intensity, 0, 16) * edge * edge / (1 + 8 * d * d);
            g->r[i] += light * clamp(l->r, 0, 1);
            g->g[i] += light * clamp(l->g, 0, 1);
            g->b[i] += light * clamp(l->b, 0, 1);
            ++used;
        }
        g->dirty[i] = 0;
        ++rebuilt;
    }
    if (rebuilt) ++g->dirty_rebuilds;
    r->stats.dirty_cells_updated += rebuilt;
}

bool div_renderer_is_rain_visible_at(const div_renderer_t *r, uint32_t x, uint32_t y)
{
    return r && x < W && y < H && r->weather.rain_intensity > 0 && !r->light_grid.roof_mask[y * W + x];
}

void div_renderer_load_aleroth_demo_scene(div_renderer_t *r)
{
    if (!r) return;
    r->scene = (div_render_scene_t){.player_x = 11, .player_y = 14, .apprentice_x = 13,
        .apprentice_y = 12, .barrel_x = 6, .barrel_y = 12, .pyramid_x = 12, .pyramid_y = 14};
    r->light_grid = (div_light_grid_t){.width = W, .height = H, .version = r->light_grid.version + 1};
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        int i = y * W + x;
        div_tile_kind_t tile = DIV_TILE_GRASS;
        if ((x >= 5 && x <= 16 && y >= 7 && y <= 16) || (x >= 10 && x <= 11) ||
            (y >= 13 && y <= 14)) tile = DIV_TILE_COBBLESTONE;
        if (x >= 13 && x <= 19 && y >= 6 && y <= 11) tile = DIV_TILE_COBBLESTONE;
        if (x >= 14 && x <= 18 && y >= 7 && y <= 10 && (x != 18 || (y > 7 && y < 10)) &&
            (x != 14 || y != 7)) tile = DIV_TILE_WATER;
        if (x >= 5 && x <= 11 && y >= 7 && y <= 12) {
            bool wall = x == 5 || x == 11 || y == 7 || y == 12;
            tile = wall ? DIV_TILE_STONE_WALL : DIV_TILE_WOOD_FLOOR;
            r->scene.roof_mask[i] = r->light_grid.roof_mask[i] = 1;
            if (y == 12 && (x == 8 || x == 10)) tile = DIV_TILE_DOOR_CLOSED;
        }
        r->scene.tiles[i] = tile;
        r->light_grid.occluders[i] = tile == DIV_TILE_STONE_WALL || tile == DIV_TILE_DOOR_CLOSED;
    }
    const div_light_emitter_t lights[] = {
        {1, DIV_LIGHT_TORCH, 6, 13, 3.2f, 1.0f, 1, .54f, .18f, 0, true, 0},
        {2, DIV_LIGHT_TORCH, 10, 13, 3.2f, 1.0f, 1, .54f, .18f, 2, true, 0},
        {3, DIV_LIGHT_CAMPFIRE, 15, 13, 5, 1.4f, 1, .43f, .12f, 1, true, 0},
        {4, DIV_LIGHT_PYRAMID, 12, 14, 4, 1.1f, .2f, .8f, 1, 0, true, 0},
        {5, DIV_LIGHT_SCONCE, 8, 10, 7, 2.8f, 1, .43f, .12f, 3, true, 0},
        {6, DIV_LIGHT_TORCH, 16, 11, 3.5f, 1, 1, .63f, .22f, 4, true, 0}};
    memcpy(r->scene.emitters, lights, sizeof lights);
    r->scene.emitter_count = sizeof lights / sizeof lights[0];
    r->weather = (div_weather_state_t){.time_of_day = .78f, .rain_intensity = .35f,
        .mist_intensity = .30f, .dust_intensity = .25f, .wind_x = .4f};
    r->camera.y = r->camera.prev_y = (W + H - 2) * DIV_RENDER_TILE_H * .25f * r->camera.zoom;
    memset(r->light_grid.dirty, 1, sizeof r->light_grid.dirty);
    div_renderer_update_light_grid(r);
}

typedef struct { double x, y; } point_t;
typedef struct { double x0, y0, hw, hh; float zoom; bool hd; } view_t;

static point_t project(view_t v, double x, double y)
{
    return (point_t){(x - y) * v.hw + v.x0, (x + y) * v.hh + v.y0};
}

static void pixel(div_framebuffer_t *fb, int64_t x, int64_t y, uint32_t rgb, float alpha)
{
    if (x < 0 || y < 0 || x >= fb->width || y >= fb->height) return;
    uint8_t *p = fb->rgba + (size_t)y * fb->stride_bytes + (size_t)x * 4;
    for (int c = 0; c < 3; ++c) {
        float value = (rgb >> (16 - 8 * c)) & 255;
        p[c] = (uint8_t)(p[c] + (value - p[c]) * alpha);
    }
    p[3] = 255;
}

static void rect(div_framebuffer_t *fb, double x, double y, double w, double h, uint32_t rgb)
{
    int64_t left = (int64_t)fmax(0, fmin(fb->width, round(x)));
    int64_t top = (int64_t)fmax(0, fmin(fb->height, round(y)));
    int64_t right = (int64_t)fmax(0, fmin(fb->width, round(x + w)));
    int64_t bottom = (int64_t)fmax(0, fmin(fb->height, round(y + h)));
    for (int64_t j = top; j < bottom; ++j)
        for (int64_t i = left; i < right; ++i) pixel(fb, i, j, rgb, 1);
}

static uint32_t hash(uint32_t n)
{
    n = (n ^ (n >> 16)) * UINT32_C(0x7feb352d);
    n = (n ^ (n >> 15)) * UINT32_C(0x846ca68b);
    return n ^ (n >> 16);
}

static uint32_t lit(const div_light_grid_t *g, int i, uint32_t rgb, float relief, bool hd)
{
    float light[] = {g->r[i], g->g[i], g->b[i]};
    uint32_t out = 0;
    for (int c = 0; c < 3; ++c) {
        float base = (rgb >> (16 - 8 * c)) & 255;
        float gain = hd ? .56f + .92f * light[c] : .94f;
        out = (out << 8) | (uint32_t)clamp(base * gain + relief * (1 + (hd ? light[c] : 0)), 0, 255);
    }
    return out;
}

static void tile(const div_renderer_t *r, div_framebuffer_t *fb, view_t v, int i, bool raised)
{
    div_tile_kind_t kind = r->scene.tiles[i];
    bool wall = kind == DIV_TILE_STONE_WALL, door = kind == DIV_TILE_DOOR_CLOSED || kind == DIV_TILE_DOOR_OPEN;
    if (raised && !wall && !door) return;
    point_t p = project(v, i % W, i / W);
    double height = raised ? (wall ? 22 : 19) * v.zoom : 0;
    int64_t left = (int64_t)fmax(0, fmin(fb->width, floor(p.x - v.hw)));
    int64_t top = (int64_t)fmax(0, fmin(fb->height, floor(p.y - v.hh - height)));
    double right = fmin(fb->width, ceil(p.x + v.hw)), bottom = fmin(fb->height, ceil(p.y + v.hh));
    for (int64_t y = top; y < bottom; ++y) for (int64_t x = left; x < right; ++x) {
        float u = (float)((x + .5 - p.x) / v.hw), z = (float)((y + .5 - p.y) / v.hh);
        float edge = 1 - fabsf(u), q = z + (float)(height / v.hh);
        if (edge < 0 || q < -edge || z > edge) continue;
        int a = (int)clamp((u + q + 1) * 8, 0, 15), b = (int)clamp((q - u + 1) * 8, 0, 15);
        int noise = (int)(hash((uint32_t)(i * 269 + b * 16 + a)) % 13) - 6;
        uint32_t base = 0x77717c;
        float relief = noise;
        if (raised && door) {
            float panel = (u + 1) * 12;
            if (kind == DIV_TILE_DOOR_OPEN) panel = (u + .93f) * 39;
            if (panel < 2 || panel > 22 || z < -edge - height / v.hh + 1) continue;
            int row = (int)((edge - z) * DIV_RENDER_TILE_H / 2);
            base = row == 5 || row == 13 ? 0x596171 : (int)panel % 4 == 0 ? 0x61362a : 0xa2623e;
            if (row == 9 && panel > 16 && panel < 20) base = 0xe6b864;
        } else if (raised && q > edge) {
            int row = (int)((edge - z) * DIV_RENDER_TILE_H / 2), col = (int)(fabsf(u) * 16);
            base = row % 6 == 0 || (col + row / 6 * 5) % 9 == 0 ? 0x514b53 :
                   u < 0 ? 0x93909a : 0x746e80;
        } else if (raised) {
            base = a == 0 || b == 0 || a == 15 || b == 15 ? 0x905855 : 0xb18a80;
        } else if (kind == DIV_TILE_WATER) {
            base = 0x245d76;
        } else if (kind == DIV_TILE_GRASS) {
            base = (a + b * 3 + i) % 13 == 0 ? 0x78914e : 0x485f3e;
        } else if (kind == DIV_TILE_WOOD_FLOOR || door) {
            base = b % 4 == 0 || (a + b / 4 * 3) % 15 == 0 ? 0x623f33 : 0x9c6e4a;
        } else {
            int seam = (a + b / 5 * 4) % 8;
            relief += b % 5 == 0 || seam == 0 ? -23 : b % 5 == 1 || seam == 1 ? 12 : 0;
        }
        pixel(fb, x, y, lit(&r->light_grid, i, base, relief, v.hd), 1);
    }
}

static void glow(div_framebuffer_t *fb, point_t p, float rx, float ry, uint32_t rgb, float strength)
{
    if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(rx) || !isfinite(ry) ||
        !isfinite(strength) || rx <= 0 || ry <= 0) return;
    double left = floor(p.x - rx), right = ceil(p.x + rx);
    double top = floor(p.y - ry), bottom = ceil(p.y + ry);
    if (!isfinite(left) || !isfinite(right) || !isfinite(top) || !isfinite(bottom) ||
        left < (double)INT64_MIN || right > (double)INT64_MAX ||
        top < (double)INT64_MIN || bottom > (double)INT64_MAX) return;
    if (p.x + rx < 0 || p.y + ry < 0 || p.x - rx >= fb->width || p.y - ry >= fb->height) return;
    int64_t x0 = (int64_t)left, x1 = (int64_t)right;
    int64_t y0 = (int64_t)top, y1 = (int64_t)bottom;
    for (int64_t y = y0; y <= y1; ++y)
        for (int64_t x = x0; x <= x1; ++x) {
            float a = (float)((x + .5 - p.x) / rx), b = (float)((y + .5 - p.y) / ry);
            float fade = 1 - a * a - b * b;
            if (fade > 0) pixel(fb, x, y, rgb, fade * fade * strength);
        }
}

typedef struct { double x, y; unsigned kind; const div_light_emitter_t *light; } prop_t;

static void sprite(div_framebuffer_t *fb, view_t v, prop_t prop, float time)
{
    if (!isfinite(time)) time = 0.0f;
    else time = (float)fmod((double)time, 1024.0 * 6.283185307179586);
    static const char *const art[][12] = {
        {"  111  7 ", "  121  7 ", "  333  7 ", "  434  6 ", " 4414466 ", " 45144 6 ",
         " 45444   ", " 45414   ", " 55111   ", "  1 1    ", "  2 2    "},
        {"       7 ", "   11  6 ", "  1221 6 ", "  2331 6 ", "  144  6 ", "  141446 ",
         "  151  6 ", "  151  6 ", " 11511 6 ", " 11111 6 ", "  2 2    "},
        {"  22322  ", " 2333332 ", " 1212121 ", " 2454542 ", " 2454542 ",
         " 2454542 ", " 1212121 ", "  22222  "},
        {"    7    ", "    6    ", "   267   ", "   125   ", "  12655  ", "  12455  ",
         " 1333555 ", " 3334445 ", "  33445  "},
        {"     4   ", "   4 5   ", "   456   ", "  45654  ", "   555   ", "    2    ",
         "    2    ", "    1    ", "    1    "},
        {"     4   ", "   4 5   ", "   4564  ", "  45654  ", "  56654  ", " 2455542 ",
         "  21112  "}};
    static const uint32_t palette[][7] = {
        {0x343448,0xacc7cb,0xeab883,0x8c293a,0xd5474e,0xc0ad76,0xeaf7df},
        {0x383059,0x7162ac,0xe8b898,0x8874ca,0x54447f,0x9d7355,0xbdfbff},
        {0x494954,0x70412f,0xd39a62,0x98633e,0xb8834c,0xffffff,0xffffff},
        {0x275782,0x348ab7,0xa37c45,0xe9bf72,0x154267,0x6ee5fc,0xd9fcff},
        {0x4c3434,0x856448,0xebe4af,0xe85a2c,0xffa43e,0xfff0a2,0xffffff},
        {0x503839,0x926047,0xe4c084,0xe84727,0xff9635,0xfff1a4,0xffffff}};
    point_t p = project(v, prop.x, prop.y);
    float s = v.zoom * 1.45f;
    if (v.hd) glow(fb, p, 10 * s, 4 * s, 0x15121d, .62f);
    int h = 0;
    while (art[prop.kind][h]) ++h;
    float f = prop.light ? sinf(time * 10 + clamp(prop.light->flicker_phase, -1000, 1000)) : 0;
    if (!isfinite(f)) f = 1.0f;
    float pulse = f;
    if (v.hd && (prop.kind == 3 || prop.light))
        glow(fb, (point_t){p.x, p.y - h * s * .67}, 16 * s, 14 * s,
             prop.kind == 3 ? 0x5bddff : 0xff9b39, .23f + .07f * pulse);
    for (int y = 0; y < h; ++y) for (int x = 0; x < 9; ++x) {
        char c = art[prop.kind][y][x];
        if (c == ' ') continue;
        float sway = prop.kind >= 4 && y < 4 ? pulse * (4 - y) * .28f : 0;
        rect(fb, p.x + (x - 4.5 + sway) * s, p.y + (y - h) * s, s, s, palette[prop.kind][c - '1']);
    }
}

static void weather(const div_renderer_t *r, div_framebuffer_t *fb, view_t v)
{
    double t = isfinite(r->weather.anim_time) ? (double)r->weather.anim_time : 0.0;
    float rain = clamp(r->weather.rain_intensity, 0, 1);
    float wind = clamp(r->weather.wind_x, -2, 2);
    for (unsigned i = 0; i < (unsigned)(rain * 540); ++i) {
        double x = fmod(hash(i * 2 + 1) * 0x1p-32 * fb->width + (wind + 2) * t * 43, fb->width);
        double y = fmod(hash(i * 2 + 2) * 0x1p-32 * fb->height + t * (240 + i % 53), fb->height);
        for (int j = 0; j < 11; ++j) {
            int64_t px = (int64_t)floor(x - j * (.23 + wind * .12)), py = (int64_t)y + j;
            double u = (px + .5 - v.x0) / v.hw, z = (py + .5 - v.y0) / v.hh;
            double tx = floor((z + u + 1) * .5), ty = floor((z - u + 1) * .5);
            if (tx >= 0 && tx < W && ty >= 0 && ty < H &&
                div_renderer_is_rain_visible_at(r, (uint32_t)tx, (uint32_t)ty))
                pixel(fb, px, py, 0xb5cce6, .27f * (11 - j) / 11);
        }
    }
    for (unsigned i = 0; i < 13; ++i) {
        point_t p = project(v, 3 + fmod(t * (.12 + i % 3 * .08) + i * 7, 18), 4 + i * 11 % 17);
        float mist = clamp(r->weather.mist_intensity, 0, 1);
        if (mist > 0) glow(fb, p, 68 * v.zoom, 9 * v.zoom, 0xadb3ca, mist * .24f);
    }
    for (unsigned i = 0; i < (unsigned)(clamp(r->weather.dust_intensity, 0, 1) * 120); ++i) {
        point_t p = project(v, 4 + fmod(i * 7 + t * .24, 16), 5 + i * 11 % 14 + sin(fmod(t, 6.283185307179586) + i) * .3);
        if (p.x > -1 && p.x < fb->width && p.y > 0 && p.y < fb->height + 24.0)
            pixel(fb, (int64_t)p.x, (int64_t)(p.y - i % 23), 0xffdc8e, .46f);
    }
}

static void bloom(const div_renderer_t *r, div_framebuffer_t *fb)
{
    uint32_t d = (r->config.vim1s_scaled_buffers || r->config.profile == DIV_RENDER_PROFILE_VIM1S_LOW) ? 4 : 2;
    size_t w = (fb->width + (size_t)d - 1) / d, h = (fb->height + (size_t)d - 1) / d;
    if (w > SIZE_MAX / h / (6 * sizeof(float))) return;
    float *a = calloc(w * h * 6, sizeof *a);
    if (!a) return;
    float *b = a + w * h * 3;
    for (size_t y = 0; y < h; ++y) for (size_t x = 0; x < w; ++x) {
        float sum[3] = {0}; unsigned n = 0;
        for (uint32_t j = 0; j < d && y * d + j < fb->height; ++j)
            for (uint32_t i = 0; i < d && x * d + i < fb->width; ++i) {
                const uint8_t *p = fb->rgba + (y * d + j) * fb->stride_bytes + (x * d + i) * 4;
                float l = (.2126f * p[0] + .7152f * p[1] + .0722f * p[2]) / 255;
                float knee = clamp((l - .46f) / .20f, 0, 1);
                float weight = fmaxf(l - .56f, 0) + .05f * knee * knee;
                for (int c = 0; c < 3; ++c) sum[c] += p[c] / 255.0f * weight;
                ++n;
            }
        for (int c = 0; c < 3; ++c) a[(y * w + x) * 3 + c] = sum[c] / n;
    }
    static const float weights[5] = {1.0f/16, 4.0f/16, 6.0f/16, 4.0f/16, 1.0f/16};
    for (int pass = 0; pass < 2; ++pass) {
        float *src = pass ? b : a, *dst = pass ? a : b;
        for (size_t y = 0; y < h; ++y) for (size_t x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                float s = 0;
                for (int k = -2; k <= 2; ++k) {
                    size_t xx = pass ? x : (size_t)fmax(0, fmin((double)w - 1, (double)x + k));
                    size_t yy = pass ? (size_t)fmax(0, fmin((double)h - 1, (double)y + k)) : y;
                    s += src[(yy * w + xx) * 3 + c] * weights[k + 2];
                }
                dst[(y * w + x) * 3 + c] = s;
            }
    }
    float intensity = clamp(r->config.bloom_intensity, 0, 1.5f);
    for (uint32_t y = 0; y < fb->height; ++y) for (uint32_t x = 0; x < fb->width; ++x) {
        uint8_t *p = fb->rgba + (size_t)y * fb->stride_bytes + (size_t)x * 4;
        for (int c = 0; c < 3; ++c)
            p[c] = (uint8_t)clamp(p[c] + 255 * intensity * a[((size_t)(y / d) * w + x / d) * 3 + c], 0, 255);
    }
    free(a);
}

void div_renderer_apply_post_fx(const div_renderer_t *r, div_framebuffer_t *fb)
{
    if (!r || !valid_fb(fb)) return;
    if (r->config.mode == DIV_RENDER_MODE_HD2D_ULTRA && r->config.bloom_enabled && r->config.bloom_intensity > 0)
        bloom(r, fb);
    float flash = clamp(r->weather.lightning_flash, 0, 1);
    for (uint32_t y = 0; y < fb->height; ++y) for (uint32_t x = 0; x < fb->width; ++x) {
        uint8_t *p = fb->rgba + (size_t)y * fb->stride_bytes + (size_t)x * 4;
        float filter = 1;
        if (r->config.filter == DIV_FILTER_CRT_SCANLINE && (y & 1)) filter = .80f;
        if (r->config.filter == DIV_FILTER_LCD_GRID && (x % 3 == 0 || y % 3 == 0)) filter = .90f;
        for (int c = 0; c < 3; ++c) {
            float value = p[c] / 255.0f;
            if (r->config.mode == DIV_RENDER_MODE_HD2D_ULTRA) {
                float dx = (2.0f * x + 1) / fb->width - 1, dy = (2.0f * y + 1) / fb->height - 1;
                value = value * (c == 0 ? 1.06f : c == 2 ? 1.04f : .98f) + flash * .32f;
                value = value * (2.51f * value + .03f) / (value * (2.43f * value + .59f) + .14f);
                value *= 1 - .12f * clamp((dx * dx + dy * dy) * .5f, 0, 1);
            }
            p[c] = (uint8_t)clamp(value * filter * 255, 0, 255);
        }
    }
}

static void hud_text(div_framebuffer_t *fb, int x, int y, const char *s)
{
    static const char chars[] = "ACDHILRSTU2- ";
    static const uint8_t glyph[][7] = {
        {14,17,17,31,17,17,17},{14,17,16,16,16,17,14},{30,17,17,17,17,17,30},
        {17,17,17,31,17,17,17},{31,4,4,4,4,4,31},{16,16,16,16,16,16,31},
        {30,17,17,30,20,18,17},{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},
        {17,17,17,17,17,17,14},{14,17,1,2,4,8,31},{0,0,0,31,0,0,0},{0,0,0,0,0,0,0}};
    for (; *s; ++s, x += 6) {
        const char *p = strchr(chars, *s);
        if (!p) continue;
        for (int j = 0; j < 7; ++j) for (int i = 0; i < 5; ++i)
            if (glyph[p - chars][j] & (1u << (4 - i))) pixel(fb, x + i, y + j, 0xf2d999, 1);
    }
}

void div_renderer_draw_hud(const div_renderer_t *r, div_framebuffer_t *fb)
{
    if (!r || !valid_fb(fb)) return;
    if (fb->width > (uint32_t)INT_MAX) return;
    double bottom = fb->height, right = fb->width;
    for (int bar = 0; bar < 2; ++bar) {
        double y = bottom - 30 + bar * 12;
        rect(fb, 8, y, 104, 10, 0x292931); rect(fb, 9, y + 1, 102, 8, 0xc3a35b);
        rect(fb, 11, y + 2, 98, 6, 0x171820);
        for (int j = 0; j < 5; ++j)
            rect(fb, 12, y + 2 + j, bar ? 72 : 83, 1,
                 bar ? (j < 2 ? 0x528fea : 0x2053a4) : (j < 2 ? 0xe15b60 : 0x97263b));
    }
    static const uint32_t icons[] = {0xe8873f, 0x6bbbe7, 0xbc6cdb, 0xdd5263};
    for (int i = 0; i < 4; ++i) {
        double x = right - 82 + i * 19, y = bottom - 26;
        rect(fb, x, y, 17, 18, 0x34333a); rect(fb, x + 1, y + 1, 15, 16, 0xb69a59);
        rect(fb, x + 2, y + 2, 13, 14, 0x1d1c29); rect(fb, x + 5, y + 5, 7, 8, icons[i]);
        rect(fb, x + 7, y + 3, 3, 3, 0xf3ddad);
    }
    const char *label = r->config.mode == DIV_RENDER_MODE_HD2D_ULTRA ? "HD-2D ULTRA" : "CLASSIC";
    double width = strlen(label) * 6 + 8, x = right - width - 8;
    rect(fb, x, 8, width, 13, 0x9d8044); rect(fb, x + 1, 9, width - 2, 11, 0x30271f);
    hud_text(fb, (int)x + 4, 11, label);
}

typedef struct { float depth; int tile_index; prop_t prop; } draw_item_t;

static void copy_water_tiles(const div_render_scene_t *scene, div_framebuffer_t *fb,
                             const div_framebuffer_t *water_fb, view_t v)
{
    double hw = v.hw, hh = v.hh;
    for (int ty = 0; ty < H; ++ty) for (int tx = 0; tx < W; ++tx) {
        if (scene->tiles[ty * W + tx] != DIV_TILE_WATER) continue;
        point_t p = project(v, tx, ty);
        double sx = p.x, sy = p.y;
        if (sx + hw < 0 || sy + hh < 0 || sx - hw >= fb->width || sy - hh >= fb->height) continue;
        uint32_t x0 = (uint32_t)fmax(0, floor(sx - hw));
        uint32_t y0 = (uint32_t)fmax(0, floor(sy - hh));
        uint32_t x1 = (uint32_t)fmin(fb->width - 1.0, ceil(sx + hw));
        uint32_t y1 = (uint32_t)fmin(fb->height - 1.0, ceil(sy + hh));
        for (uint32_t py = y0; py <= y1; ++py) {
            uint8_t *dst = fb->rgba + (size_t)py * fb->stride_bytes;
            const uint8_t *src = water_fb->rgba + (size_t)py * water_fb->stride_bytes;
            for (uint32_t px = x0; px <= x1; ++px) {
                float dx = (float)((px + 0.5 - sx) / hw), dy = (float)((py + 0.5 - sy) / hh);
                if (fabsf(dx) + fabsf(dy) <= 1.0f) memcpy(dst + (size_t)px * 4, src + (size_t)px * 4, 4);
            }
        }
    }
}

div_status_t div_renderer_render_frame(div_renderer_t *r, div_framebuffer_t *fb, float interp_alpha, float elapsed_seconds)
{
    if (!r || !valid_fb(fb) || !r->initialized) return DIV_ERR_INVALID;
    div_camera_t camera = r->camera;
    camera.interp_alpha = clamp(interp_alpha, 0, 1);
    if (!isfinite(camera.x) || !isfinite(camera.y) ||
        !isfinite(camera.prev_x) || !isfinite(camera.prev_y) ||
        !isfinite(camera.zoom) || camera.zoom < DIV_RENDER_ZOOM_MIN || camera.zoom > DIV_RENDER_ZOOM_MAX ||
        (camera.photo_mode && (!isfinite(camera.photo_offset_x) || !isfinite(camera.photo_offset_y))))
        return DIV_ERR_INVALID;
    float cx, cy; div_camera_get_interpolated(&camera, &cx, &cy);
    float zoom = camera.zoom;
    if (!isfinite(cx) || !isfinite(cy)) return DIV_ERR_INVALID;
    if (r->mode_toggle_pending) { r->config.mode = r->pending_mode; r->mode_toggle_pending = false; }
    r->weather.anim_time = isfinite(elapsed_seconds) ? elapsed_seconds : 0;
    ++r->weather.frame_index;
    r->camera.interp_alpha = camera.interp_alpha;
    if (fb->height > 360u) {
        float resolution_scale = clamp((float)fb->height / 360.0f, 1.0f, DIV_RENDER_ZOOM_MAX);
        if (zoom * resolution_scale > DIV_RENDER_ZOOM_MAX) resolution_scale = DIV_RENDER_ZOOM_MAX / zoom;
        cx *= resolution_scale; cy *= resolution_scale; zoom *= resolution_scale;
    }
    div_renderer_update_light_grid(r);
    view_t v = {fb->width * .5 - cx, fb->height * .5 - cy,
                DIV_RENDER_TILE_W * .5 * zoom, DIV_RENDER_TILE_H * .5 * zoom, zoom,
                r->config.mode == DIV_RENDER_MODE_HD2D_ULTRA};
    for (uint32_t y = 0; y < fb->height; ++y) {
        float t = (float)y / fb->height;
        uint32_t color = v.hd ? ((uint32_t)(25 + 18 * t) << 16) | ((uint32_t)(20 + 8 * t) << 8) | (uint32_t)(39 + 14 * t) : 0x252c35;
        rect(fb, 0, y, fb->width, 1, color);
    }
    uint32_t calls = 1;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { tile(r, fb, v, y * W + x, false); ++calls; }
    bool has_water = false;
    for (int i = 0; i < CELLS; ++i) {
        if (r->scene.tiles[i] != DIV_TILE_WATER) continue;
        point_t p = project(v, i % W, i / W);
        if (p.x + v.hw >= 0 && p.y + v.hh >= 0 &&
            p.x - v.hw < fb->width && p.y - v.hh < fb->height) {
            has_water = true;
            break;
        }
    }
    draw_item_t items[CELLS + 4 + DIV_RENDER_MAX_LIGHTS]; size_t count = 0;
    for (int i = 0; i < CELLS; ++i) {
        div_tile_kind_t k = r->scene.tiles[i];
        if (k == DIV_TILE_STONE_WALL || k == DIV_TILE_DOOR_CLOSED || k == DIV_TILE_DOOR_OPEN)
            items[count++] = (draw_item_t){.depth = (float)(i % W + i / W), .tile_index = i};
    }
    prop_t props[] = {{r->scene.player_x,r->scene.player_y,0,NULL}, {r->scene.apprentice_x,r->scene.apprentice_y,1,NULL},
                      {r->scene.barrel_x,r->scene.barrel_y,2,NULL}, {r->scene.pyramid_x,r->scene.pyramid_y,3,NULL}};
    for (size_t i = 0; i < sizeof props / sizeof props[0]; ++i)
        if (isfinite(props[i].x) && isfinite(props[i].y)) items[count++] = (draw_item_t){(float)(props[i].x + props[i].y), -1, props[i]};
    uint32_t total = r->scene.emitter_count < DIV_RENDER_MAX_LIGHTS ? r->scene.emitter_count : DIV_RENDER_MAX_LIGHTS;
    uint32_t active = 0;
    for (uint32_t i = 0; i < total; ++i) {
        const div_light_emitter_t *l = &r->scene.emitters[i];
        if (!l->enabled) continue;
        ++active;
        if ((l->kind == DIV_LIGHT_TORCH || l->kind == DIV_LIGHT_CAMPFIRE) && isfinite(l->x) && isfinite(l->y)) {
            prop_t p = {l->x, l->y, l->kind == DIV_LIGHT_TORCH ? 4u : 5u, l};
            items[count++] = (draw_item_t){l->x + l->y, -1, p};
        }
    }
    for (size_t i = 1; i < count; ++i) {
        draw_item_t item = items[i]; size_t j = i;
        while (j && items[j - 1].depth > item.depth) { items[j] = items[j - 1]; --j; }
        items[j] = item;
    }
    if (has_water) {
        div_framebuffer_t water_fb = {0};
        if (div_fb_init(&water_fb, fb->width, fb->height) == DIV_OK) {
            for (uint32_t y = 0; y < fb->height; ++y)
                memcpy(water_fb.rgba + (size_t)y * water_fb.stride_bytes,
                       fb->rgba + (size_t)y * fb->stride_bytes, (size_t)fb->width * 4);
            for (size_t i = 0; i < count; ++i) {
                if (items[i].tile_index >= 0) tile(r, &water_fb, v, items[i].tile_index, true);
                else sprite(&water_fb, v, items[i].prop, r->weather.anim_time);
            }
            div_water_apply_reflection_pass(r, &water_fb);
            copy_water_tiles(&r->scene, fb, &water_fb, v);
            div_fb_free(&water_fb);
        } else {
            div_water_apply_reflection_pass(r, fb);
        }
        ++calls;
    }
    for (size_t i = 0; i < count; ++i) {
        if (items[i].tile_index >= 0) tile(r, fb, v, items[i].tile_index, true);
        else sprite(fb, v, items[i].prop, r->weather.anim_time);
        ++calls;
    }
    if (v.hd) { weather(r, fb, v); ++calls; }
    div_renderer_apply_post_fx(r, fb); ++calls;
    if (r->config.show_hud) { div_renderer_draw_hud(r, fb); ++calls; }
    r->stats.draw_calls = calls; r->stats.lights_active = active; r->stats.lights_culled = total - active;
    r->stats.vim1s_profile_active = r->config.profile == DIV_RENDER_PROFILE_VIM1S_LOW;
    r->stats.last_mode = r->config.mode; r->stats.last_tick = r->current_tick;
    r->stats.cache_bytes_used = r->upscale_cache.used_bytes;
    return DIV_OK;
}
