// SPDX-License-Identifier: GPL-3.0-or-later
#include "divinity/render.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { RGBA_BYTES = 4 };

static bool framebuffer_valid(const div_framebuffer_t *fb)
{
    if (!fb || !fb->rgba || !fb->width || !fb->height ||
        (uint64_t)fb->width * RGBA_BYTES > fb->stride_bytes) {
        return false;
    }

    const size_t row_bytes = (size_t)fb->width * RGBA_BYTES;
    return row_bytes <= fb->capacity_bytes &&
           fb->height - 1 <= (fb->capacity_bytes - row_bytes) / fb->stride_bytes;
}

static div_status_t validate_upscale(const div_framebuffer_t *src,
                                     const div_framebuffer_t *dst)
{
    if (!framebuffer_valid(src) || !framebuffer_valid(dst)) {
        return DIV_ERR_INVALID;
    }
    if (dst->width != (uint64_t)src->width * 2 ||
        dst->height != (uint64_t)src->height * 2) {
        return DIV_ERR_INVALID;
    }
    const size_t src_span = (size_t)(src->height - 1) * src->stride_bytes +
                            (size_t)src->width * RGBA_BYTES;
    const size_t dst_span = (size_t)(dst->height - 1) * dst->stride_bytes +
                            (size_t)dst->width * RGBA_BYTES;
    const uintptr_t s_start = (uintptr_t)src->rgba;
    const uintptr_t d_start = (uintptr_t)dst->rgba;
    if (s_start <= d_start ? d_start - s_start < src_span : s_start - d_start < dst_span) {
        return DIV_ERR_INVALID;
    }
    return DIV_OK;
}

static uint8_t *pixel_at(const div_framebuffer_t *fb, uint32_t x, uint32_t y)
{
    return fb->rgba + (size_t)y * fb->stride_bytes + (size_t)x * RGBA_BYTES;
}

static bool same_pixel(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, RGBA_BYTES) == 0;
}

div_status_t div_upscale_scale2x(const div_framebuffer_t *src, div_framebuffer_t *dst)
{
    const div_status_t status = validate_upscale(src, dst);
    if (status != DIV_OK) return status;

    for (uint32_t y = 0; y < src->height; ++y) {
        const uint32_t top = y > 0 ? y - 1 : y;
        const uint32_t bottom = y + 1 < src->height ? y + 1 : y;
        for (uint32_t x = 0; x < src->width; ++x) {
            const uint32_t left = x > 0 ? x - 1 : x;
            const uint32_t right = x + 1 < src->width ? x + 1 : x;
            const uint8_t *p = pixel_at(src, x, y);
            const uint8_t *a = pixel_at(src, x, top);
            const uint8_t *b = pixel_at(src, right, y);
            const uint8_t *c = pixel_at(src, left, y);
            const uint8_t *d = pixel_at(src, x, bottom);
            const bool edge = !same_pixel(a, d) && !same_pixel(b, c);
            uint8_t *upper = pixel_at(dst, x * 2, y * 2);
            uint8_t *lower = upper + dst->stride_bytes;

            memcpy(upper, edge && same_pixel(c, a) ? a : p, RGBA_BYTES);
            memcpy(upper + RGBA_BYTES, edge && same_pixel(a, b) ? b : p, RGBA_BYTES);
            memcpy(lower, edge && same_pixel(d, c) ? c : p, RGBA_BYTES);
            memcpy(lower + RGBA_BYTES, edge && same_pixel(b, d) ? d : p, RGBA_BYTES);
        }
    }
    return DIV_OK;
}

static unsigned color_distance(const uint8_t *a, const uint8_t *b)
{
    // Fixed-point luma and chroma differences, weighted by visible coverage.
    const int red = (int)a[0] - b[0];
    const int green = (int)a[1] - b[1];
    const int blue = (int)a[2] - b[2];
    const int luma = (77 * red + 150 * green + 29 * blue) / 256;
    const unsigned color = (unsigned)(2 * abs(luma) + abs(blue - luma) + abs(red - luma));
    const unsigned coverage = a[3] < b[3] ? a[3] : b[3];
    return (color * coverage + 127) / 255 + 2u * (unsigned)abs((int)a[3] - b[3]);
}

static uint32_t offset_clamped(uint32_t position, uint32_t limit, int offset)
{
    if (offset < 0 && position < (uint32_t)-offset) return 0;
    if (offset > 0 && (uint32_t)offset >= limit - position) return limit - 1;
    return offset < 0 ? position - (uint32_t)-offset : position + (uint32_t)offset;
}

typedef struct {
    uint32_t edge_w;
    uint32_t sum_r, sum_g, sum_b, sum_a;
} blend_accum_t;

static void accumulate_blend(blend_accum_t *accum, const uint8_t *edge,
                             uint32_t weight)
{
    const uint32_t alpha = weight * edge[3];
    accum->edge_w += weight;
    accum->sum_r += alpha * edge[0];
    accum->sum_g += alpha * edge[1];
    accum->sum_b += alpha * edge[2];
    accum->sum_a += alpha;
}

static void composite_blend(uint8_t *out, const uint8_t *center,
                            const blend_accum_t *accum)
{
    if (accum->edge_w == 0) {
        memcpy(out, center, RGBA_BYTES);
        return;
    }
    // Preserve percentage weights up to 100; normalize overlapping edges beyond that.
    const uint32_t center_w = accum->edge_w < 100u ? 100u - accum->edge_w : 0u;
    const uint32_t total_w = center_w + accum->edge_w;
    const uint32_t center_alpha = center_w * center[3];
    const uint32_t alpha = center_alpha + accum->sum_a;
    if (alpha == 0) {
        out[0] = 0;
        out[1] = 0;
        out[2] = 0;
        out[3] = 0;
        return;
    }

    out[0] = (uint8_t)((center_alpha * center[0] + accum->sum_r + alpha / 2) / alpha);
    out[1] = (uint8_t)((center_alpha * center[1] + accum->sum_g + alpha / 2) / alpha);
    out[2] = (uint8_t)((center_alpha * center[2] + accum->sum_b + alpha / 2) / alpha);
    out[3] = (uint8_t)((alpha + total_w / 2) / total_w);
}

static void blend_corner(blend_accum_t *out, blend_accum_t *horizontal_out,
                         blend_accum_t *vertical_out, const uint8_t *samples[4][4])
{
    const uint8_t *p = samples[1][1];
    const uint8_t *horizontal = samples[1][2];
    const uint8_t *vertical = samples[2][1];
    const unsigned hd = color_distance(p, horizontal);
    const unsigned vd = color_distance(p, vertical);
    const unsigned contrast = hd < vd ? hd : vd;
    if (contrast < 16 || color_distance(horizontal, vertical) * 3 >= contrast) return;

    uint8_t avg_edge[RGBA_BYTES];
    const uint8_t *edge = hd < vd ? horizontal : vertical;
    if (hd == vd) {
        const unsigned a_sum = (unsigned)horizontal[3] + vertical[3];
        for (size_t c = 0; c < 3; ++c) {
            avg_edge[c] = a_sum > 0
                ? (uint8_t)(((unsigned)horizontal[c] * horizontal[3] +
                             (unsigned)vertical[c] * vertical[3] + a_sum / 2) / a_sum)
                : (uint8_t)(((unsigned)horizontal[c] + vertical[c] + 1) / 2);
        }
        avg_edge[3] = (uint8_t)((a_sum + 1) / 2);
        edge = avg_edge;
    }
    // Fit half-planes through the corner to all 16 samples. Straight-edge
    // competitors prevent rounding a boundary that merely runs past the pixel.
    unsigned scores[5] = {0, 0, 0, 0, 0};
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            const int dx = col - 1;
            const int dy = row - 1;
            const unsigned center_cost = color_distance(samples[row][col], p);
            const unsigned edge_cost = color_distance(samples[row][col], edge);
            const unsigned local_weight = (dx >= 0 && dx <= 1 && dy >= 0 && dy <= 1)
                                        ? 2u : 1u;
            const bool inside[5] = {dx + dy >= 1, 2 * dx + dy >= 1,
                                    dx + 2 * dy >= 1, dx >= 1, dy >= 1};
            for (size_t model = 0; model < 5; ++model) {
                scores[model] += local_weight * (inside[model] ? edge_cost : center_cost);
            }
        }
    }
    size_t best = 0;
    if (scores[1] != scores[2]) {
        const size_t preferred = scores[1] < scores[2] ? 1u : 2u;
        if (scores[preferred] < scores[best]) best = preferred;
    }
    if (scores[best] >= scores[3] || scores[best] >= scores[4]) return;
    // Steep and shallow lines cover three quarters of the corner and one
    // quarter of the adjacent subpixel along the line's major axis.
    accumulate_blend(out, edge, best == 0 ? 21u : 75u);
    if (best == 1) accumulate_blend(vertical_out, edge, 25u);
    if (best == 2) accumulate_blend(horizontal_out, edge, 25u);
}

div_status_t div_upscale_xbrz2x(const div_framebuffer_t *src, div_framebuffer_t *dst)
{
    const div_status_t status = validate_upscale(src, dst);
    if (status != DIV_OK) return status;

    for (uint32_t y = 0; y < src->height; ++y) {
        for (uint32_t x = 0; x < src->width; ++x) {
            blend_accum_t accum[4] = {0};
            for (uint32_t v = 0; v < 2; ++v) {
                for (uint32_t h = 0; h < 2; ++h) {
                    const uint8_t *samples[4][4];
                    for (int row = 0; row < 4; ++row) {
                        for (int col = 0; col < 4; ++col) {
                            const int dx = (col - 1) * (h ? 1 : -1);
                            const int dy = (row - 1) * (v ? 1 : -1);
                            samples[row][col] = pixel_at(src,
                                offset_clamped(x, src->width, dx),
                                offset_clamped(y, src->height, dy));
                        }
                    }
                    blend_corner(&accum[v * 2 + h],
                                 &accum[v * 2 + (1 - h)],
                                 &accum[(1 - v) * 2 + h],
                                 samples);
                }
            }
            for (uint32_t v = 0; v < 2; ++v) {
                for (uint32_t h = 0; h < 2; ++h) {
                    composite_blend(pixel_at(dst, x * 2 + h, y * 2 + v),
                                    pixel_at(src, x, y), &accum[v * 2 + h]);
                }
            }
        }
    }
    return DIV_OK;
}

static div_status_t allocate_image(div_framebuffer_t *fb, uint32_t width,
                                   uint32_t height, size_t bytes)
{
    uint8_t *rgba = malloc(bytes);
    if (!rgba) return DIV_ERR_INTERNAL;
    *fb = (div_framebuffer_t){
        .width = width,
        .height = height,
        .stride_bytes = (size_t)width * RGBA_BYTES,
        .rgba = rgba,
        .capacity_bytes = bytes,
        .owns_buffer = true
    };
    return DIV_OK;
}

static void copy_image(div_framebuffer_t *dst, const div_framebuffer_t *src)
{
    const size_t row_bytes = dst->stride_bytes;
    for (uint32_t y = 0; y < src->height; ++y) {
        memcpy(pixel_at(dst, 0, y), pixel_at(src, 0, y), row_bytes);
    }
}

static void release_entry(div_upscale_cache_entry_t *entry)
{
    free(entry->source.rgba);
    free(entry->image.rgba);
    *entry = (div_upscale_cache_entry_t){0};
}

static div_upscale_cache_entry_t *evict_oldest(div_upscale_cache_t *cache,
                                              const div_upscale_cache_entry_t *protected_entry)
{
    div_upscale_cache_entry_t *oldest = NULL;
    for (uint32_t i = 0; i < cache->max_entries; ++i) {
        div_upscale_cache_entry_t *entry = &cache->entries[i];
        if (entry->occupied && entry != protected_entry &&
            (!oldest || entry->last_access < oldest->last_access)) {
            oldest = entry;
        }
    }
    if (oldest) {
        cache->used_bytes -= oldest->source.capacity_bytes + oldest->image.capacity_bytes;
        release_entry(oldest);
        ++cache->evictions;
    }
    return oldest;
}

div_status_t div_upscale_cache_init(div_upscale_cache_t *cache, uint32_t max_entries,
                                    size_t max_bytes)
{
    if (!cache || !max_entries || !max_bytes) return DIV_ERR_INVALID;
    *cache = (div_upscale_cache_t){
        .max_entries = max_entries < DIV_RENDER_MAX_CACHE_ENTRIES
                     ? max_entries : DIV_RENDER_MAX_CACHE_ENTRIES,
        .max_bytes = max_bytes < DIV_RENDER_MAX_CACHE_BYTES
                   ? max_bytes : DIV_RENDER_MAX_CACHE_BYTES
    };
    return DIV_OK;
}

void div_upscale_cache_free(div_upscale_cache_t *cache)
{
    if (!cache) return;
    for (uint32_t i = 0; i < cache->max_entries; ++i) {
        if (cache->entries[i].occupied) release_entry(&cache->entries[i]);
    }
    *cache = (div_upscale_cache_t){0};
}

div_status_t div_upscale_cache_get_or_queue(div_upscale_cache_t *cache, uint64_t key,
                                           const div_framebuffer_t *src,
                                           div_upscale_algo_t algo,
                                           const div_framebuffer_t **out_image)
{
    if (!out_image) return DIV_ERR_INVALID;
    *out_image = NULL;
    if (!cache || !cache->max_entries || algo > DIV_UPSCALE_XBRZ2X) return DIV_ERR_INVALID;

    div_upscale_cache_entry_t *slot = NULL;
    for (uint32_t i = 0; i < cache->max_entries; ++i) {
        div_upscale_cache_entry_t *entry = &cache->entries[i];
        if (!entry->occupied) {
            if (!slot) slot = entry;
            continue;
        }
        if (entry->key == key) {
            entry->last_access = ++cache->access_counter;
            ++cache->hits;
            if (algo != entry->requested_algo) {
                entry->requested_algo = algo;
                entry->upgrade_pending = algo != entry->current_algo && algo != DIV_UPSCALE_NONE;
            }
            *out_image = algo == DIV_UPSCALE_NONE ? &entry->source : &entry->image;
            return DIV_OK;
        }
    }

    ++cache->misses;
    if (!framebuffer_valid(src)) return DIV_ERR_INVALID;
    const size_t stride = (size_t)src->width * RGBA_BYTES;
    if (src->height > cache->max_bytes / 2 / stride) return DIV_ERR_BOUNDS;
    const size_t bytes = stride * src->height;
    div_upscale_cache_entry_t incoming = {
        .key = key,
        .requested_algo = algo,
        .current_algo = DIV_UPSCALE_NONE,
        .occupied = true,
        .upgrade_pending = algo != DIV_UPSCALE_NONE
    };
    div_status_t status = allocate_image(&incoming.source, src->width, src->height, bytes);
    if (status != DIV_OK) return status;
    status = allocate_image(&incoming.image, src->width, src->height, bytes);
    if (status != DIV_OK) {
        release_entry(&incoming);
        return status;
    }

    // The supplied source may be an image borrowed from an entry about to be evicted.
    copy_image(&incoming.source, src);
    copy_image(&incoming.image, &incoming.source);
    while (!slot || cache->max_bytes - cache->used_bytes < 2 * bytes) {
        div_upscale_cache_entry_t *evicted = evict_oldest(cache, NULL);
        if (!slot) slot = evicted;
    }

    incoming.last_access = ++cache->access_counter;
    *slot = incoming;
    cache->used_bytes += 2 * bytes;
    *out_image = (algo == DIV_UPSCALE_NONE) ? &slot->source : &slot->image;
    return DIV_OK;
}

div_status_t div_upscale_cache_step_upgrade(div_upscale_cache_t *cache)
{
    if (!cache || !cache->max_entries) return DIV_ERR_INVALID;

    for (uint32_t i = 0; i < cache->max_entries; ++i) {
        div_upscale_cache_entry_t *entry = &cache->entries[i];
        if (!entry->occupied || !entry->upgrade_pending) continue;

        const div_framebuffer_t *src = &entry->source;
        if (src->capacity_bytes > cache->max_bytes / 5) {
            entry->upgrade_pending = false;
            return DIV_OK;
        }

        const size_t bytes = src->capacity_bytes * 4;
        div_framebuffer_t upgraded;
        div_status_t status = allocate_image(&upgraded, src->width * 2, src->height * 2, bytes);
        if (status != DIV_OK) return status;
        status = entry->requested_algo == DIV_UPSCALE_SCALE2X
               ? div_upscale_scale2x(src, &upgraded) : div_upscale_xbrz2x(src, &upgraded);
        if (status != DIV_OK) {
            free(upgraded.rgba);
            return status;
        }

        const size_t old_bytes = entry->image.capacity_bytes;
        while (bytes > cache->max_bytes - (cache->used_bytes - old_bytes)) {
            evict_oldest(cache, entry);
        }
        free(entry->image.rgba);
        entry->image = upgraded;
        cache->used_bytes = cache->used_bytes - old_bytes + bytes;
        entry->current_algo = entry->requested_algo;
        entry->upgrade_pending = false;
        return DIV_OK;
    }
    return DIV_OK;
}
