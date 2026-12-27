#include "divinity/formats.h"

#include <stdlib.h>
#include <string.h>

static uint16_t read16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t read_i32(const uint8_t *p)
{
    uint32_t v = read32(p);
    return v <= INT32_MAX ? (int32_t)v : -1 - (int32_t)(UINT32_MAX - v);
}

static int16_t signed16(uint16_t v)
{
    return v <= INT16_MAX ? (int16_t)v : (int16_t)(-1 - (int32_t)(UINT16_MAX - v));
}

static div_status_t index_count(const void *buf, size_t len, size_t stride,
                                const void *out, const void *count_out, size_t limit, size_t *count)
{
    if (buf == NULL || out == NULL || count_out == NULL) return DIV_ERR_INVALID;
    if (len % stride != 0) return DIV_ERR_INVALID;
    *count = len / stride;
    if (*count > limit) return DIV_ERR_BOUNDS;
    return DIV_OK;
}

div_status_t div_cpacked_read_index(const uint8_t *idx_buf, size_t idx_len,
                                    div_cpacked_record_t **out_records, uint32_t *out_count)
{
    size_t count;
    div_status_t status = index_count(idx_buf, idx_len, 56, out_records, out_count, DIV_MAX_IMGLIST_ENTRIES, &count);
    if (out_records != NULL) *out_records = NULL;
    if (out_count != NULL) *out_count = 0;
    if (status != DIV_OK || count == 0) return status;
    if (count > SIZE_MAX / sizeof(**out_records)) return DIV_ERR_BOUNDS;
    div_cpacked_record_t *records = calloc(count, sizeof(*records));
    if (records == NULL) return DIV_ERR_INTERNAL;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *p = idx_buf + i * 56;
        div_cpacked_record_t *r = &records[i];
        r->offset = read32(p); r->width = read32(p + 4);
        r->height = read32(p + 8); r->flags = read32(p + 12);
        r->x_min = read_i32(p + 16); r->y_min = read_i32(p + 20);
        r->x_max = read_i32(p + 24); r->y_max = read_i32(p + 28);
        r->packed_pivot = read32(p + 32);
        for (size_t j = 0; j < 5; ++j) r->reserved[j] = read32(p + 36 + j * 4);
        if (r->offset != UINT32_MAX && r->width != 0 && r->height != 0 &&
            r->x_min <= r->x_max && r->y_min <= r->y_max &&
            (r->width > DIV_MAX_IMAGE_DIM || r->height > DIV_MAX_IMAGE_DIM)) {
            free(records); return DIV_ERR_INVALID;
        }
    }
    *out_records = records; *out_count = (uint32_t)count;
    return DIV_OK;
}

div_status_t div_cpacked_parse_blob_header(const uint8_t *blob_buf, size_t blob_len,
                                           uint32_t offset, div_cpacked_blob_header_t *out_hdr)
{
    if (out_hdr != NULL) memset(out_hdr, 0, sizeof(*out_hdr));
    if (blob_buf == NULL || out_hdr == NULL) return DIV_ERR_INVALID;
    size_t pos = offset;
    if (pos > blob_len || blob_len - pos < 25) return DIV_ERR_BOUNDS;
    const uint8_t *p = blob_buf + pos;
    div_cpacked_blob_header_t h = {0};
    h.total_size = read32(p); h.tag = p[4]; h.payload_size = read32(p + 5);
    h.unk = read32(p + 9); h.w = read16(p + 13); h.h = read16(p + 15);
    h.x0 = read16(p + 17); h.y0 = read16(p + 19);
    h.w2 = read16(p + 21); h.h2 = read16(p + 23);
    if (h.tag != 0x1f) return DIV_ERR_INVALID;
    /* Two observed CPackedb frame conventions after the 25-byte header:
     * 1. Equal-size (GOG DD1/BD CPackedb.*): total_size == payload_size, both giving
     *    the payload byte extent starting at pos + 25 (record spans [pos, pos + 25 + payload_size)).
     * 2. Header-inclusive framing: total_size >= 21 includes the 21 remaining header bytes
     *    plus the payload (payload_size <= total_size - 21; record spans [pos, pos + 4 + total_size)). */
    if (h.payload_size == h.total_size) {
        if ((size_t)h.payload_size > blob_len - pos - 25) return DIV_ERR_BOUNDS;
    } else {
        if (h.total_size < 21 || (size_t)h.total_size > blob_len - pos - 4 ||
            h.payload_size > h.total_size - 21)
            return DIV_ERR_BOUNDS;
    }
    if (h.w > DIV_MAX_IMAGE_DIM || h.h > DIV_MAX_IMAGE_DIM) return DIV_ERR_BOUNDS;
    h.pixel_data_offset = pos + 25;
    *out_hdr = h;
    return DIV_OK;
}

static void rgb565(uint8_t *dst, const uint8_t *src)
{
    uint16_t pixel = read16(src);
    uint8_t r = (uint8_t)((pixel >> 11) & 31u);
    uint8_t g = (uint8_t)((pixel >> 5) & 63u);
    uint8_t b = (uint8_t)(pixel & 31u);
    dst[0] = (uint8_t)((r << 3) | (r >> 2));
    dst[1] = (uint8_t)((g << 2) | (g >> 4));
    dst[2] = (uint8_t)((b << 3) | (b >> 2));
    dst[3] = 255;
}

div_status_t div_cpacked_decode_rgba8(const div_cpacked_record_t *rec,
                                      const uint8_t *blob_buf, size_t blob_len,
                                      div_sprite_rgba_t *out_sprite)
{
    if (out_sprite != NULL) memset(out_sprite, 0, sizeof(*out_sprite));
    if (rec == NULL || blob_buf == NULL || out_sprite == NULL) return DIV_ERR_INVALID;
    div_cpacked_blob_header_t h;
    div_status_t status = div_cpacked_parse_blob_header(blob_buf, blob_len, rec->offset, &h);
    if (status != DIV_OK) return status;
    uint32_t w = h.w != 0 ? h.w : rec->width;
    uint32_t height = h.h != 0 ? h.h : rec->height;
    if (w == 0 || height == 0 || w > DIV_MAX_IMAGE_DIM || height > DIV_MAX_IMAGE_DIM ||
        (size_t)w > SIZE_MAX / height) return DIV_ERR_BOUNDS;
    size_t pixels = (size_t)w * height;
    if (pixels > DIV_MAX_PIXELS || pixels > SIZE_MAX / 4) return DIV_ERR_BOUNDS;
    uint8_t *rgba = calloc(pixels, 4);
    if (rgba == NULL) return DIV_ERR_INTERNAL;
    size_t pos = h.pixel_data_offset, end = pos + h.payload_size, pixel = 0;
    while (pos < end) {
        uint8_t op = blob_buf[pos++];
        if (op == 0) break;
        size_t run = op & 0x7fu;
        if (run > pixels - pixel || ((op & 0x80u) == 0 && run > (end - pos) / 2)) {
            free(rgba); return DIV_ERR_BOUNDS;
        }
        if ((op & 0x80u) != 0) pixel += run;
        else {
            for (size_t i = 0; i < run; ++i, ++pixel, pos += 2)
                rgb565(rgba + pixel * 4, blob_buf + pos);
        }
    }
    out_sprite->width = w; out_sprite->height = height;
    out_sprite->pivot_x = signed16((uint16_t)rec->packed_pivot);
    out_sprite->pivot_y = signed16((uint16_t)(rec->packed_pivot >> 16));
    out_sprite->x_min = rec->x_min; out_sprite->y_min = rec->y_min;
    out_sprite->x_max = rec->x_max; out_sprite->y_max = rec->y_max;
    out_sprite->rgba = rgba; out_sprite->rgba_size = pixels * 4;
    return DIV_OK;
}

void div_sprite_free(div_sprite_rgba_t *sprite)
{
    if (sprite != NULL) { free(sprite->rgba); memset(sprite, 0, sizeof(*sprite)); }
}

div_status_t div_apacked_read_index(const uint8_t *idx_buf, size_t idx_len,
                                    div_apacked_record_t **out_records, uint32_t *out_count)
{
    size_t count;
    div_status_t status = index_count(idx_buf, idx_len, 16, out_records, out_count, DIV_MAX_ARCHIVE_ENTRIES, &count);
    if (out_records != NULL) *out_records = NULL;
    if (out_count != NULL) *out_count = 0;
    if (status != DIV_OK || count == 0) return status;
    if (count > SIZE_MAX / sizeof(**out_records)) return DIV_ERR_BOUNDS;
    div_apacked_record_t *records = calloc(count, sizeof(*records));
    if (records == NULL) return DIV_ERR_INTERNAL;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *p = idx_buf + i * 16;
        records[i].offset = read32(p); records[i].size = read32(p + 4);
        records[i].flags = read32(p + 8); records[i].reserved = read32(p + 12);
    }
    *out_records = records; *out_count = (uint32_t)count;
    return DIV_OK;
}

div_status_t div_hero_read_index(const uint8_t *idx_buf, size_t idx_len,
                                 div_hero_record_t **out_records, uint32_t *out_count)
{
    size_t count;
    div_status_t status = index_count(idx_buf, idx_len, 16, out_records, out_count, DIV_MAX_ARCHIVE_ENTRIES, &count);
    if (out_records != NULL) *out_records = NULL;
    if (out_count != NULL) *out_count = 0;
    if (status != DIV_OK || count == 0) return status;
    if (count > SIZE_MAX / sizeof(**out_records)) return DIV_ERR_BOUNDS;
    div_hero_record_t *records = calloc(count, sizeof(*records));
    if (records == NULL) return DIV_ERR_INTERNAL;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *p = idx_buf + i * 16;
        records[i].offset = read32(p); records[i].size = read32(p + 4);
        records[i].width = read32(p + 8); records[i].height = read32(p + 12);
        if (records[i].width > DIV_MAX_IMAGE_DIM || records[i].height > DIV_MAX_IMAGE_DIM) {
            free(records); return DIV_ERR_BOUNDS;
        }
    }
    *out_records = records; *out_count = (uint32_t)count;
    return DIV_OK;
}

div_status_t div_hero_read_blob(const uint8_t *blob_buf, size_t blob_len,
                                const div_hero_record_t *rec, const uint8_t **out_data,
                                size_t *out_size)
{
    if (out_data != NULL) *out_data = NULL;
    if (out_size != NULL) *out_size = 0;
    if (blob_buf == NULL || rec == NULL || out_data == NULL || out_size == NULL)
        return DIV_ERR_INVALID;
    size_t offset = rec->offset;
    if (offset > blob_len || (size_t)rec->size > blob_len - offset) return DIV_ERR_BOUNDS;
    *out_data = blob_buf + offset; *out_size = rec->size;
    return DIV_OK;
}

div_status_t div_collide_read(const uint8_t *buf, size_t len,
                              div_collide_box_t **out_boxes, uint32_t *out_count)
{
    size_t count;
    div_status_t status = index_count(buf, len, 24, out_boxes, out_count, DIV_MAX_ARCHIVE_ENTRIES, &count);
    if (out_boxes != NULL) *out_boxes = NULL;
    if (out_count != NULL) *out_count = 0;
    if (status != DIV_OK || count == 0) return status;
    if (count > SIZE_MAX / sizeof(**out_boxes)) return DIV_ERR_BOUNDS;
    div_collide_box_t *boxes = calloc(count, sizeof(*boxes));
    if (boxes == NULL) return DIV_ERR_INTERNAL;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *p = buf + i * 24;
        boxes[i].id = read32(p); boxes[i].x_min = read_i32(p + 4);
        boxes[i].y_min = read_i32(p + 8); boxes[i].x_max = read_i32(p + 12);
        boxes[i].y_max = read_i32(p + 16); boxes[i].flags = read32(p + 20);
        if (boxes[i].x_min > boxes[i].x_max || boxes[i].y_min > boxes[i].y_max) {
            free(boxes); return DIV_ERR_INVALID;
        }
    }
    *out_boxes = boxes; *out_count = (uint32_t)count;
    return DIV_OK;
}

div_status_t div_roofs_parse_index(const uint8_t *buf, size_t len, uint32_t max_entries,
                                   div_roof_index_t *out_index)
{
    if (out_index != NULL) memset(out_index, 0, sizeof(*out_index));
    if (buf == NULL || out_index == NULL) return DIV_ERR_INVALID;
    if (len < 4) return DIV_ERR_BOUNDS;
    uint32_t count = read32(buf);
    if (count > max_entries || count > DIV_MAX_ARCHIVE_ENTRIES ||
        (size_t)count > (len - 4) / 8)
        return DIV_ERR_BOUNDS;
    div_roof_index_t result = {0};
    result.count = count; result.file_size = len;
    if (count != 0) {
        result.offsets = calloc(count, sizeof(*result.offsets));
        result.sizes = calloc(count, sizeof(*result.sizes));
        if (result.offsets == NULL || result.sizes == NULL) {
            div_roofs_free(&result); return DIV_ERR_INTERNAL;
        }
        for (size_t i = 0; i < count; ++i) {
            result.offsets[i] = read32(buf + 4 + i * 8);
            result.sizes[i] = read32(buf + 8 + i * 8);
            size_t offset = result.offsets[i];
            if (offset > len || (size_t)result.sizes[i] > len - offset) {
                div_roofs_free(&result); return DIV_ERR_BOUNDS;
            }
        }
    }
    *out_index = result;
    return DIV_OK;
}

void div_roofs_free(div_roof_index_t *index)
{
    if (index != NULL) {
        free(index->offsets); free(index->sizes); memset(index, 0, sizeof(*index));
    }
}
