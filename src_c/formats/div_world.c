#include "divinity/formats.h"

#include <stdlib.h>
#include <string.h>

static uint32_t read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t read_i32(const uint8_t *p)
{
    uint32_t value = read_u32(p);
    if (value <= INT32_MAX) return (int32_t)value;
    return -1 - (int32_t)(UINT32_MAX - value);
}

static bool span_ok(size_t offset, size_t size, size_t len)
{
    return offset <= len && size <= len - offset;
}

static int compare_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

div_status_t div_data000_parse_header(const uint8_t *buf, size_t len,
                                      div_data000_header_t *out_hdr)
{
    if (!buf || !out_hdr) return DIV_ERR_INVALID;
    if (len < 76u) return DIV_ERR_BOUNDS;
    if (memcmp(buf, "Divinity Save Game", 18u) != 0 || !memchr(buf, 0, 64u))
        return DIV_ERR_INVALID;
    div_data000_header_t result = {0};
    memcpy(result.magic, buf, 64u);
    result.version = read_u32(buf + 64u);
    result.payload_offset = read_u32(buf + 68u);
    result.payload_size = read_u32(buf + 72u);
    if (result.payload_offset < 76u ||
        !span_ok(result.payload_offset, result.payload_size, len)) return DIV_ERR_BOUNDS;
    *out_hdr = result;
    return DIV_OK;
}

void div_sector_table_free(div_sector_table_t *table)
{
    if (!table) return;
    free(table->offsets);
    free(table->sizes);
    memset(table, 0, sizeof(*table));
}

div_status_t div_world_parse_sector_table(const uint8_t *buf, size_t len,
                                          uint32_t grid_w, uint32_t grid_h,
                                          div_sector_table_t *out_table)
{
    if (!buf || !out_table || !grid_w || !grid_h) return DIV_ERR_INVALID;
    if (grid_w > DIV_MAX_SECTOR_COUNT / grid_h) return DIV_ERR_BOUNDS;
    uint32_t count = grid_w * grid_h;
    size_t table_bytes = (size_t)count * 4u;
    if (len < table_bytes) return DIV_ERR_BOUNDS;
    div_sector_table_t result = {0};
    result.offsets = calloc(count, sizeof(*result.offsets));
    result.sizes = calloc(count, sizeof(*result.sizes));
    uint32_t *sorted = malloc((size_t)count * sizeof(*sorted));
    if (!result.offsets || !result.sizes || !sorted) {
        free(sorted);
        div_sector_table_free(&result);
        return DIV_ERR_INTERNAL;
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t offset = read_u32(buf + (size_t)i * 4u);
        result.offsets[i] = offset;
        if (offset != 0u) {
            if ((size_t)offset < table_bytes || (size_t)offset > len) goto bounds;
            sorted[n++] = offset;
        }
    }
    qsort(sorted, n, sizeof(*sorted), compare_u32);
    for (uint32_t i = 1; i < n; ++i) {
        if (sorted[i] == sorted[i - 1u]) goto bounds;
    }
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t offset = result.offsets[i];
        if (offset != 0u) {
            uint32_t lo = 0, hi = n;
            while (lo < hi) {
                uint32_t mid = lo + (hi - lo) / 2u;
                if (sorted[mid] <= offset) lo = mid + 1u;
                else hi = mid;
            }
            size_t end = lo < n ? (size_t)sorted[lo] : len;
            if (end - (size_t)offset > UINT32_MAX) goto bounds;
            result.sizes[i] = (uint32_t)(end - (size_t)offset);
        }
    }
    free(sorted);
    result.sector_count = count;
    result.grid_w = grid_w;
    result.grid_h = grid_h;
    result.file_size = len;
    *out_table = result;
    return DIV_OK;
bounds:
    free(sorted);
    div_sector_table_free(&result);
    return DIV_ERR_BOUNDS;
}

void div_object_index_free(div_object_index_t *index)
{
    if (!index) return;
    free(index->entries);
    memset(index, 0, sizeof(*index));
}

div_status_t div_objects_parse_index(const uint8_t *buf, size_t len,
                                     div_object_index_t *out_index)
{
    if (!buf || !out_index) return DIV_ERR_INVALID;
    if (len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = read_u32(buf);
    if (count > DIV_MAX_SECTOR_COUNT || (size_t)count > (len - 4u) / 24u)
        return DIV_ERR_BOUNDS;
    div_object_index_t result = {0};
    if (count != 0u) {
        result.entries = calloc(count, sizeof(*result.entries));
        if (!result.entries) return DIV_ERR_INTERNAL;
    }
    result.count = count;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *p = buf + 4u + (size_t)i * 24u;
        div_object_entry_t *entry = &result.entries[i];
        entry->object_id = read_u32(p);
        entry->x = read_i32(p + 4u);
        entry->y = read_i32(p + 8u);
        entry->sector_index = read_u32(p + 12u);
        entry->data_offset = read_u32(p + 16u);
        entry->data_size = read_u32(p + 20u);
        if (!span_ok(entry->data_offset, entry->data_size, len)) {
            div_object_index_free(&result);
            return DIV_ERR_BOUNDS;
        }
    }
    *out_index = result;
    return DIV_OK;
}

div_status_t div_shroud_parse_header(const uint8_t *buf, size_t len,
                                     div_shroud_header_t *out_hdr)
{
    if (!buf || !out_hdr) return DIV_ERR_INVALID;
    if (len < 12u) return DIV_ERR_BOUNDS;
    div_shroud_header_t result = {0};
    result.width = read_u32(buf);
    result.height = read_u32(buf + 4u);
    result.row_bytes = read_u32(buf + 8u);
    if (!result.width || !result.height || result.width > DIV_MAX_IMAGE_DIM ||
        result.height > DIV_MAX_IMAGE_DIM ||
        result.row_bytes < (result.width + 7u) / 8u) return DIV_ERR_INVALID;
    if ((size_t)result.row_bytes > (len - 12u) / result.height) return DIV_ERR_BOUNDS;
    result.data_offset = 12u;
    result.data_size = (size_t)result.row_bytes * result.height;
    *out_hdr = result;
    return DIV_OK;
}

void div_mapflags_free(div_mapflag_list_t *list)
{
    if (!list) return;
    free(list->entries);
    memset(list, 0, sizeof(*list));
}

div_status_t div_mapflags_parse(const uint8_t *buf, size_t len,
                                div_mapflag_list_t *out_list)
{
    if (!buf || !out_list) return DIV_ERR_INVALID;
    if (len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = read_u32(buf);
    if (count > DIV_MAX_ARCHIVE_ENTRIES || (size_t)count > (len - 4u) / 16u)
        return DIV_ERR_BOUNDS;
    div_mapflag_list_t result = {0};
    if (count != 0u) {
        result.entries = calloc(count, sizeof(*result.entries));
        if (!result.entries) return DIV_ERR_INTERNAL;
    }
    result.count = count;
    size_t pos = 4u;
    for (uint32_t i = 0; i < count; ++i) {
        if (!span_ok(pos, 16u, len)) goto bounds;
        div_mapflag_entry_t *entry = &result.entries[i];
        entry->x = read_i32(buf + pos);
        entry->y = read_i32(buf + pos + 4u);
        entry->flags = read_u32(buf + pos + 8u);
        uint32_t note_len = read_u32(buf + pos + 12u);
        pos += 16u;
        if (note_len >= DIV_MAX_NAME_LEN || !span_ok(pos, note_len, len)) goto bounds;
        memcpy(entry->note, buf + pos, note_len);
        entry->note[note_len] = '\0';
        pos += note_len;
    }
    *out_list = result;
    return DIV_OK;
bounds:
    div_mapflags_free(&result);
    return DIV_ERR_BOUNDS;
}

div_status_t div_quest_log_parse_header(const uint8_t *buf, size_t len,
                                        div_quest_log_header_t *out_hdr)
{
    if (!buf || !out_hdr) return DIV_ERR_INVALID;
    if (len < 14u) return DIV_ERR_BOUNDS;
    if (memcmp(buf, "ML3ID\0", 6u) != 0) return DIV_ERR_INVALID;
    div_quest_log_header_t result = {0};
    memcpy(result.magic, buf, 6u);
    result.version = read_u32(buf + 6u);
    result.entry_count = read_u32(buf + 10u);
    if (result.entry_count > DIV_MAX_TEXT_ENTRIES) return DIV_ERR_BOUNDS;
    result.data_offset = 14u;
    result.data_size = len - 14u;
    *out_hdr = result;
    return DIV_OK;
}

div_status_t div_world_meta_parse_header(const uint8_t *buf, size_t len,
                                         div_world_meta_header_t *out_hdr)
{
    if (!buf || !out_hdr) return DIV_ERR_INVALID;
    if (len < 12u) return DIV_ERR_BOUNDS;
    div_world_meta_header_t result = {0};
    result.version = read_u32(buf);
    result.entry_count = read_u32(buf + 4u);
    result.flags = read_u32(buf + 8u);
    if (result.entry_count > DIV_MAX_ARCHIVE_ENTRIES) return DIV_ERR_BOUNDS;
    result.payload_offset = 12u;
    result.payload_size = len - 12u;
    *out_hdr = result;
    return DIV_OK;
}

void div_sector_cache_init(div_sector_cache_t *cache)
{
    if (cache) memset(cache, 0, sizeof(*cache));
}

static void advance_clock(div_sector_cache_t *cache)
{
    if (cache->clock == UINT64_MAX) {
        uint64_t rank[DIV_SECTOR_CACHE_MAX] = {0};
        for (uint32_t i = 0; i < DIV_SECTOR_CACHE_MAX; ++i) {
            if (!cache->slots[i].valid) continue;
            rank[i] = 1u;
            for (uint32_t j = 0; j < DIV_SECTOR_CACHE_MAX; ++j) {
                if (cache->slots[j].valid &&
                    (cache->slots[j].last_used < cache->slots[i].last_used ||
                     (cache->slots[j].last_used == cache->slots[i].last_used && j < i)))
                    ++rank[i];
            }
        }
        for (uint32_t i = 0; i < DIV_SECTOR_CACHE_MAX; ++i)
            if (cache->slots[i].valid) cache->slots[i].last_used = rank[i];
        cache->clock = DIV_SECTOR_CACHE_MAX;
    }
    ++cache->clock;
}

div_status_t div_sector_cache_touch(div_sector_cache_t *cache, uint32_t act_id,
                                    uint32_t layer_id, uint32_t sector_index,
                                    uint32_t byte_size, bool pinned, uint32_t *out_slot,
                                    bool *out_evicted, uint32_t *out_evicted_sector)
{
    if (!cache) return DIV_ERR_INVALID;
    advance_clock(cache);
    if (out_evicted) *out_evicted = false;
    uint32_t free_slot = DIV_SECTOR_CACHE_MAX, oldest = DIV_SECTOR_CACHE_MAX;
    for (uint32_t i = 0; i < DIV_SECTOR_CACHE_MAX; ++i) {
        div_sector_cache_slot_t *slot = &cache->slots[i];
        if (slot->valid && slot->act_id == act_id && slot->layer_id == layer_id &&
            slot->sector_index == sector_index) {
            slot->last_used = cache->clock;
            slot->byte_size = byte_size;
            slot->pinned = slot->pinned || pinned;
            if (out_slot) *out_slot = i;
            return DIV_OK;
        }
        if (!slot->valid && free_slot == DIV_SECTOR_CACHE_MAX) free_slot = i;
        if (slot->valid && !slot->pinned &&
            (oldest == DIV_SECTOR_CACHE_MAX || slot->last_used < cache->slots[oldest].last_used))
            oldest = i;
    }
    uint32_t chosen = free_slot != DIV_SECTOR_CACHE_MAX ? free_slot : oldest;
    if (chosen == DIV_SECTOR_CACHE_MAX) return DIV_ERR_BOUNDS;
    div_sector_cache_slot_t *slot = &cache->slots[chosen];
    if (slot->valid) {
        if (out_evicted) *out_evicted = true;
        if (out_evicted_sector) *out_evicted_sector = slot->sector_index;
    } else {
        ++cache->count;
    }
    *slot = (div_sector_cache_slot_t){act_id, layer_id, sector_index, cache->clock,
                                      byte_size, true, pinned};
    if (out_slot) *out_slot = chosen;
    return DIV_OK;
}

div_status_t div_sector_cache_unpin(div_sector_cache_t *cache, uint32_t act_id,
                                    uint32_t layer_id, uint32_t sector_index)
{
    if (!cache) return DIV_ERR_INVALID;
    for (uint32_t i = 0; i < DIV_SECTOR_CACHE_MAX; ++i) {
        div_sector_cache_slot_t *slot = &cache->slots[i];
        if (slot->valid && slot->act_id == act_id && slot->layer_id == layer_id &&
            slot->sector_index == sector_index) {
            slot->pinned = false;
            return DIV_OK;
        }
    }
    return DIV_ERR_INVALID;
}
