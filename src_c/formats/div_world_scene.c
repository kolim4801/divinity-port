/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/formats.h"
#include "../app/div_world_sim.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <dirent.h>
#endif

#define PATH_CAP 4096
#define SECTORS 1024u
#define TILES 512u
#define SHROUD_SIZE (1u + 513u * 1025u)
#define OBJECT_ID_LIMIT (1u << 20)
#define MAX_WORLD_SIZE (256ULL * 1024ULL * 1024ULL)
#define MAX_SHROUD_SIZE (4ULL * 1024ULL * 1024ULL)
#define MAX_OBJECTS_SIZE ((uint64_t)OBJECT_ID_LIMIT * sizeof(world_object_disk_t))
#define MAX_META_SIZE (16ULL * 1024ULL * 1024ULL)
enum { WORLD_WIDTH = 512 * 64, WORLD_HEIGHT = 1024 * 64 };
enum { STATIC_GROUND_LAYER = 0x01000000u, WORLD_OBJECT_HIDDEN = 0x20000000u };
enum layer_kind { LAYER_WORLD, LAYER_SHROUD, LAYER_OBJECTS };
enum { HERO_BIC_SLOTS = 16, HERO_SPRITE_SLOTS = 64, HERO_PARTS = 5, HERO_DIRECTIONS = 20 };
#define HERO_IDC_RECORD_SIZE 40u
#define HERO_MAX_UNPACKED (64u * 1024u * 1024u)
#define HERO_MAX_COMPRESSED (32u * 1024u * 1024u)

/* Seven little-endian words, decoded independently of host layout. */
typedef struct { uint8_t words[7][4]; } world_object_disk_t;

typedef struct {
    uint8_t cls, female;
    char part;
    uint32_t start, end;
    uint8_t *unpacked;
    size_t unpacked_len;
    uint32_t *frame_offs, *frame_sizes;
    uint16_t *rx, *ry;
    uint64_t age;
} hero_bic_block_t;

typedef struct {
    div_sprite_rgba_t sprite;
    uint8_t cls, female, anim_state, running, armor_tier, weapon_class, has_shield;
    char anim_code;
    uint32_t dir20, step;
    uint64_t age;
} hero_sprite_slot_t;

struct div_world_scene_state {
    uint8_t *world;
    uint8_t *shroud;
    uint8_t *shroud_orig;
    size_t shroud_len;
    uint8_t *objects_raw, *objects_seen;
    size_t objects_len, objects_count;
    bool has_objects_layer;
    uint32_t current_map_or_act;
    bool is_bd;
    size_t world_len;
    size_t row_offset[1024], row_size[1024];
    div_cpacked_bank_t banks[14];
    bool bank_loaded[14];
    bool bank_tried[14];
    char data_dir[PATH_CAP];
    div_retail_gfx_t *retail_gfx;
    int32_t collide_max_x, collide_max_y;
    int64_t player_wx, player_wy;
    bool has_player_pos;
    uint32_t *st_w0, *st_w1, *st_w7;
    size_t obj_def_count;
    div_world_sector_t sectors[12];
    uint64_t ages[12], clock;
    bool hero_key_valid;
    uint8_t hero_key_cls, hero_key_female;
    div_dd1_hero_bank_t hero_key_bank;
    hero_bic_block_t hero_bic[HERO_BIC_SLOTS];
    uint64_t hero_bic_clock;
    hero_sprite_slot_t hero[HERO_SPRITE_SLOTS];
    uint64_t hero_clock;
    bool dense_scanned, dense_valid;
    uint32_t dense_x, dense_y, dense_count;
};

static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t u32(const uint8_t *p) { return (uint32_t)u16(p) | (uint32_t)u16(p + 2) << 16; }
static int16_t i16(const uint8_t *p) { uint16_t v = u16(p); return v <= INT16_MAX ? (int16_t)v : (int16_t)((int32_t)v - 65536); }

div_status_t div_dd1_hero_key_parse(div_dd1_hero_bank_t *bank, const char *text, size_t len)
{
    if (!bank || (!text && len)) return DIV_ERR_INVALID;
    memset(bank, 0, sizeof *bank);
    size_t pos = 0;
    while (pos < len) {
        size_t end = pos;
        while (end < len && text[end] != '\n' && text[end] != '\r') ++end;
        size_t p = pos;
        while (p < end && (text[p] == ' ' || text[p] == '\t')) ++p;
        if (pos == 0 && end - p >= 8 && tolower((unsigned char)text[p]) == 'm' &&
            tolower((unsigned char)text[p + 1]) == 'a' && tolower((unsigned char)text[p + 2]) == 'x' &&
            text[p + 3] == ' ' && tolower((unsigned char)text[p + 4]) == 's' &&
            tolower((unsigned char)text[p + 5]) == 'i' && tolower((unsigned char)text[p + 6]) == 'z' &&
            tolower((unsigned char)text[p + 7]) == 'e') {
            pos = end;
            while (pos < len && (text[pos] == '\n' || text[pos] == '\r')) ++pos;
            continue;
        }
        if (p < end) {
            if (bank->count == DIV_DD1_HERO_KEY_MAX) return DIV_ERR_BOUNDS;
            div_dd1_hero_key_t entry = {{0}, 0, 0};
            size_t n = 0;
            while (p < end && text[p] != ',') {
                unsigned char c = (unsigned char)text[p++];
                if (c < 33 || c > 126 || n + 1 >= sizeof entry.tag) return DIV_ERR_INVALID;
                entry.tag[n++] = (char)c;
            }
            if (!n || p == end) return DIV_ERR_INVALID;
            ++p;
            uint32_t *values[2] = {&entry.start, &entry.end};
            for (unsigned i = 0; i < 2; ++i) {
                while (p < end && (text[p] == ' ' || text[p] == '\t')) ++p;
                if (p == end || text[p] < '0' || text[p] > '9') return DIV_ERR_INVALID;
                while (p < end && text[p] >= '0' && text[p] <= '9') {
                    unsigned digit = (unsigned)(text[p++] - '0');
                    if (*values[i] > (UINT32_MAX - digit) / 10u) return DIV_ERR_BOUNDS;
                    *values[i] = *values[i] * 10u + digit;
                }
                while (p < end && (text[p] == ' ' || text[p] == '\t')) ++p;
                if (i == 0 && (p == end || text[p++] != ',')) return DIV_ERR_INVALID;
            }
            if (p != end || entry.end < entry.start) return DIV_ERR_INVALID;
            bank->keys[bank->count++] = entry;
        }
        pos = end;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r')) ++pos;
    }
    return DIV_OK;
}

static bool resolve(char out[PATH_CAP], const char *root, const char *rel);
static bool read_file(const char *path, uint8_t **out, size_t *len, uint64_t max_bytes);

static bool hero_path(char out[PATH_CAP], const char *prefix, const char *suffix)
{
    char path[PATH_CAP], dir[PATH_CAP];
    int n = snprintf(path, sizeof path, "%s%s", prefix, suffix);
    if (n < 0 || (size_t)n >= sizeof path) return false;
    char *slash = strrchr(path, '/');
#ifdef _WIN32
    char *back = strrchr(path, '\\');
    if (back && (!slash || back > slash)) slash = back;
#endif
    const char *name = path;
    if (slash) {
        size_t len = (size_t)(slash - path);
        if (!len) len = 1;
        memcpy(dir, path, len); dir[len] = '\0'; name = slash + 1;
    } else strcpy(dir, ".");
    return resolve(out, dir, name);
}

static div_status_t hero_bic_unpack(const char *prefix, char part, uint32_t offset,
                                   size_t total, uint8_t **out)
{
#if LONG_MAX < UINT32_MAX
    if (offset > (uint32_t)LONG_MAX) return DIV_ERR_BOUNDS;
#endif
    char path[PATH_CAP], suffix[8];
    snprintf(suffix, sizeof suffix, "%c.bic", part);
    if (!hero_path(path, prefix, suffix)) return DIV_ERR_INVALID;
    FILE *f = fopen(path, "rb");
    if (!f) return DIV_ERR_INVALID;
    uint8_t header[4];
    bool ok = fseek(f, (long)offset, SEEK_SET) == 0 &&
              fread(header, 1, sizeof header, f) == sizeof header;
    uint32_t comp_size = ok ? u32(header) : 0;
    if (!comp_size || comp_size > HERO_MAX_COMPRESSED) {
        fclose(f);
        return DIV_ERR_BOUNDS;
    }

    uint8_t *compressed = malloc(comp_size), *unpacked = malloc(total);
    div_status_t status = DIV_ERR_INTERNAL;
    if (compressed && unpacked) {
        status = DIV_ERR_BOUNDS;
        if (fread(compressed, 1, comp_size, f) == comp_size) {
            size_t written = 0;
            status = div_lzo1x_decompress(compressed, comp_size, unpacked, total, &written);
            if (status == DIV_OK && written != total) status = DIV_ERR_INVALID;
        }
    }
    fclose(f);
    free(compressed);
    if (status == DIV_OK) *out = unpacked;
    else free(unpacked);
    return status;
}

div_status_t div_dd1_hero_sprite_load(const char *prefix, char part, uint32_t index,
                                       uint8_t record[40], uint8_t **data, size_t *data_size)
{
    if (data) *data = NULL;
    if (data_size) *data_size = 0;
    if (!prefix || !record || !data || !data_size || part < 'A' || part > 'E') return DIV_ERR_INVALID;
    memset(record, 0, 40);
    char path[PATH_CAP], suffix[8]; uint8_t *key = NULL, *unpacked = NULL;
    size_t key_len = 0, total = 0, frame_off = 0, frame_size = 0;
    div_status_t status = DIV_ERR_INVALID;
    div_dd1_hero_bank_t bank;
    if (!hero_path(path, prefix, ".key") || !read_file(path, &key, &key_len, 256u * 1024u)) goto done;
    status = div_dd1_hero_key_parse(&bank, (const char *)key, key_len);
    if (status != DIV_OK) goto done;
    const div_dd1_hero_key_t *entry = NULL; char current = 'A';
    for (size_t k = 0; k < bank.count; ++k) {
        if (k && bank.keys[k].start == 0) ++current;
        if (current == part && index >= bank.keys[k].start && index < bank.keys[k].end) { entry = &bank.keys[k]; break; }
    }
    status = DIV_ERR_INVALID;
    if (!entry || (uint64_t)entry->start * HERO_IDC_RECORD_SIZE > LONG_MAX ||
        entry->end - entry->start > HERO_MAX_UNPACKED / HERO_IDC_RECORD_SIZE) goto done;
    snprintf(suffix, sizeof suffix, "%c.idc", part);
    if (!hero_path(path, prefix, suffix)) goto done;
    FILE *f = fopen(path, "rb"); if (!f) goto done;
    bool ok = fseek(f, (long)((uint64_t)entry->start * HERO_IDC_RECORD_SIZE), SEEK_SET) == 0;
    uint32_t offset = 0; uint8_t rec[HERO_IDC_RECORD_SIZE];
    for (uint32_t i = entry->start; ok && i < entry->end; ++i) {
        if (fread(rec, 1, sizeof rec, f) != sizeof rec) { ok = false; break; }
        if (i == entry->start) offset = u32(rec);
        uint32_t size = u32(rec + 4);
        if (size > HERO_MAX_UNPACKED - total) { ok = false; break; }
        if (i == index) { memcpy(record, rec, sizeof rec); frame_off = total; frame_size = size; }
        total += size;
    }
    fclose(f);
    status = DIV_ERR_BOUNDS;
    if (!ok || !total || !frame_size) goto done;
    status = hero_bic_unpack(prefix, part, offset, total, &unpacked);
    if (status != DIV_OK) goto done;
    *data = malloc(frame_size);
    if (!*data) { status = DIV_ERR_INTERNAL; goto done; }
    memcpy(*data, unpacked + frame_off, frame_size); *data_size = frame_size;
    status = DIV_OK;
done:
    free(key); free(unpacked);
    if (status != DIV_OK) memset(record, 0, 40);
    return status;
}

div_status_t div_dd1_hero_decode_frame_rgba(const uint8_t *frame, size_t len, div_sprite_rgba_t *out_sprite)
{
    if (!out_sprite) return DIV_ERR_INVALID;
    memset(out_sprite, 0, sizeof *out_sprite);
    if (!frame || len < 12 || u32(frame) != len) return DIV_ERR_INVALID;
    size_t pixel = u32(frame + 4), w = u16(frame + 8), h = u16(frame + 10), pos = 12;
    if (pixel > len || pixel < 12 || !w || !h || w > 512 || h > 512) return DIV_ERR_INVALID;
    uint8_t *rgba = calloc(w * h, 4);
    if (!rgba) return DIV_ERR_INTERNAL;
    for (size_t y = 0; y < h; ++y) {
        if (pos > pixel || pixel - pos < 2) goto invalid;
        size_t runs = u16(frame + pos); pos += 2;
        if (!runs) continue;
        if (pixel - pos < 4 || runs > (pixel - pos - 4) / 4) goto invalid;
        size_t off = u32(frame + pos); pos += 4;
        if (off > len - pixel) goto invalid;
        size_t pp = pixel + off;
        for (size_t r = 0; r < runs; ++r) {
            size_t x = u16(frame + pos), count = u16(frame + pos + 2); pos += 4;
            if (x > w || count > w - x || count > (len - pp) / 2) goto invalid;
            for (size_t k = 0; k < count; ++k) {
                uint16_t p = u16(frame + pp); pp += 2;
                uint8_t *dst = rgba + (y * w + x + k) * 4;
                unsigned red = p >> 11, green = (p >> 5) & 63u, blue = p & 31u;
                dst[0] = (uint8_t)((red << 3) | (red >> 2));
                dst[1] = (uint8_t)((green << 2) | (green >> 4));
                dst[2] = (uint8_t)((blue << 3) | (blue >> 2)); dst[3] = 255;
            }
        }
        if (pixel - pos < 2 || u16(frame + pos) != runs) goto invalid;
        pos += 2;
    }
    out_sprite->width = (uint32_t)w; out_sprite->height = (uint32_t)h;
    out_sprite->rgba = rgba; out_sprite->rgba_size = w * h * 4;
    return DIV_OK;
invalid:
    free(rgba); return DIV_ERR_INVALID;
}

static bool valid_world_buffer(const uint8_t *buf, size_t len, struct div_world_scene_state *s)
{
    enum { MIN_ROW_SIZE = 512 * 2 + 16 };
    size_t row_off[1024] = {0}, row_sz[1024] = {0}, sorted[1024];
    if (len < 4096u) return false;
    size_t nrows = 0;
    for (size_t i = 0; i < 1024u; ++i) {
        size_t offset = u32(buf + i * 4u);
        if (!offset) continue;
        if (len < 4096u + MIN_ROW_SIZE || offset < 4096u ||
            offset > len - MIN_ROW_SIZE) return false;
        row_off[i] = offset;
        size_t j = nrows++;
        while (j && sorted[j - 1] > offset) { sorted[j] = sorted[j - 1]; --j; }
        sorted[j] = offset;
    }
    if (!nrows) {
        /* All-zero row table represents a valid empty map; non-zero junk fails row/tile checks. */
        if (s) {
            memset(s->row_offset, 0, sizeof s->row_offset);
            memset(s->row_size, 0, sizeof s->row_size);
        }
        return true;
    }
    for (size_t i = 1; i < nrows; ++i)
        if (sorted[i] != sorted[i - 1] && sorted[i] - sorted[i - 1] < MIN_ROW_SIZE) return false;
    for (size_t y = 0; y < 1024u; ++y) {
        size_t base = row_off[y];
        if (!base) continue;
        size_t i = 0;
        while (i < nrows && sorted[i] <= base) ++i;
        size_t rsz = (i < nrows ? sorted[i] : len) - base;
        row_sz[y] = rsz;
        if (rsz < 1024u) return false;
        for (size_t x = 0; x < 512u; ++x) {
            size_t rel = u16(buf + base + x * 2u);
            if (rel > rsz - 1024u || rsz - 1024u - rel < 16u) return false;
            size_t pos = base + 1024u + rel;
            if ((size_t)buf[pos + 6u] > (base + rsz - (pos + 16u)) / 8u) return false;
        }
    }
    if (s) {
        memcpy(s->row_offset, row_off, sizeof row_off);
        memcpy(s->row_size, row_sz, sizeof row_sz);
    }
    return true;
}

/* Resolve each component separately, preserving the spelling on disk. */
static bool resolve(char out[PATH_CAP], const char *root, const char *rel)
{
    size_t n = strlen(root);
    if (!n || n >= PATH_CAP) return false;
    memcpy(out, root, n + 1);
    while (*rel) {
        while (*rel == '/' || *rel == '\\') ++rel;
        if (!*rel) break;
        const char *end = rel;
        while (*end && *end != '/' && *end != '\\') ++end;
        size_t len = (size_t)(end - rel);
        if (!len || len >= PATH_CAP || (len == 1 && rel[0] == '.') ||
            (len == 2 && rel[0] == '.' && rel[1] == '.')) return false;
        const char *name = rel;
#ifndef _WIN32
        char found[PATH_CAP];
        DIR *dir = opendir(out);
        if (!dir) return false;
        bool match = false;
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            size_t k = strlen(entry->d_name), i = 0;
            if (k != len) continue;
            while (i < len && tolower((unsigned char)entry->d_name[i]) ==
                              tolower((unsigned char)rel[i])) ++i;
            if (i == len) { memcpy(found, entry->d_name, len + 1); match = true; break; }
        }
        closedir(dir);
        if (!match) return false;
        name = found;
#endif
        if (n + len + 2 > PATH_CAP) return false;
        if (n && out[n - 1] != '/' && out[n - 1] != '\\') out[n++] = '/';
        memcpy(out + n, name, len); n += len; out[n] = '\0';
        rel = end;
    }
    return true;
}

static bool read_file(const char *path, uint8_t **out, size_t *len, uint64_t max_bytes)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long size = ftell(f);
    if (size < 0 || (uint64_t)size > max_bytes || (uintmax_t)size > SIZE_MAX ||
        fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    uint8_t *p = malloc(size ? (size_t)size : 1u);
    if (!p) { fclose(f); return false; }
    bool ok = fread(p, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    if (!ok) { free(p); return false; }
    *out = p; *len = (size_t)size; return true;
}

static const div_dd1_hero_bank_t *hero_get_key_bank(struct div_world_scene_state *s,
                                                   uint8_t cls, bool is_female, const char *prefix)
{
    if (s->hero_key_valid && s->hero_key_cls == cls && s->hero_key_female == is_female)
        return &s->hero_key_bank;

    char path[PATH_CAP];
    if (!hero_path(path, prefix, ".key")) return NULL;
    uint8_t *text = NULL;
    size_t len = 0;
    if (!read_file(path, &text, &len, 256u * 1024u)) return NULL;
    s->hero_key_valid = false;
    div_status_t status = div_dd1_hero_key_parse(&s->hero_key_bank, (const char *)text, len);
    free(text);
    if (status != DIV_OK) return NULL;

    s->hero_key_cls = cls;
    s->hero_key_female = is_female;
    s->hero_key_valid = true;
    return &s->hero_key_bank;
}

static void hero_bic_clear(hero_bic_block_t *block)
{
    free(block->unpacked);
    free(block->frame_offs);
    free(block->frame_sizes);
    free(block->rx);
    free(block->ry);
    *block = (hero_bic_block_t){0};
}

static hero_bic_block_t *hero_load_bic_block(struct div_world_scene_state *s, const char *prefix,
                                            uint8_t cls, bool is_female, char part,
                                            uint32_t start, uint32_t end)
{
    hero_bic_block_t *slot = &s->hero_bic[0];
    for (size_t i = 0; i < HERO_BIC_SLOTS; ++i) {
        hero_bic_block_t *block = &s->hero_bic[i];
        if (block->unpacked && block->cls == cls && block->female == is_female &&
            block->part == part && block->start == start && block->end == end) {
            block->age = ++s->hero_bic_clock;
            return block;
        }
        if (block->age < slot->age) slot = block;
    }
    hero_bic_clear(slot);

    uint64_t idc_offset = (uint64_t)start * HERO_IDC_RECORD_SIZE;
    if (end <= start || end - start > HERO_MAX_UNPACKED / HERO_IDC_RECORD_SIZE ||
        idc_offset > LONG_MAX) return NULL;
    size_t count = end - start;
    char path[PATH_CAP], suffix[8];
    snprintf(suffix, sizeof suffix, "%c.idc", part);
    if (!hero_path(path, prefix, suffix)) return NULL;

    slot->frame_offs = malloc(count * sizeof *slot->frame_offs);
    slot->frame_sizes = malloc(count * sizeof *slot->frame_sizes);
    slot->rx = malloc(count * sizeof *slot->rx);
    slot->ry = malloc(count * sizeof *slot->ry);
    if (!slot->frame_offs || !slot->frame_sizes || !slot->rx || !slot->ry) goto fail;

    FILE *f = fopen(path, "rb");
    if (!f) goto fail;
    bool ok = fseek(f, (long)idc_offset, SEEK_SET) == 0;
    size_t total = 0;
    uint32_t offset = 0;
    for (size_t i = 0; ok && i < count; ++i) {
        uint8_t record[HERO_IDC_RECORD_SIZE];
        if (fread(record, 1, sizeof record, f) != sizeof record) {
            ok = false;
            break;
        }
        if (i == 0) offset = u32(record);
        uint32_t size = u32(record + 4);
        if (size > HERO_MAX_UNPACKED - total) {
            ok = false;
            break;
        }
        slot->frame_offs[i] = (uint32_t)total;
        slot->frame_sizes[i] = size;
        slot->rx[i] = u16(record + 8);
        slot->ry[i] = u16(record + 10);
        total += size;
    }
    fclose(f);
    if (!ok || !total || hero_bic_unpack(prefix, part, offset, total, &slot->unpacked) != DIV_OK)
        goto fail;

    slot->cls = cls;
    slot->female = is_female;
    slot->part = part;
    slot->start = start;
    slot->end = end;
    slot->unpacked_len = total;
    slot->age = ++s->hero_bic_clock;
    return slot;

fail:
    hero_bic_clear(slot);
    return NULL;
}

static const div_dd1_hero_key_t *hero_find_key_entry(const div_dd1_hero_bank_t *bank,
                                                   char part, char anim_code, char pref_var)
{
    const div_dd1_hero_key_t *first = NULL;
    int current_part = 'A';
    for (size_t k = 0; k < bank->count; ++k) {
        const div_dd1_hero_key_t *entry = &bank->keys[k];
        if (k > 0 && entry->start == 0) ++current_part;
        if (current_part > part) break;
        if (current_part != part || entry->end <= entry->start ||
            toupper((unsigned char)entry->tag[1]) != anim_code ||
            toupper((unsigned char)entry->tag[2]) != part) continue;
        if (!pref_var || toupper((unsigned char)entry->tag[3]) == toupper((unsigned char)pref_var))
            return entry;
        if (!first) first = entry;
    }
    return first;
}

static int16_t hero_pivot(int32_t value)
{
    if (value < INT16_MIN) return INT16_MIN;
    if (value > INT16_MAX) return INT16_MAX;
    return (int16_t)value;
}

const div_sprite_rgba_t *div_world_scene_dd1_hero_sprite_ex(
    div_world_scene_t *scene, uint8_t hero_class, bool is_female,
    uint8_t anim_state, bool running, float yaw_rad,
    uint8_t armor_tier, uint8_t weapon_class, bool has_shield, float anim_time)
{
    if (!scene || !scene->state || scene->state->is_bd) return NULL;
    struct div_world_scene_state *s = scene->state;
    static const char *const classes[] = {"war", "wiz", "sur"};
    static const int16_t feet[][2][2] = {
        {{114, 153}, {108, 146}},
        {{113, 194}, {108, 179}},
        {{113, 153}, {108, 146}},
    };
    static const char weapon_variants[] = {
        [DIV_WPN_SWORD] = 'B', [DIV_WPN_AXE] = 'G', [DIV_WPN_SPEAR] = 'A',
        [DIV_WPN_BOW] = 'N', [DIV_WPN_CROSSBOW] = 'O', [DIV_WPN_STAFF] = 'I',
        [DIV_WPN_DAGGER] = 'D', [DIV_WPN_CLUB] = 'M',
    };
    uint8_t cls = hero_class == 1 ? 1 : hero_class == 2 ? 2 : 0;
    if (armor_tier > 3) armor_tier = 3;
    char prefix[PATH_CAP];
    int n = snprintf(prefix, sizeof prefix, "%s/static/heroes/%s%c",
                     s->data_dir, classes[cls], is_female ? 'f' : 'm');
    if (n < 0 || (size_t)n >= sizeof prefix) return NULL;
    const div_dd1_hero_bank_t *bank = hero_get_key_bank(s, cls, is_female, prefix);
    if (!bank) return NULL;

    char anim_code;
    double fps = 10.0;
    switch (anim_state) {
    case 1:
        anim_code = running ? 'C' : 'A';
        fps = running ? 28.0 : 24.0;
        break;
    case 2:
        switch (weapon_class) {
        case DIV_WPN_UNARMED: anim_code = 'Q'; break;
        case DIV_WPN_BOW: anim_code = 'W'; break;
        case DIV_WPN_CROSSBOW: anim_code = 'Y'; break;
        case DIV_WPN_SPEAR: anim_code = 'I'; break;
        case DIV_WPN_STAFF: anim_code = 'S'; break;
        case DIV_WPN_SWORD:
        case DIV_WPN_AXE:
        case DIV_WPN_DAGGER:
        case DIV_WPN_CLUB: anim_code = 'K'; break;
        default: anim_code = 'I'; break;
        }
        fps = 24.0;
        break;
    case 3: anim_code = 'E'; break;
    case 4: anim_code = 'D'; break;
    case 5: anim_code = 'F'; break;
    default: anim_code = 'B'; break;
    }

    double y = isfinite(yaw_rad) ? (double)yaw_rad : 1.5707963267948966;
    double ang = atan2(-cos(y), -sin(y)); /* 0=N, +pi/2=W, pi=S, -pi/2=E */
    int direction = (int)floor(ang * (10.0 / 3.14159265358979323846) + 0.5);
    uint32_t dir20 = (uint32_t)((direction + HERO_DIRECTIONS) % HERO_DIRECTIONS);
    const char variants[HERO_PARTS] = {
        (char)('0' + (armor_tier > 2 ? 2 : armor_tier)),
        (char)('0' + armor_tier),
        weapon_class < sizeof weapon_variants ? weapon_variants[weapon_class] : 0,
        (char)('0' + armor_tier),
        armor_tier >= 2 ? '2' : '1',
    };
    bool show_shield = has_shield && anim_code != 'E' &&
        (weapon_class == DIV_WPN_SWORD || weapon_class == DIV_WPN_AXE ||
         weapon_class == DIV_WPN_DAGGER || weapon_class == DIV_WPN_CLUB);
    const div_dd1_hero_key_t *entries[HERO_PARTS] = {0};
    for (size_t i = 0; i < HERO_PARTS; ++i) {
        char part = (char)('A' + i);
        if (part == 'C' && (anim_code == 'E' || weapon_class == DIV_WPN_UNARMED)) continue;
        if (part == 'E' && !show_shield) continue;
        entries[i] = hero_find_key_entry(bank, part, anim_code, variants[i]);
        if (!entries[i] && anim_code == 'Y')
            entries[i] = hero_find_key_entry(bank, part, 'W', variants[i]);
        if (!entries[i] && (part == 'A' || part == 'B' || part == 'D'))
            entries[i] = hero_find_key_entry(bank, part, 'B', variants[i]);
    }
    const div_dd1_hero_key_t *base_entry = entries[0] ? entries[0] :
                                          entries[1] ? entries[1] : entries[3];
    if (!base_entry) return NULL;

    uint32_t base_count = base_entry->end - base_entry->start;
    uint32_t per_dir = base_count / HERO_DIRECTIONS;
    if (!per_dir) per_dir = 1;
    double ticks = isfinite(anim_time) && anim_time > 0.0f ? floor((double)anim_time * fps) : 0.0;
    uint32_t step = anim_state == 3
        ? (ticks >= (double)(per_dir - 1u) ? per_dir - 1u : (uint32_t)ticks)
        : (uint32_t)fmod(ticks, (double)per_dir);
    hero_sprite_slot_t *slot = &s->hero[0];
    for (size_t i = 0; i < HERO_SPRITE_SLOTS; ++i) {
        hero_sprite_slot_t *frame = &s->hero[i];
        if (frame->sprite.rgba && frame->cls == cls && frame->female == is_female &&
            frame->anim_state == anim_state && frame->running == running &&
            frame->armor_tier == armor_tier && frame->weapon_class == weapon_class &&
            frame->has_shield == has_shield && frame->anim_code == anim_code &&
            frame->dir20 == dir20 && frame->step == step) {
            frame->age = ++s->hero_clock;
            return &frame->sprite;
        }
        if (frame->age < slot->age) slot = frame;
    }

    div_sprite_rgba_t part_sp[HERO_PARTS] = {0};
    uint16_t part_rx[HERO_PARTS] = {0}, part_ry[HERO_PARTS] = {0};
    int32_t min_x = INT32_MAX, min_y = INT32_MAX, max_x = 0, max_y = 0;
    for (size_t i = 0; i < HERO_PARTS; ++i) {
        const div_dd1_hero_key_t *entry = entries[i];
        if (!entry) continue;
        const hero_bic_block_t *block = hero_load_bic_block(
            s, prefix, cls, is_female, (char)('A' + i), entry->start, entry->end);
        if (!block) continue;

        uint32_t count = entry->end - entry->start;
        uint32_t part_per_dir = count / HERO_DIRECTIONS;
        if (!part_per_dir) part_per_dir = 1;
        uint32_t part_step = anim_state == 3u && step + 1u >= per_dir ? part_per_dir - 1u : (uint32_t)((uint64_t)step * part_per_dir / per_dir);
        if (part_step >= part_per_dir) part_step = part_per_dir - 1u;
        uint64_t rel = (uint64_t)dir20 * part_per_dir + part_step;
        if (rel >= count) rel = count - 1u;
        if (div_dd1_hero_decode_frame_rgba(block->unpacked + block->frame_offs[rel],
                                         block->frame_sizes[rel], &part_sp[i]) != DIV_OK) continue;

        part_rx[i] = block->rx[rel];
        part_ry[i] = block->ry[rel];
        int32_t left = part_rx[i], top = part_ry[i];
        int32_t right = left + (int32_t)part_sp[i].width, bottom = top + (int32_t)part_sp[i].height;
        if (left < min_x) min_x = left;
        if (top < min_y) min_y = top;
        if (right > max_x) max_x = right;
        if (bottom > max_y) max_y = bottom;
    }

    div_sprite_rgba_t sprite = {0};
    if (!part_sp[0].rgba && !part_sp[1].rgba && !part_sp[3].rgba)
        goto done;
    if (max_x <= min_x || max_y <= min_y || max_x - min_x > 512 || max_y - min_y > 512)
        goto done;
    uint32_t cw = (uint32_t)(max_x - min_x), ch = (uint32_t)(max_y - min_y);
    uint8_t *rgba = calloc((size_t)cw * ch, 4u);
    if (!rgba) goto done;
    sprite = (div_sprite_rgba_t){
        .width = cw, .height = ch,
        .pivot_x = hero_pivot(feet[cls][is_female][0] - min_x),
        .pivot_y = hero_pivot(feet[cls][is_female][1] - min_y),
        .rgba = rgba, .rgba_size = (size_t)cw * ch * 4u,
    };
    for (size_t i = 0; i < HERO_PARTS; ++i) {
        const div_sprite_rgba_t *part = &part_sp[i];
        if (!part->rgba) continue;
        size_t dx = (size_t)(part_rx[i] - min_x), dy = (size_t)(part_ry[i] - min_y);
        for (size_t row = 0; row < part->height; ++row) {
            const uint8_t *src = part->rgba + row * part->width * 4u;
            uint8_t *dst = rgba + ((dy + row) * cw + dx) * 4u;
            for (size_t col = 0; col < part->width; ++col, src += 4, dst += 4) {
                if (src[3] > 0) memcpy(dst, src, 4u);
            }
        }
    }

done:
    for (size_t i = 0; i < HERO_PARTS; ++i) div_sprite_free(&part_sp[i]);
    if (!sprite.rgba) return NULL;
    div_sprite_free(&slot->sprite);
    *slot = (hero_sprite_slot_t){
        .sprite = sprite, .cls = cls, .female = is_female, .anim_state = anim_state,
        .running = running, .armor_tier = armor_tier, .weapon_class = weapon_class,
        .has_shield = has_shield, .anim_code = anim_code, .dir20 = dir20, .step = step,
        .age = ++s->hero_clock,
    };
    return &slot->sprite;
}

const div_sprite_rgba_t *div_world_scene_dd1_hero_sprite(div_world_scene_t *scene, uint8_t hero_class,
                                                        bool is_female, uint8_t anim_state,
                                                        uint8_t dir8, float anim_time)
{
    return div_world_scene_dd1_hero_sprite_ex(scene, hero_class, is_female, anim_state, false,
        (float)(dir8 & 7u) * 0.7853981633974483f, 1u, 1u, true, anim_time);
}

void div_world_scene_close(div_world_scene_t *scene)
{
    if (!scene || !scene->state) return;
    struct div_world_scene_state *s = scene->state;
    for (size_t i = 0; i < HERO_SPRITE_SLOTS; ++i) div_sprite_free(&s->hero[i].sprite);
    for (size_t i = 0; i < HERO_BIC_SLOTS; ++i) hero_bic_clear(&s->hero_bic[i]);
    for (size_t i = 0; i < 12; ++i) free(s->sectors[i].obj_pool);
    for (size_t i = 0; i < 14; ++i) div_cpacked_bank_close(&s->banks[i]);
    free(s->objects_seen); free(s->objects_raw);
    free(s->st_w0); free(s->st_w1); free(s->st_w7);
    free(s->shroud_orig); free(s->shroud); free(s->world); free(s); scene->state = NULL;
}

static bool layer_file_size(const char *dir, const char *name, char path[PATH_CAP], uint64_t *size)
{
    if (!resolve(path, dir, name)) return false;
#ifndef _WIN32
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) return false;
#else
    struct _stat64 st;
    if (_stat64(path, &st) != 0 || (st.st_mode & _S_IFMT) != _S_IFREG || st.st_size < 0) return false;
#endif
    *size = (uint64_t)st.st_size;
    return true;
}

static bool layer_size_valid(enum layer_kind kind, uint64_t size)
{
    switch (kind) {
    case LAYER_WORLD: return size >= 4096u && size <= MAX_WORLD_SIZE;
    case LAYER_SHROUD: return size >= SHROUD_SIZE && size <= MAX_SHROUD_SIZE;
    case LAYER_OBJECTS: return size <= MAX_OBJECTS_SIZE && size % sizeof(world_object_disk_t) == 0u;
    }
    return false;
}

static uint64_t layer_max_size(enum layer_kind kind)
{
    switch (kind) {
    case LAYER_WORLD: return MAX_WORLD_SIZE;
    case LAYER_SHROUD: return MAX_SHROUD_SIZE;
    case LAYER_OBJECTS: return MAX_OBJECTS_SIZE;
    }
    return 0;
}

static bool read_layer(const char *root, const char *rel, struct div_world_scene_state *world,
                       uint8_t **out, size_t *len, enum layer_kind kind)
{
    char path[PATH_CAP];
    uint64_t size;
    if (!layer_file_size(root, rel, path, &size) || !layer_size_valid(kind, size) ||
        !read_file(path, out, len, layer_max_size(kind))) return false;
    if (!layer_size_valid(kind, *len) ||
        (kind == LAYER_WORLD && !valid_world_buffer(*out, *len, world)) ||
        (kind == LAYER_SHROUD && (*out)[0] != 1u)) {
        free(*out);
        *out = NULL;
        *len = 0;
        return false;
    }
    return true;
}

static bool try_layer(const char *root, const char *dir, const char *file,
                      struct div_world_scene_state *world, uint8_t **out,
                      size_t *len, enum layer_kind kind)
{
    char rel[128];
    int n = snprintf(rel, sizeof(rel), "%s%s%s", dir, *dir ? "/" : "", file);
    if (n < 0 || (size_t)n >= sizeof(rel) ||
        !read_layer(root, rel, world, out, len, kind)) return false;
    return true;
}

static bool load_world_layer(struct div_world_scene_state *s, const char *data_dir,
                             const char *save_dir, char out_root[PATH_CAP], char out_dir[128],
                             bool *out_world_from_save, bool *out_save_world_rejected)
{
    char file[32], dirs[5][128];
    const char *roots[5];
    size_t count = 0, save_count;
    *out_world_from_save = false;
    *out_save_world_rejected = false;
    (void)snprintf(file, sizeof(file), "world.x%u", s->is_bd ? 0u : (unsigned)s->current_map_or_act);
    if (save_dir && *save_dir) {
        if (s->is_bd) {
            roots[count] = save_dir;
            (void)snprintf(dirs[count++], sizeof(dirs[0]), "Act%u", (unsigned)s->current_map_or_act);
            roots[count] = save_dir;
            (void)snprintf(dirs[count++], sizeof(dirs[0]), "Act%u/Dynamic", (unsigned)s->current_map_or_act);
        }
        if (!s->is_bd || s->current_map_or_act == 1u) {
            roots[count] = save_dir;
            dirs[count++][0] = '\0';
        }
    }
    save_count = count;
    if (s->is_bd) {
        roots[count] = data_dir;
        (void)snprintf(dirs[count++], sizeof(dirs[0]), "savegames/BD_ACT%u_START", (unsigned)s->current_map_or_act);
        roots[count] = data_dir;
        (void)snprintf(dirs[count++], sizeof(dirs[0]), "Acts/Act%u/Dynamic", (unsigned)s->current_map_or_act);
    } else {
        roots[count] = data_dir;
        (void)snprintf(dirs[count++], sizeof(dirs[0]), "main/startup");
    }
    for (size_t i = 0; i < count; ++i) {
        if (try_layer(roots[i], dirs[i], file, s, &s->world, &s->world_len, LAYER_WORLD)) {
            size_t dlen = strlen(dirs[i]);
            if (dlen >= 128u || strlen(roots[i]) >= PATH_CAP) return false;
            memcpy(out_root, roots[i], strlen(roots[i]) + 1u);
            memcpy(out_dir, dirs[i], dlen + 1u);
            *out_world_from_save = i < save_count;
            return true;
        }
        if (i < save_count) {
            char rel[128], path[PATH_CAP];
            int n = snprintf(rel, sizeof(rel), "%s%s%s", dirs[i], *dirs[i] ? "/" : "", file);
            if (n >= 0 && (size_t)n < sizeof(rel) && resolve(path, roots[i], rel))
                *out_save_world_rejected = true;
        }
    }
    return false;
}

bool div_world_scene_load_door_bitset(const char *data_dir, bool is_bd, uint32_t map_or_act,
                                      const char *save_dir, uint8_t **out_bits, uint32_t *out_count)
{
    if (!out_bits || !out_count) return false;
    *out_bits = NULL; *out_count = 0u;
    if (!data_dir || !*data_dir || map_or_act > (is_bd ? 5u : 4u)) return false;
    uint32_t eff_map = is_bd && !map_or_act ? 1u : map_or_act;
    char path[PATH_CAP], world_root[PATH_CAP], world_dir[128], file[32];
    bool world_from_save, save_world_rejected;
    uint64_t size;
    uint8_t *defs = NULL, *obj_raw = NULL;
    size_t defs_len = 0u, obj_len = 0u;
    if (!layer_file_size(data_dir, "static/objects.000", path, &size) || size > MAX_META_SIZE ||
        !read_file(path, &defs, &defs_len, MAX_META_SIZE)) return false;
    size_t def_count = defs_len / 148u;
    if (!def_count) { free(defs); return false; }
    struct div_world_scene_state *tmp = calloc(1, sizeof *tmp);
    if (!tmp) { free(defs); return false; }
    tmp->is_bd = is_bd;
    tmp->current_map_or_act = eff_map;
    if (!load_world_layer(tmp, data_dir, save_dir, world_root, world_dir,
                          &world_from_save, &save_world_rejected)) {
        free(defs); free(tmp->world); free(tmp); return false;
    }
    free(tmp->world); free(tmp);
    (void)snprintf(file, sizeof(file), "objects.x%u", is_bd ? 0u : (unsigned)eff_map);
    (void)try_layer(world_root, world_dir, file, NULL, &obj_raw, &obj_len, LAYER_OBJECTS);
    size_t obj_count = obj_len / sizeof(world_object_disk_t);
    size_t ids = obj_count < OBJECT_ID_LIMIT ? obj_count : OBJECT_ID_LIMIT;
    if (!ids) { free(defs); free(obj_raw); return false; }
    uint8_t *bits = calloc((ids + 7u) / 8u, 1u);
    if (!bits) { free(defs); free(obj_raw); return false; }
    for (size_t id = 0u; id < ids; ++id) {
        const uint8_t *r = obj_raw + id * sizeof(world_object_disk_t);
        uint32_t static_def_id = u32(r + 24) >> 16;
        if (static_def_id < def_count && (u32(defs + static_def_id * 148u) & 0x00000002u))
            bits[id >> 3] |= (uint8_t)(1u << (id & 7u));
    }
    free(defs); free(obj_raw);
    *out_bits = bits; *out_count = (uint32_t)ids;
    return true;
}

div_status_t div_world_scene_open(div_world_scene_t *scene, const char *data_dir,
                                   bool is_bd, const char *save_dir)
{
    return div_world_scene_open_map(scene, data_dir, is_bd, 0, save_dir);
}

div_status_t div_world_scene_open_map(div_world_scene_t *scene, const char *data_dir,
                                      bool is_bd, uint32_t map_or_act, const char *save_dir)
{
    if (!scene) return DIV_ERR_INVALID;
    scene->state = NULL;
    if (!data_dir || !*data_dir || map_or_act > (is_bd ? 5u : 4u)) return DIV_ERR_INVALID;
    struct div_world_scene_state *s = calloc(1, sizeof(*s));
    if (!s) return DIV_ERR_INTERNAL;
    scene->state = s;
    char path[PATH_CAP], idx[PATH_CAP], blob[PATH_CAP], rel[128];
    char world_root[PATH_CAP], world_dir[128];
    char file[32];
    bool world_from_save, save_world_rejected;
    s->is_bd = is_bd;
    s->current_map_or_act = is_bd && !map_or_act ? 1u : map_or_act;
    /* Objects always match the winning world dir. Shroud matches the winning world dir (no stock shroud on saved worlds), except exploration-only saves with no save world file may supply shroud over the startup world. */
    if (!load_world_layer(s, data_dir, save_dir, world_root, world_dir,
                          &world_from_save, &save_world_rejected)) {
        div_world_scene_close(scene);
        return DIV_ERR_INVALID;
    }
    size_t shroud_len;
    (void)snprintf(file, sizeof(file), "shroud.x%u", s->is_bd ? 0u : (unsigned)s->current_map_or_act);
    if (!world_from_save && !save_world_rejected && save_dir && *save_dir) {
        if (s->is_bd) {
            (void)snprintf(rel, sizeof(rel), "Act%u", (unsigned)s->current_map_or_act);
            (void)try_layer(save_dir, rel, file, NULL, &s->shroud, &shroud_len, LAYER_SHROUD);
            if (!s->shroud) {
                (void)snprintf(rel, sizeof(rel), "Act%u/Dynamic", (unsigned)s->current_map_or_act);
                (void)try_layer(save_dir, rel, file, NULL, &s->shroud, &shroud_len, LAYER_SHROUD);
            }
        }
        if (!s->shroud && (!s->is_bd || s->current_map_or_act == 1u))
            (void)try_layer(save_dir, "", file, NULL, &s->shroud, &shroud_len, LAYER_SHROUD);
    }
    if (!s->shroud)
        (void)try_layer(world_root, world_dir, file, NULL, &s->shroud, &shroud_len, LAYER_SHROUD);
    if (s->shroud && shroud_len > 0) {
        s->shroud_orig = malloc(shroud_len);
        if (!s->shroud_orig) { div_world_scene_close(scene); return DIV_ERR_INTERNAL; }
        memcpy(s->shroud_orig, s->shroud, shroud_len);
        s->shroud_len = shroud_len;
    }
    (void)snprintf(file, sizeof(file), "objects.x%u", s->is_bd ? 0u : (unsigned)s->current_map_or_act);
    if (try_layer(world_root, world_dir, file, NULL, &s->objects_raw, &s->objects_len, LAYER_OBJECTS)) {
        s->has_objects_layer = true;
        s->objects_count = s->objects_len / sizeof(world_object_disk_t);
        size_t ids = s->objects_count < OBJECT_ID_LIMIT ? s->objects_count : OBJECT_ID_LIMIT;
        if (ids) {
            s->objects_seen = malloc((ids + 7u) / 8u);
            if (!s->objects_seen) { div_world_scene_close(scene); return DIV_ERR_INTERNAL; }
        }
    }
    static const unsigned ids[] = {0, 1, 2, 3, 8, 12};
    static const size_t limits[] = {16u << 20, 16u << 20, 8u << 20, 4u << 20, 4u << 20, 4u << 20};
    snprintf(s->data_dir, sizeof s->data_dir, "%s", data_dir);
    for (size_t i = 0; i < 6; ++i) {
        unsigned bid = ids[i];
        (void)snprintf(rel, sizeof(rel), "static/imagelists/CPackedi.%uc", bid);
        if (!resolve(idx, data_dir, rel)) { if (bid == 1) continue; div_world_scene_close(scene); return DIV_ERR_INVALID; }
        (void)snprintf(rel, sizeof(rel), "static/imagelists/CPackedb.%uc", bid);
        if (!resolve(blob, data_dir, rel)) { if (bid == 1) continue; div_world_scene_close(scene); return DIV_ERR_INVALID; }
        div_status_t status = div_cpacked_bank_open(&s->banks[bid], idx, blob, limits[i]);
        if (status != DIV_OK) { div_world_scene_close(scene); return status; }
        s->bank_loaded[bid] = true;
    }
    uint8_t *defs = NULL;
    size_t defs_len = 0;
    uint64_t defs_sz;
    if (layer_file_size(data_dir, "static/objects.000", path, &defs_sz) &&
        defs_sz <= MAX_META_SIZE && read_file(path, &defs, &defs_len, MAX_META_SIZE)) {
        s->obj_def_count = defs_len / 148u;
        if (s->obj_def_count) {
            s->st_w0 = calloc(s->obj_def_count, sizeof(*s->st_w0));
            s->st_w1 = calloc(s->obj_def_count, sizeof(*s->st_w1));
            s->st_w7 = calloc(s->obj_def_count, sizeof(*s->st_w7));
            if (!s->st_w0 || !s->st_w1 || !s->st_w7) { free(defs); div_world_scene_close(scene); return DIV_ERR_INTERNAL; }
            for (size_t i = 0; i < s->obj_def_count; ++i) {
                s->st_w0[i] = u32(defs + i * 148u);
                s->st_w1[i] = u32(defs + i * 148u + 4u);
                s->st_w7[i] = u32(defs + i * 148u + 28u);
            }
        }
        free(defs);
    }
    return DIV_OK;
}

uint32_t div_world_scene_current_map(const div_world_scene_t *scene)
{
    return scene && scene->state ? scene->state->current_map_or_act : 0;
}

size_t div_world_scene_object_count(const div_world_scene_t *scene)
{
    return scene && scene->state ? scene->state->objects_count : 0;
}

/* An absent row contributes empty tiles; malformed present records are rejected. */
static bool tile_pos(const struct div_world_scene_state *s, uint32_t x, uint32_t y, size_t *pos)
{
    size_t base = s->row_offset[y], size = s->row_size[y];
    if (!base) { *pos = 0; return true; }
    if (size < 1024u) return false;
    size_t rel = u16(s->world + base + x * 2u);
    if (rel > size - 1024u || size - 1024u - rel < 16u) return false;
    *pos = base + 1024u + rel;
    return (size_t)s->world[*pos + 6] <= (base + size - (*pos + 16u)) / 8u;
}

static bool scan_sector(const struct div_world_scene_state *s, uint32_t index,
                        uint32_t *count, bool visible_only)
{
    uint32_t total = 0, sx = index % 32u, sy = index / 32u;
    for (uint32_t i = 0; i < TILES; ++i) {
        size_t pos;
        if (!tile_pos(s, sx * 16u + i % 16u, sy * 32u + i / 16u, &pos)) return false;
        if (!pos) continue;
        uint32_t n = s->world[pos + 6];
        if (!visible_only) total += n;
        else for (uint32_t j = 0; j < n; ++j)
            if (!(u32(s->world + pos + 20u + j * 8u) & 0x20000000u)) ++total;
    }
    *count = total; return true;
}

const div_world_sector_t *div_world_scene_get_sector(div_world_scene_t *scene, uint32_t sx, uint32_t sy)
{
    if (!scene || !scene->state || sx >= 32 || sy >= 32) return NULL;
    struct div_world_scene_state *s = scene->state;
    size_t slot = 0;
    for (size_t i = 0; i < 12; ++i) {
        if (s->sectors[i].loaded && s->sectors[i].sector_x == sx && s->sectors[i].sector_y == sy) {
            s->ages[i] = ++s->clock; return &s->sectors[i];
        }
        if (!s->sectors[i].loaded || (s->sectors[slot].loaded && s->ages[i] < s->ages[slot])) slot = i;
    }
    uint32_t count;
    if (!scan_sector(s, sy * 32u + sx, &count, false)) return NULL;
    div_world_obj_ref_t *pool = count ? calloc(count, sizeof(*pool)) : NULL;
    if (count && !pool) return NULL;
    div_world_sector_t *sector = &s->sectors[slot];
    free(sector->obj_pool); memset(sector, 0, sizeof(*sector));
    sector->sector_x = sx; sector->sector_y = sy; sector->obj_pool = pool; sector->obj_count = count;
    size_t next = 0;
    for (uint32_t i = 0; i < TILES; ++i) {
        uint32_t tx = sx * 16u + i % 16u, ty = sy * 32u + i / 16u;
        size_t pos = 0;
        div_world_tile_t *t = &sector->tiles[i];
        t->g0 = -1; t->g1 = -1;
        if (!tile_pos(s, tx, ty, &pos) || !pos) continue;
        const uint8_t *p = s->world + pos;
        t->g0 = i16(p); t->g1 = i16(p + 2); t->flags0 = u16(p + 4);
        t->obj_count = p[6]; t->flags1 = p[7];
        for (size_t j = 0; j < 4; ++j) t->extra[j] = u16(p + 8 + j * 2);
        pos += 16;
        t->objs = t->obj_count ? pool + next : NULL;
        for (size_t j = 0; j < t->obj_count; ++j) {
            div_world_obj_ref_t *o = &pool[next++];
            o->w0 = u32(s->world + pos); o->w1 = u32(s->world + pos + 4); pos += 8;
            o->sprite_id = (o->w1 >> 10) & 0x3FFFu; o->instance_id = o->w0 >> 12;
            o->local_dx = (int16_t)(o->w0 & 0x3Fu); o->local_dy = (int16_t)((o->w0 >> 6) & 0x3Fu);
            o->z = (int32_t)(o->w1 & 0x3FFu); o->flags = (uint16_t)(o->w1 >> 24);
            o->tile_x = (int32_t)tx; o->tile_y = (int32_t)ty;
        }
    }
    sector->loaded = true; s->ages[slot] = ++s->clock; return sector;
}

static bool sector_range(int64_t center, int64_t radius, int64_t span,
                         uint32_t *first, uint32_t *last)
{
    int64_t low = center < INT64_MIN + radius ? INT64_MIN : center - radius;
    int64_t high = center > INT64_MAX - radius ? INT64_MAX : center + radius;
    if (high < 0 || low >= span * 32) return false;
    *first = low < 0 ? 0u : (uint32_t)(low / span);
    *last = high >= span * 32 ? 31u : (uint32_t)(high / span);
    return true;
}

static bool classify_dynamic_object(div_world_scene_object_record_t *obj)
{
    uint32_t flags = obj->static_w0;
    if (flags & 0x00000002u) obj->obj_class = DIV_OBJ_CLASS_DOOR;
    else if (flags & 0x00000004u) obj->obj_class = DIV_OBJ_CLASS_CONTAINER;
    else if (flags & 0x00000010u) obj->obj_class = DIV_OBJ_CLASS_PORTAL;
    else if (flags & 0x00000040u) obj->obj_class = DIV_OBJ_CLASS_BARREL;
    else if (flags & 0x00000200u) obj->obj_class = DIV_OBJ_CLASS_PICKUP;
    else if (flags & 0x00000800u) obj->obj_class = DIV_OBJ_CLASS_PROP;
    else if ((flags & 0x00000001u) && obj->rec_w0 && obj->rec_w0 != UINT32_MAX)
        obj->obj_class = DIV_OBJ_CLASS_ACTOR_ANCHOR;
    else return false;
    return true;
}

typedef struct { uint64_t hi, lo; } u128_t;

static u128_t mul_u64(uint64_t a, uint64_t b)
{
    uint64_t a0 = (uint32_t)a, a1 = a >> 32;
    uint64_t b0 = (uint32_t)b, b1 = b >> 32;
    uint64_t p0 = a0 * b0, p1 = a0 * b1, p2 = a1 * b0, p3 = a1 * b1;
    uint64_t middle = (p0 >> 32) + (uint32_t)p1 + (uint32_t)p2;
    return (u128_t){p3 + (p1 >> 32) + (p2 >> 32) + (middle >> 32),
                    (middle << 32) | (uint32_t)p0};
}

static bool dist_sq_gt(uint64_t dx, uint64_t dy, uint64_t r)
{
    u128_t x2 = mul_u64(dx, dx), y2 = mul_u64(dy, dy), r2 = mul_u64(r, r);
    uint64_t lo = x2.lo + y2.lo;
    uint64_t carry = lo < x2.lo;
    if (x2.hi > UINT64_MAX - y2.hi ||
        (x2.hi + y2.hi == UINT64_MAX && carry)) return true;
    uint64_t hi = x2.hi + y2.hi + carry;
    return hi > r2.hi || (hi == r2.hi && lo > r2.lo);
}

size_t div_world_scene_collect_dynamic_objects(div_world_scene_t *scene,
    int64_t center_wx, int64_t center_wy, int64_t radius_px, bool is_bd,
    div_world_scene_object_record_t *out_objs, size_t max_objs)
{
    (void)is_bd;
    if (!scene || !scene->state || radius_px < 0 || !out_objs || !max_objs) return 0;
    uint32_t sx0, sx1, sy0, sy1;
    if (!sector_range(center_wx, radius_px, WORLD_WIDTH / 32, &sx0, &sx1) ||
        !sector_range(center_wy, radius_px, WORLD_HEIGHT / 32, &sy0, &sy1)) return 0;

    struct div_world_scene_state *s = scene->state;
    if (s->has_objects_layer && s->objects_count == 0) return 0;
    size_t ids = OBJECT_ID_LIMIT;
    if (s->objects_raw && s->objects_count < ids) ids = s->objects_count;
    if (!ids || !s->obj_def_count) return 0;
    size_t seen_bytes = (ids + 7u) / 8u;
    if (!s->objects_seen) s->objects_seen = malloc(seen_bytes);
    if (!s->objects_seen) return 0;
    memset(s->objects_seen, 0, seen_bytes);

    size_t count = 0;
    for (uint32_t sy = sy0; sy <= sy1; ++sy) for (uint32_t sx = sx0; sx <= sx1; ++sx) {
        const div_world_sector_t *sector = div_world_scene_get_sector(scene, sx, sy);
        if (!sector) continue;
        for (size_t i = 0; i < TILES; ++i) {
            const div_world_tile_t *tile = &sector->tiles[i];
            for (size_t j = 0; j < tile->obj_count; ++j) {
                const div_world_obj_ref_t *ref = &tile->objs[j];
                uint32_t id = ref->instance_id;
                if ((ref->w1 & WORLD_OBJECT_HIDDEN) || id >= ids) continue;
                uint8_t mask = (uint8_t)(1u << (id % 8u));
                if (s->objects_seen[id / 8u] & mask) continue;

                div_world_scene_object_record_t obj = {
                    .instance_id = id, .static_def_id = ref->sprite_id, .sprite_id = ref->sprite_id,
                    .world_x = (int64_t)ref->tile_x * 64 + ref->local_dx,
                    .world_y = (int64_t)ref->tile_y * 64 + ref->local_dy,
                    .tile_x = ref->tile_x, .tile_y = ref->tile_y, .z = ref->z,
                    .world_w0 = ref->w0, .world_w1 = ref->w1,
                };
                uint64_t dx = obj.world_x >= center_wx ? (uint64_t)obj.world_x - (uint64_t)center_wx
                                                       : (uint64_t)center_wx - (uint64_t)obj.world_x;
                uint64_t dy = obj.world_y >= center_wy ? (uint64_t)obj.world_y - (uint64_t)center_wy
                                                       : (uint64_t)center_wy - (uint64_t)obj.world_y;
                uint64_t radius = (uint64_t)radius_px;
                if (dx > radius || dy > radius || dist_sq_gt(dx, dy, radius)) continue;
                if (s->objects_raw) {
                    const uint8_t *r = s->objects_raw + id * sizeof(world_object_disk_t);
                    obj.rec_w0 = u32(r);
                    obj.rec_w5 = u32(r + 20);
                    obj.rec_w6 = u32(r + 24);
                    obj.static_def_id = obj.rec_w6 >> 16;
                }
                if (obj.static_def_id >= s->obj_def_count) continue;
                obj.static_w0 = s->st_w0[obj.static_def_id];
                obj.static_w1 = s->st_w1[obj.static_def_id];
                if (!classify_dynamic_object(&obj)) continue;
                if (obj.obj_class == DIV_OBJ_CLASS_PROP || obj.obj_class == DIV_OBJ_CLASS_ACTOR_ANCHOR) continue;
                s->objects_seen[id / 8u] |= mask;
                out_objs[count++] = obj;
                if (count == max_objs) return count;
            }
        }
    }
    return count;
}

const div_sprite_rgba_t *div_world_scene_sprite(div_world_scene_t *scene, uint32_t bank, uint32_t id)
{
    if (!scene || !scene->state || bank >= 14u) return NULL;
    struct div_world_scene_state *s = scene->state;
    if (!s->bank_loaded[bank] && !s->bank_tried[bank] && s->data_dir[0]) {
        s->bank_tried[bank] = true;
        char rel[256], idx[PATH_CAP], blob[PATH_CAP];
        snprintf(rel, sizeof rel, "static/imagelists/CPackedi.%uc", (unsigned)bank);
        if (resolve(idx, s->data_dir, rel)) {
            snprintf(rel, sizeof rel, "static/imagelists/CPackedb.%uc", (unsigned)bank);
            if (resolve(blob, s->data_dir, rel) &&
                div_cpacked_bank_open(&s->banks[bank], idx, blob, 4u << 20) == DIV_OK) {
                s->bank_loaded[bank] = true;
            }
        }
    }
    return s->bank_loaded[bank] ? div_cpacked_bank_get(&s->banks[bank], id) : NULL;
}

static bool blocking_box(const div_collide_entry_t *box)
{
    return box->flag != 0u && box->width > 8u && box->height > 8u;
}

void div_world_scene_set_retail_gfx(div_world_scene_t *scene, div_retail_gfx_t *gfx)
{
    if (!scene || !scene->state) return;
    struct div_world_scene_state *s = scene->state;
    s->retail_gfx = gfx;
    s->collide_max_x = s->collide_max_y = 0;
    if (!gfx || !gfx->has_collide_world) return;
    for (uint32_t i = 0u; i < gfx->collide_world.count; ++i) {
        const div_collide_entry_t *box = &gfx->collide_world.entries[i];
        if (!blocking_box(box)) continue;
        if (box->max_x > s->collide_max_x) s->collide_max_x = box->max_x;
        if (box->max_y > s->collide_max_y) s->collide_max_y = box->max_y;
    }
}

void div_world_scene_set_player_pos(div_world_scene_t *scene, int64_t wx, int64_t wy)
{
    if (scene && scene->state) {
        scene->state->player_wx = wx;
        scene->state->player_wy = wy;
        scene->state->has_player_pos = true;
    }
}

static uint32_t dd1_scan_dir_block(const div_cpacked_bank_t *bank, uint32_t start_id,
                                   uint32_t ref_h, uint32_t min_h_num, uint32_t min_h_den,
                                   bool allow_uniform,
                                   uint32_t dir_start[20], uint32_t dir_len[20], uint32_t *out_end)
{
    uint64_t min_height = (uint64_t)ref_h * min_h_num / min_h_den;
    uint64_t max_height = (uint64_t)ref_h * 4u / 3u;
    uint32_t num_dirs = 0u, first_len = 0u;
    uint32_t start = start_id, w, h;
    *out_end = start_id;
    if (!div_cpacked_bank_get_dims(bank, start, &w, &h)) return 0u;

    while (num_dirs < 20u && w && h && h >= min_height && h <= max_height) {
        uint32_t end = start, next_w, next_h;
        bool have_next;
        do {
            if (end - start == 32u && num_dirs == 0u && allow_uniform) break;
            if (end == UINT32_MAX || end - start == 32u) return num_dirs;
            ++end;
            have_next = div_cpacked_bank_get_dims(bank, end, &next_w, &next_h);
        } while (have_next && next_w == w && next_h == h);

        uint32_t len = end - start;
        if (num_dirs == 0u) first_len = len;
        uint32_t min_len = first_len > 2u ? first_len - 2u : 1u;
        if (len < min_len || len > first_len + 2u) break;
        dir_start[num_dirs] = start;
        dir_len[num_dirs] = len;
        ++num_dirs;
        *out_end = end;

        if (len == 32u && have_next && next_w == w && next_h == h) break;
        if (!have_next) break;
        start = end;
        w = next_w;
        h = next_h;
    }
    return num_dirs;
}

uint32_t div_world_scene_dd1_anim_sprite(div_world_scene_t *scene, uint32_t base_sprite_id,
                                        uint8_t dir8, uint8_t anim_state, float anim_time)
{
    if (!scene || !scene->state || !div_world_scene_sprite(scene, 1, base_sprite_id))
        return base_sprite_id;
    const div_cpacked_bank_t *bank = &scene->state->banks[1];
    uint32_t w0, h0;
    if (!div_cpacked_bank_get_dims(bank, base_sprite_id, &w0, &h0) || !w0 || !h0)
        return base_sprite_id;

    uint32_t run_start = base_sprite_id;

    uint32_t primary_start[20], primary_len[20], block_end;
    uint32_t num_dirs = dd1_scan_dir_block(bank, run_start, h0, 2u, 3u, true,
                                           primary_start, primary_len, &block_end);
    if (num_dirs == 0u) return base_sprite_id;
    uint32_t run_len = primary_len[0], nw, nh;
    dir8 &= 7u;
    double time = isfinite(anim_time) && anim_time > 0.0f ? anim_time : 0.0;
    if (num_dirs == 1u && run_len == 32u && run_start <= UINT32_MAX - 32u &&
        div_cpacked_bank_get_dims(bank, run_start + 32u, &nw, &nh) && nw == w0 && nh == h0) {
        uint32_t offset = dir8 * 5u;
        if (anim_state == DIV_ANIM_WALK || anim_state == DIV_ANIM_ATTACK) {
            double fps = anim_state == DIV_ANIM_WALK ? 8.0 : 12.0;
            offset += (uint32_t)fmod(floor(time * fps), 5.0);
            if (anim_state == DIV_ANIM_ATTACK && base_sprite_id <= UINT32_MAX - offset - 43u) {
                uint32_t candidate = base_sprite_id + offset + 43u;
                const div_sprite_rgba_t *sp = div_world_scene_sprite(scene, 1, candidate);
                if (sp && sp->width && sp->height) return candidate;
            }
        } else if (anim_state == DIV_ANIM_DIE) {
            double frame = floor(time * 10.0);
            offset = 40u + (frame >= 2.0 ? 2u : (uint32_t)frame);
        }
        if (base_sprite_id <= UINT32_MAX - offset) {
            uint32_t candidate = base_sprite_id + offset;
            const div_sprite_rgba_t *sp = div_world_scene_sprite(scene, 1, candidate);
            if (sp && sp->width && sp->height) return candidate;
        }
        return base_sprite_id;
    }
    const uint32_t *dir_start = primary_start, *dir_len = primary_len;

    uint32_t follow_start[20], follow_len[20], die_start[20], die_len[20];
    if (anim_state == DIV_ANIM_ATTACK || anim_state == DIV_ANIM_DIE) {
        uint32_t follow_end;
        uint32_t min_h_num = anim_state == DIV_ANIM_DIE ? 1u : 2u;
        uint32_t follow_dirs = dd1_scan_dir_block(bank, block_end, h0, min_h_num, 3u, false,
                                                  follow_start, follow_len, &follow_end);
        if (follow_dirs >= 1u && follow_len[0] >= 2u) {
            dir_start = follow_start;
            dir_len = follow_len;
            num_dirs = follow_dirs;
            if (anim_state == DIV_ANIM_DIE && follow_dirs >= 4u) {
                uint32_t die_end;
                uint32_t die_dirs = dd1_scan_dir_block(bank, follow_end, h0, 1u, 3u, false,
                                                        die_start, die_len, &die_end);
                if (die_dirs >= 1u && die_len[0] >= 2u) {
                    dir_start = die_start;
                    dir_len = die_len;
                    num_dirs = die_dirs;
                }
            }
        }
    }

    uint32_t dir_idx = num_dirs >= 4u ? dir8 * num_dirs / 8u : 0u;
    if (dir_idx >= num_dirs) dir_idx = num_dirs - 1u;
    uint32_t dlen = dir_len[dir_idx];
    uint32_t step = 0u;
    switch (anim_state) {
    case DIV_ANIM_IDLE:
        if (dlen > 2u)
            step = (uint32_t)fmod(floor(time * 2.5), (double)(dlen < 4u ? dlen : 4u));
        break;
    case DIV_ANIM_WALK:
        step = (uint32_t)fmod(floor(time * 9.0), (double)dlen);
        break;
    case DIV_ANIM_ATTACK:
        step = (uint32_t)fmod(floor(time * 12.0), (double)dlen);
        break;
    case DIV_ANIM_DIE: {
        double frame = floor(time * 8.0);
        step = frame >= dlen ? dlen - 1u : (uint32_t)frame;
        break;
    }
    default:
        break;
    }
    uint32_t candidate = dir_start[dir_idx] + step;
    const div_sprite_rgba_t *cand_sp = div_world_scene_sprite(scene, 1, candidate);
    if (cand_sp && cand_sp->width && cand_sp->height) return candidate;
    return base_sprite_id;
}

bool div_world_scene_find_densest_sector(div_world_scene_t *scene, uint32_t *sx, uint32_t *sy, uint32_t *count)
{
    if (!scene || !scene->state || !sx || !sy || !count) return false;
    struct div_world_scene_state *s = scene->state;
    if (!s->dense_scanned) {
        for (uint32_t i = 0, n; i < SECTORS; ++i) if (scan_sector(s, i, &n, true) && (!s->dense_valid || n > s->dense_count)) {
            s->dense_valid = true; s->dense_count = n; s->dense_x = i % 32; s->dense_y = i / 32;
        }
        s->dense_scanned = true;
    }
    if (!s->dense_valid) return false;
    *sx = s->dense_x; *sy = s->dense_y; *count = s->dense_count; return true;
}

static bool shroud_center(const uint8_t *shroud, int32_t *out_tx, int32_t *out_ty)
{
    ++shroud;
    uint64_t sum_x = 0, sum_y = 0, count = 0;
    for (uint32_t y = 0; y <= 1024; ++y) for (uint32_t x = 0; x <= 512; ++x) {
        if ((shroud[y * 513u + x] & 0x0fu) >= 15u) continue;
        sum_x += x; sum_y += y; ++count;
    }
    if (!count) return false;
    *out_tx = (int32_t)(sum_x / count);
    *out_ty = (int32_t)(sum_y / count);
    return true;
}

bool div_world_scene_find_shroud_center(div_world_scene_t *scene, int32_t *out_tx, int32_t *out_ty)
{
    if (!scene || !scene->state || !scene->state->shroud || !out_tx || !out_ty) return false;
    return shroud_center(scene->state->shroud, out_tx, out_ty);
}

void div_world_scene_reveal_shroud(div_world_scene_t *scene, int64_t wx, int64_t wy, int32_t radius_tiles)
{
    if (!scene || !scene->state || !scene->state->shroud || radius_tiles <= 0) return;
    if (radius_tiles > 32) radius_tiles = 32;
    uint8_t *grid = scene->state->shroud + 1u;
    int64_t cx = wx >= 0 ? wx / 64 : (wx - 63) / 64;
    int64_t cy = wy >= 0 ? wy / 64 : (wy - 63) / 64;
    int64_t r2 = (int64_t)radius_tiles * (int64_t)radius_tiles;
    int64_t inner2 = (int64_t)(radius_tiles > 1 ? radius_tiles - 1 : 0) * (int64_t)(radius_tiles > 1 ? radius_tiles - 1 : 0);
    for (int32_t dy = -radius_tiles; dy <= radius_tiles; ++dy) {
        int64_t ty = cy + dy;
        if (ty < 0 || ty > 1024) continue;
        for (int32_t dx = -radius_tiles; dx <= radius_tiles; ++dx) {
            int64_t tx = cx + dx;
            if (tx < 0 || tx > 512) continue;
            int64_t d2 = (int64_t)dx * (int64_t)dx + (int64_t)dy * (int64_t)dy;
            if (d2 > r2) continue;
            uint8_t target = 0u;
            if (d2 > inner2) {
                double dist = sqrt((double)d2);
                double frac = dist - (double)(radius_tiles > 1 ? radius_tiles - 1 : 0);
                int t = (int)(frac * 10.0);
                if (t < 0) t = 0;
                if (t > 14) t = 14;
                target = (uint8_t)t;
            }
            uint8_t *cell = &grid[(size_t)ty * 513u + (size_t)tx];
            uint8_t cur = (uint8_t)(*cell & 0x0fu);
            if (target < cur) *cell = (uint8_t)((*cell & 0xf0u) | target);
        }
    }
}

void div_world_scene_reset_shroud(div_world_scene_t *scene)
{
    if (!scene || !scene->state) return;
    if (scene->state->shroud && scene->state->shroud_orig && scene->state->shroud_len) {
        memcpy(scene->state->shroud, scene->state->shroud_orig, scene->state->shroud_len);
    } else if (!scene->state->shroud_orig) {
        free(scene->state->shroud);
        scene->state->shroud = NULL;
        scene->state->shroud_len = 0u;
    }
}

const uint8_t *div_world_scene_get_shroud(const div_world_scene_t *scene, size_t *out_len)
{
    if (!scene || !scene->state || !scene->state->shroud || scene->state->shroud_len < SHROUD_SIZE) {
        if (out_len) *out_len = 0u;
        return NULL;
    }
    if (out_len) *out_len = SHROUD_SIZE;
    return scene->state->shroud;
}

bool div_world_scene_set_shroud(div_world_scene_t *scene, const uint8_t *buf, size_t len)
{
    if (!scene || !scene->state || !buf || len != SHROUD_SIZE || buf[0] != 1u) return false;
    if (!scene->state->shroud || scene->state->shroud_len < SHROUD_SIZE) {
        uint8_t *copy = malloc(SHROUD_SIZE);
        if (!copy) return false;
        memcpy(copy, buf, SHROUD_SIZE);
        free(scene->state->shroud);
        scene->state->shroud = copy;
        scene->state->shroud_len = SHROUD_SIZE;
        return true;
    }
    memmove(scene->state->shroud, buf, SHROUD_SIZE);
    return true;
}

static bool find_save_layer(const char *save_dir, bool is_bd, uint32_t act_or_map,
                            const char *layer, enum layer_kind kind, char path[PATH_CAP], uint64_t *size,
                            unsigned *match_idx, const unsigned *only_idx)
{
    char file[32], name[128];
    (void)snprintf(file, sizeof file, "%s.x%u", layer, is_bd ? 0u : (unsigned)act_or_map);
    unsigned candidates = is_bd ? (act_or_map == 1u ? 3u : 2u) : 1u;
    for (unsigned i = 0; i < candidates; ++i) {
        if (only_idx && i != *only_idx) continue;
        if (is_bd && i == 0u)
            (void)snprintf(name, sizeof name, "Act%u/%s", (unsigned)act_or_map, file);
        else if (is_bd && i == 1u)
            (void)snprintf(name, sizeof name, "Act%u/Dynamic/%s", (unsigned)act_or_map, file);
        else
            (void)snprintf(name, sizeof name, "%s", file);
        uint64_t sz;
        if (!layer_file_size(save_dir, name, path, &sz) || !layer_size_valid(kind, sz)) continue;
        if (kind == LAYER_WORLD) {
            uint8_t *tmp;
            size_t tmp_len;
            if (!read_file(path, &tmp, &tmp_len, MAX_WORLD_SIZE)) continue;
            bool valid = valid_world_buffer(tmp, tmp_len, NULL);
            free(tmp);
            if (!valid) continue;
            sz = tmp_len;
        } else if (kind == LAYER_SHROUD) {
            FILE *f = fopen(path, "rb");
            if (!f) continue;
            int ch = fgetc(f);
            fclose(f);
            if (ch != 1) continue;
        }
        *size = sz;
        if (match_idx) *match_idx = i;
        return true;
    }
    return false;
}

static uint32_t save_info_count(uint64_t value)
{
    return value > UINT32_MAX ? UINT32_MAX : (uint32_t)value;
}

div_status_t div_world_retail_save_load(const char *save_dir, bool is_bd,
                                        div_world_retail_save_info_t *out_info)
{
    if (!out_info) return DIV_ERR_INVALID;
    *out_info = (div_world_retail_save_info_t){.is_bd = is_bd, .act_or_map = is_bd ? 1u : 0u};
    if (!save_dir || !*save_dir) { memset(out_info, 0, sizeof *out_info); return DIV_ERR_INVALID; }

    char path[PATH_CAP];
    uint64_t size;
    bool has_data000 = layer_file_size(save_dir, "data.000", path, &size);
    if (has_data000) {
        out_info->data000_size = save_info_count(size);
        FILE *f = fopen(path, "rb");
        if (f) {
            int ch = EOF;
            size_t scanned = 0;
            while (scanned < 4096u && (ch = fgetc(f)) != EOF) {
                ++scanned;
                if (ch >= 0x20 && ch <= 0x7e) break;
            }
            for (size_t i = 0; i < sizeof(out_info->banner) - 1u && ch >= 0x20 && ch <= 0x7e; ++i) {
                out_info->banner[i] = (char)ch;
                ch = scanned < 4096u ? fgetc(f) : EOF;
                ++scanned;
            }
            fclose(f);
        }
    }
    uint64_t world_len = 0;
    unsigned world_cand = 0;
    bool has_world = false;
    for (unsigned map = is_bd ? 1u : 0u; map <= (is_bd ? 5u : 4u); ++map) {
        if (find_save_layer(save_dir, is_bd, map, "world", LAYER_WORLD, path, &world_len,
                            &world_cand, NULL)) {
            out_info->act_or_map = map;
            has_world = true;
            break;
        }
    }
    if (!has_world) {
        memset(out_info, 0, sizeof *out_info);
        return DIV_ERR_INVALID;
    }
    out_info->valid = true;

    if (layer_file_size(save_dir, "items.000", path, &size))
        out_info->items000_size = save_info_count(size);
    /* Contract: report objects and shroud only from the selected valid save world's directory. */
    if (find_save_layer(save_dir, is_bd, out_info->act_or_map, "objects", LAYER_OBJECTS, path, &size,
                        NULL, &world_cand))
        out_info->objects_count = save_info_count(size / sizeof(world_object_disk_t));
    uint8_t *buf;
    size_t len;
    if (layer_file_size(save_dir, "mapflags.000", path, &size) && size <= MAX_META_SIZE &&
        read_file(path, &buf, &len, MAX_META_SIZE)) {
        div_mapflag_list_t flags;
        if (div_mapflags_parse(buf, len, &flags) == DIV_OK) {
            out_info->mapflag_count = flags.count;
            div_mapflags_free(&flags);
        }
        free(buf);
    }
    if (find_save_layer(save_dir, is_bd, out_info->act_or_map, "shroud", LAYER_SHROUD, path, &size,
                        NULL, &world_cand)) {
        FILE *f = fopen(path, "rb");
        if (f) {
            buf = malloc(SHROUD_SIZE);
            if (buf && fread(buf, 1, SHROUD_SIZE, f) == SHROUD_SIZE && buf[0] == 1u)
                out_info->has_shroud_center = shroud_center(buf, &out_info->shroud_tx, &out_info->shroud_ty);
            free(buf);
            fclose(f);
        }
    }
    return DIV_OK;
}

bool div_world_scene_is_marker_object(div_world_scene_t *scene, uint32_t id)
{
    const div_sprite_rgba_t *sp = div_world_scene_sprite(scene, 0, id);
    if (!sp || !sp->rgba) return true;
    size_t n = (size_t)sp->width * sp->height, red = 0, opaque = 0;
    if (n > sp->rgba_size / 4u) return true;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t *p = sp->rgba + i * 4;
        if (p[3] >= 128) { ++opaque; if (p[0] > 180 && p[1] < 40 && p[2] < 40) ++red; }
    }
    return sp->width <= 96 && sp->height <= 96 && red >= 80 && opaque < n / 2;
}

typedef struct {
    uint32_t id, bank, flags;
    int64_t x, y, z, sort_y, bottom_y;
    unsigned layer;
    uint8_t alpha_scale;
    const div_world_actor_overlay_t *actor;
} draw_object;
static int object_order(const void *a, const void *b)
{
    const draw_object *x = a, *y = b;
#define CMP(field) if (x->field != y->field) return x->field < y->field ? -1 : 1
    CMP(layer); CMP(sort_y); CMP(bottom_y); CMP(x); CMP(z); CMP(id);
#undef CMP
    return 0;
}

static void rect(uint8_t *fb, uint32_t w, uint32_t h, size_t stride,
                 int64_t x, int64_t y, int64_t rw, int64_t rh, uint32_t color)
{
    int64_t x1 = x + rw, y1 = y + rh;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (int64_t j = y; j < y1; ++j) for (int64_t i = x; i < x1; ++i) {
        uint8_t *p = fb + (size_t)j * stride + (size_t)i * 4;
        p[0] = (uint8_t)(color >> 16); p[1] = (uint8_t)(color >> 8); p[2] = (uint8_t)color; p[3] = 255;
    }
}

static void blit_alpha(uint8_t *fb, uint32_t w, uint32_t h, size_t stride,
                       const div_sprite_rgba_t *sp, int64_t x, int64_t y, uint8_t alpha_scale)
{
    if (!sp || !sp->rgba || !sp->height || (size_t)sp->width > sp->rgba_size / 4u / sp->height) return;
    int64_t x0 = x < 0 ? -x : 0, y0 = y < 0 ? -y : 0;
    int64_t x1 = sp->width, y1 = sp->height;
    if (x1 > (int64_t)w - x) x1 = (int64_t)w - x;
    if (y1 > (int64_t)h - y) y1 = (int64_t)h - y;
    for (int64_t j = y0; j < y1; ++j) for (int64_t i = x0; i < x1; ++i) {
        const uint8_t *src = sp->rgba + ((size_t)j * sp->width + (size_t)i) * 4;
        uint8_t *dst = fb + (size_t)(y + j) * stride + (size_t)(x + i) * 4;
        unsigned a = ((unsigned)src[3] * alpha_scale + 127u) / 255u;
        for (size_t k = 0; k < 3; ++k) dst[k] = (uint8_t)((src[k] * a + dst[k] * (255u - a) + 127u) / 255u);
        dst[3] = 255;
    }
}

static void blit(uint8_t *fb, uint32_t w, uint32_t h, size_t stride,
                 const div_sprite_rgba_t *sp, int64_t x, int64_t y)
{
    blit_alpha(fb, w, h, stride, sp, x, y, 255u);
}

static void blit_clipped_center(uint8_t *fb, uint32_t w, uint32_t h, size_t stride,
                                const div_sprite_rgba_t *sp, int64_t slot_x, int64_t slot_y)
{
    if (!sp || !sp->rgba || !sp->height || (size_t)sp->width > sp->rgba_size / 4u / sp->height) return;
    int64_t x = slot_x + (42 - (int64_t)sp->width) / 2;
    int64_t y = slot_y + (35 - (int64_t)sp->height) / 2;
    int64_t x0 = x > slot_x ? x : slot_x, y0 = y > slot_y ? y : slot_y;
    int64_t x1 = x + sp->width, y1 = y + sp->height;
    if (x1 > slot_x + 42) x1 = slot_x + 42;
    if (y1 > slot_y + 35) y1 = slot_y + 35;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (int64_t j = y0; j < y1; ++j) for (int64_t i = x0; i < x1; ++i) {
        const uint8_t *src = sp->rgba + ((size_t)(j - y) * sp->width + (size_t)(i - x)) * 4;
        uint8_t *dst = fb + (size_t)j * stride + (size_t)i * 4;
        unsigned a = src[3];
        for (size_t k = 0; k < 3; ++k) dst[k] = (uint8_t)((src[k] * a + dst[k] * (255u - a) + 127u) / 255u);
        dst[3] = 255;
    }
}

static void blit_fit_box(uint8_t *fb, uint32_t w, uint32_t h, size_t stride,
                         const div_sprite_rgba_t *sp, int64_t slot_x, int64_t slot_y,
                         uint32_t box_w, uint32_t box_h)
{
    if (!sp || !sp->rgba || !sp->width || !sp->height || !box_w || !box_h ||
        (size_t)sp->width > sp->rgba_size / 4u / sp->height) return;
    uint32_t fit_w = box_w, fit_h = box_h;
    if ((uint64_t)box_w * sp->height <= (uint64_t)box_h * sp->width) {
        fit_h = (uint32_t)((uint64_t)box_w * sp->height / sp->width);
        if (!fit_h) fit_h = 1;
    } else {
        fit_w = (uint32_t)((uint64_t)box_h * sp->width / sp->height);
        if (!fit_w) fit_w = 1;
    }
    int64_t x = slot_x + (box_w - fit_w) / 2u, y = slot_y + (box_h - fit_h) / 2u;
    int64_t x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int64_t x1 = x + fit_w, y1 = y + fit_h;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (int64_t j = y0; j < y1; ++j) {
        size_t sy = (size_t)(((uint64_t)(j - y) * sp->height + sp->height / 2u) / fit_h);
        for (int64_t i = x0; i < x1; ++i) {
            size_t sx = (size_t)(((uint64_t)(i - x) * sp->width + sp->width / 2u) / fit_w);
            const uint8_t *src = sp->rgba + (sy * sp->width + sx) * 4;
            uint8_t *dst = fb + (size_t)j * stride + (size_t)i * 4;
            unsigned a = src[3];
            for (size_t k = 0; k < 3; ++k)
                dst[k] = (uint8_t)((src[k] * a + dst[k] * (255u - a) + 127u) / 255u);
            dst[3] = 255;
        }
    }
}

static void blit_clipped_h(uint8_t *fb, uint32_t w, uint32_t h, size_t stride,
                           const div_sprite_rgba_t *sp, int64_t x, int64_t y, uint32_t max_w)
{
    if (!sp) return;
    if (max_w >= sp->width) { blit(fb, w, h, stride, sp, x, y); return; }
    /* Preserve the source row pitch while clipping the destination. */
    if (x >= (int64_t)w || x + max_w <= 0) return;
    uint32_t right = (uint32_t)(x + max_w < (int64_t)w ? x + max_w : (int64_t)w);
    blit(fb, right, h, stride, sp, x, y);
}

static float unit_ratio(float value)
{
    return !(value > 0.0f) ? 0.0f : value > 1.0f ? 1.0f : value;
}

static void hud_vital(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                      size_t stride, uint32_t id, int64_t x, int64_t y, float ratio)
{
    const div_sprite_rgba_t *sp = div_world_scene_sprite(scene, 8, id);
    if (sp) blit_clipped_h(fb, w, h, stride, sp, x, y,
                           (uint32_t)((double)sp->width * ratio + 0.5));
}

static bool warm(const div_sprite_rgba_t *sp)
{
    if (!sp || !sp->rgba || !sp->height || (size_t)sp->width > sp->rgba_size / 4u / sp->height) return false;
    size_t n = (size_t)sp->width * sp->height, count = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t *p = sp->rgba + i * 4;
        if (p[3] > 128 && p[0] > 210 && p[1] > 80 && p[2] < 90 && ++count >= 8) return true;
    }
    return false;
}

typedef struct { int64_t x, y; float r, g, b, radius; } scene_light;
static float light_strength(const scene_light *l, int64_t x, int64_t y)
{
    float dx = (float)(x - l->x), dy = (float)(y - l->y);
    float d2 = (dx * dx + dy * dy) / (l->radius * l->radius);
    if (d2 >= 1.0f) return 0.0f;
    float v = 1.0f - d2;
    return v * v;
}
static uint8_t channel(float v)
{
    return (uint8_t)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v);
}

static void hud_sprite(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                       size_t stride, uint32_t bank, uint32_t id, int64_t x, int64_t y)
{
    blit(fb, w, h, stride, div_world_scene_sprite(scene, bank, id), x, y);
}

void div_world_scene_render_hud(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                size_t stride, bool bd, int32_t cam_ty)
{
    div_world_scene_render_hud_vitals(scene, fb, w, h, stride, bd, cam_ty, 1.0f, 1.0f, 1.0f);
}

void div_world_scene_render_hud_vitals(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                                      size_t stride, bool bd, int32_t cam_ty,
                                      float hp_ratio, float mp_ratio, float xp_ratio)
{
    div_world_scene_render_hud_vitals_party(scene, fb, w, h, stride, bd, cam_ty,
                                           hp_ratio, mp_ratio, xp_ratio, 1.0f, 1.0f, 1.0f);
}

void div_world_scene_render_hud_vitals_party(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                                            size_t stride, bool bd, int32_t cam_ty,
                                            float hp0, float mp0, float xp0,
                                            float hp1, float mp1, float xp1)
{
    if (!scene || !scene->state || !fb || !w || !h ||
        (uint64_t)w * 4u > SIZE_MAX || stride < (size_t)w * 4u ||
        (h > 1 && stride > (SIZE_MAX - (size_t)w * 4u) / (h - 1u))) return;
    hp0 = unit_ratio(hp0); mp0 = unit_ratio(mp0); xp0 = unit_ratio(xp0);
    hp1 = unit_ratio(hp1); mp1 = unit_ratio(mp1); xp1 = unit_ratio(xp1);
    if (!bd) {
        const div_sprite_rgba_t *bar = div_world_scene_sprite(scene, 8, 121);
        if (!bar) return;
        int64_t x = ((int64_t)w - 660) / 2, y = (int64_t)h - 101;
        blit(fb, w, h, stride, bar, x, y);
        hud_vital(scene, fb, w, h, stride, 137, x + 31, y + 70, hp0);
        hud_vital(scene, fb, w, h, stride, 138, x + 530, y + 70, mp0);
        hud_vital(scene, fb, w, h, stride, 182, x + 280, y + 86, xp0);
        static const uint32_t top_icons[6] = {225, 229, 233, 10, 13, 16};
        static const uint32_t bottom_icons[6] = {221, 129, 217, 239, 126, 123};
        static const int64_t slot_x[6] = {171, 223, 275, 344, 396, 448};
        static const int64_t bot_x[6] = {144, 190, 236, 389, 435, 481};
        for (size_t i = 0; i < 6; ++i) {
            const div_sprite_rgba_t *icon = div_world_scene_sprite(scene, 8, top_icons[i]);
            if (i < 3) blit_clipped_center(fb, w, h, stride, icon, x + slot_x[i], y + 26);
            else blit_fit_box(fb, w, h, stride, icon, x + slot_x[i], y + 26, 42, 35);
            blit_fit_box(fb, w, h, stride, div_world_scene_sprite(scene, 8, bottom_icons[i]),
                          x + bot_x[i], y + 66, 36, 30);
        }

        return;
    }
    for (unsigned i = 0; i < (cam_ty <= 300 ? 2u : 1u); ++i) {
        int64_t x = (int64_t)w - (cam_ty <= 300 ? 184 : 92) + (int64_t)i * 92, y = 4;
        hud_sprite(scene, fb, w, h, stride, 8, 705, x, y);
        hud_sprite(scene, fb, w, h, stride, 3, i ? 460 : 1512, x + 4, y + 4);
        hud_sprite(scene, fb, w, h, stride, 8, 706, x + 66, y + 4);
        hud_sprite(scene, fb, w, h, stride, 8, 706, x + 66, y + 34);
        hud_sprite(scene, fb, w, h, stride, 8, 710, x + 66, y + 64);
        hud_vital(scene, fb, w, h, stride, 714, x + 5, y + 66, i ? hp1 : hp0);
        hud_vital(scene, fb, w, h, stride, 715, x + 5, y + 75, i ? mp1 : mp0);
        hud_vital(scene, fb, w, h, stride, 746, x + 5, y + 84, i ? xp1 : xp0);
    }
    int64_t x = (int64_t)w - 189, y = 102;
    hud_sprite(scene, fb, w, h, stride, 8, 716, x, y);
    static const uint32_t buttons[] = {717, 721, 725, 863, 733, 259};
    for (size_t i = 0; i < 6; ++i)
        hud_sprite(scene, fb, w, h, stride, 8, buttons[i], x + 6 + (int64_t)(i % 3) * 59,
                   y + (i < 3 ? 5 : 37));
}

div_status_t div_world_scene_render_px_ex(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                                        size_t stride, int64_t cam_x, int64_t cam_y,
                                        bool hd2d, bool draw_hud, bool is_bd,
                                        const div_world_actor_overlay_t *actors, size_t actor_count,
                                        div_world_bd_actor_draw_fn bd_draw_cb, void *bd_draw_user)
{
    if (!scene || !scene->state || !fb || !w || !h) return DIV_ERR_INVALID;
    if ((uint64_t)w * 4u > SIZE_MAX || stride < (size_t)w * 4u || (h > 1 && stride > (SIZE_MAX - (size_t)w * 4u) / (h - 1u))) return DIV_ERR_BOUNDS;
    if (actor_count && !actors) return DIV_ERR_INVALID;
    rect(fb, w, h, stride, 0, 0, w, h, is_bd ? 0x050406 : 0x0b0d0a);
    draw_object *objects = NULL; size_t count = 0, cap = 0;
    for (uint32_t sy = 0; sy < 32; ++sy) for (uint32_t sx = 0; sx < 32; ++sx) {
        int64_t left = (int64_t)sx * 1024 - cam_x, top = (int64_t)sy * 2048 - cam_y;
        if (left >= (int64_t)w + 768 || top >= (int64_t)h + 768 || left + 1024 <= -768 || top + 2048 <= -1280) continue;
        const div_world_sector_t *sector = div_world_scene_get_sector(scene, sx, sy);
        if (!sector) continue;
        for (size_t i = 0; i < TILES; ++i) {
            int64_t x = left + (int64_t)(i % 16) * 64, y = top + (int64_t)(i / 16) * 64;
            const div_world_tile_t *tile = &sector->tiles[i];
            if (x < w && y < h && x + 64 > 0 && y + 64 > 0) {
                if (tile->g0 >= 0) blit(fb, w, h, stride, div_world_scene_sprite(scene, 2, (uint32_t)tile->g0), x, y);
                if (tile->g1 >= 0) blit(fb, w, h, stride, div_world_scene_sprite(scene, 2, (uint32_t)tile->g1), x, y);
            }
            if (x >= (int64_t)w + 768 || x + 64 <= -768 || y >= (int64_t)h + 768 || y + 64 <= -1280) continue;
            for (size_t j = 0; j < tile->obj_count; ++j) {
                const div_world_obj_ref_t *o = &tile->objs[j];
                if ((o->w1 & 0x20000000u) || div_world_scene_is_marker_object(scene, o->sprite_id)) continue;
                if (count == cap) {
                    size_t next = cap ? cap * 2 : 256;
                    if (next < cap || next > SIZE_MAX / sizeof(*objects)) { free(objects); return DIV_ERR_BOUNDS; }
                    draw_object *p = realloc(objects, next * sizeof(*p));
                    if (!p) { free(objects); return DIV_ERR_INTERNAL; }
                    objects = p; cap = next;
                }
                const div_sprite_rgba_t *sp = div_world_scene_sprite(scene, 0, o->sprite_id);
                if (!sp) continue;
                int64_t ox = (int64_t)o->tile_x * 64 + o->local_dx;
                int64_t oy = (int64_t)o->tile_y * 64 + o->local_dy;
                const struct div_world_scene_state *s = scene->state;
                bool has_def = o->sprite_id < s->obj_def_count;
                uint32_t flags = has_def ? s->st_w0[o->sprite_id] : 0;
                uint8_t alpha_scale = has_def && s->st_w7 && (s->st_w7[o->sprite_id] & 0x2u) ? 115u : 255u;
                objects[count++] = (draw_object){o->sprite_id, 0, flags, ox, oy, o->z,
                    oy + sp->pivot_y, oy + sp->height, (flags & 0x01000000u) ? 0u : 1u,
                    alpha_scale, NULL};
            }
        }
    }
for (size_t i = 0; i < actor_count; ++i) {
    bool bd_actor = is_bd && bd_draw_cb;
    const div_sprite_rgba_t *sp = bd_actor ? NULL : (actors[i].custom_sprite ? actors[i].custom_sprite : div_world_scene_sprite(scene, actors[i].bank, actors[i].sprite_id));
    if (!bd_actor && !sp) continue;
    if (count == cap) {
        size_t next = cap ? cap * 2 : 256;
        if (next < cap || next > SIZE_MAX / sizeof(*objects)) { free(objects); return DIV_ERR_BOUNDS; }
        draw_object *p = realloc(objects, next * sizeof(*p));
        if (!p) { free(objects); return DIV_ERR_INTERNAL; }
        objects = p; cap = next;
    }
    objects[count++] = (draw_object){actors[i].sprite_id, actors[i].bank, 0,
        actors[i].world_x, actors[i].world_y, 0, actors[i].foot_sort_y,
        bd_actor ? actors[i].foot_sort_y : actors[i].world_y + sp->height, 1, 255u, &actors[i]};
}
    scene_light lights[48], emissive[64]; size_t light_count = 0, emissive_count = 0;
qsort(objects, count, sizeof(*objects), object_order);

    for (size_t i = 0; i < count; ++i) {
        if (is_bd && bd_draw_cb && objects[i].actor) {
            bd_draw_cb(bd_draw_user, (int64_t)objects[i].actor->sprite_id, fb, w, h, stride, cam_x, cam_y);
            continue;
        }
        const div_sprite_rgba_t *sp = objects[i].actor && objects[i].actor->custom_sprite ? objects[i].actor->custom_sprite : div_world_scene_sprite(scene, objects[i].bank, objects[i].id);
        if (!sp) continue;
        /* World objects use sprite top-left coordinates. Actors use foot coordinates. */
        int64_t x = objects[i].x - cam_x;
        int64_t y = objects[i].y - objects[i].z - cam_y;
if (objects[i].actor) {
    const div_world_actor_overlay_t *a = objects[i].actor;
    if (a->draw_ring) {
        int64_t cx = a->world_x - cam_x, cy = a->world_y - cam_y;
        for (int dy = -9; dy <= 9; ++dy) for (int dx = -19; dx <= 19; ++dx) {
            int d = dx * dx * 289 + dy * dy * 1444;
            if (d > 104329 || cx + dx < 0 || cy + dy < 0 || cx + dx >= w || cy + dy >= h) continue;
            uint8_t *p = fb + (size_t)(cy + dy) * stride + (size_t)(cx + dx) * 4;
            if (d > 70000) { p[0] = (uint8_t)(a->ring_rgb >> 16); p[1] = (uint8_t)(a->ring_rgb >> 8); p[2] = (uint8_t)a->ring_rgb; }
            else for (unsigned k = 0; k < 3; ++k) p[k] /= 2;
        }
    }
    if (a->custom_sprite && (sp->pivot_x != 0 || sp->pivot_y != 0)) {
        x = a->world_x - cam_x - sp->pivot_x;
        y = a->world_y - cam_y - sp->pivot_y;
    } else {
        x -= sp->width / 2;
        y = a->world_y - cam_y - sp->height + 6;
    }
}

    blit_alpha(fb, w, h, stride, sp, x, y, objects[i].alpha_scale);
    if (!objects[i].actor && x < (int64_t)w && y < (int64_t)h &&
        x + sp->width > 0 && y + sp->height > 0) {
        int64_t cx = x + sp->width / 2, cy = y + sp->height / 2;
        if ((objects[i].flags & 0x800u) && emissive_count < 64)
            emissive[emissive_count++] = (scene_light){cx, cy, 1.0f, 0.42f, 0.14f, 135.0f};
        if (hd2d && light_count < 48) {
            if (objects[i].flags & 0x800u)
                lights[light_count++] = (scene_light){cx, cy, 1.0f, 0.42f, 0.14f, 180.0f};
            else if (warm(sp))
                lights[light_count++] = (scene_light){cx, cy, 1.0f, 0.68f, 0.28f, 135.0f};
        }
    }
}
    if (scene->state->shroud) for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) {
        int64_t wx = cam_x + x, wy = cam_y + y;
        int64_t tx = wx >= 0 ? wx / 64 : (wx - 63) / 64;
        int64_t ty = wy >= 0 ? wy / 64 : (wy - 63) / 64;
        unsigned vis = 0;
        if (tx >= 0 && tx < 512 && ty >= 0 && ty < 1024) {
            unsigned fx = (unsigned)(wx - tx * 64), fy = (unsigned)(wy - ty * 64);
            const uint8_t *p = scene->state->shroud + 1 + (size_t)ty * 513u + (size_t)tx;
            unsigned b00 = (15u - (p[0] & 15u)) * 255u / 15u;
            unsigned b10 = (15u - (p[1] & 15u)) * 255u / 15u;
            unsigned b01 = (15u - (p[513] & 15u)) * 255u / 15u;
            unsigned b11 = (15u - (p[514] & 15u)) * 255u / 15u;
            vis = (b00 * (64u - fx) * (64u - fy) + b10 * fx * (64u - fy) +
                   b01 * (64u - fx) * fy + b11 * fx * fy) / 4096u;
        }
        uint8_t *p = fb + (size_t)y * stride + (size_t)x * 4;
float nearby = 0.0f;
for (size_t i = 0; i < emissive_count; ++i) {
    float v = light_strength(&emissive[i], x, y);
    if (v > nearby) nearby = v;
}
unsigned boost = (unsigned)(nearby * (p[0] > 90 && p[0] > p[1] ? 235.0f : 72.0f));
if (boost > vis) vis = boost;
for (size_t k = 0; k < 3; ++k) p[k] = (uint8_t)(p[k] * vis / 255u);

    }
free(objects);
if (hd2d) for (uint32_t by = 0; by < h; by += 4) for (uint32_t bx = 0; bx < w; bx += 4) {
    float corners[4][3] = {{0}};
    for (unsigned c = 0; c < 4; ++c) for (size_t i = 0; i < light_count; ++i) {
        float v = light_strength(&lights[i], (int64_t)bx + (c & 1u) * 4, (int64_t)by + (c >> 1) * 4);
        corners[c][0] += v * lights[i].r; corners[c][1] += v * lights[i].g; corners[c][2] += v * lights[i].b;
    }
    for (uint32_t dy = 0; dy < 4 && by + dy < h; ++dy) for (uint32_t dx = 0; dx < 4 && bx + dx < w; ++dx) {
        uint32_t x = bx + dx, y = by + dy;
        uint8_t *p = fb + (size_t)y * stride + (size_t)x * 4;
        if (scene->state->shroud && p[0] == 0 && p[1] == 0 && p[2] == 0 &&
            div_world_scene_shroud_vis_at(scene, cam_x + x, cam_y + y) == 0u) continue;
        float fx = (float)dx / 4.0f, fy = (float)dy / 4.0f;
        float edge_x = (float)x / (float)w - 0.5f, edge_y = (float)y / (float)h - 0.5f;
        float vignette = 1.0f - 0.22f * (edge_x * edge_x + edge_y * edge_y);
        bool bright = p[0] > 195 && (int)p[0] > (int)p[2] + 60;
        for (unsigned k = 0; k < 3; ++k) {
            float l = corners[0][k] * (1-fx) * (1-fy) + corners[1][k] * fx * (1-fy) +
                      corners[2][k] * (1-fx) * fy + corners[3][k] * fx * fy;
            if (l > 1.0f) l = 1.0f;
            float v = p[k] * (0.78f + 0.55f * l) + 38.0f * l;
            if (k == 2) v += 4.0f * (1.0f - l);
            if (bright && k < 2) v += (k == 0 ? 8.0f : 4.0f) * l;
            p[k] = channel(v * vignette);
        }
    }
}
    if (draw_hud) div_world_scene_render_hud(scene, fb, w, h, stride, is_bd, (int32_t)((cam_y + (int64_t)h / 2) / 64));
    return DIV_OK;
}

div_status_t div_world_scene_render_px(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                                       size_t stride, int64_t cam_x, int64_t cam_y,
                                       bool hd2d, bool draw_hud, bool is_bd,
                                       const div_world_actor_overlay_t *actors, size_t actor_count)
{
    return div_world_scene_render_px_ex(scene, fb, w, h, stride, cam_x, cam_y,
                                        hd2d, draw_hud, is_bd, actors, actor_count, NULL, NULL);
}

div_status_t div_world_scene_render(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                                     size_t stride, int32_t cam_tx, int32_t cam_ty,
                                     bool hd2d, bool draw_hud, bool is_bd)
{
    return div_world_scene_render_px(scene, fb, w, h, stride,
        (int64_t)cam_tx * 64 - (int64_t)w / 2, (int64_t)cam_ty * 64 - (int64_t)h / 2,
        hd2d, draw_hud, is_bd, NULL, 0);
}

bool div_world_scene_is_indoor_tile(div_world_scene_t *scene, int64_t wx, int64_t wy)
{
    if (!scene || !scene->state || wx < 0 || wy < 0 || wx >= 512 * 64 || wy >= 1024 * 64) return false;
    uint32_t tx = (uint32_t)(wx / 64), ty = (uint32_t)(wy / 64);
    const div_world_sector_t *sector = div_world_scene_get_sector(scene, tx / 16, ty / 32);
    const div_world_tile_t *tile = sector ? &sector->tiles[(ty % 32) * 16 + tx % 16] : NULL;
    return tile && (tile->flags1 & 0x04u) != 0;
}

uint8_t div_world_scene_shroud_vis_at(const div_world_scene_t *scene, int64_t wx, int64_t wy)
{
    if (!scene || !scene->state || !scene->state->shroud ||
        scene->state->shroud_len < SHROUD_SIZE || scene->state->shroud[0] != 1u) return 255u;
    if (wx < 0 || wx >= WORLD_WIDTH || wy < 0 || wy >= WORLD_HEIGHT) return 0u;
    int64_t tx = wx / 64, ty = wy / 64;
    unsigned fx = (unsigned)(wx - tx * 64), fy = (unsigned)(wy - ty * 64);
    const uint8_t *p = scene->state->shroud + 1u + (size_t)ty * 513u + (size_t)tx;
    unsigned b00 = (15u - (p[0] & 15u)) * 255u / 15u;
    unsigned b10 = (15u - (p[1] & 15u)) * 255u / 15u;
    unsigned b01 = (15u - (p[513] & 15u)) * 255u / 15u;
    unsigned b11 = (15u - (p[514] & 15u)) * 255u / 15u;
    return (uint8_t)((b00 * (64u - fx) * (64u - fy) + b10 * fx * (64u - fy) +
                      b01 * (64u - fx) * fy + b11 * fx * fy) / 4096u);
}

static void draw_roof_bricks(uint8_t *fb, size_t stride, int64_t cam_x, int64_t cam_y,
                             int64_t x0, int64_t y0, int64_t x1, int64_t y1, unsigned alpha)
{
    for (int64_t y = y0; y < y1; ++y) for (int64_t x = x0; x < x1; ++x) {
        unsigned lx = (unsigned)(x % 64), ly = (unsigned)(y % 64);
        bool mortar = (ly & 7u) == 0 || ((lx + ((ly / 8u & 1u) ? 8u : 0u)) & 15u) == 0;
        int shade = mortar ? -9 : (ly < 3u || ly >= 61u ? 5 : 0);
        const int color[3] = {56 + shade, 48 + shade, 42 + shade};
        uint8_t *p = fb + (size_t)(y - cam_y) * stride + (size_t)(x - cam_x) * 4u;
        for (size_t k = 0; k < 3; ++k)
            p[k] = (uint8_t)(((unsigned)color[k] * alpha + p[k] * (255u - alpha) + 127u) / 255u);
        p[3] = 255;
    }
}

void div_world_scene_render_roof_overlay(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                                         size_t stride, int64_t cam_x, int64_t cam_y, float roof_alpha)
{
    if (!scene || !scene->state || !fb || !w || !h ||
        (uint64_t)w * 4u > SIZE_MAX || stride < (size_t)w * 4u ||
        (h > 1 && stride > (SIZE_MAX - (size_t)w * 4u) / (h - 1u))) return;
    if (cam_x >= 512 * 64 || cam_y >= 1024 * 64 ||
        cam_x <= -(int64_t)w || cam_y <= -(int64_t)h) return;
    struct div_world_scene_state *s = scene->state;
    bool has_retail_roofs = s->retail_gfx && s->retail_gfx->has_roofs && s->retail_gfx->has_roof_stream;
    if (has_retail_roofs) {
        uint32_t want_map = s->is_bd ? 0u : s->current_map_or_act;
        for (uint32_t i = 0u; i < s->retail_gfx->roofs.count; ++i) {
            const div_roof_entry_t *r = &s->retail_gfx->roofs.entries[i];
            if (r->map_id != want_map || r->width == 0u || r->height == 0u) continue;
            int64_t rx0 = (int64_t)r->world_x;
            int64_t ry0 = (int64_t)r->world_y;
            int64_t rx1 = rx0 + (int64_t)r->width;
            int64_t ry1 = ry0 + (int64_t)r->height;
            if (rx1 <= cam_x || ry1 <= cam_y || rx0 >= cam_x + (int64_t)w || ry0 >= cam_y + (int64_t)h)
                continue;
            float alpha_f = 1.0f;
            if (!s->has_player_pos) {
                alpha_f = unit_ratio(roof_alpha);
            } else {
                int64_t px = s->player_wx, py = s->player_wy;
                bool player_under = div_world_scene_is_indoor_tile(scene, px, py) &&
                                    px >= rx0 && px <= rx1 &&
                                    py >= ry0 && py <= ry1 + (int64_t)r->world_height;
                if (player_under) alpha_f = unit_ratio(roof_alpha);
            }
            unsigned alpha = alpha_f > 0.02f ? (unsigned)(alpha_f * 255.0f + 0.5f) : 0u;
            div_roof_stream_blit_shrouded(&s->retail_gfx->roof_stream, r->id, fb, w, h, stride,
                                          rx0, ry0, cam_x, cam_y, alpha, r->width, r->height,
                                          s->shroud, s->shroud_len);
        }
        return;
    }
    if (s->is_bd) return;
    if (!(roof_alpha > 0.02f)) return;
    int64_t left = cam_x > 0 ? cam_x : 0, top = cam_y > 0 ? cam_y : 0;
    int64_t right = cam_x + w, bottom = cam_y + h;
    if (right > 512 * 64) right = 512 * 64;
    if (bottom > 1024 * 64) bottom = 1024 * 64;
    unsigned alpha = (unsigned)(unit_ratio(roof_alpha) * 0.90f * 255.0f + 0.5f);
    for (int64_t ty = top / 64; ty <= (bottom - 1) / 64; ++ty) {
        for (int64_t tx = left / 64; tx <= (right - 1) / 64; ++tx) {
            if (!div_world_scene_is_indoor_tile(scene, tx * 64, ty * 64)) continue;
            int64_t x0 = tx * 64 > left ? tx * 64 : left;
            int64_t y0 = ty * 64 > top ? ty * 64 : top;
            int64_t x1 = tx * 64 + 64 < right ? tx * 64 + 64 : right;
            int64_t y1 = ty * 64 + 64 < bottom ? ty * 64 + 64 : bottom;
            draw_roof_bricks(fb, stride, cam_x, cam_y, x0, y0, x1, y1, alpha);
        }
    }
}

static bool ground_walkable(int16_t g0, uint8_t flags1, bool is_bd)
{
    return g0 >= 0 && !(is_bd && g0 == 274) && (flags1 & 0x50u) == 0;
}

bool div_world_scene_has_los(div_world_scene_t *scene, int64_t x0, int64_t y0,
                             int64_t x1, int64_t y1, bool is_bd)
{
    if (!scene || !scene->state || x0 < 0 || x0 >= WORLD_WIDTH || y0 < 0 || y0 >= WORLD_HEIGHT ||
        x1 < 0 || x1 >= WORLD_WIDTH || y1 < 0 || y1 >= WORLD_HEIGHT) return false;
    if (x0 > x1 || (x0 == x1 && y0 > y1)) {
        int64_t tmp = x0; x0 = x1; x1 = tmp;
        tmp = y0; y0 = y1; y1 = tmp;
    }
    int32_t tx = (int32_t)(x0 / 64), ty = (int32_t)(y0 / 64);
    int32_t end_tx = (int32_t)(x1 / 64), end_ty = (int32_t)(y1 / 64);
    const struct div_world_scene_state *s = scene->state;
    size_t start_pos = 0, end_pos = 0;
    if (!tile_pos(s, (uint32_t)tx, (uint32_t)ty, &start_pos) || !start_pos ||
        !ground_walkable(i16(s->world + start_pos), s->world[start_pos + 7u], is_bd) ||
        !tile_pos(s, (uint32_t)end_tx, (uint32_t)end_ty, &end_pos) || !end_pos ||
        !ground_walkable(i16(s->world + end_pos), s->world[end_pos + 7u], is_bd))
        return false;
    if (tx == end_tx && ty == end_ty) return true;
    int64_t adx = x1 - x0, ady = llabs(y1 - y0);
    int32_t sy = y1 >= y0 ? 1 : -1;
    for (unsigned step = 0; step < 2048u; ++step) {
        uint64_t lhs = tx < end_tx ? (uint64_t)((int64_t)(tx + 1) * 64 - x0) * (uint64_t)ady : UINT64_MAX;
        uint64_t rhs = ty != end_ty ? (uint64_t)(sy > 0 ? (int64_t)(ty + 1) * 64 - y0 : y0 - (int64_t)ty * 64) * (uint64_t)adx : UINT64_MAX;
        if (adx == 0) ty += sy;
        else if (ady == 0) ++tx;
        else if (lhs < rhs) ++tx;
        else if (rhs < lhs) ty += sy;
        else {
            int32_t cx[2] = {tx + 1, tx}, cy[2] = {ty, ty + sy};
            for (unsigned i = 0; i < 2; ++i) {
                if (cx[i] == end_tx && cy[i] == end_ty) continue;
                size_t pos;
                if (!tile_pos(s, (uint32_t)cx[i], (uint32_t)cy[i], &pos) || !pos ||
                    !ground_walkable(i16(s->world + pos), s->world[pos + 7u], is_bd)) return false;
            }
            ++tx; ty += sy;
        }
        if (tx == end_tx && ty == end_ty) return true;
        size_t pos;
        if (!tile_pos(s, (uint32_t)tx, (uint32_t)ty, &pos) || !pos ||
            !ground_walkable(i16(s->world + pos), s->world[pos + 7u], is_bd)) return false;
    }
    return false;
}

static bool tile_objects_block(div_world_scene_t *scene, const div_world_tile_t *tile,
                               const div_collide_table_t *boxes, int32_t lx, int32_t ly,
                               bool on_tile)
{
    for (size_t i = 0; i < tile->obj_count; ++i) {
        const div_world_obj_ref_t *o = &tile->objs[i];
        uint32_t flags = o->sprite_id < scene->state->obj_def_count ? scene->state->st_w0[o->sprite_id] : 0;
        if ((flags & 0x01000000u) || (o->w1 & 0x20000000u)) continue;
        if (div_world_scene_is_marker_object(scene, o->sprite_id)) continue;
        if (boxes && o->sprite_id < boxes->count) {
            const div_collide_entry_t *ce = &boxes->entries[o->sprite_id];
            if (blocking_box(ce)) {
                if (div_collide_hits_box(boxes, o->sprite_id, lx, ly)) return true;
                continue;
            }
        }
        if (!on_tile) continue;
        const div_sprite_rgba_t *sp = div_world_scene_sprite(scene, 0, o->sprite_id);
        if (sp && sp->height >= 48) return true;
    }
    return false;
}

static bool tile_walkable(div_world_scene_t *scene, int64_t wx, int64_t wy, bool is_bd)
{
    if (!scene || !scene->state || wx < 0 || wy < 0 || wx >= WORLD_WIDTH || wy >= WORLD_HEIGHT) return false;
    uint32_t tx = (uint32_t)(wx / 64), ty = (uint32_t)(wy / 64);
    const div_world_sector_t *sector = div_world_scene_get_sector(scene, tx / 16, ty / 32);
    if (!sector) return false;
    const div_world_tile_t *tile = &sector->tiles[(ty % 32) * 16 + tx % 16];
    if (!ground_walkable(tile->g0, tile->flags1, is_bd)) return false;
    const div_retail_gfx_t *gfx = scene->state->retail_gfx;
    const div_collide_table_t *boxes = gfx && gfx->has_collide_world ? &gfx->collide_world : NULL;
    int32_t lx = (int32_t)(wx % 64), ly = (int32_t)(wy % 64);
    if (tile_objects_block(scene, tile, boxes, lx, ly, true)) return false;
    if (!boxes || lx > scene->state->collide_max_x || ly > scene->state->collide_max_y) return true;

    /* Unsigned box minima exclude tiles starting to the right or below the point. */
    uint32_t rx = (uint32_t)(scene->state->collide_max_x - lx) / 64u;
    uint32_t ry = (uint32_t)(scene->state->collide_max_y - ly) / 64u;
    for (uint32_t dy = 0u; dy <= ry && dy <= ty; ++dy) {
        uint32_t ny = ty - dy;
        /* A wide scan can evict the starting sector before the next row. */
        const div_world_sector_t *neighbor = div_world_scene_get_sector(scene, tx / 16u, ny / 32u);
        for (uint32_t dx = 0u; dx <= rx && dx <= tx; ++dx) {
            if (!dx && !dy) continue;
            uint32_t nx = tx - dx;
            if (dx && nx % 16u == 15u)
                neighbor = div_world_scene_get_sector(scene, nx / 16u, ny / 32u);
            if (!neighbor) continue;
            const div_world_tile_t *other = &neighbor->tiles[(ny % 32) * 16 + nx % 16];
            if (tile_objects_block(scene, other, boxes, lx + (int32_t)dx * 64,
                                   ly + (int32_t)dy * 64, false)) return false;
        }
    }
    return true;
}

bool div_world_scene_is_walkable(div_world_scene_t *scene, int64_t wx, int64_t wy, bool is_bd)
{
    return tile_walkable(scene, wx, wy, is_bd) &&
           tile_walkable(scene, wx - 12, wy - 8, is_bd) &&
           tile_walkable(scene, wx + 12, wy - 8, is_bd) &&
           tile_walkable(scene, wx - 12, wy + 8, is_bd) &&
           tile_walkable(scene, wx + 12, wy + 8, is_bd);
}

void div_world_scene_find_default_spawn(div_world_scene_t *scene, bool is_bd, int64_t *out_wx, int64_t *out_wy)
{
    int32_t tx, ty;
    int64_t x = 93 * 64 + 32, y = 73 * 64 + 16;
    if (is_bd) {
        if (div_world_scene_find_shroud_center(scene, &tx, &ty) && ty > 300) {
            x = 171 * 64 + 32; y = 586 * 64 + 16;
        } else { x = 443 * 64 + 16; y = 61 * 64 + 24; }
    } else if (scene && !div_world_scene_is_walkable(scene, x, y, false)) {
        bool found = false;
        for (int r = 1; r <= 8 && !found; ++r) {
            for (int dy = -r; dy <= r && !found; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (dx != -r && dx != r && dy != -r && dy != r) continue;
                    int64_t cx = (93 + dx) * 64 + 32, cy = (73 + dy) * 64 + 16;
                    if (div_world_scene_is_walkable(scene, cx, cy, false)) {
                        x = cx; y = cy; found = true; break;
                    }
                }
            }
        }
    }
    if (out_wx) *out_wx = x;
    if (out_wy) *out_wy = y;
}
