/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/formats.h"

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

/* Seven little-endian words, decoded independently of host layout. */
typedef struct { uint8_t words[7][4]; } world_object_disk_t;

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
    uint8_t *roof_cov_bits;
    size_t roof_cov_bytes;
    uint32_t roof_cov_count;
    int32_t collide_max_x, collide_max_y;
    int64_t player_wx, player_wy;
    bool has_player_pos;
    uint32_t *st_w0, *st_w1;
    size_t obj_def_count;
    div_world_sector_t sectors[12];
    uint64_t ages[12], clock;
    struct { div_sprite_rgba_t sprite; uint8_t cls, female, anim, dir; uint32_t frame; uint64_t age; } hero[16];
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

div_status_t div_dd1_hero_sprite_load(const char *prefix, char part, uint32_t index,
                                       uint8_t record[40], uint8_t **data, size_t *data_size)
{
    if (data) *data = NULL;
    if (data_size) *data_size = 0;
    if (!prefix || !record || !data || !data_size || part < 'A' || part > 'E') return DIV_ERR_INVALID;
    memset(record, 0, 40);
    char path[PATH_CAP], suffix[8]; uint8_t *key = NULL, *compressed = NULL, *unpacked = NULL;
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
    if (!entry || (uint64_t)entry->start * 40u > LONG_MAX ||
        (uint64_t)entry->end - entry->start > (64u * 1024u * 1024u) / 40u) goto done;
    snprintf(suffix, sizeof suffix, "%c.idc", part);
    if (!hero_path(path, prefix, suffix)) goto done;
    FILE *f = fopen(path, "rb"); if (!f) goto done;
    bool ok = fseek(f, (long)((uint64_t)entry->start * 40u), SEEK_SET) == 0;
    uint32_t offset = 0; uint8_t rec[40];
    for (uint32_t i = entry->start; ok && i < entry->end; ++i) {
        if (fread(rec, 1, sizeof rec, f) != sizeof rec) { ok = false; break; }
        if (i == entry->start) offset = u32(rec);
        size_t size = u32(rec + 4);
        if (size > 64u * 1024u * 1024u - total) { ok = false; break; }
        if (i == index) { memcpy(record, rec, 40); frame_off = total; frame_size = size; }
        total += size;
    }
    fclose(f);
    status = DIV_ERR_BOUNDS;
    if (!ok || !total || !frame_size) goto done;
#if LONG_MAX < UINT32_MAX
    if (offset > (uint32_t)LONG_MAX) goto done;
#endif
    snprintf(suffix, sizeof suffix, "%c.bic", part);
    status = DIV_ERR_INVALID;
    if (!hero_path(path, prefix, suffix) || !(f = fopen(path, "rb"))) goto done;
    uint8_t header[4];
    ok = fseek(f, (long)offset, SEEK_SET) == 0 && fread(header, 1, 4, f) == 4;
    size_t comp_size = ok ? u32(header) : 0;
    if (!comp_size || comp_size > 32u * 1024u * 1024u) { fclose(f); status = DIV_ERR_BOUNDS; goto done; }
    compressed = malloc(comp_size); unpacked = malloc(total);
    if (!compressed || !unpacked) { fclose(f); status = DIV_ERR_INTERNAL; goto done; }
    ok = fread(compressed, 1, comp_size, f) == comp_size; fclose(f);
    if (!ok) { status = DIV_ERR_BOUNDS; goto done; }
    size_t written = 0;
    status = div_lzo1x_decompress(compressed, comp_size, unpacked, total, &written);
    if (status != DIV_OK) goto done;
    if (written != total) { status = DIV_ERR_INVALID; goto done; }
    *data = malloc(frame_size);
    if (!*data) { status = DIV_ERR_INTERNAL; goto done; }
    memcpy(*data, unpacked + frame_off, frame_size); *data_size = frame_size;
    status = DIV_OK;
done:
    free(key); free(compressed); free(unpacked);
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

const div_sprite_rgba_t *div_world_scene_dd1_hero_sprite(div_world_scene_t *scene, uint8_t hero_class,
                                                        bool is_female, uint8_t anim_state,
                                                        uint8_t dir8, float anim_time)
{
    if (!scene || !scene->state || scene->state->is_bd) return NULL;
    struct div_world_scene_state *s = scene->state;
    const char *cls = hero_class == 1 ? "wiz" : hero_class == 2 ? "sur" : "war";
    char prefix[PATH_CAP], path[PATH_CAP];
    int n = snprintf(prefix, sizeof prefix, "%s/static/heroes/%s%c", s->data_dir, cls, is_female ? 'f' : 'm');
    if (n < 0 || (size_t)n >= sizeof prefix || !hero_path(path, prefix, ".key")) return NULL;
    uint8_t *text = NULL; size_t len = 0;
    if (!read_file(path, &text, &len, 256u * 1024u)) return NULL;
    div_dd1_hero_bank_t bank;
    div_status_t status = div_dd1_hero_key_parse(&bank, (const char *)text, len);
    free(text);
    if (status != DIV_OK) return NULL;
    const div_dd1_hero_key_t *first = NULL, *chosen = NULL;
    unsigned wanted = anim_state == 1 ? 1u : anim_state == 2 ? 2u : 0u, ordinal = 0;
    for (size_t i = 0; i < bank.count; ++i) {
        if (i && bank.keys[i].start == 0) break;
        if (bank.keys[i].end <= bank.keys[i].start) continue;
        if (!first) first = &bank.keys[i];
        if (ordinal++ == wanted) { chosen = &bank.keys[i]; break; }
    }
    if (!chosen) chosen = first;
    if (!chosen) return NULL;
    uint32_t count = chosen->end - chosen->start, per_dir = count / 8u;
    if (!per_dir) per_dir = 1;
    double ticks = isfinite(anim_time) && anim_time > 0 ? floor((double)anim_time * 10.0) : 0;
    uint32_t step = anim_state == 3 ? per_dir - 1u : (uint32_t)fmod(ticks, (double)per_dir);
    uint64_t relative = (uint64_t)(dir8 % 8u) * per_dir + step;
    if (relative >= count) relative = count - 1u;
    uint32_t index = chosen->start + (uint32_t)relative;
    for (size_t i = 0; i < 16; ++i) {
        if (s->hero[i].sprite.rgba && s->hero[i].cls == hero_class && s->hero[i].female == (uint8_t)is_female &&
            s->hero[i].anim == anim_state && s->hero[i].dir == dir8 % 8u && s->hero[i].frame == index) {
            s->hero[i].age = ++s->hero_clock; return &s->hero[i].sprite;
        }
    }
    uint8_t record[40], *data = NULL; size_t size = 0;
    if (div_dd1_hero_sprite_load(prefix, 'A', index, record, &data, &size) != DIV_OK) return NULL;
    div_sprite_rgba_t sprite;
    status = div_dd1_hero_decode_frame_rgba(data, size, &sprite); free(data);
    if (status != DIV_OK) return NULL;
    size_t slot = 0;
    for (size_t i = 1; i < 16; ++i) if (s->hero[i].age < s->hero[slot].age) slot = i;
    div_sprite_free(&s->hero[slot].sprite);
    s->hero[slot].sprite = sprite; s->hero[slot].cls = hero_class;
    s->hero[slot].female = (uint8_t)is_female; s->hero[slot].anim = anim_state;
    s->hero[slot].dir = dir8 % 8u; s->hero[slot].frame = index; s->hero[slot].age = ++s->hero_clock;
    return &s->hero[slot].sprite;
}

void div_world_scene_close(div_world_scene_t *scene)
{
    if (!scene || !scene->state) return;
    struct div_world_scene_state *s = scene->state;
    for (size_t i = 0; i < 16; ++i) div_sprite_free(&s->hero[i].sprite);
    for (size_t i = 0; i < 12; ++i) free(s->sectors[i].obj_pool);
    for (size_t i = 0; i < 14; ++i) div_cpacked_bank_close(&s->banks[i]);
    free(s->objects_seen); free(s->objects_raw);
    free(s->roof_cov_bits);
    free(s->st_w0); free(s->st_w1); free(s->shroud_orig); free(s->shroud); free(s->world); free(s); scene->state = NULL;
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
            if (!s->st_w0 || !s->st_w1) { free(defs); div_world_scene_close(scene); return DIV_ERR_INTERNAL; }
            for (size_t i = 0; i < s->obj_def_count; ++i) {
                s->st_w0[i] = u32(defs + i * 148u);
                s->st_w1[i] = u32(defs + i * 148u + 4u);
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
    free(s->roof_cov_bits);
    s->roof_cov_count = gfx ? gfx->roofs.count : 0u;
    s->roof_cov_bytes = s->roof_cov_count / 8u + (s->roof_cov_count % 8u != 0u);
    s->roof_cov_bits = s->roof_cov_bytes ? malloc(s->roof_cov_bytes) : NULL;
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

uint32_t div_world_scene_dd1_anim_sprite(div_world_scene_t *scene, uint32_t base_sprite_id,
                                        uint8_t dir8, uint8_t anim_state, float anim_time)
{
    dir8 &= 7u;
    double time = isfinite(anim_time) && anim_time > 0.0f ? anim_time : 0.0;
    uint32_t offset = dir8 * 5u;
    if (anim_state == 1u || anim_state == 2u) {
        double frames = time * (anim_state == 1u ? 8.0 : 12.0);
        offset += (uint32_t)fmod(frames, 5.0);
        if (anim_state == 2u && base_sprite_id <= UINT32_MAX - offset - 43u) {
            uint32_t candidate = base_sprite_id + offset + 43u;
            const div_sprite_rgba_t *sprite = div_world_scene_sprite(scene, 1, candidate);
            if (sprite && sprite->width && sprite->height) return candidate;
        }
    } else if (anim_state == 3u) {
        double frames = time * 10.0;
        offset = 40u + (frames >= 2.0 ? 2u : (uint32_t)frames);
    }
    if (base_sprite_id <= UINT32_MAX - offset) {
        uint32_t candidate = base_sprite_id + offset;
        const div_sprite_rgba_t *sprite = div_world_scene_sprite(scene, 1, candidate);
        if (sprite && sprite->width && sprite->height) return candidate;
    }
    if (base_sprite_id <= UINT32_MAX - dir8) {
        uint32_t candidate = base_sprite_id + dir8;
        const div_sprite_rgba_t *sprite = div_world_scene_sprite(scene, 1, candidate);
        if (sprite && sprite->width && sprite->height) return candidate;
    }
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

static void blit(uint8_t *fb, uint32_t w, uint32_t h, size_t stride,
                 const div_sprite_rgba_t *sp, int64_t x, int64_t y)
{
    if (!sp || !sp->rgba || !sp->height || (size_t)sp->width > sp->rgba_size / 4u / sp->height) return;
    int64_t x0 = x < 0 ? -x : 0, y0 = y < 0 ? -y : 0;
    int64_t x1 = sp->width, y1 = sp->height;
    if (x1 > (int64_t)w - x) x1 = (int64_t)w - x;
    if (y1 > (int64_t)h - y) y1 = (int64_t)h - y;
    for (int64_t j = y0; j < y1; ++j) for (int64_t i = x0; i < x1; ++i) {
        const uint8_t *src = sp->rgba + ((size_t)j * sp->width + (size_t)i) * 4;
        uint8_t *dst = fb + (size_t)(y + j) * stride + (size_t)(x + i) * 4;
        unsigned a = src[3];
        for (size_t k = 0; k < 3; ++k) dst[k] = (uint8_t)((src[k] * a + dst[k] * (255u - a) + 127u) / 255u);
        dst[3] = 255;
    }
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
        static const uint32_t icons[] = {126, 123, 129, 225, 229, 233};
        static const int64_t slot_x[6] = {171, 223, 275, 344, 396, 448};
        for (size_t i = 0; i < 6; ++i)
            blit_clipped_center(fb, w, h, stride, div_world_scene_sprite(scene, 8, icons[i]),
                                x + slot_x[i], y + 26);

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
uint32_t flags = o->sprite_id < scene->state->obj_def_count ? scene->state->st_w0[o->sprite_id] : 0;
objects[count++] = (draw_object){o->sprite_id, 0, flags, ox, oy, o->z,
    oy + sp->pivot_y, oy + sp->height, (flags & 0x01000000u) ? 0u : 1u, NULL};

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
        bd_actor ? actors[i].foot_sort_y : actors[i].world_y + sp->height, 1, &actors[i]};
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
        /* World coordinates are the sprite's screen-aligned top-left.
         * The pivot is its foot/sort anchor, not a draw-origin offset. */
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
    x -= sp->width / 2; y = a->world_y - cam_y - sp->height + 6;
}

    blit(fb, w, h, stride, sp, x, y);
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
if (is_bd && (cam_y + (int64_t)h / 2) / 64 <= 300 &&
    x > w * 28u / 100u && x < w * 75u / 100u && y < h * 62u / 100u) {
    float nx = (float)x / (float)w, ny = (float)y / (float)h;
    float envelope = (nx - 0.28f) * (0.75f - nx) * (0.62f - ny);
    float ray = (float)((x + y / 2u) % 120u) / 120.0f;
    ray = ray < 0.5f ? ray * 2.0f : (1.0f - ray) * 2.0f;
    float add = envelope * ray * (float)vis / 255.0f * 90.0f;
    p[0] = channel(p[0] + add); p[1] = channel(p[1] + add); p[2] = channel(p[2] + add * 0.9f);
}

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

static void draw_uncovered_bricks(const div_retail_gfx_t *gfx, uint32_t want_map,
                                  const uint8_t *cov_bits,
                                  uint8_t *fb, size_t stride, int64_t cam_x, int64_t cam_y,
                                  int64_t x0, int64_t y0, int64_t x1, int64_t y1, unsigned alpha)
{
    unsigned tw = (unsigned)(x1 - x0), th = (unsigned)(y1 - y0);
    uint64_t cov[64] = {0};
    uint64_t full = tw == 64u ? UINT64_MAX : (1ULL << tw) - 1ULL;
    bool any_cov = false;
    for (uint32_t i = 0u; cov_bits && i < gfx->roofs.count; ++i) {
        if (!(cov_bits[i >> 3] & (1u << (i & 7u)))) continue;
        const div_roof_entry_t *r = &gfx->roofs.entries[i];
        if (r->map_id != want_map || !r->width || !r->height) continue;
        int64_t rx0 = (int64_t)r->world_x - (int64_t)r->offset_x;
        int64_t ry0 = (int64_t)r->world_y - (int64_t)r->offset_y - (int64_t)r->world_height;
        if (rx0 >= x1 || ry0 >= y1 || rx0 + r->width <= x0 || ry0 + r->height <= y0) continue;
        uint32_t bw, bh;
        if (!div_roof_stream_get_dims(&gfx->roof_stream, r->id, &bw, &bh)) continue;
        uint32_t rw = bw && bw < r->width ? bw : r->width;
        uint32_t rh = bh && bh < r->height ? bh : r->height;
        int64_t rx1 = rx0 + rw;
        int64_t ry1 = ry0 + rh;
        int64_t ix0 = rx0 > x0 ? rx0 : x0, iy0 = ry0 > y0 ? ry0 : y0;
        int64_t ix1 = rx1 < x1 ? rx1 : x1, iy1 = ry1 < y1 ? ry1 : y1;
        if (ix0 >= ix1 || iy0 >= iy1) continue;
        unsigned lx0 = (unsigned)(ix0 - x0), lw = (unsigned)(ix1 - ix0);
        uint64_t mask = lw == 64u ? UINT64_MAX : ((1ULL << lw) - 1ULL) << lx0;
        for (int64_t y = iy0; y < iy1; ++y) cov[y - y0] |= mask;
        any_cov = true;
    }
    if (!any_cov) {
        draw_roof_bricks(fb, stride, cam_x, cam_y, x0, y0, x1, y1, alpha);
        return;
    }
    bool all_cov = true;
    for (unsigned dy = 0; dy < th; ++dy) {
        if (cov[dy] != full) {
            all_cov = false;
            break;
        }
    }
    if (all_cov) return;
    for (unsigned dy = 0; dy < th; ++dy) {
        uint64_t rem = ~cov[dy] & full;
        unsigned ex = 0;
        while (rem) {
            while (!(rem & 1u)) {
                rem >>= 1;
                ++ex;
            }
            unsigned sx = ex;
            while (rem & 1u) {
                rem >>= 1;
                ++ex;
            }
            draw_roof_bricks(fb, stride, cam_x, cam_y, x0 + sx, y0 + dy,
                             x0 + ex, y0 + dy + 1, alpha);
        }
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
    /* Real retail roofs.000 streaming renderer with per-building proximity fade. */
    uint32_t want_map = s->is_bd ? 0u : s->current_map_or_act;
    bool has_retail_roofs = s->retail_gfx && s->retail_gfx->has_roofs && s->retail_gfx->has_roof_stream;
    uint8_t stack_bits[64] = {0};
    uint8_t *cov_bits = NULL;
    if (has_retail_roofs && !s->is_bd) {
        uint32_t count = s->retail_gfx->roofs.count;
        if (s->roof_cov_bits && s->roof_cov_count == count) {
            cov_bits = s->roof_cov_bits;
            memset(cov_bits, 0, s->roof_cov_bytes);
        } else if (count <= sizeof stack_bits * 8u) {
            cov_bits = stack_bits;
        }
    }
    bool render_retail = has_retail_roofs && (s->is_bd || cov_bits != NULL);
    if (render_retail) {
        for (uint32_t i = 0u; i < s->retail_gfx->roofs.count; ++i) {
            const div_roof_entry_t *r = &s->retail_gfx->roofs.entries[i];
            if (r->map_id != want_map || r->width == 0u || r->height == 0u) continue;
            int64_t rx0 = (int64_t)r->world_x - (int64_t)r->offset_x;
            int64_t ry0 = (int64_t)r->world_y - (int64_t)r->offset_y - (int64_t)r->world_height;
            int64_t rx1 = rx0 + (int64_t)r->width;
            int64_t ry1 = ry0 + (int64_t)r->height;
            if (rx1 <= cam_x || ry1 <= cam_y || rx0 >= cam_x + (int64_t)w || ry0 >= cam_y + (int64_t)h)
                continue;
            /* Fade only the specific building roof whose footprint contains the player. */
            int64_t fy0 = (int64_t)r->world_y - (int64_t)r->offset_y;
            int64_t fy1 = fy0 + (int64_t)r->height;
            float alpha_f = s->has_player_pos ? 1.0f : unit_ratio(roof_alpha);
            int64_t px = s->player_wx, py = s->player_wy;
            if (s->has_player_pos && px >= rx0 && px <= rx1 && py >= fy0 && py <= fy1) {
                float dx = fminf((float)(px - rx0), (float)(rx1 - px));
                float dy = fminf((float)(py - fy0), (float)(fy1 - py));
                float half_min_dim = 0.5f * fminf((float)r->width, (float)r->height);
                float t = unit_ratio(fminf(dx, dy) / fminf(48.0f, half_min_dim));
                alpha_f = 1.0f - t * (1.0f - unit_ratio(roof_alpha) * 0.18f);
            }
            unsigned alpha = alpha_f > 0.02f ? (unsigned)(alpha_f * 255.0f + 0.5f) : 0u;
            if (div_roof_stream_blit(&s->retail_gfx->roof_stream, r->id, fb, w, h, stride,
                                     rx0, ry0, cam_x, cam_y, alpha, r->width, r->height) != DIV_OK)
                continue;
            if (cov_bits) cov_bits[i >> 3] |= (uint8_t)(1u << (i & 7u));
        }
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
            if (!has_retail_roofs) {
                draw_roof_bricks(fb, stride, cam_x, cam_y, x0, y0, x1, y1, alpha);
                continue;
            }
            draw_uncovered_bricks(s->retail_gfx, want_map, cov_bits, fb, stride, cam_x, cam_y,
                                  x0, y0, x1, y1, alpha);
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
