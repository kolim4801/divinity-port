#include "divinity/formats.h"

#include <stdlib.h>
#include <string.h>

static uint16_t read_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void store_pixel(uint8_t *rgba, size_t idx, size_t width, size_t height,
                        bool top, bool right, const uint8_t *pixel, bool has_alpha)
{
    size_t x = idx % width;
    size_t y = idx / width;
    if (right) x = width - 1u - x;
    if (!top) y = height - 1u - y;
    uint8_t *dst = rgba + (y * width + x) * 4u;
    dst[0] = pixel[2];
    dst[1] = pixel[1];
    dst[2] = pixel[0];
    dst[3] = has_alpha ? pixel[3] : 255u;
}

div_status_t div_tga_decode_rgba8(const uint8_t *buf, size_t len, div_tga_image_t *out_img)
{
    if (out_img != NULL) memset(out_img, 0, sizeof(*out_img));
    if (buf == NULL || out_img == NULL) return DIV_ERR_INVALID;
    if (len < 18u) return DIV_ERR_BOUNDS;
    if (buf[1] != 0u || (buf[2] != 2u && buf[2] != 10u) ||
        (buf[16] != 24u && buf[16] != 32u)) return DIV_ERR_UNSUPPORTED;
    if ((buf[17] & 0xc0u) != 0u) return DIV_ERR_UNSUPPORTED;
    uint8_t alpha_bits = (uint8_t)(buf[17] & 0x0fu);
    if ((buf[16] == 24u && alpha_bits != 0u) ||
        (buf[16] == 32u && alpha_bits != 0u && alpha_bits != 8u))
        return DIV_ERR_UNSUPPORTED;

    size_t width = read_u16(buf + 12u), height = read_u16(buf + 14u);
    if (width == 0u || height == 0u || width > DIV_MAX_IMAGE_DIM ||
        height > DIV_MAX_IMAGE_DIM || width > SIZE_MAX / height) return DIV_ERR_BOUNDS;
    size_t pixels = width * height;
    if (pixels > DIV_MAX_PIXELS || pixels > SIZE_MAX / 4u) return DIV_ERR_BOUNDS;
    size_t pos = 18u;
    if (pos > len || (size_t)buf[0] > len - pos) return DIV_ERR_BOUNDS;
    pos += buf[0];
    size_t pixel_size = buf[16] / 8u;
    size_t data_end = len;
    bool has_alpha = (buf[16] == 32u && alpha_bits == 8u);
    /* Truevision TGA 2.0 spec: a 26-byte tail after header+ID ending in "TRUEVISION-XFILE.\0"
     * identifies a TGA 2.0 footer; pixel data strictly precedes the footer and referenced areas. */
    if (len - 18u >= 26u && memcmp(buf + len - 18u, "TRUEVISION-XFILE.\0", 18u) == 0) {
        if (pos > len - 26u) return DIV_ERR_BOUNDS;
        data_end = len - 26u;
        uint32_t ext_offset = read_u32(buf + len - 26u);
        uint32_t dev_offset = read_u32(buf + len - 22u);
        if (ext_offset != 0u) {
            if ((size_t)ext_offset < pos || len - 26u < 2u ||
                (size_t)ext_offset > len - 26u - 2u) return DIV_ERR_BOUNDS;
            uint16_t ext_size = read_u16(buf + ext_offset);
            if (ext_size < 495u || (size_t)ext_size > (len - 26u) - (size_t)ext_offset)
                return DIV_ERR_BOUNDS;
            uint32_t color_corr_offset = read_u32(buf + ext_offset + 482u);
            uint32_t stamp_offset = read_u32(buf + ext_offset + 486u);
            uint32_t scan_line_offset = read_u32(buf + ext_offset + 490u);
            size_t footer_start = len - 26u;
            if (color_corr_offset != 0u) {
                size_t off = (size_t)color_corr_offset;
                if (off < pos || off > footer_start || footer_start - off < 2048u)
                    return DIV_ERR_BOUNDS;
                if (off < data_end) data_end = off;
            }
            if (scan_line_offset != 0u) {
                size_t off = (size_t)scan_line_offset;
                if (off < pos || off > footer_start || height > (footer_start - off) / 4u)
                    return DIV_ERR_BOUNDS;
                if (off < data_end) data_end = off;
            }
            if (stamp_offset != 0u) {
                size_t off = (size_t)stamp_offset;
                if (off < pos || off > footer_start || footer_start - off < 2u)
                    return DIV_ERR_BOUNDS;
                size_t sw = buf[off], sh = buf[off + 1u];
                if (sw > 64u || sh > 64u || sw * sh * pixel_size > footer_start - off - 2u)
                    return DIV_ERR_BOUNDS;
                if (off < data_end) data_end = off;
            }
            uint8_t attr_type = buf[(size_t)ext_offset + 494u];
            if (has_alpha) {
                if (attr_type <= 1u) has_alpha = false;
                else if (attr_type != 2u && attr_type != 3u) return DIV_ERR_UNSUPPORTED;
            }
            if ((size_t)ext_offset < data_end) data_end = (size_t)ext_offset;
        }
        if (dev_offset != 0u) {
            if ((size_t)dev_offset < pos || len - 26u < 2u ||
                (size_t)dev_offset > len - 26u - 2u) return DIV_ERR_BOUNDS;
            uint16_t tag_count = read_u16(buf + dev_offset);
            if ((size_t)tag_count > ((len - 26u) - (size_t)dev_offset - 2u) / 10u)
                return DIV_ERR_BOUNDS;
            for (size_t i = 0u; i < tag_count; ++i) {
                uint32_t entry_off = read_u32(buf + dev_offset + 2u + i * 10u + 2u);
                uint32_t entry_size = read_u32(buf + dev_offset + 2u + i * 10u + 6u);
                if (entry_size != 0u || entry_off != 0u) {
                    if ((size_t)entry_off < pos || (size_t)entry_off > len - 26u ||
                        (size_t)entry_size > (len - 26u) - (size_t)entry_off)
                        return DIV_ERR_BOUNDS;
                    if ((size_t)entry_off < data_end) data_end = (size_t)entry_off;
                }
            }
            if ((size_t)dev_offset < data_end) data_end = (size_t)dev_offset;
        }
    }
    uint8_t *rgba = malloc(pixels * 4u);
    if (rgba == NULL) return DIV_ERR_INTERNAL;
    size_t idx = 0u;
    bool top = (buf[17] & 0x20u) != 0u;
    bool right = (buf[17] & 0x10u) != 0u;
    while (idx < pixels) {
        size_t count = 1u;
        bool repeat = false;
        if (buf[2] == 10u) {
            if (pos == data_end) goto bounds;
            uint8_t packet = buf[pos++];
            count = (size_t)(packet & 0x7fu) + 1u;
            repeat = (packet & 0x80u) != 0u;
        }
        if (count > pixels - idx) goto bounds;
        size_t input_count = repeat ? 1u : count;
        if (input_count > (data_end - pos) / pixel_size) goto bounds;
        for (size_t i = 0u; i < count; ++i) {
            store_pixel(rgba, idx++, width, height, top, right,
                        buf + pos + (repeat ? 0u : i * pixel_size), has_alpha);
        }
        pos += input_count * pixel_size;
    }
    out_img->width = (uint32_t)width;
    out_img->height = (uint32_t)height;
    out_img->bpp = buf[16];
    out_img->top_origin = top;
    out_img->rgba = rgba;
    out_img->rgba_size = pixels * 4u;
    return DIV_OK;

bounds:
    free(rgba);
    return DIV_ERR_BOUNDS;
}

void div_tga_free(div_tga_image_t *img)
{
    if (img != NULL) {
        free(img->rgba);
        memset(img, 0, sizeof(*img));
    }
}

div_status_t div_lzi_parse_index(const uint8_t *lzi_buf, size_t lzi_len, size_t lzb_len,
                                 div_lzi_index_t *out_index)
{
    if (out_index != NULL) memset(out_index, 0, sizeof(*out_index));
    if (lzi_buf == NULL || out_index == NULL) return DIV_ERR_INVALID;
    if (lzi_len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = read_u32(lzi_buf);
    if (count > DIV_MAX_ARCHIVE_ENTRIES || (size_t)count > (lzi_len - 4u) / 8u) return DIV_ERR_BOUNDS;
    uint32_t *offsets = NULL, *sizes = NULL;
    if (count != 0u) {
        offsets = malloc((size_t)count * sizeof(*offsets));
        sizes = malloc((size_t)count * sizeof(*sizes));
        if (offsets == NULL || sizes == NULL) {
            free(offsets);
            free(sizes);
            return DIV_ERR_INTERNAL;
        }
    }
    for (size_t i = 0u; i < count; ++i) {
        uint32_t offset = read_u32(lzi_buf + 4u + i * 8u);
        uint32_t size = read_u32(lzi_buf + 8u + i * 8u);
        if ((size_t)offset > lzb_len || (size_t)size > lzb_len - (size_t)offset) {
            free(offsets);
            free(sizes);
            return DIV_ERR_BOUNDS;
        }
        offsets[i] = offset;
        sizes[i] = size;
    }
    out_index->count = count;
    out_index->offsets = offsets;
    out_index->compressed_sizes = sizes;
    out_index->lzb_size = lzb_len;
    return DIV_OK;
}

void div_lzi_free(div_lzi_index_t *index)
{
    if (index != NULL) {
        free(index->offsets);
        free(index->compressed_sizes);
        memset(index, 0, sizeof(*index));
    }
}

div_status_t div_lzb_read_tile(const div_lzi_index_t *index,
                               const uint8_t *lzb_buf, size_t lzb_len, uint32_t tile_index,
                               uint8_t *out_buf, size_t out_cap, size_t *out_size,
                               bool *out_compressed)
{
    if (out_size != NULL) *out_size = 0u;
    if (out_compressed != NULL) *out_compressed = false;
    if (index == NULL || lzb_buf == NULL || out_buf == NULL || out_size == NULL ||
        out_compressed == NULL) return DIV_ERR_INVALID;
    if (tile_index >= index->count || lzb_len < index->lzb_size) return DIV_ERR_BOUNDS;
    if (index->offsets == NULL || index->compressed_sizes == NULL) return DIV_ERR_INVALID;
    size_t offset = index->offsets[tile_index], size = index->compressed_sizes[tile_index];
    if (offset > lzb_len || size > lzb_len - offset || size > DIV_MAX_LZB_OUTPUT)
        return DIV_ERR_BOUNDS;
    if (size == 0u) return DIV_OK;
    const uint8_t *src = lzb_buf + offset;
    if (size >= 4u && size < 8u && memcmp(src, "LZBR", 4u) == 0)
        return DIV_ERR_BOUNDS;
    if (size >= 8u && memcmp(src, "LZBR", 4u) == 0) {
        size_t raw_size = read_u32(src + 4u), in = 8u, out = 0u;
        if (raw_size > DIV_MAX_LZB_OUTPUT || raw_size > out_cap) return DIV_ERR_BOUNDS;
        while (in < size) {
            uint8_t op = src[in++];
            size_t count = (size_t)(op & 0x7fu) + 1u;
            if (count > raw_size - out) return DIV_ERR_BOUNDS;
            if ((op & 0x80u) != 0u) {
                if (in == size) return DIV_ERR_BOUNDS;
                memset(out_buf + out, src[in++], count);
            } else {
                if (count > size - in) return DIV_ERR_BOUNDS;
                memcpy(out_buf + out, src + in, count);
                in += count;
            }
            out += count;
        }
        if (out != raw_size) return DIV_ERR_BOUNDS;
        *out_size = raw_size;
        *out_compressed = false;
    } else {
        if (size > out_cap) return DIV_ERR_BOUNDS;
        memcpy(out_buf, src, size);
        *out_size = size;
        *out_compressed = true;
    }
    return DIV_OK;
}
