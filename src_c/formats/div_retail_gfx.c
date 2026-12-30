/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Clean-room retail graphics, font, collision box, roof, and automap strip parsers. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "divinity/formats.h"

#include <ctype.h>
#include <float.h>
#include <math.h>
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

/* Retail DD1 & BD roofs.dat format: u32 count followed by count variable-stride records
 * (48B header + (ea+eb)*4B extra arrays). Replaces the earlier placeholder 24B stub that never matched retail game data. */
div_status_t div_roof_dat_parse(const uint8_t *buf, size_t len, div_roof_table_t *out)
{
    /* Reject the unverified pre-RE 24-byte placeholder. It matched no retail roofs.dat.
       A u32 count precedes records with a 48-byte header and (ea + eb) * 4 bytes of
       extra arrays. Verified bytes consumed/file size for DD1 and BD Acts 1-4 in order
       were 7188/7188, 52/52, 340/340, 1252/1252 and 4/4. */
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!buf || len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = rd_u32(buf);
    if (count > 65536u) return DIV_ERR_BOUNDS;
    if (count == 0u) return len == 4u ? DIV_OK : DIV_ERR_BOUNDS;
    if ((size_t)count > (len - 4u) / 48u) return DIV_ERR_BOUNDS;
    out->entries = calloc((size_t)count, sizeof *out->entries);
    if (!out->entries) return DIV_ERR_INTERNAL;
    size_t pos = 4u;
    for (uint32_t i = 0; i < count; ++i) {
        if (len - pos < 48u) {
            div_roof_table_free(out);
            return DIV_ERR_BOUNDS;
        }
        const uint8_t *e = buf + pos;
        div_roof_entry_t *r = &out->entries[i];
        r->id = rd_u32(e + 0u);
        r->list_id = rd_u32(e + 4u);
        r->flags = r->list_id;
        r->offset_x = rd_u32(e + 8u);
        r->offset_y = rd_u32(e + 12u);
        r->world_x = rd_u32(e + 16u);
        r->world_y = rd_u32(e + 20u);
        r->world_height = rd_u32(e + 24u);
        r->map_id = rd_u32(e + 28u);
        r->width = rd_u32(e + 32u);
        r->height = rd_u32(e + 36u);
        uint32_t ea = rd_u32(e + 40u);
        uint32_t eb = rd_u32(e + 44u);
        if (r->width == 0u || r->height == 0u || r->width > 8192u || r->height > 8192u ||
            r->map_id > 16u || ea > 1024u || eb > 1024u ||
            (size_t)(ea + eb) > (len - pos - 48u) / 4u) {
            div_roof_table_free(out);
            return DIV_ERR_BOUNDS;
        }
        pos += 48u + (size_t)(ea + eb) * 4u;
    }
    if (pos != len) {
        div_roof_table_free(out);
        return DIV_ERR_BOUNDS;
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

static void put_rgb16(uint8_t *dst, uint16_t px, bool is_rgb555)
{
    if (is_rgb555) {
        uint8_t r = (uint8_t)((px >> 10) & 31u);
        uint8_t g = (uint8_t)((px >> 5) & 31u);
        uint8_t b = (uint8_t)(px & 31u);
        dst[0] = (uint8_t)((r << 3) | (r >> 2));
        dst[1] = (uint8_t)((g << 3) | (g >> 2));
        dst[2] = (uint8_t)((b << 3) | (b >> 2));
    } else {
        uint8_t r = (uint8_t)((px >> 11) & 31u);
        uint8_t g = (uint8_t)((px >> 5) & 63u);
        uint8_t b = (uint8_t)(px & 31u);
        dst[0] = (uint8_t)((r << 3) | (r >> 2));
        dst[1] = (uint8_t)((g << 2) | (g >> 4));
        dst[2] = (uint8_t)((b << 3) | (b >> 2));
    }
    dst[3] = 255u;
}

static bool roof_header_valid(uint32_t ntiles, uint32_t rw, uint32_t rh)
{
    return ntiles > 0u && ntiles <= 4096u && rw > 0u && rh > 0u && rw <= 4096u && rh <= 4096u &&
           (size_t)rw <= (DIV_ROOF_CACHE_MAX_BYTES / 4u) / rh;
}

static bool read_roof_tile_header(const uint8_t *rec, size_t remaining, div_roof_tile_desc_t *td)
{
    if (remaining < 20u) return false;
    td->tx = rd_u32(rec);
    td->ty = rd_u32(rec + 4u);
    td->tlen = rd_u32(rec + 8u);
    td->tab_end = rd_u32(rec + 12u);
    td->tw = rd_u16(rec + 16u);
    td->th = rd_u16(rec + 18u);
    return td->tlen >= 12u && td->tlen <= 524288u && td->tlen <= remaining - 8u &&
           td->tab_end >= 12u && td->tab_end <= td->tlen &&
           td->tw > 0u && td->tw <= 256u && td->th > 0u && td->th <= 256u;
}

static bool validate_roof_tile_spans(const uint8_t *raw, div_roof_tile_desc_t *td,
                                     uint32_t bound_w, uint32_t bound_h, bool *out_hits);

div_status_t div_roof_decode_entry_rgba(const uint8_t *buf, size_t sz, bool is_bd,
                                        uint32_t *out_w, uint32_t *out_h, uint8_t **out_rgba)
{
    if (out_w) *out_w = 0u;
    if (out_h) *out_h = 0u;
    if (out_rgba) *out_rgba = NULL;
    if (!buf || sz < 28u || !out_w || !out_h || !out_rgba) return DIV_ERR_INVALID;
    uint32_t ntiles = rd_u32(buf + 8u);
    uint32_t rw = rd_u32(buf + 20u);
    uint32_t rh = rd_u32(buf + 24u);
    if (!roof_header_valid(ntiles, rw, rh) || ntiles > (sz - 28u) / 20u) return DIV_ERR_BOUNDS;
    uint8_t *rgba = calloc((size_t)rw * rh, 4u);
    if (!rgba) return DIV_ERR_INTERNAL;
    size_t pos = 28u;
    bool any_in_bounds = false;
    for (uint32_t t = 0u; t < ntiles; ++t) {
        div_roof_tile_desc_t td = {0};
        if (!read_roof_tile_header(buf + pos, sz - pos, &td)) goto malformed;
        const uint8_t *blk = buf + pos + 8u;
        bool hits;
        if (!validate_roof_tile_spans(blk, &td, rw, rh, &hits)) goto malformed;
        if (hits) any_in_bounds = true;
        size_t rp = 12u;
        size_t pbase = td.tab_end;
        for (uint32_t y = 0u; y < td.th; ++y) {
            uint16_t sc = rd_u16(blk + rp);
            uint32_t ppos = rd_u32(blk + rp + 2u);
            rp += 6u;
            for (uint16_t sp = 0u; sp < sc; ++sp, rp += 4u) {
                uint16_t sx = rd_u16(blk + rp);
                uint16_t sn = rd_u16(blk + rp + 2u);
                for (uint16_t k = 0u; k < sn; ++k) {
                    uint64_t dx = (uint64_t)td.tx + sx + k;
                    uint64_t dy = (uint64_t)td.ty + y;
                    if (dx < rw && dy < rh)
                        put_rgb16(rgba + ((size_t)dy * rw + (size_t)dx) * 4u, rd_u16(blk + pbase + ppos), is_bd);
                    ppos += 2u;
                }
            }
            rp += 2u;
        }
        pos += 8u + (size_t)td.tlen;
    }
    if (!any_in_bounds) goto malformed;
    *out_w = rw;
    *out_h = rh;
    *out_rgba = rgba;
    return DIV_OK;

malformed:
    free(rgba);
    return DIV_ERR_BOUNDS;
}

div_status_t div_roof_stream_open(div_roof_stream_t *st, const char *path, bool is_bd)
{
    if (!st) return DIV_ERR_INVALID;
    memset(st, 0, sizeof *st);
    if (!path || !path[0]) return DIV_ERR_INVALID;
    FILE *f = fopen(path, "rb");
    if (!f) return DIV_ERR_INTERNAL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return DIV_ERR_INTERNAL; }
    long flen = ftell(f);
    if (flen < 4 || flen > INT32_MAX || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return DIV_ERR_BOUNDS; }
    uint8_t h4[4];
    if (fread(h4, 1, 4, f) != 4) { fclose(f); return DIV_ERR_INTERNAL; }
    uint32_t count = rd_u32(h4);
    if (count == 0u || count > 4096u || (size_t)count > ((size_t)flen - 4u) / 12u) {
        fclose(f);
        return DIV_ERR_BOUNDS;
    }
    div_roof_blob_dir_t *dir = calloc(count, sizeof *dir);
    if (!dir) { fclose(f); return DIV_ERR_INTERNAL; }
    for (uint32_t i = 0u; i < count; ++i) {
        uint8_t rec[12];
        if (fread(rec, 1, 12, f) != 12) { free(dir); fclose(f); return DIV_ERR_INTERNAL; }
        dir[i].offset = rd_u32(rec);
        dir[i].id = rd_u32(rec + 4u);
        dir[i].flags = rd_u32(rec + 8u);
        uint32_t data_start = 4u + count * 12u;
        if (dir[i].offset < data_start || dir[i].offset >= (uint32_t)flen) {
            free(dir);
            fclose(f);
            return DIV_ERR_BOUNDS;
        }
        for (uint32_t j = 0u; j < i; ++j) {
            if (dir[j].offset == dir[i].offset || dir[j].id == dir[i].id) {
                free(dir);
                fclose(f);
                return DIV_ERR_BOUNDS;
            }
        }
    }
    st->tile_cache = calloc(DIV_ROOF_TILE_CACHE_SLOTS, sizeof *st->tile_cache);
    if (!st->tile_cache) { free(dir); fclose(f); return DIV_ERR_INTERNAL; }
    st->is_bd = is_bd;
    st->count = count;
    st->file_size = (uint32_t)flen;
    st->fp = f;
    st->dir = dir;
    return DIV_OK;
}

static void discard_roof_tile(div_roof_stream_t *st, div_roof_tile_slot_t *slot)
{
    st->tile_cache_bytes -= slot->tlen;
    free(slot->raw);
    *slot = (div_roof_tile_slot_t){0};
}

static bool evict_roof_index(div_roof_stream_t *st, uint32_t dir_idx)
{
    div_roof_blob_dir_t *oldest = NULL;
    for (uint32_t i = 0u; i < st->count; ++i) {
        div_roof_blob_dir_t *entry = &st->dir[i];
        if (i == dir_idx || !entry->indexed || !entry->tiles) continue;
        if (!oldest || entry->index_last_used < oldest->index_last_used) oldest = entry;
    }
    if (!oldest) return false;
    for (uint32_t i = 0u; i < DIV_ROOF_TILE_CACHE_SLOTS; ++i) {
        div_roof_tile_slot_t *slot = &st->tile_cache[i];
        if (slot->used && slot->roof_id == oldest->id) discard_roof_tile(st, slot);
    }
    st->index_cache_bytes -= (size_t)oldest->tile_count * sizeof *oldest->tiles;
    free(oldest->tiles);
    oldest->tiles = NULL;
    oldest->tile_count = 0u;
    oldest->indexed = false;
    return true;
}

static bool validate_roof_tile_spans(const uint8_t *raw, div_roof_tile_desc_t *td,
                                     uint32_t bound_w, uint32_t bound_h, bool *out_hits)
{
    *out_hits = false;
    td->min_x = td->tw;
    td->min_y = td->th;
    td->max_x = td->max_y = 0u;
    size_t rp = 12u;
    size_t pbase = td->tab_end;
    size_t pixel_bytes = td->tlen - pbase;
    for (uint32_t y = 0u; y < td->th; ++y) {
        if (rp > pbase || pbase - rp < 8u) return false;
        uint16_t sc = rd_u16(raw + rp);
        size_t ppos = rd_u32(raw + rp + 2u);
        rp += 6u;
        if (sc > td->tw || sc > (pbase - rp - 2u) / 4u || (sc > 0u && ppos > pixel_bytes)) return false;
        uint32_t prev_end = 0u;
        for (uint16_t sp = 0u; sp < sc; ++sp, rp += 4u) {
            uint32_t sx = rd_u16(raw + rp);
            uint32_t sn = rd_u16(raw + rp + 2u);
            if (sx < prev_end || sx > td->tw || sn > td->tw - sx) return false;
            if (sn > (pixel_bytes - ppos) / 2u) return false;
            prev_end = sx + sn;
            if (sn == 0u) continue;
            if ((uint64_t)td->tx + sx < bound_w && (uint64_t)td->ty + y < bound_h)
                *out_hits = true;
            if (sx < td->min_x) td->min_x = (uint16_t)sx;
            if (prev_end > td->max_x) td->max_x = (uint16_t)prev_end;
            if (y < td->min_y) td->min_y = (uint16_t)y;
            td->max_y = (uint16_t)(y + 1u);
            ppos += sn * 2u;
        }
        rp += 2u;
    }
    return true;
}

static div_status_t index_roof_tiles(div_roof_stream_t *st, uint32_t dir_idx)
{
    div_roof_blob_dir_t *dir = &st->dir[dir_idx];
    div_roof_tile_desc_t *tiles = NULL;
    uint8_t *vbuf = NULL;
    size_t vcap = 0u;
    uint32_t off = dir->offset;
    uint32_t end = st->file_size;
    for (uint32_t i = 0u; i < st->count; ++i) {
        if (st->dir[i].offset > off && st->dir[i].offset < end) end = st->dir[i].offset;
    }
    if (end <= off || end - off < 28u) goto malformed;
    size_t sz = end - off;
    FILE *f = st->fp;
    uint8_t hdr[28];
    if (fseek(f, (long)off, SEEK_SET) != 0 || fread(hdr, 1, sizeof hdr, f) != sizeof hdr)
        return DIV_ERR_INTERNAL;
    uint32_t ntiles = rd_u32(hdr + 8u);
    uint32_t rw = rd_u32(hdr + 20u);
    uint32_t rh = rd_u32(hdr + 24u);
    if (ntiles == 0u || ntiles > 4096u || !rw || !rh || rw > 8192u || rh > 8192u) goto malformed;

    /* Unique offsets give each tile index a disjoint blob with at least 20 bytes per tile. */
    if (ntiles > (sz - sizeof hdr) / 20u) goto malformed;
    size_t need = (size_t)ntiles * sizeof *tiles;
    if (need > DIV_ROOF_INDEX_CACHE_BYTES) goto malformed;
    while (st->index_cache_bytes > DIV_ROOF_INDEX_CACHE_BYTES - need) {
        if (!evict_roof_index(st, dir_idx)) return DIV_ERR_INTERNAL;
    }
    tiles = calloc(ntiles, sizeof *tiles);
    if (!tiles) return DIV_ERR_INTERNAL;
    bool any_in_bounds = false;
    size_t pos = sizeof hdr;
    for (uint32_t t = 0u; t < ntiles; ++t) {
        uint8_t rec[20];
        if (sz - pos < sizeof rec) goto malformed;
        if (fread(rec, 1, sizeof rec, f) != sizeof rec) goto internal_error;
        div_roof_tile_desc_t *td = &tiles[t];
        if (!read_roof_tile_header(rec, sz - pos, td)) goto malformed;
        td->file_off = off + (uint32_t)(pos + 8u);
        if (td->tlen > vcap) {
            uint8_t *grown = realloc(vbuf, td->tlen);
            if (!grown) goto internal_error;
            vbuf = grown;
            vcap = td->tlen;
        }
        memcpy(vbuf, rec + 8u, 12u);
        size_t rem = td->tlen - 12u;
        if (fread(vbuf + 12u, 1, rem, f) != rem) goto internal_error;
        bool hits;
        if (!validate_roof_tile_spans(vbuf, td, rw, rh, &hits)) goto malformed;
        td->validated = true;
        if (hits) any_in_bounds = true;
        pos += 8u + (size_t)td->tlen;
    }
    if (!any_in_bounds) goto malformed;
    dir->width = rw;
    dir->height = rh;
    dir->tile_count = ntiles;
    dir->tiles = tiles;
    dir->indexed = true;
    st->index_cache_bytes += need;
    free(vbuf);
    return DIV_OK;

internal_error:
    free(vbuf);
    free(tiles);
    return DIV_ERR_INTERNAL;

malformed:
    free(vbuf);
    free(tiles);
    dir->failed = true;
    return DIV_ERR_BOUNDS;
}

static const uint8_t *load_roof_tile_raw(div_roof_stream_t *st, uint32_t roof_id,
                                         uint32_t tile_idx, const div_roof_tile_desc_t *td,
                                         uint64_t blit_start, uint8_t **out_temp)
{
    *out_temp = NULL;
    ++st->clock;
    div_roof_tile_slot_t *victim = NULL;
    for (uint32_t i = 0u; i < DIV_ROOF_TILE_CACHE_SLOTS; ++i) {
        div_roof_tile_slot_t *slot = &st->tile_cache[i];
        if (!slot->used) {
            if (!victim) victim = slot;
        } else if (slot->roof_id == roof_id && slot->tile_idx == tile_idx) {
            slot->last_used = st->clock;
            return slot->raw;
        }
    }

    uint8_t *raw = malloc(td->tlen);
    if (!raw) return NULL;
    FILE *f = st->fp;
    if (fseek(f, (long)td->file_off, SEEK_SET) != 0 || fread(raw, 1, td->tlen, f) != td->tlen) {
        free(raw);
        return NULL;
    }
    while (!victim || st->tile_cache_bytes + td->tlen > DIV_ROOF_TILE_CACHE_BYTES) {
        div_roof_tile_slot_t *oldest = NULL;
        for (uint32_t i = 0u; i < DIV_ROOF_TILE_CACHE_SLOTS; ++i) {
            div_roof_tile_slot_t *slot = &st->tile_cache[i];
            if (!slot->used || slot->last_used >= blit_start) continue;
            if (!oldest || slot->last_used < oldest->last_used) oldest = slot;
        }
        if (!oldest) {
            *out_temp = raw;
            return raw;
        }
        discard_roof_tile(st, oldest);
        victim = oldest;
    }
    *victim = (div_roof_tile_slot_t){
        .roof_id = roof_id, .tile_idx = tile_idx, .tlen = td->tlen,
        .last_used = st->clock, .raw = raw, .used = true
    };
    st->tile_cache_bytes += td->tlen;
    return raw;
}

#define ROOF_SHROUD_SIZE (1u + 513u * 1025u)

static uint8_t roof_shroud_vis(const uint8_t *shroud, size_t shroud_len, int64_t wx, int64_t wy)
{
    if (!shroud || shroud_len < ROOF_SHROUD_SIZE || shroud[0] != 1u) return 255u;
    if (wx < 0 || wx >= 512 * 64 || wy < 0 || wy >= 1024 * 64) return 0u;
    int64_t tx = wx / 64, ty = wy / 64;
    unsigned fx = (unsigned)(wx - tx * 64), fy = (unsigned)(wy - ty * 64);
    const uint8_t *p = shroud + 1u + (size_t)ty * 513u + (size_t)tx;
    unsigned b00 = (15u - (p[0] & 15u)) * 255u / 15u;
    unsigned b10 = (15u - (p[1] & 15u)) * 255u / 15u;
    unsigned b01 = (15u - (p[513] & 15u)) * 255u / 15u;
    unsigned b11 = (15u - (p[514] & 15u)) * 255u / 15u;
    return (uint8_t)((b00 * (64u - fx) * (64u - fy) + b10 * fx * (64u - fy) +
                      b01 * (64u - fx) * fy + b11 * fx * fy) / 4096u);
}

static div_status_t blit_tile_spans(div_roof_stream_t *st, div_roof_blob_dir_t *dir,
                                    uint8_t *fb, uint32_t fb_w, uint32_t fb_h, size_t stride,
                                    int64_t rx0, int64_t ry0, int64_t cam_x, int64_t cam_y,
                                    unsigned alpha, const uint8_t *shroud, size_t shroud_len)
{
    bool has_shroud = shroud && shroud_len >= ROOF_SHROUD_SIZE && shroud[0] == 1u;
    uint8_t *temp = NULL;
    uint8_t *written = NULL;
    if (alpha < 254u) {
        written = calloc(((size_t)fb_w * fb_h + 7u) / 8u, sizeof *written);
        if (!written) return DIV_ERR_INTERNAL;
    }
    /* The first masked write must match the last opaque write. */
    for (uint32_t ti = dir->tile_count; ti-- > 0u; ) {
        uint32_t t = written ? ti : dir->tile_count - 1u - ti;
        div_roof_tile_desc_t *td = &dir->tiles[t];
        if (td->tx >= dir->width || td->ty >= dir->height) continue;
        int64_t tx = rx0 + td->tx;
        int64_t ty = ry0 + td->ty;
        int64_t sx0 = tx > cam_x ? tx : cam_x;
        int64_t sy0 = ty > cam_y ? ty : cam_y;
        int64_t sx1 = td->tw > dir->width - td->tx ? rx0 + dir->width : tx + td->tw;
        int64_t sy1 = td->th > dir->height - td->ty ? ry0 + dir->height : ty + td->th;
        if (sx1 > cam_x + fb_w) sx1 = cam_x + fb_w;
        if (sy1 > cam_y + fb_h) sy1 = cam_y + fb_h;
        if (sx0 >= sx1 || sy0 >= sy1) continue;

        const uint8_t *raw = load_roof_tile_raw(st, dir->id, t, td, dir->index_last_used, &temp);
        if (!raw) {
            free(written);
            return DIV_ERR_INTERNAL;
        }
        size_t rp = 12u;
        size_t pbase = td->tab_end;
        size_t pixel_bytes = td->tlen - pbase;
        for (uint32_t y = 0u; y < td->th; ++y) {
            if (rp > pbase || pbase - rp < 8u) goto malformed;
            uint16_t sc = rd_u16(raw + rp);
            size_t ppos = rd_u32(raw + rp + 2u);
            rp += 6u;
            if (pbase - rp < 2u || sc > td->tw || sc > (pbase - rp - 2u) / 4u) goto malformed;
            uint32_t prev_end = 0u;
            for (uint16_t sp = 0u; sp < sc; ++sp, rp += 4u) {
                uint32_t sx = rd_u16(raw + rp);
                uint32_t sn = rd_u16(raw + rp + 2u);
                if (sx < prev_end || sx > td->tw || sn > td->tw - sx) goto malformed;
                prev_end = sx + sn;
                if (sn == 0u) continue;
                if (ppos > pixel_bytes || sn > (pixel_bytes - ppos) / 2u) goto malformed;
                const uint8_t *pixels = raw + pbase + ppos;
                ppos += sn * 2u;
                if (y < sy0 - ty || y >= sy1 - ty) continue;
                int64_t dy = ty + y;
                for (uint32_t x = sx; x < prev_end; ++x) {
                    if (x < sx0 - tx || x >= sx1 - tx) continue;
                    int64_t dx = tx + x;
                    if (written) {
                        size_t bit = (size_t)(dy - cam_y) * fb_w + (size_t)(dx - cam_x);
                        uint8_t mask = (uint8_t)(1u << (bit % 8u));
                        if (written[bit / 8u] & mask) continue;
                        written[bit / 8u] |= mask;
                    }
                    unsigned vis = has_shroud ? roof_shroud_vis(shroud, shroud_len, dx, dy) : 255u;
                    if (vis == 0u) continue;
                    uint8_t px[4];
                    put_rgb16(px, rd_u16(pixels + (x - sx) * 2u), st->is_bd);
                    if (vis < 255u) {
                        for (size_t k = 0u; k < 3u; ++k)
                            px[k] = (uint8_t)(px[k] * vis / 255u);
                    }
                    uint8_t *dst = fb + (size_t)(dy - cam_y) * stride + (size_t)(dx - cam_x) * 4u;
                    if (alpha >= 254u) {
                        memcpy(dst, px, sizeof px);
                    } else {
                        for (size_t k = 0u; k < 3u; ++k)
                            dst[k] = (uint8_t)((px[k] * alpha + dst[k] * (255u - alpha) + 127u) / 255u);
                        dst[3] = 255u;
                    }
                }
            }
            rp += 2u;
        }
        free(temp);
    }
    free(written);
    return DIV_OK;

malformed:
    free(temp);
    free(written);
    dir->failed = true;
    return DIV_ERR_BOUNDS;
}

bool div_roof_stream_get_dims(const div_roof_stream_t *st, uint32_t roof_id, uint32_t *out_w, uint32_t *out_h)
{
    if (!st || !st->dir || !out_w || !out_h) return false;
    for (uint32_t i = 0u; i < st->count; ++i) {
        const div_roof_blob_dir_t *dir = &st->dir[i];
        if (dir->id != roof_id) continue;
        if (dir->failed || !dir->width || !dir->height) return false;
        *out_w = dir->width;
        *out_h = dir->height;
        return true;
    }
    return false;
}

static div_status_t roof_tile_hits_placement(div_roof_stream_t *st, div_roof_blob_dir_t *dir,
                                             uint32_t t, uint32_t roof_w, uint32_t roof_h, bool *hits)
{
    div_roof_tile_desc_t *td = &dir->tiles[t];
    *hits = false;
    if (td->max_x <= td->min_x || td->max_y <= td->min_y ||
        (uint64_t)td->tx + td->min_x >= roof_w || (uint64_t)td->ty + td->min_y >= roof_h)
        return DIV_OK;
    if ((uint64_t)td->tx + td->max_x <= roof_w && (uint64_t)td->ty + td->max_y <= roof_h) {
        *hits = true;
        return DIV_OK;
    }

    /* A sparse tile can reach its minimum x and y on different rows. */
    uint8_t *temp = NULL;
    const uint8_t *raw = load_roof_tile_raw(st, dir->id, t, td, dir->index_last_used, &temp);
    if (!raw) return DIV_ERR_INTERNAL;
    bool valid = validate_roof_tile_spans(raw, td, roof_w, roof_h, hits);
    free(temp);
    if (!valid) {
        dir->failed = true;
        return DIV_ERR_BOUNDS;
    }
    return DIV_OK;
}

div_status_t div_roof_stream_blit(div_roof_stream_t *st, uint32_t roof_id, uint8_t *fb,
                                  uint32_t fb_w, uint32_t fb_h, size_t stride,
                                  int64_t rx0, int64_t ry0, int64_t cam_x, int64_t cam_y, unsigned alpha,
                                  uint32_t max_w, uint32_t max_h)
{
    return div_roof_stream_blit_shrouded(st, roof_id, fb, fb_w, fb_h, stride,
                                        rx0, ry0, cam_x, cam_y, alpha, max_w, max_h, NULL, 0u);
}

div_status_t div_roof_stream_blit_shrouded(div_roof_stream_t *st, uint32_t roof_id, uint8_t *fb,
                                          uint32_t fb_w, uint32_t fb_h, size_t stride,
                                          int64_t rx0, int64_t ry0, int64_t cam_x, int64_t cam_y,
                                          unsigned alpha, uint32_t max_w, uint32_t max_h,
                                          const uint8_t *shroud, size_t shroud_len)
{
    if (!st || !st->dir || !st->tile_cache || !st->fp || !fb || !fb_w || !fb_h ||
        (uint64_t)fb_w * 4u > SIZE_MAX || stride < (size_t)fb_w * 4u ||
        (fb_h > 1u && stride > (SIZE_MAX - (size_t)fb_w * 4u) / (fb_h - 1u)))
        return DIV_ERR_INVALID;

    uint32_t dir_idx = 0u;
    while (dir_idx < st->count && st->dir[dir_idx].id != roof_id) ++dir_idx;
    if (dir_idx == st->count || st->dir[dir_idx].failed) return DIV_ERR_BOUNDS;
    div_roof_blob_dir_t *dir = &st->dir[dir_idx];
    if (!dir->indexed) {
        div_status_t status = index_roof_tiles(st, dir_idx);
        if (status != DIV_OK) return status;
    }
    /* This timestamp also protects tiles touched during the current blit from eviction. */
    dir->index_last_used = ++st->clock;
    if (dir->tile_count == 0u) return DIV_ERR_BOUNDS;
    uint32_t roof_w = max_w && max_w < dir->width ? max_w : dir->width;
    uint32_t roof_h = max_h && max_h < dir->height ? max_h : dir->height;
    /* Indexing already checked the full blob. A smaller placement can miss every span. */
    if (roof_w < dir->width || roof_h < dir->height) {
        bool hits = false;
        for (uint32_t t = 0u; t < dir->tile_count && !hits; ++t) {
            div_status_t status = roof_tile_hits_placement(st, dir, t, roof_w, roof_h, &hits);
            if (status != DIV_OK) return status;
        }
        if (!hits) return DIV_ERR_BOUNDS;
    }
    if (alpha == 0u) return DIV_OK;
    if (rx0 > INT64_MAX - dir->width || ry0 > INT64_MAX - dir->height ||
        cam_x > INT64_MAX - fb_w || cam_y > INT64_MAX - fb_h) return DIV_ERR_BOUNDS;

    /* Limit both passes to the placement without changing the shared blob dimensions. */
    int64_t left = rx0 > cam_x ? rx0 : cam_x;
    int64_t top = ry0 > cam_y ? ry0 : cam_y;
    int64_t right = rx0 + roof_w;
    int64_t bottom = ry0 + roof_h;
    if (right > cam_x + fb_w) right = cam_x + fb_w;
    if (bottom > cam_y + fb_h) bottom = cam_y + fb_h;
    if (left >= right || top >= bottom) return DIV_OK;
    uint32_t width = (uint32_t)(right - left);
    uint32_t height = (uint32_t)(bottom - top);
    uint8_t *dst = fb + (size_t)(top - cam_y) * stride + (size_t)(left - cam_x) * 4u;

    /* The clipped rectangle lies entirely within the roof. Cache hits cannot evict tiles. */
    bool any_missing = false;
    for (uint32_t t = 0u; t < dir->tile_count; ++t) {
        const div_roof_tile_desc_t *td = &dir->tiles[t];
        if (td->tx >= right - rx0 || td->ty >= bottom - ry0 ||
            (int64_t)td->tx + td->tw <= left - rx0 ||
            (int64_t)td->ty + td->th <= top - ry0) continue;
        if (!td->validated) {
            any_missing = true;
            break;
        }
        bool resident = false;
        for (uint32_t i = 0u; i < DIV_ROOF_TILE_CACHE_SLOTS; ++i) {
            const div_roof_tile_slot_t *slot = &st->tile_cache[i];
            if (slot->used && slot->roof_id == dir->id && slot->tile_idx == t) {
                resident = true;
                break;
            }
        }
        if (!resident) {
            any_missing = true;
            break;
        }
    }
    if (!any_missing)
        return blit_tile_spans(st, dir, dst, width, height, stride,
                               rx0, ry0, left, top, alpha, shroud, shroud_len);

    /* A load or validation failure must leave the entire destination untouched. */
    size_t row_bytes = (size_t)width * 4u;
    uint8_t *scratch = malloc(row_bytes * height);
    if (!scratch) return DIV_ERR_INTERNAL;
    for (uint32_t y = 0u; y < height; ++y)
        memcpy(scratch + y * row_bytes, dst + y * stride, row_bytes);
    div_status_t bs = blit_tile_spans(st, dir, scratch, width, height, row_bytes,
                                     rx0, ry0, left, top, alpha, shroud, shroud_len);
    if (bs != DIV_OK) {
        free(scratch);
        return bs;
    }
    for (uint32_t y = 0u; y < height; ++y)
        memcpy(dst + y * stride, scratch + y * row_bytes, row_bytes);
    free(scratch);
    return DIV_OK;
}

void div_roof_stream_close(div_roof_stream_t *st)
{
    if (!st) return;
    for (uint32_t i = 0u; i < st->count; ++i) free(st->dir[i].tiles);
    free(st->dir);
    if (st->tile_cache) {
        for (uint32_t i = 0u; i < DIV_ROOF_TILE_CACHE_SLOTS; ++i) free(st->tile_cache[i].raw);
        free(st->tile_cache);
    }
    if (st->fp) fclose((FILE *)st->fp);
    memset(st, 0, sizeof *st);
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
    out->offset_count = count;
    return DIV_OK;
}

div_status_t div_automap_decode_rgb565(const div_automap_index_t *idx,
                                       const uint8_t *lzb_buf, size_t lzb_len,
                                       div_automap_img_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!idx || !idx->strip_offsets || !lzb_buf || idx->width == 0u || idx->height == 0u ||
        (idx->width % 64u) != 0u || (idx->height % 64u) != 0u) return DIV_ERR_INVALID;
    uint32_t cols = idx->width / 64u;
    uint32_t rows = idx->height / 64u;
    if (cols == 0u || rows == 0u || cols > 256u || rows > 256u || cols > 4096u / rows)
        return DIV_ERR_BOUNDS;
    uint32_t expected = cols * rows;
    if (expected > idx->strip_count || expected >= idx->offset_count) return DIV_ERR_BOUNDS;
    uint16_t *rgb = calloc((size_t)idx->width * idx->height, sizeof *rgb);
    if (!rgb) return DIV_ERR_INTERNAL;
    uint8_t tile[64u * 64u * 2u];
    uint32_t decoded = 0u;
    for (uint32_t s = 0u; s < expected; ++s) {
        uint32_t o0 = idx->strip_offsets[s];
        uint32_t o1 = idx->strip_offsets[s + 1u];
        if (o0 < 16u || o1 < o0 || o1 > lzb_len) { free(rgb); return DIV_ERR_BOUNDS; }
        size_t written = 0u;
        if (o1 == o0) continue;
        if (div_lzo1x_decompress(lzb_buf + o0, o1 - o0, tile, sizeof tile, &written) != DIV_OK ||
            written != sizeof tile) {
            free(rgb);
            return DIV_ERR_INVALID;
        }
        ++decoded;
        uint32_t tx = (s % cols) * 64u;
        uint32_t ty = (s / cols) * 64u;
        for (uint32_t y = 0u; y < 64u; ++y) {
            uint16_t *dst = rgb + (size_t)(ty + y) * idx->width + tx;
            const uint8_t *src = tile + (size_t)y * 128u;
            for (uint32_t x = 0u; x < 64u; ++x) dst[x] = rd_u16(src + x * 2u);
        }
    }
    if (decoded == 0u) { free(rgb); return DIV_ERR_INVALID; }
    out->width = idx->width;
    out->height = idx->height;
    out->rgb565 = rgb;
    return DIV_OK;
}

void div_automap_img_free(div_automap_img_t *img)
{
    if (!img) return;
    free(img->rgb565);
    memset(img, 0, sizeof *img);
}

void div_automap_index_free(div_automap_index_t *idx)
{
    if (!idx) return;
    free(idx->strip_offsets);
    memset(idx, 0, sizeof *idx);
}

div_status_t div_usernotes_parse(const uint8_t *buf, size_t len, div_usernote_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!buf || len < 8u) return DIV_ERR_BOUNDS;
    uint32_t cap = 64u, found = 0u;
    div_usernote_entry_t *entries = calloc(cap, sizeof *entries);
    if (!entries) return DIV_ERR_INTERNAL;
    /* Retail usernotes.bin chunks may end with an empty {count, body_size} sentinel. */
    size_t p = 0u;
    while (p < len) {
        if (len - p < 8u) { free(entries); return DIV_ERR_BOUNDS; }
        if (len - p == 8u && rd_u32(buf + p) == 0u && rd_u32(buf + p + 4u) == 0u) {
            p += 8u;
            break;
        }
        uint32_t cnt = rd_u32(buf + p);
        uint32_t bsz = rd_u32(buf + p + 4u);
        if (cnt > 4096u || bsz > len - p - 8u) {
            free(entries);
            return DIV_ERR_BOUNDS;
        }
        size_t q = p + 8u;
        size_t end = q + (size_t)bsz;
        for (uint32_t i = 0u; i < cnt; ++i) {
            if (end - q < 24u) { free(entries); return DIV_ERR_BOUNDS; }
            uint16_t x = rd_u16(buf + q);
            uint16_t y = rd_u16(buf + q + 2u);
            uint32_t flags = rd_u32(buf + q + 4u);
            uint32_t slen = rd_u32(buf + q + 20u);
            if (slen == 0u || slen > sizeof entries[0].text ||
                end - q - 24u < (size_t)slen + 4u || buf[q + 24u + slen - 1u] != 0u) {
                free(entries);
                return DIV_ERR_BOUNDS;
            }
            if (found >= 4096u) { free(entries); return DIV_ERR_BOUNDS; }
            if (found == cap) {
                uint32_t nc = cap * 2u;
                div_usernote_entry_t *grown = realloc(entries, (size_t)nc * sizeof *grown);
                if (!grown) { free(entries); return DIV_ERR_INTERNAL; }
                entries = grown;
                cap = nc;
            }
            div_usernote_entry_t *e = &entries[found++];
            e->x = (int32_t)x;
            e->y = (int32_t)y;
            e->flags = flags;
            memcpy(e->text, buf + q + 24u, slen);
            q += 24u + (size_t)slen + 4u;
        }
        if (q != end) { free(entries); return DIV_ERR_BOUNDS; }
        p = end;
    }
    if (found == 0u) { free(entries); return DIV_OK; }
    out->entries = entries;
    out->count = found;
    return DIV_OK;
}

void div_usernotes_free(div_usernote_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof *t);
}

static bool parse_bounded_float(const char **pp, float *out)
{
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') ++p;
    bool negative = *p == '-';
    if (*p == '+' || *p == '-') ++p;

    double value = 0.0;
    int scale = 0;
    bool fraction = false, have_digit = false;
    for (;;) {
        if (*p == '.' && !fraction) {
            fraction = true;
            ++p;
            continue;
        }
        if (*p < '0' || *p > '9') break;
        have_digit = true;
        /* Keep 15 significant digits and account for omitted digits in the scale. */
        if (value < 1e14) value = value * 10.0 + (*p - '0');
        else ++scale;
        if (fraction) --scale;
        ++p;
    }
    if (!have_digit) return false;
    if (*p == 'e' || *p == 'E') {
        ++p;
        bool subtract = *p == '-';
        if (*p == '+' || *p == '-') ++p;
        if (*p < '0' || *p > '9') return false;
        int exponent = 0;
        do {
            /* The input line is at most 4095 bytes, so larger exponents dominate. */
            if (exponent < 10000) exponent = exponent * 10 + (*p - '0');
            ++p;
        } while (*p >= '0' && *p <= '9');
        scale += subtract ? -exponent : exponent;
    }
    if (*p != '\0' && *p != ' ' && *p != '\t') return false;
    if (value != 0.0 && scale != 0) value *= pow(10.0, scale);
    if (!isfinite(value) || value > FLT_MAX) return false;
    *pp = p;
    *out = (float)(negative ? -value : value);
    return true;
}

static float clamp_light_color(float v)
{
    if (v < 0.0f) return 0.0f;
    return v > 16.0f ? 16.0f : v;
}

static bool match_kw(const char *s, const char *kw)
{
    size_t n = strlen(kw);
    return strncmp(s, kw, n) == 0 && (s[n] == '\0' || s[n] == ' ' || s[n] == '\t');
}

div_status_t div_light_lib_parse(const char *text, size_t len, div_light_lib_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!text || len == 0u) return DIV_ERR_INVALID;
    uint32_t cap = 64u, count = 0u;
    div_light_def_t *defs = calloc(cap, sizeof *defs);
    if (!defs) return DIV_ERR_INTERNAL;
    div_light_def_t cur = {0};
    bool in_block = false;
    size_t pos = 0u;
    while (pos < len) {
        size_t e = pos;
        while (e < len && text[e] != '\n' && text[e] != '\r') ++e;
        char line[4096];
        size_t n = e - pos;
        if (n >= sizeof line) { free(defs); return DIV_ERR_BOUNDS; }
        memcpy(line, text + pos, n);
        line[n] = '\0';
        pos = e;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r')) ++pos;
        char *s = line;
        while (*s == ' ' || *s == '\t') ++s;
        if (match_kw(s, "BEGIN")) {
            if (in_block) { free(defs); return DIV_ERR_INVALID; }
            memset(&cur, 0, sizeof cur);
            cur.r = cur.g = cur.b = 1.0f;
            cur.radius = 160.0f;
            in_block = true;
        } else if (in_block && match_kw(s, "NAME")) {
            const char *q1 = strchr(s, '"');
            const char *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
            if (q1 && q2 && q2 > q1 + 1) {
                size_t l = (size_t)(q2 - (q1 + 1));
                if (l >= sizeof cur.name) l = sizeof cur.name - 1u;
                memcpy(cur.name, q1 + 1, l);
                cur.name[l] = '\0';
            }
        } else if (in_block && match_kw(s, "COLOR")) {
            const char *p = s + 5;
            float r, g, b;
            if (parse_bounded_float(&p, &r) && parse_bounded_float(&p, &g) &&
                parse_bounded_float(&p, &b)) {
                cur.r = clamp_light_color(r);
                cur.g = clamp_light_color(g);
                cur.b = clamp_light_color(b);
            }
        } else if (in_block && match_kw(s, "RADIUS")) {
            const char *p = s + 6;
            float rad;
            if (parse_bounded_float(&p, &rad) && rad > 0.0f)
                cur.radius = rad > 16384.0f ? 16384.0f : rad;
        } else if (in_block && match_kw(s, "POWER")) {
            cur.has_power = true;
        } else if (in_block && match_kw(s, "END")) {
            if (count == cap) {
                if (cap > 32768u) { free(defs); return DIV_ERR_BOUNDS; }
                uint32_t nc = cap * 2u;
                div_light_def_t *p = realloc(defs, (size_t)nc * sizeof *p);
                if (!p) { free(defs); return DIV_ERR_INTERNAL; }
                defs = p; cap = nc;
            }
            defs[count++] = cur;
            in_block = false;
        }
    }
    if (in_block) { free(defs); return DIV_ERR_BOUNDS; }
    if (count == 0u) { free(defs); return DIV_OK; }
    out->defs = defs;
    out->count = count;
    return DIV_OK;
}

void div_light_lib_free(div_light_lib_t *lib)
{
    if (!lib) return;
    free(lib->defs);
    memset(lib, 0, sizeof *lib);
}

div_status_t div_heightmap_parse(const uint8_t *buf, size_t len, div_height_map_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    const size_t w = 512u, h = 1024u, cells = w * h;
    size_t stride = 0u;
    if (!buf) return DIV_ERR_BOUNDS;
    if (len == cells * 12u || len == w * (h + 1u) * 12u) stride = 12u;
    else if (len == cells * 3u) stride = 3u;
    else return DIV_ERR_BOUNDS;
    int8_t *elev = calloc(cells, 1u);
    if (!elev) return DIV_ERR_INTERNAL;
    /* Sample 12-byte retail heightmap or 3-byte synthetic cell elevation byte clamped to [-64, 64]. */
    for (size_t i = 0u; i < cells; ++i) {
        int8_t v = (int8_t)buf[i * stride];
        if (v < -64) v = -64;
        if (v > 64) v = 64;
        elev[i] = v;
    }
    out->width = (uint32_t)w;
    out->height = (uint32_t)h;
    out->elev = elev;
    return DIV_OK;
}

void div_heightmap_free(div_height_map_t *hm)
{
    if (!hm) return;
    free(hm->elev);
    memset(hm, 0, sizeof *hm);
}

div_status_t div_retail_gfx_load(div_retail_gfx_t *out, const char *data_dir, bool is_bd, uint32_t map_idx)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!data_dir || !data_dir[0]) return DIV_OK;
    size_t len = 0;
    uint8_t *b = load_file_cap(data_dir, "fonts/fontn1.fnt", 2u * 1024u * 1024u, &len);
    if (b) {
        if (div_ml_font_parse(b, len, &out->font) == DIV_OK) out->has_font = true;
        free(b);
    }
    char path[4096];
    const char *img_dir = is_bd ? "Static/ImageLists" : "static/imagelists";
    char rel[256];
    for (uint32_t i = 0; i < 13u; ++i) {
        snprintf(rel, sizeof rel, "%s/Collide.%u", img_dir, (unsigned)i);
        b = load_file_cap(data_dir, rel, 4u * 1024u * 1024u, &len);
        if (!b) continue;
        if (div_collide_parse(b, len, &out->collide_extra[i]) == DIV_OK)
            out->collide_loaded_mask |= 1u << i;
        if (i == 8u && div_collide_parse(b, len, &out->collide) == DIV_OK) out->has_collide = true;
        if (i == 0u && div_collide_parse(b, len, &out->collide_world) == DIV_OK) out->has_collide_world = true;
        free(b);
    }
    if (!is_bd) {
        b = load_file_cap(data_dir, "static/imagelists/roofs.dat", 1024u * 1024u, &len);
        if (b) {
            if (div_roof_dat_parse(b, len, &out->roofs) == DIV_OK) out->has_roofs = true;
            free(b);
        }
        if (resolve_ci(path, data_dir, "static/imagelists/roofs.000") &&
            div_roof_stream_open(&out->roof_stream, path, false) == DIV_OK) {
            out->has_roof_stream = true;
            out->roofs.blob_count = out->roof_stream.count;
        }
        char lzi_rel[128], lzb_rel[128];
        snprintf(lzi_rel, sizeof lzi_rel, "dat/automap_%u_1024.lzi", map_idx % 5u);
        snprintf(lzb_rel, sizeof lzb_rel, "dat/automap_%u_1024.lzb", map_idx % 5u);
        size_t lzi_len = 0, lzb_len = 0;
        uint8_t *lzi = load_file_cap(data_dir, lzi_rel, 1024u * 1024u, &lzi_len);
        uint8_t *lzb = load_file_cap(data_dir, lzb_rel, 16u * 1024u * 1024u, &lzb_len);
        if (lzi && lzb && div_automap_parse_pair(lzi, lzi_len, lzb, lzb_len, &out->automap) == DIV_OK) {
            out->has_automap = true;
            if (div_automap_decode_rgb565(&out->automap, lzb, lzb_len, &out->automap_img) == DIV_OK)
                out->has_automap_img = true;
        }
        free(lzi); free(lzb);
        b = load_file_cap(data_dir, "dat/usernotes.bin", 1024u * 1024u, &len);
        if (b) {
            if (div_usernotes_parse(b, len, &out->usernotes) == DIV_OK) out->has_usernotes = true;
            free(b);
        }
    } else {
        uint32_t act = (map_idx >= 1u && map_idx <= 5u) ? map_idx : 1u;
        snprintf(rel, sizeof rel, "Acts/Act%u/Dat/roofs.dat", act);
        b = load_file_cap(data_dir, rel, 1024u * 1024u, &len);
        if (b) {
            if (div_roof_dat_parse(b, len, &out->roofs) == DIV_OK) out->has_roofs = true;
            free(b);
        }
        snprintf(rel, sizeof rel, "Acts/Act%u/Dat/roofs.000", act);
        if (resolve_ci(path, data_dir, rel) &&
            div_roof_stream_open(&out->roof_stream, path, true) == DIV_OK) {
            out->has_roof_stream = true;
            out->roofs.blob_count = out->roof_stream.count;
        }
        char lzi_rel[128], lzb_rel[128];
        snprintf(lzi_rel, sizeof lzi_rel, "Acts/Act%u/Dat/automap_0_1024.lzi", act);
        snprintf(lzb_rel, sizeof lzb_rel, "Acts/Act%u/Dat/automap_0_1024.lzb", act);
        size_t lzi_len = 0, lzb_len = 0;
        uint8_t *lzi = load_file_cap(data_dir, lzi_rel, 1024u * 1024u, &lzi_len);
        uint8_t *lzb = load_file_cap(data_dir, lzb_rel, 16u * 1024u * 1024u, &lzb_len);
        if (lzi && lzb && div_automap_parse_pair(lzi, lzi_len, lzb, lzb_len, &out->automap) == DIV_OK) {
            out->has_automap = true;
            if (div_automap_decode_rgb565(&out->automap, lzb, lzb_len, &out->automap_img) == DIV_OK)
                out->has_automap_img = true;
        }
        free(lzi); free(lzb);
        snprintf(rel, sizeof rel, "Acts/Act%u/Dat/usernotes.bin", act);
        b = load_file_cap(data_dir, rel, 1024u * 1024u, &len);
        if (b) {
            if (div_usernotes_parse(b, len, &out->usernotes) == DIV_OK) out->has_usernotes = true;
            free(b);
        }
        b = load_file_cap(data_dir, "Static/light.lib", 1024u * 1024u, &len);
        if (b) {
            if (div_light_lib_parse((const char *)b, len, &out->lights) == DIV_OK) out->has_lights = true;
            free(b);
        }
        snprintf(rel, sizeof rel, "savegames/BD_ACT%u_START/height.x0", act);
        b = load_file_cap(data_dir, rel, 16u * 1024u * 1024u, &len);
        if (b) {
            if (div_heightmap_parse(b, len, &out->heightmap) == DIV_OK) out->has_heightmap = true;
            free(b);
        }
    }
    return DIV_OK;
}

void div_retail_gfx_free(div_retail_gfx_t *gfx)
{
    if (!gfx) return;
    div_ml_font_free(&gfx->font);
    div_collide_free(&gfx->collide);
    div_collide_free(&gfx->collide_world);
    for (size_t i = 0; i < 13u; ++i) div_collide_free(&gfx->collide_extra[i]);
    div_roof_table_free(&gfx->roofs);
    div_roof_stream_close(&gfx->roof_stream);
    div_automap_img_free(&gfx->automap_img);
    div_automap_index_free(&gfx->automap);
    div_usernotes_free(&gfx->usernotes);
    div_light_lib_free(&gfx->lights);
    div_heightmap_free(&gfx->heightmap);
    memset(gfx, 0, sizeof *gfx);
}
