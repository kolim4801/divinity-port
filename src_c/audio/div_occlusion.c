#include "divinity/audio.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include <stdlib.h>

static bool div_occlusion_tile_solid(const div_occlusion_map_t *map,
                                     uint32_t x, uint32_t y,
                                     uint32_t *wall_hits, uint32_t *door_hits)
{
    const div_occlusion_tile_t *tile = &map->tiles[(size_t)y * map->width + x];

    if (tile->kind == DIV_OCC_TILE_WALL) {
        ++*wall_hits;
        return true;
    }
    if (tile->kind == DIV_OCC_TILE_DOOR &&
        (tile->door_index >= 32u ||
         ((map->door_open_mask >> tile->door_index) & 1u) == 0u)) {
        ++*door_hits;
        return true;
    }
    return false;
}

static void div_occlusion_position_tile(const div_occlusion_map_t *map,
                                        const float pos[2], uint32_t tile[2])
{
    double x = floor((double)pos[0] / (double)map->tile_size);
    double y = floor((double)pos[1] / (double)map->tile_size);

    tile[0] = !isfinite(x) || x < 0.0 ? UINT32_MAX :
              (x >= (double)map->width ? map->width : (uint32_t)x);
    tile[1] = !isfinite(y) || y < 0.0 ? UINT32_MAX :
              (y >= (double)map->height ? map->height : (uint32_t)y);
}

div_status_t div_occlusion_map_init(div_occlusion_map_t *map,
                                     const div_occlusion_tile_t *tiles,
                                     uint32_t width, uint32_t height, float tile_size,
                                     uint32_t max_rays_per_tick)
{
    static atomic_uint_fast64_t next_id = 1;

    if (map == NULL || tiles == NULL || width == 0u || height == 0u ||
        !(tile_size > 0.0f) || !isfinite(tile_size)) {
        return DIV_ERR_INVALID;
    }

    map->tiles = tiles;
    map->instance_id = atomic_fetch_add(&next_id, 1);
    map->width = width;
    map->height = height;
    map->tile_size = tile_size;
    map->door_open_mask = 0u;
    map->cache_version = 1u;
    map->max_rays_per_tick = max_rays_per_tick != 0u ? max_rays_per_tick : 8u;
    return DIV_OK;
}

void div_occlusion_set_door_mask(div_occlusion_map_t *map, uint32_t door_open_mask)
{
    if (map != NULL && map->door_open_mask != door_open_mask) {
        map->door_open_mask = door_open_mask;
        ++map->cache_version;
    }
}

void div_occlusion_cache_init(div_occlusion_cache_t *cache)
{
    if (cache != NULL) {
        memset(cache, 0, sizeof(*cache));
    }
}

div_occlusion_result_t div_occlusion_raycast(const div_occlusion_map_t *map,
                                              const float from[2], const float to[2])
{
    div_occlusion_result_t result = {0};
    int64_t x, y, end_x, end_y, start_x, start_y;
    double dx, dy, t_delta_x, t_delta_y, t_max_x, t_max_y;
    int step_x, step_y;
    uint64_t max_iterations;

    result.gain = 1.0f;
    result.lpf_hz = 20000.0f;
    result.wet_send = 0.15f;
    if (map == NULL || map->tiles == NULL || from == NULL || to == NULL ||
        map->width == 0u || map->height == 0u || !(map->tile_size > 0.0f) ||
        !isfinite(map->tile_size) || !isfinite(from[0]) || !isfinite(from[1]) ||
        !isfinite(to[0]) || !isfinite(to[1])) {
        return result;
    }

    double limit[2] = {(double)map->width * map->tile_size,
                       (double)map->height * map->tile_size};
    double mid[2] = {limit[0] * 0.5, limit[1] * 0.5};
    double from_dist = hypot(from[0] - mid[0], from[1] - mid[1]);
    double to_dist = hypot(to[0] - mid[0], to[1] - mid[1]);
    bool near_is_from = from_dist <= to_dist;
    const float *near = near_is_from ? from : to;
    const float *far = near_is_from ? to : from;
    double max_dim = fmax(limit[0], limit[1]);
    double d[2] = {(double)far[0] - near[0], (double)far[1] - near[1]};
    double len = hypot(d[0], d[1]);
    double clipped_from[2], clipped_to[2];
    if (len == 0.0) {
        if (from[0] < 0.0 || from[0] >= limit[0] ||
            from[1] < 0.0 || from[1] >= limit[1]) {
            result.valid = true;
            return result;
        }
        clipped_from[0] = clipped_to[0] = from[0];
        clipped_from[1] = clipped_to[1] = from[1];
    } else {
        /* Anchoring at the nearer endpoint preserves its exact coordinates. */
        bool anchor_at_near = fmin(from_dist, to_dist) <= 1e6 * max_dim;
        double u[2] = {d[0] / len, d[1] / len};
        double anchor[2] = {near[0], near[1]};
        double s_enter = 0.0, s_exit = len;
        if (!anchor_at_near) {
            double M[2] = {0.5 * (double)from[0] + 0.5 * (double)to[0],
                           0.5 * (double)from[1] + 0.5 * (double)to[1]};
            double half_len = len * 0.5;
            if (!near_is_from) {
                u[0] = -u[0];
                u[1] = -u[1];
            }
            double s0 = fmax(-half_len, fmin(half_len,
                (mid[0] - M[0]) * u[0] + (mid[1] - M[1]) * u[1]));
            anchor[0] = fma(s0, u[0], M[0]);
            anchor[1] = fma(s0, u[1], M[1]);
            s_enter = -half_len - s0;
            s_exit = half_len - s0;
        }
        for (size_t axis = 0; axis < 2; ++axis) {
            if (u[axis] == 0.0) {
                if (anchor[axis] < 0.0 || anchor[axis] >= limit[axis]) {
                    result.valid = true;
                    return result;
                }
            } else {
                double a = -anchor[axis] / u[axis];
                double b = (limit[axis] - anchor[axis]) / u[axis];
                if (a > b) { double swap = a; a = b; b = swap; }
                if (a > s_enter) s_enter = a;
                if (b < s_exit) s_exit = b;
            }
        }
        if (s_enter > s_exit || (s_enter == s_exit &&
            (fma(s_enter, u[0], anchor[0]) >= limit[0] ||
             fma(s_enter, u[1], anchor[1]) >= limit[1]))) {
            result.valid = true;
            return result;
        }
        bool reversed = anchor_at_near && !near_is_from;
        double *clipped_enter = reversed ? clipped_to : clipped_from;
        double *clipped_exit = reversed ? clipped_from : clipped_to;
        for (size_t axis = 0; axis < 2; ++axis) {
            clipped_enter[axis] = fmax(0.0, fmin(nextafter(limit[axis], 0.0),
                fma(s_enter, u[axis], anchor[axis])));
            clipped_exit[axis] = fmax(0.0, fmin(nextafter(limit[axis], 0.0),
                fma(s_exit, u[axis], anchor[axis])));
        }
    }
    double fx = floor(clipped_from[0] / map->tile_size);
    double fy = floor(clipped_from[1] / map->tile_size);
    double tx = floor(clipped_to[0] / map->tile_size);
    double ty = floor(clipped_to[1] / map->tile_size);
    fx = fmin(fx, (double)map->width - 1.0);
    fy = fmin(fy, (double)map->height - 1.0);
    tx = fmin(tx, (double)map->width - 1.0);
    ty = fmin(ty, (double)map->height - 1.0);
    start_x = x = (int64_t)fx;
    start_y = y = (int64_t)fy;
    end_x = (int64_t)tx;
    end_y = (int64_t)ty;

    dx = clipped_to[0] - clipped_from[0];
    dy = clipped_to[1] - clipped_from[1];
    step_x = (dx > 0.0) - (dx < 0.0);
    step_y = (dy > 0.0) - (dy < 0.0);
    t_delta_x = step_x == 0 ? INFINITY : fabs((double)map->tile_size / dx);
    t_delta_y = step_y == 0 ? INFINITY : fabs((double)map->tile_size / dy);
    t_max_x = step_x > 0 ? (((double)(x + 1) * map->tile_size - clipped_from[0]) / dx) :
              step_x < 0 ? (((double)x * map->tile_size - clipped_from[0]) / dx) : INFINITY;
    t_max_y = step_y > 0 ? (((double)(y + 1) * map->tile_size - clipped_from[1]) / dy) :
              step_y < 0 ? (((double)y * map->tile_size - clipped_from[1]) / dy) : INFINITY;
    max_iterations = (uint64_t)map->width + map->height + 4u;

    (void)div_occlusion_tile_solid(map, (uint32_t)start_x, (uint32_t)start_y,
                                   &result.wall_hits, &result.door_hits);
    for (uint64_t i = 0; i < max_iterations && (x != end_x || y != end_y); ++i) {
        bool can_x = step_x != 0 && x != end_x;
        bool can_y = step_y != 0 && y != end_y;

        if (can_x && (!can_y || t_max_x < t_max_y)) {
            x += step_x;
            t_max_x += t_delta_x;
        } else if (can_y && (!can_x || t_max_y < t_max_x)) {
            y += step_y;
            t_max_y += t_delta_y;
        } else {
            if (!can_x && !can_y) break;
            x += step_x;
            y += step_y;
            t_max_x += t_delta_x;
            t_max_y += t_delta_y;
        }
        if (x < 0 || y < 0 || x >= map->width || y >= map->height) {
            break;
        }
        if (div_occlusion_tile_solid(map, (uint32_t)x, (uint32_t)y,
                                     &result.wall_hits, &result.door_hits)) {
            continue;
        }
    }

    for (uint32_t i = 0; i < result.door_hits; ++i) {
        result.gain *= 0.45f;
        result.lpf_hz *= 0.32f;
        result.wet_send += 0.25f;
    }
    for (uint32_t i = 0; i < result.wall_hits; ++i) {
        result.gain *= 0.22f;
        result.lpf_hz *= 0.18f;
        result.wet_send += 0.35f;
    }
    if (result.gain < 0.04f) result.gain = 0.04f;
    if (result.lpf_hz < 350.0f) result.lpf_hz = 350.0f;
    if (result.lpf_hz > 20000.0f) result.lpf_hz = 20000.0f;
    if (result.wet_send < 0.0f) result.wet_send = 0.0f;
    if (result.wet_send > 0.95f) result.wet_send = 0.95f;
    result.occluded = result.wall_hits + result.door_hits > 0u;
    result.valid = true;
    return result;
}

typedef struct {
    uint32_t index;
    double score;
} div_occlusion_priority_t;

void div_occlusion_update_voices(const div_occlusion_map_t *map,
                                 div_occlusion_cache_t *cache, div_eax_dsp_t *dsp,
                                 uint64_t tick)
{
    div_occlusion_priority_t order[DIV_AUDIO_MAX_VOICES];
    uint32_t count = 0u;
    uint32_t rays_used;
    uint32_t listener_tile[2];

    if (map == NULL || cache == NULL || dsp == NULL || map->tiles == NULL ||
        map->width == 0u || map->height == 0u || !(map->tile_size > 0.0f)) {
        return;
    }
    bool same_map = cache->map_ptr == map && cache->map_instance_id == map->instance_id &&
        cache->tiles_ptr == map->tiles &&
        cache->map_width == map->width && cache->map_height == map->height &&
        cache->map_tile_size == map->tile_size;
    if (!same_map ||
        cache->map_width != map->width || cache->map_height != map->height ||
        cache->door_mask_stamp != map->door_open_mask) {
        memset(cache->entries, 0, sizeof(cache->entries));
        if (!same_map) {
            cache->has_tick = false;
            cache->rays_used_last_tick = 0u;
        }
        cache->map_ptr = map;
        cache->map_instance_id = map->instance_id;
        cache->tiles_ptr = map->tiles;
        cache->map_width = map->width;
        cache->map_height = map->height;
        cache->map_tile_size = map->tile_size;
        cache->door_mask_stamp = map->door_open_mask;
    }
    rays_used = cache->has_tick && tick == cache->last_tick ?
                cache->rays_used_last_tick : 0u;
    div_occlusion_position_tile(map, dsp->listener.pos, listener_tile);

    for (uint32_t i = 0; i < DIV_AUDIO_MAX_VOICES; ++i) {
        uint32_t id = cache->entries[i].voice_id;
        if (id == 0u) continue;
        bool active = false;
        for (uint32_t j = 0; j < DIV_AUDIO_MAX_VOICES; ++j) {
            if (dsp->voices[j].active && dsp->voices[j].id == id) {
                active = true;
                break;
            }
        }
        if (!active) memset(&cache->entries[i], 0, sizeof(cache->entries[i]));
    }

    for (uint32_t i = 0; i < DIV_AUDIO_MAX_VOICES; ++i) {
        const div_audio_voice_t *voice = &dsp->voices[i];
        if (voice->active && (!isfinite(voice->desc.pos[0]) ||
                              !isfinite(voice->desc.pos[1]))) {
            div_occlusion_result_t result = {0};
            result.valid = true;
            (void)div_eax_dsp_set_voice_occlusion(dsp, voice->id, &result);
            continue;
        }
        if (voice->active) {
            double dx = (double)voice->desc.pos[0] - dsp->listener.pos[0];
            double dy = (double)voice->desc.pos[1] - dsp->listener.pos[1];
            double distance = sqrt(dx * dx + dy * dy);
            double score = (double)voice->desc.gain / (1.0 + distance) +
                           (double)voice->desc.priority +
                           (double)(tick >= voice->last_ray_tick ?
                                    tick - voice->last_ray_tick : 0u);
            uint32_t at = count++;
            while (at > 0u && order[at - 1u].score < score) {
                order[at] = order[at - 1u];
                --at;
            }
            order[at].index = i;
            order[at].score = score;
        }
    }

    for (uint32_t n = 0; n < count; ++n) {
        div_audio_voice_t *voice = &dsp->voices[order[n].index];
        uint32_t voice_tile[2];
        div_occlusion_cache_entry_t *entry = NULL;
        div_occlusion_cache_entry_t *free_entry = NULL;
        bool hit = false;

        div_occlusion_position_tile(map, voice->desc.pos, voice_tile);
        for (uint32_t i = 0; i < DIV_AUDIO_MAX_VOICES; ++i) {
            div_occlusion_cache_entry_t *candidate = &cache->entries[i];
            if (candidate->voice_id == voice->id && candidate->voice_id != 0u) {
                entry = candidate;
                break;
            }
            if (free_entry == NULL && candidate->voice_id == 0u) free_entry = candidate;
        }
        if (entry != NULL && entry->result.valid &&
            entry->map_version == map->cache_version &&
            memcmp(entry->listener_tile, listener_tile, sizeof(listener_tile)) == 0 &&
            memcmp(entry->voice_tile, voice_tile, sizeof(voice_tile)) == 0 &&
            entry->listener_pos[0] == dsp->listener.pos[0] &&
            entry->listener_pos[1] == dsp->listener.pos[1] &&
            entry->voice_pos[0] == voice->desc.pos[0] &&
            entry->voice_pos[1] == voice->desc.pos[1]) {
            hit = true;
        }
        if (hit) {
            (void)div_eax_dsp_set_voice_occlusion(dsp, voice->id, &entry->result);
        } else if (rays_used < map->max_rays_per_tick) {
            div_occlusion_result_t result = div_occlusion_raycast(
                map, dsp->listener.pos, voice->desc.pos);
            if (entry == NULL) entry = free_entry;
            if (entry != NULL) {
                entry->voice_id = voice->id;
                entry->map_version = map->cache_version;
                memcpy(entry->listener_tile, listener_tile, sizeof(listener_tile));
                memcpy(entry->voice_tile, voice_tile, sizeof(voice_tile));
                memcpy(entry->listener_pos, dsp->listener.pos, sizeof(entry->listener_pos));
                memcpy(entry->voice_pos, voice->desc.pos, sizeof(entry->voice_pos));
                entry->result = result;
            }
            ++rays_used;
            voice->last_ray_tick = tick;
            (void)div_eax_dsp_set_voice_occlusion(dsp, voice->id, &result);
        }
    }
    cache->last_tick = tick;
    cache->rays_used_last_tick = rays_used;
    cache->has_tick = true;
}
