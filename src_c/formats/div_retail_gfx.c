/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Clean-room retail graphics, font, collision box, roof, and automap strip parsers. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "divinity/formats.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <dirent.h>
#endif

static uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool resolve_ci(char out[4096], const char *root, const char *rel)
{
    if (!root || !rel) return false;
    size_t n = strlen(root);
    if (!n || n >= 4096u) return false;
    memcpy(out, root, n + 1u);
    while (*rel) {
        while (*rel == '/' || *rel == '\\') ++rel;
        if (!*rel) break;
        const char *end = rel;
        while (*end && *end != '/' && *end != '\\') ++end;
        size_t len = (size_t)(end - rel);
        if (!len || len >= 4096u) return false;
        const char *name = rel;
#ifndef _WIN32
        char found[4096];
        DIR *dir = opendir(out);
        if (!dir) return false;
        bool match = false;
        struct dirent *de;
        while ((de = readdir(dir)) != NULL) {
            if (strlen(de->d_name) != len) continue;
            size_t i = 0;
            while (i < len && tolower((unsigned char)de->d_name[i]) ==
                              tolower((unsigned char)rel[i])) ++i;
            if (i == len) { memcpy(found, de->d_name, len + 1u); match = true; break; }
        }
        closedir(dir);
        if (!match) return false;
        name = found;
#endif
        if (n + len + 2u > 4096u) return false;
        if (out[n - 1u] != '/' && out[n - 1u] != '\\') out[n++] = '/';
        memcpy(out + n, name, len);
        n += len;
        out[n] = '\0';
        rel = end;
    }
    return true;
}

static uint8_t *load_file_cap(const char *root, const char *rel, size_t max_bytes, size_t *out_len)
{
    char path[4096];
    if (!resolve_ci(path, root, rel)) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    size_t n = (size_t)sz < max_bytes ? (size_t)sz : max_bytes;
    uint8_t *b = malloc(n ? n : 1u);
    if (!b) { fclose(f); return NULL; }
    size_t got = n ? fread(b, 1, n, f) : 0u;
    fclose(f);
    if (got != n) { free(b); return NULL; }
    *out_len = got;
    return b;
}

div_status_t div_ml_font_parse(const uint8_t *buf, size_t len, div_ml_font_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!buf || len < 22u + 256u * 4u) return DIV_ERR_BOUNDS;
    if (memcmp(buf, "ML_FONT_01\0", 11u) != 0) return DIV_ERR_INVALID;
    out->version = buf[11];
    out->line_height = rd_u32(buf + 14u);
    out->glyph_count = rd_u32(buf + 18u);
    if (out->line_height == 0u || out->line_height > 256u) return DIV_ERR_BOUNDS;
    out->raw = malloc(len);
    if (!out->raw) return DIV_ERR_INTERNAL;
    memcpy(out->raw, buf, len);
    out->raw_size = len;
    for (uint32_t c = 0; c < 256u; ++c) {
        uint32_t off = rd_u32(buf + 22u + c * 4u);
        out->glyph_offsets[c] = off;
        if (off == 0u) continue;
        /* Glyph header at off + 0x26 when global 38-byte preamble precedes first glyph. */
        size_t hdr = (size_t)off + 0x26u;
        if (hdr + 18u <= len) {
            uint16_t code = rd_u16(buf + hdr + 4u);
            uint16_t w = rd_u16(buf + hdr + 14u);
            uint16_t h = rd_u16(buf + hdr + 16u);
            if (code == c && w > 0u && w <= 128u && h > 0u && h <= 128u) {
                out->glyphs[c].code = code;
                out->glyphs[c].total_bytes = rd_u32(buf + hdr + 6u);
                out->glyphs[c].px_offset = rd_u32(buf + hdr + 10u);
                out->glyphs[c].width = w;
                out->glyphs[c].height = h;
                out->glyphs[c].file_offset = (uint32_t)hdr;
                continue;
            }
        }
        if ((size_t)off + 18u <= len) {
            uint16_t code = rd_u16(buf + off + 4u);
            uint16_t w = rd_u16(buf + off + 14u);
            uint16_t h = rd_u16(buf + off + 16u);
            if (code == c && w > 0u && w <= 128u && h > 0u && h <= 128u) {
                out->glyphs[c].code = code;
                out->glyphs[c].total_bytes = rd_u32(buf + off + 6u);
                out->glyphs[c].px_offset = rd_u32(buf + off + 10u);
                out->glyphs[c].width = w;
                out->glyphs[c].height = h;
                out->glyphs[c].file_offset = off;
            }
        }
    }
    return DIV_OK;
}

void div_ml_font_free(div_ml_font_t *f)
{
    if (!f) return;
    free(f->raw);
    memset(f, 0, sizeof *f);
}

int32_t div_ml_font_measure(const div_ml_font_t *f, const char *text)
{
    if (!f || !text) return 0;
    int32_t w = 0;
    for (const unsigned char *s = (const unsigned char *)text; *s; ++s) {
        if (*s == ' ') w += (int32_t)(f->line_height / 3u + 2u);
        else if (f->glyphs[*s].width > 0u) w += (int32_t)f->glyphs[*s].width + 1;
        else w += 6;
    }
    return w;
}

div_status_t div_ml_font_draw_rgba(const div_ml_font_t *f, uint8_t *rgba, uint32_t fb_w,
                                   uint32_t fb_h, uint32_t stride, int32_t x, int32_t y,
                                   const char *text, uint32_t rgb)
{
    if (!f || !f->raw || !rgba || !text) return DIV_ERR_INVALID;
    uint8_t cr = (uint8_t)((rgb >> 16) & 0xFFu);
    uint8_t cg = (uint8_t)((rgb >> 8) & 0xFFu);
    uint8_t cb = (uint8_t)(rgb & 0xFFu);
    int32_t cx = x;
    for (const unsigned char *s = (const unsigned char *)text; *s; ++s) {
        if (*s == ' ') { cx += (int32_t)(f->line_height / 3u + 2u); continue; }
        const div_ml_glyph_t *g = &f->glyphs[*s];
        if (g->width == 0u || g->file_offset == 0u) { cx += 6; continue; }
        size_t pos = (size_t)g->file_offset + 18u;
        for (uint16_t row = 0; row < g->height && pos + 6u <= f->raw_size; ++row) {
            uint16_t nr = rd_u16(f->raw + pos);
            pos += 6u; /* u16 run_count, u32 px_byte_offset */
            if (nr > 32u) break;
            for (uint16_t r = 0; r < nr && pos + 4u <= f->raw_size; ++r) {
                uint16_t x0 = rd_u16(f->raw + pos);
                uint16_t cnt = rd_u16(f->raw + pos + 2u);
                pos += 4u;
                int32_t py = y + (int32_t)row;
                if (py < 0 || (uint32_t)py >= fb_h) continue;
                for (uint16_t k = 0; k < cnt && k < 128u; ++k) {
                    int32_t px = cx + (int32_t)x0 + (int32_t)k;
                    if (px < 0 || (uint32_t)px >= fb_w) continue;
                    uint8_t *dst = rgba + (size_t)py * stride + (size_t)px * 4u;
                    dst[0] = cr; dst[1] = cg; dst[2] = cb; dst[3] = 255u;
                }
            }
            if (pos + 2u <= f->raw_size) pos += 2u; /* trailing run count mirror */
        }
        cx += (int32_t)g->width + 1;
    }
    return DIV_OK;
}

div_status_t div_collide_parse(const uint8_t *buf, size_t len, div_collide_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!buf || (len % 16u) != 0u) return DIV_ERR_BOUNDS;
    uint32_t count = (uint32_t)(len / 16u);
    if (count > 262144u) return DIV_ERR_BOUNDS;
    if (count == 0u) return DIV_OK;
    out->entries = malloc((size_t)count * sizeof *out->entries);
    if (!out->entries) return DIV_ERR_INTERNAL;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *e = buf + (size_t)i * 16u;
        out->entries[i].min_x = rd_u16(e);
        out->entries[i].max_x = rd_u16(e + 2u);
        out->entries[i].min_y = rd_u16(e + 4u);
        out->entries[i].max_y = rd_u16(e + 6u);
        out->entries[i].width = rd_u16(e + 8u);
        out->entries[i].height = rd_u16(e + 10u);
        out->entries[i].flag = rd_u32(e + 12u);
    }
    out->count = count;
    return DIV_OK;
}

bool div_collide_hits_box(const div_collide_table_t *t, uint32_t entry_idx, int32_t px, int32_t py)
{
    if (!t || !t->entries || entry_idx >= t->count) return false;
    const div_collide_entry_t *e = &t->entries[entry_idx];
    return px >= (int32_t)e->min_x && px <= (int32_t)e->max_x &&
           py >= (int32_t)e->min_y && py <= (int32_t)e->max_y;
}

void div_collide_free(div_collide_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof *t);
}

div_status_t div_roof_dat_parse(const uint8_t *buf, size_t len, div_roof_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!buf || len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = rd_u32(buf);
    if (count > 65536u || (size_t)count > (len - 4u) / 24u) return DIV_ERR_BOUNDS;
    if (count == 0u) return DIV_OK;
    out->entries = malloc((size_t)count * sizeof *out->entries);
    if (!out->entries) return DIV_ERR_INTERNAL;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *e = buf + 4u + (size_t)i * 24u;
        out->entries[i].id = rd_u32(e);
        out->entries[i].flags = rd_u32(e + 4u);
        out->entries[i].width = rd_u32(e + 8u);
        out->entries[i].height = rd_u32(e + 12u);
        out->entries[i].world_x = rd_u32(e + 16u);
        out->entries[i].world_y = rd_u32(e + 20u);
    }
    out->count = count;
    return DIV_OK;
}

void div_roof_table_free(div_roof_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof *t);
}

div_status_t div_automap_parse_pair(const uint8_t *lzi_buf, size_t lzi_len,
                                    const uint8_t *lzb_hdr, size_t lzb_hdr_len,
                                    div_automap_index_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!lzi_buf || !lzb_hdr || lzb_hdr_len < 16u || lzi_len < 8u || (lzi_len % 4u) != 0u)
        return DIV_ERR_BOUNDS;
    uint32_t count = (uint32_t)(lzi_len / 4u);
    if (count > 131072u) return DIV_ERR_BOUNDS;
    uint32_t w = rd_u32(lzb_hdr), h = rd_u32(lzb_hdr + 4u);
    uint32_t ow = rd_u32(lzb_hdr + 8u), oh = rd_u32(lzb_hdr + 12u);
    if (w == 0u || h == 0u || w > 16384u || h > 16384u) return DIV_ERR_BOUNDS;
    out->strip_offsets = malloc((size_t)count * sizeof *out->strip_offsets);
    if (!out->strip_offsets) return DIV_ERR_INTERNAL;
    for (uint32_t i = 0; i < count; ++i) out->strip_offsets[i] = rd_u32(lzi_buf + (size_t)i * 4u);
    out->width = w; out->height = h; out->orig_width = ow; out->orig_height = oh;
    out->strip_count = count - 1u;
    return DIV_OK;
}

void div_automap_index_free(div_automap_index_t *idx)
{
    if (!idx) return;
    free(idx->strip_offsets);
    memset(idx, 0, sizeof *idx);
}

div_status_t div_retail_gfx_load(div_retail_gfx_t *out, const char *data_dir, bool is_bd, uint32_t map_idx)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!data_dir || !data_dir[0]) return DIV_OK;
    size_t len = 0;
    uint8_t *b = load_file_cap(data_dir, is_bd ? "fonts/fontn1.fnt" : "fonts/fontn1.fnt", 2u * 1024u * 1024u, &len);
    if (b) {
        if (div_ml_font_parse(b, len, &out->font) == DIV_OK) out->has_font = true;
        free(b);
    }
    if (!is_bd) {
        b = load_file_cap(data_dir, "static/imagelists/Collide.8", 4u * 1024u * 1024u, &len);
        if (b) {
            if (div_collide_parse(b, len, &out->collide) == DIV_OK) out->has_collide = true;
            free(b);
        }
        b = load_file_cap(data_dir, "static/imagelists/roofs.dat", 1024u * 1024u, &len);
        if (b) {
            if (div_roof_dat_parse(b, len, &out->roofs) == DIV_OK) out->has_roofs = true;
            free(b);
        }
        b = load_file_cap(data_dir, "static/imagelists/roofs.000", 4u, &len);
        if (b && len == 4u) out->roofs.blob_count = rd_u32(b);
        free(b);
        char lzi_rel[128], lzb_rel[128];
        snprintf(lzi_rel, sizeof lzi_rel, "dat/automap_%u_1024.lzi", map_idx % 5u);
        snprintf(lzb_rel, sizeof lzb_rel, "dat/automap_%u_1024.lzb", map_idx % 5u);
        size_t lzi_len = 0, lzb_len = 0;
        uint8_t *lzi = load_file_cap(data_dir, lzi_rel, 1024u * 1024u, &lzi_len);
        uint8_t *lzb = load_file_cap(data_dir, lzb_rel, 16u, &lzb_len);
        if (lzi && lzb && div_automap_parse_pair(lzi, lzi_len, lzb, lzb_len, &out->automap) == DIV_OK)
            out->has_automap = true;
        free(lzi); free(lzb);
    }
    return DIV_OK;
}

void div_retail_gfx_free(div_retail_gfx_t *gfx)
{
    if (!gfx) return;
    div_ml_font_free(&gfx->font);
    div_collide_free(&gfx->collide);
    div_roof_table_free(&gfx->roofs);
    div_automap_index_free(&gfx->automap);
    memset(gfx, 0, sizeof *gfx);
}
