#include "divinity/formats.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <dirent.h>
#endif

#define PATH_CAP 4096
#define SECTORS 1024u
#define TILES 512u

struct div_world_scene_state {
    uint8_t *world;
    uint8_t *shroud;
    size_t world_len;
    size_t row_offset[1024], row_size[1024];
    div_cpacked_bank_t banks[6];
    bool bank_loaded[6];
    uint32_t *st_w0, *st_w1;
    size_t obj_def_count;
    div_world_sector_t sectors[12];
    uint64_t ages[12], clock;
    bool dense_scanned, dense_valid;
    uint32_t dense_x, dense_y, dense_count;
};

static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t u32(const uint8_t *p) { return (uint32_t)u16(p) | (uint32_t)u16(p + 2) << 16; }
static int16_t i16(const uint8_t *p) { uint16_t v = u16(p); return v <= INT16_MAX ? (int16_t)v : (int16_t)((int32_t)v - 65536); }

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

static bool read_file(const char *path, uint8_t **out, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long size = ftell(f);
    if (size < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    uint8_t *p = malloc(size ? (size_t)size : 1u);
    if (!p) { fclose(f); return false; }
    bool ok = fread(p, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    if (!ok) { free(p); return false; }
    *out = p; *len = (size_t)size; return true;
}

void div_world_scene_close(div_world_scene_t *scene)
{
    if (!scene || !scene->state) return;
    struct div_world_scene_state *s = scene->state;
    for (size_t i = 0; i < 12; ++i) free(s->sectors[i].obj_pool);
    for (size_t i = 0; i < 6; ++i) div_cpacked_bank_close(&s->banks[i]);
    free(s->st_w0); free(s->st_w1); free(s->shroud); free(s->world); free(s); scene->state = NULL;
}

static bool load_shroud(struct div_world_scene_state *s, const char *root, const char *rel)
{
    char path[PATH_CAP];
    uint8_t *data = NULL;
    size_t len = 0;
    if (!resolve(path, root, rel) || !read_file(path, &data, &len)) return false;
    if (len < 525826u || data[0] != 1u) { free(data); return false; }
    s->shroud = data;
    return true;
}

div_status_t div_world_scene_open(div_world_scene_t *scene, const char *data_dir,
                                   bool is_bd, const char *save_dir)
{
    if (!scene) return DIV_ERR_INVALID;
    scene->state = NULL;
    if (!data_dir || !*data_dir) return DIV_ERR_INVALID;
    struct div_world_scene_state *s = calloc(1, sizeof(*s));
    if (!s) return DIV_ERR_INTERNAL;
    scene->state = s;
    char path[PATH_CAP], idx[PATH_CAP], blob[PATH_CAP], rel[128];
    bool loaded = false;
    if (is_bd && save_dir && *save_dir && resolve(path, save_dir, "world.x0"))
        loaded = read_file(path, &s->world, &s->world_len);
    const char *worlds[] = { "main/startup/world.x0", "savegames/BD_ACT1_START/world.x0", "Acts/Act1/Dynamic/world.x0" };
    for (size_t i = is_bd ? 1u : 0u; !loaded && i < (is_bd ? 3u : 1u); ++i)
        if (resolve(path, data_dir, worlds[i])) loaded = read_file(path, &s->world, &s->world_len);
    if (!loaded) { div_world_scene_close(scene); return DIV_ERR_INVALID; }
    if (is_bd) {
        bool shroud_loaded = save_dir && *save_dir && load_shroud(s, save_dir, "shroud.x0");
        if (!shroud_loaded) shroud_loaded = load_shroud(s, data_dir, "savegames/BD_ACT1_START/shroud.x0");
        if (!shroud_loaded) (void)load_shroud(s, data_dir, "Acts/Act1/Dynamic/shroud.x0");
    }
    if (s->world_len < 4096u) { div_world_scene_close(scene); return DIV_ERR_INVALID; }
    size_t sorted[1024], nrows = 0;
    for (size_t y = 0; y < 1024; ++y) {
        size_t off = u32(s->world + y * 4u);
        if (off && (off < 4096u || off > s->world_len)) {
            div_world_scene_close(scene); return DIV_ERR_INVALID;
        }
        s->row_offset[y] = off;
        if (off) {
            size_t i = nrows++;
            while (i && sorted[i - 1] > off) { sorted[i] = sorted[i - 1]; --i; }
            sorted[i] = off;
        }
    }
    for (size_t y = 0; y < 1024; ++y) if (s->row_offset[y]) {
        size_t i = 0;
        while (i < nrows && sorted[i] <= s->row_offset[y]) ++i;
        s->row_size[y] = (i < nrows ? sorted[i] : s->world_len) - s->row_offset[y];
    }
    static const unsigned ids[] = {0, 1, 2, 3, 8, 12};
    static const size_t limits[] = {16u << 20, 16u << 20, 8u << 20, 4u << 20, 4u << 20, 4u << 20};
    for (size_t i = 0; i < 6; ++i) {
        (void)snprintf(rel, sizeof(rel), "static/imagelists/CPackedi.%uc", ids[i]);
        if (!resolve(idx, data_dir, rel)) { if (ids[i] == 1) continue; div_world_scene_close(scene); return DIV_ERR_INVALID; }
        (void)snprintf(rel, sizeof(rel), "static/imagelists/CPackedb.%uc", ids[i]);
        if (!resolve(blob, data_dir, rel)) { if (ids[i] == 1) continue; div_world_scene_close(scene); return DIV_ERR_INVALID; }
        div_status_t status = div_cpacked_bank_open(&s->banks[i], idx, blob, limits[i]);
        if (status != DIV_OK) { div_world_scene_close(scene); return status; }
        s->bank_loaded[i] = true;
    }
uint8_t *defs = NULL; size_t defs_len = 0;
if (resolve(path, data_dir, "static/objects.000") && read_file(path, &defs, &defs_len)) {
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

const div_sprite_rgba_t *div_world_scene_sprite(div_world_scene_t *scene, uint32_t bank, uint32_t id)
{
    if (!scene || !scene->state) return NULL;
    static const uint32_t ids[] = {0, 1, 2, 3, 8, 12};
    for (size_t i = 0; i < 6; ++i) if (ids[i] == bank && scene->state->bank_loaded[i]) return div_cpacked_bank_get(&scene->state->banks[i], id);
    return NULL;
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

bool div_world_scene_find_shroud_center(div_world_scene_t *scene, int32_t *out_tx, int32_t *out_ty)
{
    if (!scene || !scene->state || !scene->state->shroud || !out_tx || !out_ty) return false;
    const uint8_t *shroud = scene->state->shroud + 1;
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
    if (!scene || !scene->state || !fb || !w || !h ||
        (uint64_t)w * 4u > SIZE_MAX || stride < (size_t)w * 4u ||
        (h > 1 && stride > (SIZE_MAX - (size_t)w * 4u) / (h - 1u))) return;
    hp_ratio = unit_ratio(hp_ratio); mp_ratio = unit_ratio(mp_ratio); xp_ratio = unit_ratio(xp_ratio);
    if (!bd) {
        const div_sprite_rgba_t *bar = div_world_scene_sprite(scene, 8, 121);
        if (!bar) return;
        int64_t x = ((int64_t)w - 660) / 2, y = (int64_t)h - 101;
        blit(fb, w, h, stride, bar, x, y);
        hud_vital(scene, fb, w, h, stride, 137, x + 31, y + 70, hp_ratio);
        hud_vital(scene, fb, w, h, stride, 138, x + 530, y + 70, mp_ratio);
        hud_vital(scene, fb, w, h, stride, 182, x + 280, y + 86, xp_ratio);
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
        hud_vital(scene, fb, w, h, stride, 714, x + 5, y + 66, i ? 1.0f : hp_ratio);
        hud_vital(scene, fb, w, h, stride, 715, x + 5, y + 75, i ? 1.0f : mp_ratio);
        hud_vital(scene, fb, w, h, stride, 746, x + 5, y + 84, i ? 1.0f : xp_ratio);
    }
    int64_t x = (int64_t)w - 189, y = 102;
    hud_sprite(scene, fb, w, h, stride, 8, 716, x, y);
    static const uint32_t buttons[] = {717, 721, 725, 863, 733, 259};
    for (size_t i = 0; i < 6; ++i)
        hud_sprite(scene, fb, w, h, stride, 8, buttons[i], x + 6 + (int64_t)(i % 3) * 59,
                   y + (i < 3 ? 5 : 37));
}

div_status_t div_world_scene_render_px(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                                        size_t stride, int64_t cam_x, int64_t cam_y,
                                        bool hd2d, bool draw_hud, bool is_bd,
                                        const div_world_actor_overlay_t *actors, size_t actor_count)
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
    const div_sprite_rgba_t *sp = div_world_scene_sprite(scene, actors[i].bank, actors[i].sprite_id);
    if (!sp) continue;
    if (count == cap) {
        size_t next = cap ? cap * 2 : 256;
        if (next < cap || next > SIZE_MAX / sizeof(*objects)) { free(objects); return DIV_ERR_BOUNDS; }
        draw_object *p = realloc(objects, next * sizeof(*p));
        if (!p) { free(objects); return DIV_ERR_INTERNAL; }
        objects = p; cap = next;
    }
    objects[count++] = (draw_object){actors[i].sprite_id, actors[i].bank, 0,
        actors[i].world_x, actors[i].world_y, 0, actors[i].foot_sort_y,
        actors[i].world_y + sp->height, 1, &actors[i]};
}
    scene_light lights[48], emissive[64]; size_t light_count = 0, emissive_count = 0;
qsort(objects, count, sizeof(*objects), object_order);

    for (size_t i = 0; i < count; ++i) {
        const div_sprite_rgba_t *sp = div_world_scene_sprite(scene, objects[i].bank, objects[i].id);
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

void div_world_scene_render_roof_overlay(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h,
                                         size_t stride, int64_t cam_x, int64_t cam_y, float roof_alpha)
{
    if (!scene || !scene->state || !fb || !w || !h || !(roof_alpha > 0.02f) ||
        (uint64_t)w * 4u > SIZE_MAX || stride < (size_t)w * 4u ||
        (h > 1 && stride > (SIZE_MAX - (size_t)w * 4u) / (h - 1u))) return;
    if (cam_x >= 512 * 64 || cam_y >= 1024 * 64 ||
        cam_x <= -(int64_t)w || cam_y <= -(int64_t)h) return;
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
    }
}

static bool tile_walkable(div_world_scene_t *scene, int64_t wx, int64_t wy, bool is_bd)
{
    if (!scene || !scene->state || wx < 0 || wy < 0 || wx >= 512 * 64 || wy >= 1024 * 64) return false;
    uint32_t tx = (uint32_t)(wx / 64), ty = (uint32_t)(wy / 64);
    const div_world_sector_t *sector = div_world_scene_get_sector(scene, tx / 16, ty / 32);
    if (!sector) return false;
    const div_world_tile_t *tile = &sector->tiles[(ty % 32) * 16 + tx % 16];
    if (tile->g0 < 0 || (is_bd && tile->g0 == 274) || (tile->flags1 & 0x50u) != 0) return false;
    for (size_t i = 0; i < tile->obj_count; ++i) {
        const div_world_obj_ref_t *o = &tile->objs[i];
        uint32_t flags = o->sprite_id < scene->state->obj_def_count ? scene->state->st_w0[o->sprite_id] : 0;
        if ((flags & 0x01000000u) || (o->w1 & 0x20000000u)) continue;
        const div_sprite_rgba_t *sp = div_world_scene_sprite(scene, 0, o->sprite_id);
        if (sp && sp->height >= 48 && !div_world_scene_is_marker_object(scene, o->sprite_id)) return false;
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
    int64_t x = 118 * 64 + 32, y = 304 * 64 + 16;
    if (is_bd) {
        if (div_world_scene_find_shroud_center(scene, &tx, &ty) && ty > 300) {
            x = 171 * 64 + 32; y = 586 * 64 + 16;
        } else { x = 443 * 64 + 16; y = 61 * 64 + 24; }
    }
    if (out_wx) *out_wx = x;
    if (out_wy) *out_wy = y;
}
