#include "divinity/formats.h"

#include <stdio.h>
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

enum { CPACKED_INDEX_STRIDE = 56, CPACKED_SIZE_PREFIX = 4, LZO_END_SIZE = 3 };

static void cpacked_read_record(const uint8_t *p, div_cpacked_record_t *r)
{
    r->offset = read32(p); r->width = read32(p + 4);
    r->height = read32(p + 8); r->flags = read32(p + 12);
    r->x_min = read_i32(p + 16); r->y_min = read_i32(p + 20);
    r->x_max = read_i32(p + 24); r->y_max = read_i32(p + 28);
    r->packed_pivot = read32(p + 32);
    for (size_t j = 0; j < 5; ++j) r->reserved[j] = read32(p + 36 + j * 4);
}

static bool cpacked_has_image(const div_cpacked_record_t *r)
{
    return r->offset != UINT32_MAX && r->width != 0 && r->height != 0 &&
           r->x_min <= r->x_max && r->y_min <= r->y_max;
}

div_status_t div_cpacked_read_index(const uint8_t *idx_buf, size_t idx_len,
                                    div_cpacked_record_t **out_records, uint32_t *out_count)
{
    size_t count;
    div_status_t status = index_count(idx_buf, idx_len, CPACKED_INDEX_STRIDE,
                                     out_records, out_count, DIV_MAX_IMGLIST_ENTRIES, &count);
    if (out_records != NULL) *out_records = NULL;
    if (out_count != NULL) *out_count = 0;
    if (status != DIV_OK || count == 0) return status;
    if (count > SIZE_MAX / sizeof(**out_records)) return DIV_ERR_BOUNDS;
    div_cpacked_record_t *records = calloc(count, sizeof(*records));
    if (records == NULL) return DIV_ERR_INTERNAL;
    for (size_t i = 0; i < count; ++i) {
        div_cpacked_record_t *r = &records[i];
        cpacked_read_record(idx_buf + i * CPACKED_INDEX_STRIDE, r);
        if (cpacked_has_image(r) &&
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

static bool lzo_length(const uint8_t *in, size_t in_len, size_t *pos,
                       size_t base, size_t *length)
{
    if (*length != 0) {
        *length += base;
        return true;
    }

    size_t total = base + (base == 3 ? 15 : 0);
    while (*pos < in_len) {
        size_t byte = in[(*pos)++];
        size_t step = byte == 0 ? 255 : byte;
        if (step > SIZE_MAX - total) return false;
        total += step;
        if (byte != 0) {
            *length = total;
            return true;
        }
    }
    return false;
}

div_status_t div_lzo1x_decompress(const uint8_t *in, size_t in_len,
                                 uint8_t *out, size_t out_cap, size_t *out_written)
{
    if (out_written == NULL) return DIV_ERR_INVALID;
    *out_written = 0;
    if (in == NULL || (out == NULL && out_cap != 0)) return DIV_ERR_INVALID;
    if (in_len < LZO_END_SIZE) return DIV_ERR_BOUNDS;

    size_t ip = 0, op = 0, literals = 0;
    enum { FULL_LITERAL_RUN = 4 };
    /* State 0 or 1..3 describes the last match's trailing literal count.
     * A full literal run gives the next short opcode a different distance. */
    unsigned state = 0;
    if (in[0] > 17) {
        literals = in[ip++] - 17u;
        state = literals < FULL_LITERAL_RUN ? (unsigned)literals : FULL_LITERAL_RUN;
    }

    for (;;) {
        if (literals > in_len - ip || literals > out_cap - op) return DIV_ERR_BOUNDS;
        if (literals != 0) memcpy(out + op, in + ip, literals);
        ip += literals;
        op += literals;
        if (ip == in_len) return DIV_ERR_BOUNDS;

        unsigned tag = in[ip++];
        size_t length, distance;
        if (tag < 16 && state == 0) {
            literals = tag;
            if (!lzo_length(in, in_len, &ip, 3, &literals)) return DIV_ERR_BOUNDS;
            state = FULL_LITERAL_RUN;
            continue;
        }

        if (tag < 16 || tag >= 64) {
            if (ip == in_len) return DIV_ERR_BOUNDS;
            unsigned offset = in[ip++];
            literals = tag & 3u;
            if (tag >= 64) {
                length = (tag >> 5) + 1u;
                distance = 1u + ((tag >> 2) & 7u) + (offset << 3);
            } else {
                length = 2;
                distance = 1u + (tag >> 2) + (offset << 2);
                if (state == FULL_LITERAL_RUN) {
                    length = 3;
                    distance += 0x800;
                }
            }
        } else {
            unsigned mask = tag >= 32 ? 31 : 7;
            length = tag & mask;
            if (!lzo_length(in, in_len, &ip, 2u + (length == 0 ? mask : 0), &length) ||
                in_len - ip < 2) return DIV_ERR_BOUNDS;

            unsigned offset = read16(in + ip);
            ip += 2;
            literals = offset & 3u;
            distance = offset >> 2;
            if (tag >= 32) {
                ++distance;
            } else {
                distance += (tag & 8u) << 11;
                if (distance == 0) {
                    if (length != 3 || ip != in_len) return DIV_ERR_INVALID;
                    *out_written = op;
                    return DIV_OK;
                }
                distance += 0x4000;
            }
        }

        if (distance > op || length > out_cap - op) return DIV_ERR_BOUNDS;
        while (length-- != 0) {
            out[op] = out[op - distance];
            ++op;
        }
        state = (unsigned)literals;
    }
}

enum { CPACKED_SPAN_HEADER = 12, CPACKED_ROW_FIXED = 8, CPACKED_SPAN_SIZE = 4 };

static size_t cpacked_pixel_count(const div_cpacked_record_t *rec)
{
    if (!cpacked_has_image(rec) || rec->width > DIV_MAX_IMAGE_DIM ||
        rec->height > DIV_MAX_IMAGE_DIM ||
        (size_t)rec->width > SIZE_MAX / 4 / rec->height) return 0;
    size_t pixels = (size_t)rec->width * rec->height;
    return pixels <= DIV_MAX_PIXELS ? pixels : 0;
}

static bool cpacked_frame_fits(const div_cpacked_record_t *rec, size_t pixels,
                               size_t decoded_len, size_t frame_len)
{
    size_t minimum = pixels * 2, maximum = minimum;
    if (rec->flags != 0) {
        minimum = CPACKED_SPAN_HEADER + (size_t)rec->height * CPACKED_ROW_FIXED;
        /* At most one span descriptor plus one RGB565 value per pixel. */
        size_t bytes_per_pixel = CPACKED_SPAN_SIZE + 2;
        maximum = pixels > (SIZE_MAX - minimum) / bytes_per_pixel
                ? SIZE_MAX : minimum + pixels * bytes_per_pixel;
    }
    if (decoded_len < minimum || decoded_len > maximum ||
        frame_len < CPACKED_SIZE_PREFIX + LZO_END_SIZE) return false;

    /* Matches use at most one encoded byte per output byte. The literal
     * runs add at most one byte per four output bytes, plus the first tag. */
    size_t stream_len = frame_len - CPACKED_SIZE_PREFIX - LZO_END_SIZE - 1;
    return stream_len <= decoded_len || stream_len - decoded_len <= decoded_len / 4;
}

static div_status_t cpacked_render_spans(const div_cpacked_record_t *rec,
                                         const uint8_t *bytes, size_t len, uint8_t *rgba)
{
    if (read32(bytes) != len || read16(bytes + 8) != rec->width ||
        read16(bytes + 10) != rec->height) return DIV_ERR_INVALID;
    size_t table_end = read32(bytes + 4), pos = CPACKED_SPAN_HEADER;
    if (table_end < pos || table_end > len) return DIV_ERR_BOUNDS;
    size_t pixel_bytes = len - table_end;

    for (size_t y = 0; y < rec->height; ++y) {
        if (table_end - pos < CPACKED_ROW_FIXED) return DIV_ERR_BOUNDS;
        size_t count = read16(bytes + pos);
        size_t pixel_pos = read32(bytes + pos + 2);
        pos += 6;
        if (count > (table_end - pos - 2) / CPACKED_SPAN_SIZE ||
            pixel_pos > pixel_bytes) return DIV_ERR_BOUNDS;

        size_t row_pixels = 0;
        for (size_t span = 0; span < count; ++span, pos += CPACKED_SPAN_SIZE) {
            size_t x = read16(bytes + pos), n = read16(bytes + pos + 2);
            if (x > rec->width || n > rec->width - x || n > rec->width - row_pixels ||
                n > (pixel_bytes - pixel_pos) / 2) return DIV_ERR_BOUNDS;
            for (size_t i = 0; i < n; ++i) {
                rgb565(rgba + (y * rec->width + x + i) * 4,
                       bytes + table_end + pixel_pos);
                pixel_pos += 2;
            }
            row_pixels += n;
        }
        pos += 2; /* Row tail. Its value is not needed to locate pixels. */
    }
    return pos == table_end ? DIV_OK : DIV_ERR_INVALID;
}

div_status_t div_cpacked_decode_lzo_rgba8(const div_cpacked_record_t *rec,
                                          const uint8_t *blob_buf, size_t blob_len,
                                          size_t compressed_len,
                                          div_sprite_rgba_t *out_sprite)
{
    if (out_sprite != NULL) *out_sprite = (div_sprite_rgba_t){0};
    if (rec == NULL || blob_buf == NULL || out_sprite == NULL) return DIV_ERR_INVALID;
    size_t pixels = cpacked_pixel_count(rec);
    size_t offset = rec->offset;
    if (pixels == 0 || offset > blob_len || compressed_len > blob_len - offset ||
        compressed_len < CPACKED_SIZE_PREFIX) return DIV_ERR_BOUNDS;

    const uint8_t *frame = blob_buf + offset;
    size_t decoded_len = read32(frame);
    if (!cpacked_frame_fits(rec, pixels, decoded_len, compressed_len)) return DIV_ERR_BOUNDS;
    uint8_t *decoded = malloc(decoded_len);
    if (decoded == NULL) return DIV_ERR_INTERNAL;

    size_t written;
    div_status_t status = div_lzo1x_decompress(frame + CPACKED_SIZE_PREFIX,
                                               compressed_len - CPACKED_SIZE_PREFIX,
                                               decoded, decoded_len, &written);
    if (status == DIV_OK && written != decoded_len) status = DIV_ERR_INVALID;
    if (status != DIV_OK) {
        free(decoded);
        return status;
    }

    uint8_t *rgba = calloc(pixels, 4);
    if (rgba == NULL) {
        free(decoded);
        return DIV_ERR_INTERNAL;
    }
    if (rec->flags == 0) {
        for (size_t i = 0; i < pixels; ++i) rgb565(rgba + i * 4, decoded + i * 2);
    } else {
        status = cpacked_render_spans(rec, decoded, decoded_len, rgba);
    }
    free(decoded);
    if (status != DIV_OK) {
        free(rgba);
        return status;
    }

    *out_sprite = (div_sprite_rgba_t){
        .width = rec->width, .height = rec->height,
        .pivot_x = signed16((uint16_t)rec->packed_pivot),
        .pivot_y = signed16((uint16_t)(rec->packed_pivot >> 16)),
        .x_min = rec->x_min, .y_min = rec->y_min,
        .x_max = rec->x_max, .y_max = rec->y_max,
        .rgba = rgba, .rgba_size = pixels * 4
    };
    return DIV_OK;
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

typedef struct cpacked_cache_slot {
    struct cpacked_cache_slot *prev, *next;
    uint32_t index;
    div_sprite_rgba_t sprite;
} cpacked_cache_slot_t;

struct div_cpacked_bank_state {
    div_cpacked_record_t *records;
    uint32_t count;
    uint32_t *sorted_offsets, sorted_count;
    FILE *blob_fp;
    size_t blob_size, cache_max_bytes, cache_bytes;
    uint32_t cache_count;
    cpacked_cache_slot_t *head, *tail;
};

static int cpacked_offset_compare(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

void div_cpacked_bank_close(div_cpacked_bank_t *bank)
{
    if (bank == NULL || bank->state == NULL) return;
    struct div_cpacked_bank_state *s = bank->state;
    while (s->head != NULL) {
        cpacked_cache_slot_t *slot = s->head;
        s->head = slot->next;
        div_sprite_free(&slot->sprite);
        free(slot);
    }
    if (s->blob_fp != NULL) fclose(s->blob_fp);
    free(s->records);
    free(s->sorted_offsets);
    free(s);
    bank->state = NULL;
}

div_status_t div_cpacked_bank_open(div_cpacked_bank_t *bank, const char *idx_path,
                                   const char *blob_path, size_t cache_max_bytes)
{
    if (bank == NULL) return DIV_ERR_INVALID;
    bank->state = NULL;
    if (idx_path == NULL || blob_path == NULL) return DIV_ERR_INVALID;
    struct div_cpacked_bank_state *s = calloc(1, sizeof(*s));
    if (s == NULL) return DIV_ERR_INTERNAL;
    bank->state = s;
    div_status_t status = DIV_ERR_INVALID;
    FILE *idx = fopen(idx_path, "rb");
    uint8_t *buf = NULL;
    long len;
    if (idx == NULL) goto fail;
    if (fseek(idx, 0, SEEK_END) != 0 || (len = ftell(idx)) < 0 ||
        fseek(idx, 0, SEEK_SET) != 0) goto fail;
    if ((unsigned long)len > (size_t)DIV_MAX_IMGLIST_ENTRIES * CPACKED_INDEX_STRIDE) {
        status = DIV_ERR_BOUNDS; goto fail;
    }
    buf = malloc(len != 0 ? (size_t)len : 1);
    if (buf == NULL) { status = DIV_ERR_INTERNAL; goto fail; }
    if (fread(buf, 1, (size_t)len, idx) != (size_t)len) goto fail;
    status = div_cpacked_read_index(buf, (size_t)len, &s->records, &s->count);
    free(buf); buf = NULL;
    fclose(idx); idx = NULL;
    if (status != DIV_OK) goto fail;
    status = DIV_ERR_INVALID;
    s->blob_fp = fopen(blob_path, "rb");
    if (s->blob_fp == NULL || fseek(s->blob_fp, 0, SEEK_END) != 0 ||
        (len = ftell(s->blob_fp)) < 0) goto fail;
    s->blob_size = (size_t)len;
    s->cache_max_bytes = cache_max_bytes != 0 ? cache_max_bytes : 32u * 1024u * 1024u;
    if (s->count != 0) {
        s->sorted_offsets = malloc((size_t)s->count * sizeof(*s->sorted_offsets));
        if (s->sorted_offsets == NULL) { status = DIV_ERR_INTERNAL; goto fail; }
        for (uint32_t i = 0; i < s->count; ++i) {
            uint32_t offset = s->records[i].offset;
            if (offset != UINT32_MAX && (size_t)offset < s->blob_size)
                s->sorted_offsets[s->sorted_count++] = offset;
        }
        qsort(s->sorted_offsets, s->sorted_count, sizeof(*s->sorted_offsets), cpacked_offset_compare);
        uint32_t unique = 0;
        for (uint32_t i = 0; i < s->sorted_count; ++i)
            if (unique == 0 || s->sorted_offsets[i] != s->sorted_offsets[unique - 1])
                s->sorted_offsets[unique++] = s->sorted_offsets[i];
        s->sorted_count = unique;
    }
    return DIV_OK;
fail:
    free(buf);
    if (idx != NULL) fclose(idx);
    div_cpacked_bank_close(bank);
    return status;
}

bool div_cpacked_bank_get_dims(const div_cpacked_bank_t *bank, uint32_t index,
                               uint32_t *out_w, uint32_t *out_h)
{
    if (!bank || !bank->state || !bank->state->records || index >= bank->state->count)
        return false;
    const div_cpacked_record_t *rec = &bank->state->records[index];
    if (out_w) *out_w = rec->width;
    if (out_h) *out_h = rec->height;
    return true;
}

const div_sprite_rgba_t *div_cpacked_bank_get(div_cpacked_bank_t *bank, uint32_t index)
{
    if (bank == NULL || bank->state == NULL || index >= bank->state->count) return NULL;
    struct div_cpacked_bank_state *s = bank->state;
    cpacked_cache_slot_t *slot = s->head;
    while (slot != NULL && slot->index != index) slot = slot->next;
    if (slot != NULL) {
        if (slot != s->head) {
            slot->prev->next = slot->next;
            if (slot->next != NULL) slot->next->prev = slot->prev;
            else s->tail = slot->prev;
            slot->prev = NULL; slot->next = s->head; s->head->prev = slot; s->head = slot;
        }
        return &slot->sprite;
    }
    div_cpacked_record_t rec = s->records[index];
    if (rec.offset == UINT32_MAX || rec.width == 0 || rec.height == 0 ||
        (size_t)rec.offset >= s->blob_size) return NULL;
    uint32_t lo = 0, hi = s->sorted_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (s->sorted_offsets[mid] <= rec.offset) lo = mid + 1;
        else hi = mid;
    }
    size_t end = lo < s->sorted_count ? s->sorted_offsets[lo] : s->blob_size;
    size_t compressed_len = end - rec.offset;
    uint8_t *buf = malloc(compressed_len);
    if (buf == NULL) return NULL;
    if (fseek(s->blob_fp, (long)rec.offset, SEEK_SET) != 0 ||
        fread(buf, 1, compressed_len, s->blob_fp) != compressed_len) { free(buf); return NULL; }
    rec.offset = 0;
    div_sprite_rgba_t sprite;
    div_status_t status = div_cpacked_decode_lzo_rgba8(&rec, buf, compressed_len, compressed_len, &sprite);
    free(buf);
    if (status != DIV_OK) return NULL;
    if (sprite.rgba_size > s->cache_max_bytes) { div_sprite_free(&sprite); return NULL; }
    slot = malloc(sizeof(*slot));
    if (slot == NULL) { div_sprite_free(&sprite); return NULL; }
    while (s->cache_count >= 512 || s->cache_bytes > s->cache_max_bytes - sprite.rgba_size) {
        cpacked_cache_slot_t *old = s->tail;
        s->tail = old->prev;
        if (s->tail != NULL) s->tail->next = NULL; else s->head = NULL;
        s->cache_bytes -= old->sprite.rgba_size; --s->cache_count;
        div_sprite_free(&old->sprite); free(old);
    }
    *slot = (cpacked_cache_slot_t){ .next = s->head, .index = index, .sprite = sprite };
    if (s->head != NULL) s->head->prev = slot; else s->tail = slot;
    s->head = slot; ++s->cache_count; s->cache_bytes += sprite.rgba_size;
    return &slot->sprite;
}
