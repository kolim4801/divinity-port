/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#endif
#include "divinity/formats.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RD_PATH_CAP 4096u
#define RD_FILE_CAP (16u * 1024u * 1024u)

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static int32_t rd_lei32(const uint8_t *p) { return (int32_t)rd_le32(p); }
static double rd_lef64(const uint8_t *p)
{
    double v = 0.0;
    memcpy(&v, p, 8u);
    return v;
}
static void rd_copy_str(char *dst, size_t cap, const char *src, size_t len)
{
    if (!cap) return;
    size_t i = 0u;
    if (src) {
        while (i < len && i + 1u < cap && src[i] != '\0') {
            unsigned char c = (unsigned char)src[i];
            dst[i] = (c >= 32u && c <= 126u) ? (char)c : ' ';
            ++i;
        }
    }
    dst[i] = '\0';
}
static bool rd_ci_eq(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        ++a; ++b;
    }
    return *a == '\0' && *b == '\0';
}
static bool rd_starts_ci(const char *s, const char *pfx)
{
    while (*pfx) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*pfx)) return false;
        ++s; ++pfx;
    }
    return true;
}

static bool rd_resolve(char out[RD_PATH_CAP], const char *root, const char *rel)
{
    size_t n = strlen(root);
    if (!n || n >= RD_PATH_CAP) return false;
    memcpy(out, root, n + 1u);
    while (*rel) {
        while (*rel == '/' || *rel == '\\') ++rel;
        if (!*rel) break;
        const char *end = rel;
        while (*end && *end != '/' && *end != '\\') ++end;
        size_t len = (size_t)(end - rel);
        if (!len || len >= RD_PATH_CAP || (len == 1u && rel[0] == '.') ||
            (len == 2u && rel[0] == '.' && rel[1] == '.')) return false;
        const char *name = rel;
#ifndef _WIN32
        char found[RD_PATH_CAP];
        DIR *dir = opendir(out);
        if (!dir) return false;
        bool match = false;
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (strlen(entry->d_name) != len) continue;
            size_t i = 0u;
            while (i < len && tolower((unsigned char)entry->d_name[i]) ==
                              tolower((unsigned char)rel[i])) ++i;
            if (i == len) { memcpy(found, entry->d_name, len + 1u); match = true; break; }
        }
        closedir(dir);
        if (!match) return false;
        name = found;
#endif
        if (n + len + 2u > RD_PATH_CAP) return false;
        if (out[n - 1u] != '/' && out[n - 1u] != '\\') out[n++] = '/';
        memcpy(out + n, name, len);
        n += len;
        out[n] = '\0';
        rel = end;
    }
    return true;
}

static uint8_t *rd_load_rel(const char *root, const char *rel, size_t *out_len)
{
    char path[RD_PATH_CAP];
    if (!rd_resolve(path, root, rel)) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0 || (unsigned long)sz > RD_FILE_CAP || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *buf = malloc((size_t)sz + 1u);
    if (!buf) { fclose(f); return NULL; }
    if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    buf[sz] = 0;
    if (out_len) *out_len = (size_t)sz;
    return buf;
}

/* ---- telpstates.000 ---- */
div_status_t div_telpstates_parse(const uint8_t *buf, size_t len, div_telpstate_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!buf || len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = rd_le32(buf);
    if (count > 4096u || 4u + (size_t)count * 8u > len) return DIV_ERR_BOUNDS;
    if (count == 0u) return DIV_OK;
    out->entries = calloc(count, sizeof(*out->entries));
    if (!out->entries) return DIV_ERR_INTERNAL;
    for (uint32_t i = 0; i < count; ++i) {
        out->entries[i].id = rd_le32(buf + 4u + (size_t)i * 8u);
        out->entries[i].state = rd_le32(buf + 8u + (size_t)i * 8u);
    }
    out->count = count;
    return DIV_OK;
}
void div_telpstates_free(div_telpstate_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof(*t));
}

/* ---- quest_log.000 (ML3ID\0 + u32 ver + 30-byte records) ---- */
div_status_t div_quest_log_parse_full(const uint8_t *buf, size_t len, div_quest_log_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!buf || len < 10u || memcmp(buf, "ML3ID\0", 6u) != 0) return DIV_ERR_INVALID;
    uint32_t ver = rd_le32(buf + 6u);
    size_t rem = len - 10u;
    if (rem % 30u != 0u) return DIV_ERR_BOUNDS;
    uint32_t count = (uint32_t)(rem / 30u);
    if (count > 16384u) return DIV_ERR_BOUNDS;
    out->version = ver;
    if (count == 0u) return DIV_OK;
    out->entries = calloc(count, sizeof(*out->entries));
    if (!out->entries) return DIV_ERR_INTERNAL;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *r = buf + 10u + (size_t)i * 30u;
        out->entries[i].id = rd_le32(r);
        out->entries[i].state = rd_le32(r + 4u);
        out->entries[i].aux0 = rd_le32(r + 8u);
        out->entries[i].aux1 = rd_le16(r + 12u);
        out->entries[i].parent = rd_lei32(r + 14u);
        out->entries[i].marker = rd_lei32(r + 26u);
    }
    out->count = count;
    return DIV_OK;
}
void div_quest_log_free(div_quest_log_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof(*t));
}

/* ---- props.000 (DD1 & BD identical format) ---- */
div_status_t div_props_parse(const uint8_t *buf, size_t len, div_skill_prop_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!buf || len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = rd_le32(buf);
    if (count > 4096u) return DIV_ERR_BOUNDS;
    size_t pos = 4u;
    div_skill_prop_entry_t *entries = count ? calloc(count, sizeof(*entries)) : NULL;
    if (count && !entries) return DIV_ERR_INTERNAL;
    for (uint32_t i = 0; i < count; ++i) {
        if (pos + 4u > len) { free(entries); return DIV_ERR_BOUNDS; }
        uint32_t sl = rd_le32(buf + pos); pos += 4u;
        if (sl > 256u || pos + sl + 4u > len) { free(entries); return DIV_ERR_BOUNDS; }
        rd_copy_str(entries[i].name, sizeof(entries[i].name), (const char *)(buf + pos), sl);
        pos += sl;
        uint32_t vc = rd_le32(buf + pos); pos += 4u;
        if (vc > 64u || pos + (size_t)vc * 4u > len) { free(entries); return DIV_ERR_BOUNDS; }
        entries[i].value_count = vc < DIV_PROP_MAX_VALS ? vc : DIV_PROP_MAX_VALS;
        for (uint32_t v = 0; v < vc; ++v) {
            int32_t val = rd_lei32(buf + pos); pos += 4u;
            if (v < DIV_PROP_MAX_VALS) entries[i].values[v] = val;
        }
    }
    out->count = count;
    out->entries = entries;
    return DIV_OK;
}
void div_props_free(div_skill_prop_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof(*t));
}
const div_skill_prop_entry_t *div_props_find(const div_skill_prop_table_t *t, const char *name)
{
    if (!t || !name || !name[0]) return NULL;
    for (uint32_t i = 0; i < t->count; ++i) {
        if (rd_ci_eq(t->entries[i].name, name)) return &t->entries[i];
    }
    return NULL;
}

/* ---- osiobjects.000 ---- */
div_status_t div_osiobjects_parse(const uint8_t *buf, size_t len, div_osiobject_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!buf || len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = rd_le32(buf);
    if (count > 65536u || 4u + (size_t)count * 8u > len) return DIV_ERR_BOUNDS;
    if (count == 0u) return DIV_OK;
    out->entries = calloc(count, sizeof(*out->entries));
    if (!out->entries) return DIV_ERR_INTERNAL;
    for (uint32_t i = 0; i < count; ++i) {
        out->entries[i].index = rd_le32(buf + 4u + (size_t)i * 8u);
        out->entries[i].object_id = rd_le32(buf + 8u + (size_t)i * 8u);
    }
    out->count = count;
    return DIV_OK;
}
void div_osiobjects_free(div_osiobject_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof(*t));
}

/* ---- location.000 through location.002 ---- */
div_status_t div_locations_parse(const uint8_t *buf, size_t len, div_location_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!buf || len < 32u) return DIV_ERR_BOUNDS;
    const uint8_t *nul1 = memchr(buf, 0, len < 64u ? len : 64u);
    if (!nul1 || strcmp((const char *)buf, "Divinity LocationsV1.0") != 0) return DIV_ERR_INVALID;
    size_t p = (size_t)(nul1 - buf) + 1u;
    if (p + 4u > len) return DIV_ERR_BOUNDS;
    uint32_t ver = rd_le32(buf + p); p += 4u;
    const uint8_t *nul2 = memchr(buf + p, 0, len - p);
    if (!nul2) return DIV_ERR_INVALID;
    p = (size_t)(nul2 - buf) + 1u;
    if (p + 4u > len) return DIV_ERR_BOUNDS;
    uint32_t count = rd_le32(buf + p); p += 4u;
    if (count > 32768u || count > (len - p) / 16u) return DIV_ERR_BOUNDS;
    div_location_entry_t *entries = count ? calloc(count, sizeof(*entries)) : NULL;
    if (count && !entries) return DIV_ERR_INTERNAL;
    for (uint32_t i = 0; i < count; ++i) {
        if (len - p < 16u) { free(entries); return DIV_ERR_BOUNDS; }
        entries[i].x = rd_lei32(buf + p);
        entries[i].y = rd_lei32(buf + p + 4u);
        entries[i].z = rd_lei32(buf + p + 8u);
        uint32_t sl = rd_le32(buf + p + 12u);
        p += 16u;
        if (sl > len - p) { free(entries); return DIV_ERR_BOUNDS; }
        rd_copy_str(entries[i].name, sizeof(entries[i].name), (const char *)(buf + p), sl);
        p += sl;
    }
    out->version = ver;
    out->count = count;
    out->entries = entries;
    return DIV_OK;
}
void div_locations_free(div_location_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof(*t));
}
static void div_locations_merge(div_location_table_t *dst, const div_location_table_t *src)
{
    if (!src->count) return;
    if (src->count > 32768u || dst->count > 32768u - src->count) return;
    uint32_t count = dst->count + src->count;
    div_location_entry_t *entries = realloc(dst->entries, (size_t)count * sizeof(*entries));
    if (!entries) return;
    memcpy(entries + dst->count, src->entries, (size_t)src->count * sizeof(*entries));
    if (!dst->version) dst->version = src->version;
    dst->entries = entries;
    dst->count = count;
}
const div_location_entry_t *div_locations_find(const div_location_table_t *t, const char *name)
{
    if (!t || !name || !name[0]) return NULL;
    for (uint32_t i = 0; i < t->count; ++i) {
        if (rd_ci_eq(t->entries[i].name, name)) return &t->entries[i];
    }
    return NULL;
}

/* ---- region.000 (extracts region names & IEEE-754 double vertex bounds) ---- */
div_status_t div_regions_parse(const uint8_t *buf, size_t len, div_region_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!buf || len < 32u) return DIV_ERR_BOUNDS;
    const uint8_t *nul1 = memchr(buf, 0, len < 64u ? len : 64u);
    if (!nul1 || strcmp((const char *)buf, "Divinity RegionsV1.0") != 0) return DIV_ERR_INVALID;
    size_t p = (size_t)(nul1 - buf) + 1u;
    if (p + 4u > len) return DIV_ERR_BOUNDS;
    uint32_t ver = rd_le32(buf + p); p += 4u;
    const uint8_t *nul2 = memchr(buf + p, 0, (len - p) < 64u ? (len - p) : 64u);
    if (!nul2) return DIV_ERR_INVALID;
    p = (size_t)(nul2 - buf) + 1u;
    if (p + 4u > len) return DIV_ERR_BOUNDS;
    uint32_t count = rd_le32(buf + p); p += 4u;
    if (count > 8192u) return DIV_ERR_BOUNDS;
    div_region_entry_t *entries = count ? calloc(count, sizeof(*entries)) : NULL;
    if (count && !entries) return DIV_ERR_INTERNAL;
    uint32_t parsed = 0u;
    while (parsed < count && p + 20u <= len) {
        uint32_t sl = rd_le32(buf + p + 16u);
        if (sl >= 2u && sl <= 96u && p + 20u + sl <= len && buf[p + 20u + sl - 1u] == '\0') {
            bool ok_name = true;
            for (uint32_t k = 0; k + 1u < sl; ++k) {
                unsigned char ch = buf[p + 20u + k];
                if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                      (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == ' ')) {
                    ok_name = false; break;
                }
            }
            if (ok_name) {
                div_region_entry_t *r = &entries[parsed++];
                rd_copy_str(r->name, sizeof(r->name), (const char *)(buf + p + 20u), sl - 1u);
                r->min_x = INT32_MAX; r->min_y = INT32_MAX;
                r->max_x = INT32_MIN; r->max_y = INT32_MIN;
                p += 20u + sl;
                /* Scan plausible world-space IEEE-754 double vertex pairs until next header */
                size_t scan = p;
                while (scan + 16u <= len && r->vertex_count < 256u) {
                    if (scan + 22u <= len) {
                        uint32_t nsl = rd_le32(buf + scan + 16u);
                        if (nsl >= 3u && nsl <= 80u && scan + 20u + nsl <= len &&
                            buf[scan + 20u + nsl - 1u] == '\0' && isalpha(buf[scan + 20u])) {
                            break;
                        }
                    }
                    double x = rd_lef64(buf + scan);
                    double y = rd_lef64(buf + scan + 8u);
                    if (isfinite(x) && isfinite(y) && x >= 16.0 && x <= 32768.0 &&
                        y >= 16.0 && y <= 65536.0 && fabs(x - floor(x)) < 1e-3 && fabs(y - floor(y)) < 1e-3) {
                        int32_t ix = (int32_t)x, iy = (int32_t)y;
                        if (ix < r->min_x) r->min_x = ix;
                        if (ix > r->max_x) r->max_x = ix;
                        if (iy < r->min_y) r->min_y = iy;
                        if (iy > r->max_y) r->max_y = iy;
                        ++r->vertex_count;
                        scan += 16u;
                    } else {
                        ++scan;
                    }
                }
                if (r->vertex_count == 0u) { r->min_x = r->min_y = r->max_x = r->max_y = 0; }
                p = scan;
                continue;
            }
        }
        ++p;
    }
    out->version = ver;
    out->count = parsed;
    out->entries = entries;
    return DIV_OK;
}
void div_regions_free(div_region_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof(*t));
}
const div_region_entry_t *div_regions_find_at(const div_region_table_t *t, int32_t wx, int32_t wy)
{
    if (!t) return NULL;
    for (uint32_t i = 0; i < t->count; ++i) {
        const div_region_entry_t *r = &t->entries[i];
        if (r->vertex_count > 0u && wx >= r->min_x && wx <= r->max_x && wy >= r->min_y && wy <= r->max_y)
            return r;
    }
    return NULL;
}

/* ---- Traps.dat ---- */
div_status_t div_traps_dat_parse(const char *text, size_t len, div_trap_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!text) return DIV_ERR_INVALID;
    uint32_t cap = 0u, cur_id = 0u;
    bool in_trap = false;
    size_t pos = 0u;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n' && text[pos] != '\r') ++pos;
        size_t end = pos;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r')) ++pos;
        while (start < end && (text[start] == ' ' || text[start] == '\t')) ++start;
        char line[256];
        rd_copy_str(line, sizeof(line), text + start, end - start);
        if (line[0] == '\0' || (line[0] == '/' && line[1] == '/')) continue;
        unsigned tid = 0u;
        if (sscanf(line, "trap %u", &tid) == 1) {
            cur_id = tid;
            in_trap = true;
        } else if (in_trap && rd_starts_ci(line, "teleport to")) {
            const char *q1 = strchr(line, '"');
            if (!q1) continue;
            const char *q2 = strchr(q1 + 1, '"');
            if (!q2 || q2 <= q1 + 1) continue;
            if (out->count == cap) {
                uint32_t nc = cap ? cap * 2u : 32u;
                div_trap_entry_t *np = realloc(out->entries, (size_t)nc * sizeof(*np));
                if (!np) { div_traps_free(out); return DIV_ERR_INTERNAL; }
                out->entries = np; cap = nc;
            }
            out->entries[out->count].trap_id = cur_id;
            rd_copy_str(out->entries[out->count].teleport_target,
                        sizeof(out->entries[out->count].teleport_target),
                        q1 + 1, (size_t)(q2 - (q1 + 1)));
            ++out->count;
        }
    }
    return DIV_OK;
}
void div_traps_free(div_trap_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof(*t));
}

/* ---- itemgen.txt ---- */
div_status_t div_itemgen_parse(const char *text, size_t len, div_itemgen_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!text) return DIV_ERR_INVALID;
    uint32_t cap = 0u;
    div_itemgen_entry_t cur = {0};
    bool active = false;
    int line_in_block = 0;
    size_t pos = 0u;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n' && text[pos] != '\r') ++pos;
        size_t end = pos;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r')) ++pos;
        while (start < end && (text[start] == ' ' || text[start] == '\t')) ++start;
        while (end > start && (text[end - 1u] == ' ' || text[end - 1u] == '\t')) --end;
        if (start == end) continue;
        char line[256];
        rd_copy_str(line, sizeof(line), text + start, end - start);
        if (rd_ci_eq(line, "new entry")) {
            if (active && cur.affix[0]) {
                if (out->count == cap) {
                    uint32_t nc = cap ? cap * 2u : 64u;
                    div_itemgen_entry_t *np = realloc(out->entries, (size_t)nc * sizeof(*np));
                    if (!np) { div_itemgen_free(out); return DIV_ERR_INTERNAL; }
                    out->entries = np; cap = nc;
                }
                out->entries[out->count++] = cur;
            }
            memset(&cur, 0, sizeof(cur));
            active = true;
            line_in_block = 0;
        } else if (active) {
            if (line_in_block == 0) {
                rd_copy_str(cur.stat_name, sizeof(cur.stat_name), line, strlen(line));
            } else if (rd_starts_ci(line, "Prefix") || rd_starts_ci(line, "Suffix")) {
                const char *q1 = strchr(line, '"');
                const char *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
                if (q1 && q2 && q2 > q1 + 1)
                    rd_copy_str(cur.affix, sizeof(cur.affix), q1 + 1, (size_t)(q2 - (q1 + 1)));
            } else {
                int v = 0; unsigned u = 0u;
                if (sscanf(line, "Min level %d", &v) == 1) cur.min_level = v;
                else if (sscanf(line, "Chance %d", &v) == 1) cur.chance = v;
                else if (sscanf(line, "min value %d", &v) == 1) cur.min_val = v;
                else if (sscanf(line, "max value %d", &v) == 1) cur.max_val = v;
                else if (sscanf(line, "charm id %d", &v) == 1) cur.charm_id = v;
                else if (sscanf(line, "gold %d", &v) == 1) cur.gold = v;
                else if (sscanf(line, "UniqueID %u", &u) == 1) cur.unique_id = u;
                else if (rd_starts_ci(line, "use on weapons")) cur.slot_mask |= 1u;
                else if (rd_starts_ci(line, "use on armor")) cur.slot_mask |= 2u;
                else if (rd_starts_ci(line, "use on rings")) cur.slot_mask |= 4u;
                else if (rd_starts_ci(line, "use on amulets")) cur.slot_mask |= 8u;
            }
            ++line_in_block;
        }
    }
    if (active && cur.affix[0]) {
        if (out->count == cap) {
            uint32_t nc = cap ? cap * 2u : 64u;
            div_itemgen_entry_t *np = realloc(out->entries, (size_t)nc * sizeof(*np));
            if (!np) { div_itemgen_free(out); return DIV_ERR_INTERNAL; }
            out->entries = np;
        }
        out->entries[out->count++] = cur;
    }
    return DIV_OK;
}
void div_itemgen_free(div_itemgen_table_t *t)
{
    if (!t) return;
    free(t->entries);
    memset(t, 0, sizeof(*t));
}

div_status_t div_books000_parse(const uint8_t *buf, size_t len, div_book_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!buf || len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = rd_le32(buf);
    if (count < 1u || count > 4096u) return DIV_ERR_INVALID;
    if ((size_t)count > (len - 4u) / 12u) return DIV_ERR_BOUNDS;
    size_t table_end = 4u + (size_t)count * 12u;
    if (len - table_end < 2u) return DIV_ERR_BOUNDS;
    if (count == 1u) return DIV_OK;
    uint32_t entries = count - 1u;
    out->entries = calloc(entries, sizeof(*out->entries));
    if (!out->entries) return DIV_ERR_INTERNAL;
    out->count = entries;
    size_t text_pos = table_end + 2u;
    for (uint32_t i = 0u; i < entries; ++i) {
        uint32_t blen = rd_le32(buf + 16u + (size_t)i * 12u + 8u);
        if ((size_t)blen > len - text_pos) { div_books_free(out); return DIV_ERR_BOUNDS; }
        div_book_entry_t *e = &out->entries[i];
        e->id = (int)i;
        e->full_text = malloc((size_t)blen + 1u);
        if (!e->full_text) { div_books_free(out); return DIV_ERR_INTERNAL; }
        size_t n = 0u;
        for (size_t j = 0u; j < (size_t)blen; ++j) {
            uint8_t c = buf[text_pos + j];
            if (c == '\r') {
                e->full_text[n++] = '\n';
                if (j + 1u < (size_t)blen && buf[text_pos + j + 1u] == '\n') ++j;
                continue;
            }
            e->full_text[n++] = (c == '\n' || (c >= 32u && c != 127u)) ? (char)c : ' ';
        }
        while (n > 0u && (e->full_text[n - 1u] == '\n' || e->full_text[n - 1u] == '\0' || e->full_text[n - 1u] == ' ')) --n;
        e->full_text[n] = '\0';
        size_t pn = n < sizeof e->text - 1u ? n : sizeof e->text - 1u;
        memcpy(e->text, e->full_text, pn);
        e->text[pn] = '\0';
        const char *line = e->full_text;
        while (*line) {
            const char *next = strchr(line, '\n');
            const char *end = next ? next : line + strlen(line);
            while (line < end && *line == ' ') ++line;
            while (end > line && end[-1] == ' ') --end;
            if (end > line) {
                size_t title_len = (size_t)(end - line);
                if (title_len >= sizeof e->title) title_len = sizeof e->title - 1u;
                memcpy(e->title, line, title_len);
                e->title[title_len] = '\0';
                break;
            }
            if (!next) break;
            line = next + 1;
        }
        if (!e->title[0]) snprintf(e->title, sizeof e->title, "Book #%u", (unsigned)i + 1u);
        text_pos += blen;
    }
    return DIV_OK;
}

/* ---- books.txt ---- */
div_status_t div_books_parse(const char *text, size_t len, div_book_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!text) return DIV_ERR_INVALID;
    uint32_t cap = 0u;
    div_book_entry_t cur = {0};
    bool active = false;
    size_t pos = 0u;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n' && text[pos] != '\r') ++pos;
        size_t end = pos;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r')) ++pos;
        char line[512];
        rd_copy_str(line, sizeof(line), text + start, end - start);
        int id = 0, a0 = 0, a1 = 0;
        if (sscanf(line, "[bookentry] %d %d %d", &id, &a0, &a1) == 3) {
            if (active) {
                if (out->count == cap) {
                    uint32_t nc = cap ? cap * 2u : 32u;
                    div_book_entry_t *np = realloc(out->entries, (size_t)nc * sizeof(*np));
                    if (!np) { div_books_free(out); return DIV_ERR_INTERNAL; }
                    out->entries = np; cap = nc;
                }
                out->entries[out->count++] = cur;
            }
            memset(&cur, 0, sizeof(cur));
            cur.id = id; cur.aux0 = a0; cur.aux1 = a1;
            active = true;
        } else if (active && line[0]) {
            if (!cur.title[0]) rd_copy_str(cur.title, sizeof(cur.title), line, strlen(line));
            else if (!cur.text[0]) rd_copy_str(cur.text, sizeof(cur.text), line, strlen(line));
        }
    }
    if (active) {
        if (out->count == cap) {
            uint32_t nc = cap ? cap * 2u : 32u;
            div_book_entry_t *np = realloc(out->entries, (size_t)nc * sizeof(*np));
            if (!np) { div_books_free(out); return DIV_ERR_INTERNAL; }
            out->entries = np;
        }
        out->entries[out->count++] = cur;
    }
    return DIV_OK;
}
void div_books_free(div_book_table_t *t)
{
    if (!t) return;
    for (uint32_t i = 0u; i < t->count; ++i) free(t->entries[i].full_text);
    free(t->entries);
    memset(t, 0, sizeof(*t));
}

/* ---- DD1 dialogs.000 ---- */
div_status_t div_dialogs000_parse(const uint8_t *buf, size_t len, div_dialogs000_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!buf || len < 8u) return DIV_ERR_BOUNDS;
    uint32_t count = rd_le32(buf + 4u);
    if (count > 16384u) count = 16384u;
    if (count == 0u) return DIV_OK;
    out->dialog_ids = calloc(count, sizeof(uint32_t));
    if (!out->dialog_ids) return DIV_ERR_INTERNAL;
    uint32_t stored = 0u;
    size_t p = 8u;
    while (stored < count && p + 4u <= len) {
        out->dialog_ids[stored++] = rd_le32(buf + p);
        p += 4u;
    }
    out->count = stored;
    return DIV_OK;
}
void div_dialogs000_free(div_dialogs000_table_t *t)
{
    if (!t) return;
    free(t->dialog_ids);
    memset(t, 0, sizeof(*t));
}

/* ---- Retail text tables ---- */
static char *rd_text_copy(const char *text, size_t len)
{
    if (!text || len == SIZE_MAX) return NULL;
    char *copy = malloc(len + 1u);
    if (copy) { memcpy(copy, text, len); copy[len] = '\0'; }
    return copy;
}

static char *rd_line(char **cursor)
{
    if (!**cursor) return NULL;
    char *line = *cursor, *end = strchr(line, '\n');
    if (end) { *end = '\0'; *cursor = end + 1; }
    else *cursor += strlen(*cursor);
    while (isspace((unsigned char)*line)) ++line;
    end = line + strlen(line);
    while (end > line && isspace((unsigned char)end[-1])) *--end = '\0';
    return line;
}

static char *rd_directive_arg(char *line, const char *kw)
{
    size_t n = strlen(kw);
    for (size_t i = 0; i < n; ++i)
        if (!line[i] || tolower((unsigned char)line[i]) != tolower((unsigned char)kw[i])) return NULL;
    if (line[n] != '\0' && !isspace((unsigned char)line[n])) return NULL;
    char *p = line + n;
    while (isspace((unsigned char)*p)) ++p;
    return p;
}

static bool rd_number(char **cursor, int32_t *value)
{
    char *end;
    errno = 0;
    long n = strtol(*cursor, &end, 10);
    if (end == *cursor || errno == ERANGE || n < INT32_MIN || n > INT32_MAX) return false;
    *value = (int32_t)n; *cursor = end;
    return true;
}

static bool rd_number_eol(char **cursor, int32_t *value)
{
    if (!rd_number(cursor, value)) return false;
    while (isspace((unsigned char)**cursor)) ++(*cursor);
    return **cursor == '\0';
}

static bool rd_quoted_ex(char *s, char *dst, size_t cap, bool colors, char **out_end)
{
    if (!s || !dst || cap == 0u) return false;
    while (isspace((unsigned char)*s)) ++s;
    if (*s != '"') return false;
    ++s;
    size_t n = 0u;
    while (*s && *s != '"') {
        if (colors && s[0] == '\\' && s[1] == 'r' && s[2] && s[2] != '"') { s += 3; continue; }
        if (n + 1u >= cap) return false;
        dst[n++] = *s++;
    }
    if (*s != '"') return false;
    dst[n] = '\0';
    ++s;
    if (out_end) {
        *out_end = s;
        return true;
    }
    while (isspace((unsigned char)*s)) ++s;
    return *s == '\0';
}

static bool rd_quoted(char *s, char *dst, size_t cap, bool colors)
{
    return rd_quoted_ex(s, dst, cap, colors, NULL);
}

static bool rd_grow(void *entries, uint32_t count, size_t size)
{
    if (count >= 65536u || (size_t)(count + 1u) > SIZE_MAX / size) return false;
    void *old;
    memcpy(&old, entries, sizeof(old));
    void *p = realloc(old, (size_t)(count + 1u) * size);
    if (!p) return false;
    memcpy(entries, &p, sizeof(p));
    memset((char *)p + (size_t)count * size, 0, size);
    return true;
}

void div_magic_free(div_magic_table_t *t)
{
    if (t) { free(t->entries); memset(t, 0, sizeof(*t)); }
}

div_status_t div_magic_cmp_parse(const uint8_t *buf, size_t len, div_magic_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!buf || len < 4u) return DIV_ERR_BOUNDS;
    uint32_t count = rd_le32(buf);
    if (count > 65536u || count > (len - 4u) / 28u || (len - 4u) != (size_t)count * 28u) return DIV_ERR_BOUNDS;
    out->entries = count ? calloc(count, sizeof(*out->entries)) : NULL;
    if (count && !out->entries) return DIV_ERR_INTERNAL;
    out->count = count;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *p = buf + 4u + (size_t)i * 28u;
        div_magic_timing_t *e = &out->entries[i];
        e->id = rd_lei32(p); e->min_level = rd_lei32(p + 4); e->max_level = rd_lei32(p + 8);
        e->cast_frames = rd_lei32(p + 12); e->connect_frames = rd_lei32(p + 16);
        e->exec_frames = rd_lei32(p + 20); e->after_frames = rd_lei32(p + 24);
    }
    return DIV_OK;
}

div_status_t div_magic_dat_parse(const char *text, size_t len, div_magic_table_t *out)
{
    if (!out || !text || memchr(text, '\0', len) != NULL) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    char *copy = rd_text_copy(text, len);
    if (!copy) return DIV_ERR_INTERNAL;
    char *cursor = copy, *line;
    div_status_t status = DIV_OK;
    while ((line = rd_line(&cursor)) != NULL) {
        if (!*line || *line == '#' || (line[0] == '/' && line[1] == '/')) continue;
        int32_t v[7]; char *p = line;
        for (size_t i = 0; i < 7u; ++i) {
            if (!rd_number(&p, &v[i]) || (*p && !isspace((unsigned char)*p))) { status = DIV_ERR_INVALID; goto done_magic; }
        }
        while (isspace((unsigned char)*p)) ++p;
        if (*p) { status = DIV_ERR_INVALID; goto done_magic; }
        if (!rd_grow((void **)&out->entries, out->count, sizeof(*out->entries))) { status = DIV_ERR_INTERNAL; goto done_magic; }
        out->entries[out->count++] = (div_magic_timing_t){v[0], v[1], v[2], v[3], v[4], v[5], v[6]};
    }
done_magic:
    free(copy);
    if (status != DIV_OK) div_magic_free(out);
    return status;
}

void div_bd_skills_free(div_bd_skill_table_t *t)
{
    if (t) { free(t->entries); memset(t, 0, sizeof(*t)); }
}

div_status_t div_bd_skills_parse(const char *text, size_t len, div_bd_skill_table_t *out)
{
    if (!out || !text || memchr(text, '\0', len) != NULL) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    char *copy = rd_text_copy(text, len);
    if (!copy) return DIV_ERR_INTERNAL;
    char *cursor = copy, *line; div_status_t status = DIV_OK;
    div_bd_skill_entry_t *e = NULL;
    while ((line = rd_line(&cursor)) != NULL) {
        char *arg;
        if (!e && ((arg = rd_directive_arg(line, "name")) || (arg = rd_directive_arg(line, "general description")) ||
                    (arg = rd_directive_arg(line, "cost")) || (arg = rd_directive_arg(line, "min level")) ||
                    (arg = rd_directive_arg(line, "level step")) || (arg = rd_directive_arg(line, "grouping")) || rd_ci_eq(line, "passive"))) {
            status = DIV_ERR_INVALID; break;
        }
        if ((arg = rd_directive_arg(line, "new skill"))) {
            if (!*arg) { status = DIV_ERR_INVALID; break; }
            if (!rd_grow((void **)&out->entries, out->count, sizeof(*out->entries))) { status = DIV_ERR_INTERNAL; break; }
            e = &out->entries[out->count++];
            if (!rd_quoted(arg, e->id, sizeof(e->id), false) || e->id[0] == '\0') { status = DIV_ERR_INVALID; break; }
        } else if (e) {
            char *p = NULL; int32_t *v = NULL;
            if ((arg = rd_directive_arg(line, "name"))) { if (!*arg || !rd_quoted(arg, e->name, sizeof(e->name), true)) status = DIV_ERR_INVALID; }
            else if ((arg = rd_directive_arg(line, "general description"))) { if (!*arg || !rd_quoted(arg, e->description, sizeof(e->description), true)) status = DIV_ERR_INVALID; }
            else if (rd_ci_eq(line, "passive")) e->passive = true;
            else if ((arg = rd_directive_arg(line, "cost"))) { p = arg; v = &e->cost; }
            else if ((arg = rd_directive_arg(line, "min level"))) { p = arg; v = &e->min_level; }
            else if ((arg = rd_directive_arg(line, "level step"))) { p = arg; v = &e->level_step; }
            else if ((arg = rd_directive_arg(line, "grouping"))) {
                p = arg;
                if (!rd_number(&p, &e->group_cat)) status = DIV_ERR_INVALID;
                else { while (isspace((unsigned char)*p)) ++p; if (*p++ != ',' || !rd_number_eol(&p, &e->group_sub)) status = DIV_ERR_INVALID; }
                p = NULL;
            }
            if (p && !rd_number_eol(&p, v)) status = DIV_ERR_INVALID;
            if (status != DIV_OK) break;
        }
    }
    free(copy); if (status != DIV_OK) div_bd_skills_free(out); return status;
}

div_status_t div_skillprops_parse(const char *text, size_t len, div_skill_prop_table_t *out)
{
    if (!out || !text || memchr(text, '\0', len) != NULL) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    char *copy = rd_text_copy(text, len);
    if (!copy) return DIV_ERR_INTERNAL;
    char *cursor = copy, *line; div_status_t status = DIV_OK;
    while ((line = rd_line(&cursor)) != NULL) {
        char *arg = rd_directive_arg(line, "SkillList");
        if (!arg) continue;
        if (!*arg) { status = DIV_ERR_INVALID; break; }
        if (!rd_grow((void **)&out->entries, out->count, sizeof(*out->entries))) { status = DIV_ERR_INTERNAL; break; }
        div_skill_prop_entry_t *e = &out->entries[out->count++];
        char *p = NULL;
        if (!rd_quoted_ex(arg, e->name, sizeof(e->name), false, &p) || e->name[0] == '\0') { status = DIV_ERR_INVALID; break; }
        while (isspace((unsigned char)*p)) ++p;
        if (!rd_starts_ci(p, "List") || !isspace((unsigned char)p[4])) { status = DIV_ERR_INVALID; break; }
        p += 4;
        for (;;) {
            int32_t v;
            if (!rd_number(&p, &v)) { status = DIV_ERR_INVALID; break; }
            if (e->value_count >= DIV_PROP_MAX_VALS) { status = DIV_ERR_BOUNDS; break; }
            e->values[e->value_count++] = v;
            while (isspace((unsigned char)*p)) ++p;
            if (!*p) break;
            if (*p++ != ',') { status = DIV_ERR_INVALID; break; }
        }
        if (status != DIV_OK) break;
    }
    free(copy); if (status != DIV_OK) div_props_free(out); return status;
}

void div_alignment_free(div_alignment_table_t *t)
{
    if (t) { free(t->entries); memset(t, 0, sizeof(*t)); }
}

div_status_t div_alignment_parse(const char *text, size_t len, div_alignment_table_t *out)
{
    if (!out || !text || memchr(text, '\0', len) != NULL) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    char *copy = rd_text_copy(text, len);
    if (!copy) return DIV_ERR_INTERNAL;
    char *cursor = copy, *line; div_status_t status = DIV_OK;
    div_alignment_entry_t *e = NULL;
    while ((line = rd_line(&cursor)) != NULL) {
        char *arg;
        if (!e && ((arg = rd_directive_arg(line, "default")) || (arg = rd_directive_arg(line, "new entity")))) {
            status = DIV_ERR_INVALID; break;
        }
        if ((arg = rd_directive_arg(line, "new alignment"))) {
            if (!*arg) { status = DIV_ERR_INVALID; break; }
            if (!rd_grow((void **)&out->entries, out->count, sizeof(*out->entries))) { status = DIV_ERR_INTERNAL; break; }
            e = &out->entries[out->count++];
            if (!rd_quoted(arg, e->name, sizeof(e->name), false) || e->name[0] == '\0') { status = DIV_ERR_INVALID; break; }
        } else if (e && (arg = rd_directive_arg(line, "default"))) {
            if (!*arg || !rd_number_eol(&arg, &e->default_rel)) { status = DIV_ERR_INVALID; break; }
        } else if (e && (arg = rd_directive_arg(line, "new entity"))) {
            char ent[64];
            if (!*arg || !rd_quoted(arg, ent, sizeof ent, false) || ent[0] == '\0') { status = DIV_ERR_INVALID; break; }
            if (e->entity_count == UINT32_MAX) { status = DIV_ERR_BOUNDS; break; }
            ++e->entity_count;
        }
    }
    free(copy); if (status != DIV_OK) div_alignment_free(out); return status;
}

static bool rd_has_term(const char *name, const char *term)
{
    size_t n = strlen(term);
    for (const char *p = name; (p = strstr(p, term)) != NULL; ++p) {
        if ((p == name || !isalpha((unsigned char)p[-1])) &&
            !isalpha((unsigned char)p[n])) return true;
    }
    return false;
}

static uint32_t rd_treasure_kind(const char *name)
{
    static const char *const weapons[] = {
        "knife", "dirk", "dagger", "sword", "cutlass", "scimitar", "sabre", "saber",
        "axe", "chair leg", "club", "bat", "mace", "maul", "morning star", "hammer",
        "warhammer", "scythe", "blade", "bardiche", "halberd", "pike", "spear",
        "partisan", "lance", "staff", "bow", "crossbow"
    };
    static const char *const armor[] = {
        "armor", "armour", "robe", "mail", "chest plate", "leggings", "helmet",
        "cap", "gloves", "gauntlets", "shoes", "boots", "sandals", "belt", "sash",
        "hat", "shield", "buckler"
    };
    static const char *const food[] = {
        "food", "bread", "cheese", "apple", "pear", "meat", "fish", "chicken",
        "ham", "egg", "carrot", "potato", "mushroom", "fruit", "wine", "beer", "ale"
    };
    char lower[sizeof(((div_treasure_item_t *)0)->name)];
    size_t i = 0u;
    do { lower[i] = (char)tolower((unsigned char)name[i]); } while (name[i++]);

    if (strstr(lower, "potion")) {
        if (strstr(lower, "mana") || rd_has_term(lower, "mp") ||
            strstr(lower, "magic")) return 2u;
        if (strstr(lower, "heal") || strstr(lower, "health") ||
            strstr(lower, "life") || rd_has_term(lower, "hp")) return 1u;
        return 8u;
    }
    if (rd_has_term(lower, "key") || rd_has_term(lower, "keys")) return 6u;
    for (i = 0u; i < sizeof(weapons) / sizeof(*weapons); ++i)
        if (rd_has_term(lower, weapons[i])) return 3u;
    for (i = 0u; i < sizeof(armor) / sizeof(*armor); ++i)
        if (rd_has_term(lower, armor[i])) return 4u;
    for (i = 0u; i < sizeof(food) / sizeof(*food); ++i)
        if (rd_has_term(lower, food[i])) return 7u;
    return 8u;
}

void div_treasure_free(div_treasure_table_t *t)
{
    if (t) { free(t->items); memset(t, 0, sizeof(*t)); }
}

div_status_t div_treasure_cmp_parse(const uint8_t *buf, size_t len, div_treasure_table_t *out)
{
    static const char magic[] = "Divinity Treasure tables V1.0";
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    const size_t header = 4u + sizeof(magic) + 4u;
    if (!buf || len < header) return DIV_ERR_BOUNDS;
    if (rd_le32(buf) != sizeof(magic) || memcmp(buf + 4u, magic, sizeof(magic)) != 0)
        return DIV_ERR_INVALID;
    if (!rd_le32(buf + header - 4u)) return DIV_OK;

    /* Retail names are preceded by their little-endian length including NUL. */
    for (size_t p = header; len - p >= 5u && out->count < 2048u; ++p) {
        uint32_t n = rd_le32(buf + p);
        if (n < 2u || n > sizeof(out->items->name) || n > len - p - 4u) continue;
        const uint8_t *s = buf + p + 4u;
        if (s[n - 1u] != 0u) continue;
        bool alpha = false;
        uint32_t j = 0u;
        for (; j + 1u < n && s[j] >= 32u && s[j] <= 126u; ++j)
            alpha |= isalpha(s[j]) != 0;
        if (j + 1u != n || !alpha) continue;
        p += 3u + n;

        const char *name = (const char *)s;
        uint32_t i = 0u;
        while (i < out->count && !rd_ci_eq(out->items[i].name, name)) ++i;
        if (i < out->count) continue;
        if (!out->items) {
            out->items = calloc(2048u, sizeof(*out->items));
            if (!out->items) return DIV_ERR_INTERNAL;
        }
        memcpy(out->items[i].name, name, n);
        out->items[i].kind = rd_treasure_kind(name);
        ++out->count;
    }
    return DIV_OK;
}

static bool rd_take(char **p, const char *token)
{
    while (isspace((unsigned char)**p)) ++*p;
    size_t n = strlen(token);
    if (strncmp(*p, token, n) != 0) return false;
    *p += n;
    return true;
}

static bool rd_int_fields(char **p, int32_t *values, size_t count)
{
    for (size_t i = 0u; i < count; ++i) {
        if (!rd_number(p, &values[i]) || (i + 1u < count && !isspace((unsigned char)**p)))
            return false;
    }
    return true;
}

void div_modifiers_free(div_modifier_table_t *t)
{
    if (t) { free(t->defs); memset(t, 0, sizeof(*t)); }
}

div_status_t div_modifiers_parse(const char *text, size_t len, div_modifier_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!text || memchr(text, '\0', len)) return DIV_ERR_INVALID;
    char *copy = rd_text_copy(text, len);
    if (!copy) return DIV_ERR_INTERNAL;
    char *cursor = copy, *line;
    char group[24] = {0};
    div_status_t status = DIV_OK;
    while ((line = rd_line(&cursor)) != NULL) {
        char *p = rd_directive_arg(line, "modifier");
        if (!p) continue;
        char *arg = rd_directive_arg(p, "type");
        if (arg) {
            if (rd_quoted(arg, group, sizeof(group), false) && group[0]) continue;
            status = DIV_ERR_INVALID;
            break;
        }
        if (out->count == 1024u) { status = DIV_ERR_BOUNDS; break; }
        div_modifier_def_t def = {0};
        if (!rd_quoted_ex(p, def.name, sizeof(def.name), false, &p) || !def.name[0] ||
            !rd_take(&p, ",") || !rd_quoted(p, def.value_type, sizeof(def.value_type), false) ||
            !def.value_type[0]) {
            status = DIV_ERR_INVALID;
            break;
        }
        if (!out->defs) {
            out->defs = calloc(1024u, sizeof(*out->defs));
            if (!out->defs) { status = DIV_ERR_INTERNAL; break; }
        }
        memcpy(def.group, group, strlen(group) + 1u);
        out->defs[out->count++] = def;
    }
    free(copy);
    if (status != DIV_OK) div_modifiers_free(out);
    return status;
}

void div_bf_config_free(div_bf_config_t *t)
{
    if (t) { free(t->dungeons); memset(t, 0, sizeof(*t)); }
}

div_status_t div_bf_config_parse(const char *text, size_t len, div_bf_config_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!text || memchr(text, '\0', len)) return DIV_ERR_INVALID;
    char *copy = rd_text_copy(text, len);
    if (!copy) return DIV_ERR_INTERNAL;
    char *cursor = copy, *line;
    div_status_t status = DIV_OK;
    while ((line = rd_line(&cursor)) != NULL) {
        char *p;
        char *file;
        size_t cap;
        if ((p = rd_directive_arg(line, "SET MAP"))) {
            file = out->map_file; cap = sizeof(out->map_file);
        } else if ((p = rd_directive_arg(line, "SET LAYOUT"))) {
            file = out->layout_file; cap = sizeof(out->layout_file);
        } else if ((p = rd_directive_arg(line, "SET STORY"))) {
            file = out->story_file; cap = sizeof(out->story_file);
        } else if ((p = rd_directive_arg(line, "SET STARTPOS"))) {
            int32_t x, y;
            if (rd_number(&p, &x) && isspace((unsigned char)*p) && rd_number_eol(&p, &y)) {
                out->start_x = x;
                out->start_y = y;
                continue;
            }
            status = DIV_ERR_INVALID;
            break;
        } else {
            continue;
        }
        if (*p == '"') {
            if (rd_quoted(p, file, cap, false) && file[0]) continue;
        } else if (*p && strlen(p) < cap) {
            memcpy(file, p, strlen(p) + 1u);
            continue;
        }
        status = DIV_ERR_INVALID;
        break;
    }
    free(copy);
    if (status != DIV_OK) div_bf_config_free(out);
    return status;
}

div_status_t div_bf_dgen_parse(const char *text, size_t len, div_bf_config_t *out)
{
    if (!out || !text || memchr(text, '\0', len)) return DIV_ERR_INVALID;
    char *copy = rd_text_copy(text, len);
    if (!copy) return DIV_ERR_INTERNAL;
    char *cursor = copy, *line;
    void *storage = NULL;
    uint32_t count = 0u;
    div_status_t status = DIV_OK;
    while ((line = rd_line(&cursor)) != NULL) {
        char *p;
        div_bf_dungeon_t *dungeons = storage;
        if ((p = rd_directive_arg(line, "CREATE DUNGEON"))) {
            div_bf_dungeon_t dungeon = {0};
            int32_t rect[4];
            if (!rd_quoted_ex(p, dungeon.style, sizeof(dungeon.style), false, &p) ||
                !dungeon.style[0] || !rd_int_fields(&p, rect, 4u) || !rd_take(&p, "=>") ||
                !rd_quoted(p, dungeon.id, sizeof(dungeon.id), false) || !dungeon.id[0] ||
                rect[0] > rect[2] || rect[1] > rect[3]) {
                status = DIV_ERR_INVALID;
                break;
            }
            uint32_t i = 0u;
            while (i < count && !rd_ci_eq(dungeons[i].id, dungeon.id)) ++i;
            if (i < count) { status = DIV_ERR_INVALID; break; }
            if (count == 1024u) { status = DIV_ERR_BOUNDS; break; }
            if (!rd_grow(&storage, count, sizeof(dungeon))) { status = DIV_ERR_INTERNAL; break; }
            dungeon.x0 = rect[0]; dungeon.y0 = rect[1];
            dungeon.x1 = rect[2]; dungeon.y1 = rect[3];
            dungeons = storage;
            dungeons[count++] = dungeon;
        } else if ((p = rd_directive_arg(line, "SET MONSTER REGION"))) {
            char id[24];
            uint32_t i = 0u;
            if (!rd_quoted_ex(p, id, sizeof(id), false, &p) || !id[0]) {
                status = DIV_ERR_INVALID;
                break;
            }
            while (i < count && !rd_ci_eq(dungeons[i].id, id)) ++i;
            if (i == count || !rd_quoted(p, dungeons[i].monster_region,
                                        sizeof(dungeons[i].monster_region), false) ||
                !dungeons[i].monster_region[0]) {
                status = DIV_ERR_INVALID;
                break;
            }
        }
    }
    free(copy);
    if (status == DIV_OK) {
        free(out->dungeons);
        out->dungeons = storage;
        out->dungeon_count = count;
    } else {
        free(storage);
    }
    return status;
}

void div_monstergen_free(div_monstergen_table_t *t)
{
    if (t) { free(t->entries); memset(t, 0, sizeof(*t)); }
}

div_status_t div_monstergen_parse(const char *text, size_t len, div_monstergen_table_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    if (!text || memchr(text, '\0', len)) return DIV_ERR_INVALID;
    char *copy = rd_text_copy(text, len);
    if (!copy) return DIV_ERR_INTERNAL;
    char *cursor = copy, *line;
    char group[24] = {0};
    div_status_t status = DIV_OK;
    while ((line = rd_line(&cursor)) != NULL) {
        char *p = rd_directive_arg(line, "new group");
        if (p) {
            if (rd_quoted(p, group, sizeof(group), false) && group[0]) continue;
            status = DIV_ERR_INVALID;
            break;
        }
        p = rd_directive_arg(line, "add class");
        if (!p) continue;
        div_monstergen_entry_t entry = {0};
        if (!group[0] || !rd_quoted_ex(p, entry.cls, sizeof(entry.cls), false, &p) ||
            !entry.cls[0] || !(p = rd_directive_arg(p + strspn(p, " \t"), "probability")) ||
            !rd_number_eol(&p, &entry.prob)) {
            status = DIV_ERR_INVALID;
            break;
        }
        if (out->count == 4096u) { status = DIV_ERR_BOUNDS; break; }
        void *storage = out->entries;
        if (!rd_grow(&storage, out->count, sizeof(entry))) { status = DIV_ERR_INTERNAL; break; }
        out->entries = storage;
        memcpy(entry.group, group, strlen(group) + 1u);
        out->entries[out->count++] = entry;
    }
    free(copy);
    if (status != DIV_OK) div_monstergen_free(out);
    return status;
}

/* ---- Unified loader ---- */
div_status_t div_retail_data_load(div_retail_data_t *out, const char *data_dir, bool is_bd, uint32_t act_or_map)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    out->is_bd = is_bd;
    if (!data_dir || !data_dir[0]) return DIV_OK;
    size_t len = 0u;
    uint8_t *buf = NULL;
    if (!is_bd) {
        char rel[128];
        if ((buf = rd_load_rel(data_dir, "global/location.000", &len)) != NULL) {
            (void)div_locations_parse(buf, len, &out->locations); free(buf);
        }
        for (unsigned i = 1u; i <= 2u; ++i) {
            div_location_table_t locations = {0};
            snprintf(rel, sizeof(rel), "global/location.%03u", i);
            if ((buf = rd_load_rel(data_dir, rel, &len)) != NULL) {
                if (div_locations_parse(buf, len, &locations) == DIV_OK)
                    div_locations_merge(&out->locations, &locations);
                div_locations_free(&locations); free(buf);
            }
        }
        snprintf(rel, sizeof(rel), "global/region.%03u", (unsigned)act_or_map);
        buf = rd_load_rel(data_dir, rel, &len);
        if (!buf) buf = rd_load_rel(data_dir, "global/region.000", &len);
        if (buf) { (void)div_regions_parse(buf, len, &out->regions); free(buf); }
        if ((buf = rd_load_rel(data_dir, "dat/treasure.cmp", &len)) != NULL) {
            (void)div_treasure_cmp_parse(buf, len, &out->treasure); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "dat/magic.cmp", &len)) != NULL) {
            (void)div_magic_cmp_parse(buf, len, &out->magic); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "main/startup/static/books.000", &len)) != NULL) {
            (void)div_books000_parse(buf, len, &out->books); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "main/startup/telpstates.000", &len)) != NULL) {
            (void)div_telpstates_parse(buf, len, &out->telpstates); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "main/startup/quest_log.000", &len)) != NULL) {
            (void)div_quest_log_parse_full(buf, len, &out->quest_log); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "dat/props.000", &len)) != NULL) {
            (void)div_props_parse(buf, len, &out->props); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "main/startup/dialogs.000", &len)) != NULL) {
            (void)div_dialogs000_parse(buf, len, &out->dialogs000); free(buf);
        }
    } else {
        if ((buf = rd_load_rel(data_dir, "Common/modifiers.txt", &len)) != NULL) {
            (void)div_modifiers_parse((const char *)buf, len, &out->modifiers); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "Common/skills.dat", &len)) != NULL) {
            (void)div_bd_skills_parse((const char *)buf, len, &out->bd_skills); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "Common/skillprops.dat", &len)) != NULL) {
            (void)div_skillprops_parse((const char *)buf, len, &out->skillprops); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "Common/magic.dat", &len)) != NULL) {
            (void)div_magic_dat_parse((const char *)buf, len, &out->magic); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "Common/alignment.dat", &len)) != NULL) {
            (void)div_alignment_parse((const char *)buf, len, &out->alignments); free(buf);
        }
        uint32_t act = act_or_map >= 1u && act_or_map <= 5u ? act_or_map : 1u;
        char rel[128];
        snprintf(rel, sizeof(rel), "Acts/Act%u/Dat/bf_config.txt", (unsigned)act);
        if ((buf = rd_load_rel(data_dir, rel, &len)) != NULL) {
            (void)div_bf_config_parse((const char *)buf, len, &out->bf_config); free(buf);
        }
        snprintf(rel, sizeof(rel), "Acts/Act%u/Dat/bf_dgen_layout.txt", (unsigned)act);
        if ((buf = rd_load_rel(data_dir, rel, &len)) != NULL) {
            (void)div_bf_dgen_parse((const char *)buf, len, &out->bf_config); free(buf);
        }
        snprintf(rel, sizeof(rel), "Acts/Act%u/Dat/monstergen.dat", (unsigned)act);
        if ((buf = rd_load_rel(data_dir, rel, &len)) != NULL) {
            (void)div_monstergen_parse((const char *)buf, len, &out->monstergen); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "Common/props.000", &len)) != NULL) {
            (void)div_props_parse(buf, len, &out->props); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "Common/itemgen.txt", &len)) != NULL) {
            (void)div_itemgen_parse((const char *)buf, len, &out->itemgen); free(buf);
        }
        if ((buf = rd_load_rel(data_dir, "Common/books.txt", &len)) != NULL) {
            (void)div_books_parse((const char *)buf, len, &out->books); free(buf);
        }
        snprintf(rel, sizeof(rel), "Acts/Act%u/Dynamic/osiobjects.000", (unsigned)act);
        if ((buf = rd_load_rel(data_dir, rel, &len)) != NULL) {
            (void)div_osiobjects_parse(buf, len, &out->osiobjects); free(buf);
        }
        snprintf(rel, sizeof(rel), "Acts/Act%u/Dat/location.000", (unsigned)act);
        if ((buf = rd_load_rel(data_dir, rel, &len)) != NULL) {
            (void)div_locations_parse(buf, len, &out->locations); free(buf);
        }
        snprintf(rel, sizeof(rel), "Acts/Act%u/Dat/region.000", (unsigned)act);
        if ((buf = rd_load_rel(data_dir, rel, &len)) != NULL) {
            (void)div_regions_parse(buf, len, &out->regions); free(buf);
        }
        snprintf(rel, sizeof(rel), "Acts/Act%u/Dat/Traps.dat", (unsigned)act);
        if ((buf = rd_load_rel(data_dir, rel, &len)) != NULL) {
            (void)div_traps_dat_parse((const char *)buf, len, &out->traps); free(buf);
        }
    }
    return DIV_OK;
}

void div_retail_data_free(div_retail_data_t *d)
{
    if (!d) return;
    div_treasure_free(&d->treasure);
    div_modifiers_free(&d->modifiers);
    div_bf_config_free(&d->bf_config);
    div_monstergen_free(&d->monstergen);
    div_telpstates_free(&d->telpstates);
    div_quest_log_free(&d->quest_log);
    div_props_free(&d->props);
    div_osiobjects_free(&d->osiobjects);
    div_locations_free(&d->locations);
    div_regions_free(&d->regions);
    div_traps_free(&d->traps);
    div_itemgen_free(&d->itemgen);
    div_books_free(&d->books);
    div_dialogs000_free(&d->dialogs000);
    div_magic_free(&d->magic);
    div_bd_skills_free(&d->bd_skills);
    div_props_free(&d->skillprops);
    div_alignment_free(&d->alignments);
    memset(d, 0, sizeof(*d));
}
