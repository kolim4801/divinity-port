#ifndef DIVINITY_RENDER_H
#define DIVINITY_RENDER_H

#include "divinity/abi.h"
#include "divinity/platform.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_RENDER_TILE_W 32
#define DIV_RENDER_TILE_H 16
#define DIV_RENDER_MAP_W 24
#define DIV_RENDER_MAP_H 24
#define DIV_RENDER_MAX_LIGHTS 32
#define DIV_RENDER_MAX_DIRTY_CELLS 256
#define DIV_RENDER_MAX_CACHE_ENTRIES 64
#define DIV_RENDER_MAX_CACHE_BYTES (8u * 1024u * 1024u)
#define DIV_RENDER_ZOOM_MIN 0.5f
#define DIV_RENDER_ZOOM_MAX 3.0f
#define DIV_RENDER_MAX_LIGHTS_PER_TILE_VIM1S 4u
#define DIV_RENDER_MAX_LIGHTS_PER_TILE_DESKTOP 8u

typedef uint32_t div_render_mode_t;
enum {
    DIV_RENDER_MODE_CLASSIC = 0,
    DIV_RENDER_MODE_HD2D_ULTRA = 1
};

typedef uint32_t div_render_profile_t;
enum {
    DIV_RENDER_PROFILE_DESKTOP = 0,
    DIV_RENDER_PROFILE_VIM1S_LOW = 1
};

typedef uint32_t div_upscale_algo_t;
enum {
    DIV_UPSCALE_NONE = 0,
    DIV_UPSCALE_SCALE2X = 1,
    DIV_UPSCALE_XBRZ2X = 2
};

typedef uint32_t div_crt_filter_t;
enum {
    DIV_FILTER_NONE = 0,
    DIV_FILTER_CRT_SCANLINE = 1,
    DIV_FILTER_LCD_GRID = 2
};

typedef uint32_t div_tile_kind_t;
enum {
    DIV_TILE_GRASS = 0,
    DIV_TILE_COBBLESTONE,
    DIV_TILE_WATER,
    DIV_TILE_STONE_WALL,
    DIV_TILE_DOOR_CLOSED,
    DIV_TILE_DOOR_OPEN,
    DIV_TILE_WOOD_FLOOR
};

typedef struct {
    float x, y;
    float prev_x, prev_y;
    float zoom;
    bool photo_mode;
    float photo_offset_x, photo_offset_y;
    float interp_alpha;
} div_camera_t;

typedef uint32_t div_light_kind_t;
enum {
    DIV_LIGHT_TORCH = 0,
    DIV_LIGHT_CAMPFIRE,
    DIV_LIGHT_SPELL,
    DIV_LIGHT_PYRAMID,
    DIV_LIGHT_SCONCE
};

typedef struct {
    uint32_t id;
    div_light_kind_t kind;
    float x, y;
    float radius;
    float intensity;
    float r, g, b;
    float flicker_phase;
    bool enabled;
    uint8_t dirty;
} div_light_emitter_t;

typedef struct {
    uint32_t width;
    uint32_t height;
    uint8_t occluders[DIV_RENDER_MAP_W * DIV_RENDER_MAP_H];
    uint8_t roof_mask[DIV_RENDER_MAP_W * DIV_RENDER_MAP_H];
    float r[DIV_RENDER_MAP_W * DIV_RENDER_MAP_H];
    float g[DIV_RENDER_MAP_W * DIV_RENDER_MAP_H];
    float b[DIV_RENDER_MAP_W * DIV_RENDER_MAP_H];
    uint8_t dirty[DIV_RENDER_MAP_W * DIV_RENDER_MAP_H];
    uint32_t dirty_rebuilds;
    uint32_t version;
} div_light_grid_t;

/* Presentation-only state, outside simulation lockstep. */
typedef struct {
    float time_of_day;
    float rain_intensity;
    float mist_intensity;
    float dust_intensity;
    float lightning_flash; /* This and the preceding four fields are in [0, 1]. */
    float wind_x;
    float anim_time;
    uint32_t frame_index;
} div_weather_state_t;

typedef struct {
    uint32_t draw_calls;
    uint32_t lights_active;
    uint32_t lights_culled;
    uint64_t cache_hits;
    uint64_t cache_misses;
    size_t cache_bytes_used;
    float cpu_frame_ms;
    float gpu_frame_ms;
    bool vim1s_profile_active;
    div_render_mode_t last_mode;
    uint64_t last_tick;
    uint32_t dirty_cells_updated;
} div_render_stats_t;

typedef struct {
    uint32_t width;
    uint32_t height;
    size_t stride_bytes;
    uint8_t *rgba;
    size_t capacity_bytes;
    bool owns_buffer;
} div_framebuffer_t;

typedef struct {
    uint64_t key;
    uint64_t last_access;
    div_upscale_algo_t requested_algo;
    div_upscale_algo_t current_algo;
    div_framebuffer_t source;
    div_framebuffer_t image;
    bool occupied;
    bool upgrade_pending;
} div_upscale_cache_entry_t;

typedef struct {
    div_upscale_cache_entry_t entries[DIV_RENDER_MAX_CACHE_ENTRIES];
    uint32_t max_entries;
    size_t max_bytes;
    size_t used_bytes;
    uint64_t access_counter;
    uint64_t hits;
    uint64_t misses;
    uint64_t evictions;
} div_upscale_cache_t;

typedef struct {
    div_render_mode_t mode;
    div_render_profile_t profile;
    div_upscale_algo_t upscale_algo;
    div_crt_filter_t filter;
    bool bloom_enabled;
    float bloom_intensity;
    bool show_hud;
    bool vim1s_scaled_buffers;
} div_render_config_t;

typedef struct {
    div_tile_kind_t tiles[DIV_RENDER_MAP_W * DIV_RENDER_MAP_H];
    uint8_t roof_mask[DIV_RENDER_MAP_W * DIV_RENDER_MAP_H];
    uint32_t door_open_mask;
    div_light_emitter_t emitters[DIV_RENDER_MAX_LIGHTS];
    uint32_t emitter_count;
    float player_x, player_y;
    float apprentice_x, apprentice_y;
    float barrel_x, barrel_y;
    float pyramid_x, pyramid_y;
    uint64_t world_tick;
} div_render_scene_t;

typedef struct {
    div_render_config_t config;
    div_render_mode_t pending_mode;
    bool mode_toggle_pending;
    div_camera_t camera;
    div_light_grid_t light_grid;
    div_weather_state_t weather;
    div_render_stats_t stats;
    div_render_scene_t scene;
    div_upscale_cache_t upscale_cache;
    uint64_t current_tick;
    uint64_t prev_tick;
    uint32_t last_door_mask;
    div_render_profile_t last_profile;
    bool initialized;
} div_renderer_t;

typedef struct div_gl_backend div_gl_backend_t;

div_status_t div_fb_init(div_framebuffer_t *fb, uint32_t width, uint32_t height);
void div_fb_free(div_framebuffer_t *fb);
void div_fb_clear(div_framebuffer_t *fb, uint8_t r, uint8_t g, uint8_t b, uint8_t a);

void div_camera_init(div_camera_t *camera, float x, float y);
/* Clamp zoom to [DIV_RENDER_ZOOM_MIN, DIV_RENDER_ZOOM_MAX]. */
void div_camera_set_zoom(div_camera_t *camera, float zoom);
void div_camera_set_photo_mode(div_camera_t *camera, bool enabled);
void div_camera_get_interpolated(const div_camera_t *camera, float *out_x, float *out_y);

/* The destination must be initialized at twice the source width and height. */
div_status_t div_upscale_scale2x(const div_framebuffer_t *src, div_framebuffer_t *dst);
div_status_t div_upscale_xbrz2x(const div_framebuffer_t *src, div_framebuffer_t *dst);
div_status_t div_upscale_cache_init(div_upscale_cache_t *cache, uint32_t max_entries,
                                    size_t max_bytes);
void div_upscale_cache_free(div_upscale_cache_t *cache);
/* Use a new key when source pixels change. The image is borrowed until cache mutation. */
div_status_t div_upscale_cache_get_or_queue(div_upscale_cache_t *cache, uint64_t key,
                                            const div_framebuffer_t *src,
                                            div_upscale_algo_t algo,
                                            const div_framebuffer_t **out_image);
/* Process at most one pending upgrade. */
div_status_t div_upscale_cache_step_upgrade(div_upscale_cache_t *cache);

/* Samples use packed 0xRRGGBBAA colors. */
uint32_t div_water_sample_classic(float x, float y, float anim_time);
uint32_t div_water_sample_hd2d(float x, float y, const div_weather_state_t *weather);
/* Composites water and reflections from fb using the interpolated, resolution-scaled camera. */
void div_water_apply_reflection_pass(const div_renderer_t *renderer, div_framebuffer_t *fb);

uint64_t div_render_hash_fnv1a64(const uint8_t *data, size_t size);
void div_render_hash_sha256(const uint8_t *data, size_t size, div_sha256_t *out_digest);
div_status_t div_render_write_png_file(const div_framebuffer_t *fb, const char *path);
/* Pass NULL for dst and zero capacity to query the required size. */
div_status_t div_render_encode_png_memory(const div_framebuffer_t *fb, uint8_t *dst,
                                           size_t capacity, size_t *out_size);

div_status_t div_gl_init(div_gl_backend_t **out_backend, const div_platform_t *platform);
void div_gl_shutdown(div_gl_backend_t *backend);
div_status_t div_gl_upload_framebuffer(div_gl_backend_t *backend,
                                       const div_framebuffer_t *fb);
div_status_t div_gl_get_limits(const div_gl_backend_t *backend,
                               uint32_t *out_max_texture_size,
                               uint32_t *out_max_texture_units);
div_status_t div_gl_compile_shader_cached(div_gl_backend_t *backend,
                                          const char *vertex_source,
                                          const char *fragment_source,
                                          uint32_t *out_program);

div_status_t div_renderer_init(div_renderer_t *renderer, const div_render_config_t *config);
void div_renderer_shutdown(div_renderer_t *renderer);
/* Apply the requested mode at the start of the next render frame. */
void div_renderer_request_mode_toggle(div_renderer_t *renderer);
/* Door indices follow row-major order among door tiles. */
div_status_t div_renderer_set_door_state(div_renderer_t *renderer, uint32_t door_index,
                                         bool open);
div_status_t div_renderer_set_light(div_renderer_t *renderer, const div_light_emitter_t *light);
void div_renderer_update_light_grid(div_renderer_t *renderer);
bool div_renderer_is_rain_visible_at(const div_renderer_t *renderer,
                                     uint32_t tile_x, uint32_t tile_y);
void div_renderer_load_aleroth_demo_scene(div_renderer_t *renderer);
div_status_t div_renderer_render_frame(div_renderer_t *renderer, div_framebuffer_t *fb,
                                       float interp_alpha, float elapsed_seconds);
void div_renderer_apply_post_fx(const div_renderer_t *renderer, div_framebuffer_t *fb);
void div_renderer_draw_hud(const div_renderer_t *renderer, div_framebuffer_t *fb);

#ifdef __cplusplus
}
#endif

#endif
