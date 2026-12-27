#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif
#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif
#define DIV_VFS_INTERNAL
#define _POSIX_C_SOURCE 200809L
#include "divinity/ui.h"

#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif
#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define UI_PI 3.14159265358979323846f

/* Five columns per glyph, with bit zero at the top. */
static const uint8_t glyphs[65][5] = {
    {0,0,0,0,0}, {0,0,95,0,0}, {0,7,0,7,0}, {20,127,20,127,20},
    {36,42,127,42,18}, {35,19,8,100,98}, {54,73,85,34,80}, {0,5,3,0,0},
    {0,28,34,65,0}, {0,65,34,28,0}, {20,8,62,8,20}, {8,8,62,8,8},
    {0,80,48,0,0}, {8,8,8,8,8}, {0,96,96,0,0}, {32,16,8,4,2},
    {62,81,73,69,62}, {0,66,127,64,0}, {66,97,81,73,70}, {33,65,69,75,49},
    {24,20,18,127,16}, {39,69,69,69,57}, {60,74,73,73,48}, {1,113,9,5,3},
    {54,73,73,73,54}, {6,73,73,41,30}, {0,54,54,0,0}, {0,86,54,0,0},
    {8,20,34,65,0}, {20,20,20,20,20}, {0,65,34,20,8}, {2,1,81,9,6},
    {50,73,121,65,62}, {126,17,17,17,126}, {127,73,73,73,54}, {62,65,65,65,34},
    {127,65,65,34,28}, {127,73,73,73,65}, {127,9,9,9,1}, {62,65,73,73,122},
    {127,8,8,8,127}, {0,65,127,65,0}, {32,64,65,63,1}, {127,8,20,34,65},
    {127,64,64,64,64}, {127,2,12,2,127}, {127,4,8,16,127}, {62,65,65,65,62},
    {127,9,9,9,6}, {62,65,81,33,94}, {127,9,25,41,70}, {70,73,73,73,49},
    {1,1,127,1,1}, {63,64,64,64,63}, {31,32,64,32,31}, {63,64,56,64,63},
    {99,20,8,20,99}, {7,8,112,8,7}, {97,81,73,69,67},
    {0,127,65,65,0}, {2,4,8,16,32}, {0,65,65,127,0},
    {4,2,1,2,4}, {64,64,64,64,64}, {0,0,127,0,0}
};

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (cap != 0) (void)snprintf(dst, cap, "%s", src ? src : "");
}

float div_ui_clamp_scale(float scale)
{
    if (!(scale >= DIV_UI_SCALE_MIN)) return DIV_UI_SCALE_MIN;
    return scale > DIV_UI_SCALE_MAX ? DIV_UI_SCALE_MAX : scale;
}

div_status_t div_ui_layout_init(div_ui_layout_t *out, uint32_t w, uint32_t h, float scale)
{
    if (!out || !w || !h) return DIV_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    out->scale = div_ui_clamp_scale(scale);
    out->phys_w = w; out->phys_h = h;
    out->logical_w = (uint32_t)((double)w / out->scale);
    out->logical_h = (uint32_t)((double)h / out->scale);
    out->font_scale_px = (uint32_t)(out->scale + 0.5f);
    out->glyph_w = 5u * out->font_scale_px;
    out->glyph_h = 7u * out->font_scale_px;
    out->line_h = 8u * out->font_scale_px;
    out->padding_px = 4u * out->font_scale_px;
    return DIV_OK;
}

int32_t div_ui_scale_px(float scale, int32_t px)
{
    double n = (double)div_ui_clamp_scale(scale) * px;
    if (n >= INT32_MAX) return INT32_MAX;
    if (n <= INT32_MIN) return INT32_MIN;
    return (int32_t)(n >= 0 ? n + 0.5 : n - 0.5);
}

uint32_t div_ui_measure_text_w(const char *text, uint32_t scale)
{
    uint64_t col = 0, max = 0;
    if (!text || !scale) return 0;
    for (; *text; ++text) {
        if (*text == '\n') { if (col > max) max = col; col = 0; }
        else if (col < UINT32_MAX) ++col;
    }
    if (col > max) max = col;
    if (!max) return 0;
    if (max > ((uint64_t)UINT32_MAX / scale + 1u) / 6u) return UINT32_MAX;
    return (uint32_t)((max * 6u - 1u) * scale);
}

static void pixel(div_framebuffer_t *fb, int64_t x, int64_t y, uint32_t color)
{
    size_t off;
    size_t row_bytes;
    uint32_t a = color & 255u, inv = 255u - a;
    if (!fb || !fb->rgba || !fb->stride_bytes || !fb->width || !fb->height ||
        (uint64_t)fb->width * 4u > (uint64_t)SIZE_MAX) return;
    row_bytes = (size_t)fb->width * 4u;
    if (fb->stride_bytes < row_bytes || fb->capacity_bytes < row_bytes ||
        fb->height - 1u > (fb->capacity_bytes - row_bytes) / fb->stride_bytes ||
        x < 0 || y < 0 || (uint64_t)x >= fb->width || (uint64_t)y >= fb->height ||
        (size_t)y > SIZE_MAX / fb->stride_bytes) return;
    off = (size_t)y * fb->stride_bytes;
    if ((uint64_t)x > (SIZE_MAX - off) / 4u) return;
    off += (size_t)x * 4u;
    if (off > fb->capacity_bytes || fb->capacity_bytes - off < 4u) return;
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t c = (color >> (24u - 8u * i)) & 255u;
        fb->rgba[off + i] = (uint8_t)((c * a + fb->rgba[off + i] * inv + 127u) / 255u);
    }
    fb->rgba[off + 3] = (uint8_t)(a + (fb->rgba[off + 3] * inv + 127u) / 255u);
}

static bool valid_fb(const div_framebuffer_t *fb)
{
    size_t row_bytes;
    if (!fb || !fb->rgba || !fb->stride_bytes || !fb->width || !fb->height ||
        (uint64_t)fb->width * 4u > (uint64_t)SIZE_MAX) return false;
    row_bytes = (size_t)fb->width * 4u;
    return fb->stride_bytes >= row_bytes && fb->capacity_bytes >= row_bytes &&
           fb->height - 1u <= (fb->capacity_bytes - row_bytes) / fb->stride_bytes;
}

div_status_t div_ui_draw_text(div_framebuffer_t *fb, const div_ui_layout_t *layout,
                              int32_t x, int32_t y, const char *text, uint32_t rgba,
                              uint32_t scale)
{
    int64_t cx = x, cy = y;
    if (!valid_fb(fb) || !layout || !text || !scale) return DIV_ERR_INVALID;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (cx >= (int64_t)fb->width || cy >= (int64_t)fb->height) {
            if (*p != '\n') continue;
        }
        unsigned ch = *p;
        if (ch == '\n') {
            cx = x;
            cy += (int64_t)8 * scale;
            if (cy >= (int64_t)fb->height) break;
            continue;
        }
        if (cx >= (int64_t)fb->width || cy >= (int64_t)fb->height) continue;
        unsigned gi;
        if (ch == '|') gi = 64u;
        else {
            if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
            if (ch < 32 || ch > 95) ch = '?';
            gi = ch - 32u;
        }
        for (unsigned gx = 0; gx < 5; ++gx) for (unsigned gy = 0; gy < 7; ++gy) {
            if (!(glyphs[gi][gx] & (1u << gy))) continue;
            int64_t x0 = cx + (int64_t)gx * scale, y0 = cy + (int64_t)gy * scale;
            int64_t x1 = x0 + scale, y1 = y0 + scale;
            if (x0 < 0) x0 = 0;
            if (y0 < 0) y0 = 0;
            if (x1 > fb->width) x1 = fb->width;
            if (y1 > fb->height) y1 = fb->height;
            for (int64_t yy = y0; yy < y1; ++yy)
                for (int64_t xx = x0; xx < x1; ++xx) pixel(fb, xx, yy, rgba);
        }
        cx += (int64_t)6 * scale;
    }
    return DIV_OK;
}

div_status_t div_radial_init(div_radial_wheel_t *w, div_radial_kind_t kind,
                             int32_t cx, int32_t cy, int32_t inner, int32_t outer)
{
    if (!w || kind > DIV_RADIAL_QUICK_OBJECT || inner < 0 || outer <= inner) return DIV_ERR_INVALID;
    memset(w, 0, sizeof(*w));
    w->kind = kind; w->center_x = cx; w->center_y = cy;
    w->inner_radius = inner; w->outer_radius = outer; w->selected_index = -1;
    return DIV_OK;
}

div_status_t div_radial_add_sector(div_radial_wheel_t *w, uint32_t id, const char *label,
                                   uint32_t action, uint32_t color, bool enabled)
{
    if (!w || !label) return DIV_ERR_INVALID;
    if (w->sector_count >= DIV_UI_MAX_WHEEL_SECTORS) return DIV_ERR_BOUNDS;
    div_radial_sector_t *s = &w->sectors[w->sector_count++];
    s->id = id; copy_text(s->label, sizeof(s->label), label);
    s->action_kind = action; s->color_rgba = color; s->enabled = enabled;
    return DIV_OK;
}

static int32_t radial_index(const div_radial_wheel_t *w, int32_t x, int32_t y)
{
    if (!w || !w->sector_count || w->sector_count > DIV_UI_MAX_WHEEL_SECTORS ||
        w->inner_radius < 0 || w->outer_radius <= w->inner_radius) return -1;
    double dx = (double)x - w->center_x, dy = (double)y - w->center_y;
    double d = dx * dx + dy * dy;
    if (d < (double)w->inner_radius * w->inner_radius ||
        d > (double)w->outer_radius * w->outer_radius) return -1;
    float a = atan2f((float)dy, (float)dx) + UI_PI / 2.0f;
    if (a < 0) a += 2.0f * UI_PI;
    uint32_t i = (uint32_t)(a * w->sector_count / (2.0f * UI_PI));
    return (int32_t)(i < w->sector_count ? i : 0);
}

int32_t div_radial_hit_test(const div_radial_wheel_t *w, int32_t x, int32_t y)
{
    if (!w || !w->visible) return -1;
    int32_t i = radial_index(w, x, y);
    return i >= 0 && w->sectors[i].enabled ? i : -1;
}

div_status_t div_radial_draw(const div_radial_wheel_t *w, const div_ui_layout_t *layout, div_framebuffer_t *fb)
{
    if (!w || !layout || !valid_fb(fb)) return DIV_ERR_INVALID;
    if (!w->visible || !w->sector_count) return DIV_OK;
    if (w->sector_count > DIV_UI_MAX_WHEEL_SECTORS || w->inner_radius < 0 || w->outer_radius <= w->inner_radius) return DIV_ERR_INVALID;
    int64_t x0 = (int64_t)w->center_x - w->outer_radius, x1 = (int64_t)w->center_x + w->outer_radius;
    int64_t y0 = (int64_t)w->center_y - w->outer_radius, y1 = (int64_t)w->center_y + w->outer_radius;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= fb->width) x1 = (int64_t)fb->width - 1;
    if (y1 >= fb->height) y1 = (int64_t)fb->height - 1;
    if (x1 > INT32_MAX) x1 = INT32_MAX;
    if (y1 > INT32_MAX) y1 = INT32_MAX;
    for (int64_t y = y0; y <= y1; ++y) for (int64_t x = x0; x <= x1; ++x) {
        int32_t i = radial_index(w, (int32_t)x, (int32_t)y);
        if (i < 0) continue;
        uint32_t c = w->sectors[i].color_rgba;
        if (!w->sectors[i].enabled) c = (c & 0xffffff00u) | ((c & 255u) / 2u);
        pixel(fb, x, y, c);
        if (i == w->selected_index) pixel(fb, x, y, 0xffffff60u);
    }
    for (uint32_t i = 0; i < w->sector_count; ++i) {
        char label[sizeof(w->sectors[i].label) + 1];
        size_t label_len = strnlen(w->sectors[i].label, sizeof(w->sectors[i].label));
        memcpy(label, w->sectors[i].label, label_len);
        label[label_len] = '\0';
        float a = ((float)i + 0.5f) * (2.0f * UI_PI / w->sector_count) - UI_PI / 2.0f;
        double r = ((double)w->inner_radius + w->outer_radius) / 2.0;
        double lx = w->center_x + cosf(a) * r - div_ui_measure_text_w(label, layout->font_scale_px) / 2.0;
        double ly = w->center_y + sinf(a) * r - layout->glyph_h / 2.0;
        if (lx >= INT32_MIN && lx <= INT32_MAX && ly >= INT32_MIN && ly <= INT32_MAX)
            (void)div_ui_draw_text(fb, layout, (int32_t)lx, (int32_t)ly, label, 0xffffffffu, layout->font_scale_px);
    }
    return DIV_OK;
}

void div_cheatsheet_init_default(div_controller_cheatsheet_t *s, div_lang_code_t lang)
{
    static const char *buttons[] = {"LEFT STICK", "RIGHT STICK", "A", "B", "X", "Y", "LB", "RB", "START"};
    static const char *en[] = {"MOVE", "AIM", "INTERACT", "CANCEL", "ATTACK", "INVENTORY", "PREVIOUS", "NEXT", "MENU"};
    static const char *de[] = {"BEWEGEN", "ZIELEN", "INTERAGIEREN", "ABBRECHEN", "ANGRIFF", "INVENTAR", "ZURUECK", "WEITER", "MENUE"};
    if (!s) return;
    memset(s, 0, sizeof(*s));
    copy_text(s->title, sizeof(s->title), lang == DIV_LANG_DE ? "STEUERUNG" : "CONTROLS");
    s->count = (uint32_t)(sizeof(buttons) / sizeof(buttons[0]));
    for (uint32_t i = 0; i < s->count; ++i) {
        copy_text(s->items[i].button, sizeof(s->items[i].button), buttons[i]);
        copy_text(s->items[i].action, sizeof(s->items[i].action), lang == DIV_LANG_DE ? de[i] : en[i]);
    }
}

div_status_t div_cheatsheet_draw(const div_controller_cheatsheet_t *s, const div_ui_layout_t *l,
                                 div_framebuffer_t *fb, int32_t x, int32_t y)
{
    if (!s || !l || !valid_fb(fb) || !l->font_scale_px || s->count > DIV_UI_MAX_HINT_ITEMS) return DIV_ERR_INVALID;
    if (!s->visible) return DIV_OK;
    char title[sizeof(s->title) + 1];
    size_t title_len = strnlen(s->title, sizeof(s->title));
    memcpy(title, s->title, title_len);
    title[title_len] = '\0';
    (void)div_ui_draw_text(fb, l, x, y, title, 0xffffffffu, l->font_scale_px);
    for (uint32_t i = 0; i < s->count; ++i) {
        char line[sizeof(s->items[i].button) + sizeof(s->items[i].action) + 4];
        int64_t yy = (int64_t)y + (int64_t)(i + 1u) * l->line_h;
        (void)snprintf(line, sizeof(line), "%.*s: %.*s",
                       (int)strnlen(s->items[i].button, sizeof(s->items[i].button)), s->items[i].button,
                       (int)strnlen(s->items[i].action, sizeof(s->items[i].action)), s->items[i].action);
        if (yy >= INT32_MIN && yy <= INT32_MAX)
            (void)div_ui_draw_text(fb, l, x, (int32_t)yy, line, 0xffffffffu, l->font_scale_px);
    }
    return DIV_OK;
}

#if defined(__unix__) || defined(__APPLE__)
static int open_layer_root(const char *root)
{
    if (root[0] != '/') return -1;
#if defined(__linux__)
    const int flags = O_PATH | O_DIRECTORY | O_NOFOLLOW;
#elif defined(__APPLE__)
    const int flags = O_SEARCH | O_DIRECTORY | O_NOFOLLOW;
#else
    const int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW;
#endif
    int fd = open("/", flags);
    if (fd < 0) return -1;
    const char *part = root + 1;
    while (*part) {
        while (*part == '/') ++part;
        if (!*part) break;
        const char *end = strchr(part, '/');
        size_t len = end ? (size_t)(end - part) : strlen(part);
        char name[DIV_VFS_MAX_PATH];
        if (len >= sizeof name || (len == 1 && part[0] == '.') ||
            (len == 2 && part[0] == '.' && part[1] == '.')) {
            (void)close(fd);
            return -1;
        }
        memcpy(name, part, len);
        name[len] = '\0';
        int next = openat(fd, name, flags);
        (void)close(fd);
        if (next < 0) return -1;
        fd = next;
        part = end ? end + 1 : part + len;
    }
    return fd;
}
#endif

div_status_t div_ui_build_mod_preview(const div_vfs_t *vfs, div_mod_manager_preview_t *out)
{
    if (!vfs || !out) return DIV_ERR_INVALID;
    if (vfs->layer_count > DIV_VFS_MAX_LAYERS || vfs->conflict_count > DIV_VFS_MAX_CONFLICTS) return DIV_ERR_BOUNDS;
    memset(out, 0, sizeof(*out));
    out->layer_count = (uint32_t)vfs->layer_count;
    out->total_conflicts = vfs->total_conflict_count > UINT32_MAX ? UINT32_MAX : (uint32_t)vfs->total_conflict_count;
    out->shown_conflicts = vfs->conflict_count < DIV_UI_MAX_MOD_CONFLICTS ? (uint32_t)vfs->conflict_count : DIV_UI_MAX_MOD_CONFLICTS;
    for (uint32_t i = 0; i < out->layer_count; ++i) {
        const div_vfs_layer_t *src = &vfs->layers[i];
        div_mod_layer_preview_t *dst = &out->layers[i];
        copy_text(dst->label, sizeof(dst->label), src->label);
        copy_text(dst->root, sizeof(dst->root), src->root);
        copy_text(dst->version, sizeof(dst->version), "n/a");
        dst->priority = src->priority; dst->is_mod = src->is_mod;
        dst->conflicts_won = vfs->layer_conflicts_won[i];
        dst->conflicts_lost = vfs->layer_conflicts_lost[i];
        if (dst->is_mod) ++out->mod_count;
        FILE *f = NULL;
#if defined(__unix__) || defined(__APPLE__)
        int root_fd = open_layer_root(src->root);
        if (root_fd >= 0) {
            int fd = openat(root_fd, "mod.version", O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
            (void)close(root_fd);
            if (fd >= 0) {
                struct stat st;
                if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) f = fdopen(fd, "rb");
                if (!f) (void)close(fd);
            }
        }
#elif defined(_WIN32)
        char path[DIV_VFS_MAX_PATH + 13];
        int n = snprintf(path, sizeof(path), "%s/mod.version", src->root);
        if (n >= 0 && (size_t)n < sizeof(path)) {
            HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                BY_HANDLE_FILE_INFORMATION info;
                char final[DIV_VFS_MAX_PATH + 8];
                DWORD len = GetFinalPathNameByHandleA(h, final, sizeof final, 0);
                char *resolved = final;
                if (len && len < sizeof final && !strncmp(final, "\\\\?\\UNC\\", 8)) {
                    resolved += 6;
                    *resolved = '\\';
                } else if (len && len < sizeof final && !strncmp(final, "\\\\?\\", 4)) {
                    resolved += 4;
                }
                if (len && len < sizeof final && GetFileInformationByHandle(h, &info) &&
                    !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
                    div_path_inside(src->root, resolved)) {
                    int fd = _open_osfhandle((intptr_t)h, _O_RDONLY | _O_BINARY);
                    if (fd >= 0) {
                        h = INVALID_HANDLE_VALUE;
                        f = _fdopen(fd, "rb");
                        if (!f) (void)_close(fd);
                    }
                }
                if (h != INVALID_HANDLE_VALUE) (void)CloseHandle(h);
            }
        }
#else
        char path[DIV_VFS_MAX_PATH + 13];
        int n = snprintf(path, sizeof(path), "%s/mod.version", src->root);
        if (n >= 0 && (size_t)n < sizeof(path)) f = fopen(path, "rb");
#endif
        if (f) {
            char version[sizeof(dst->version)];
            if (fgets(version, sizeof(version), f) && !ferror(f)) {
                version[strcspn(version, "\r\n")] = '\0';
                if (version[0]) copy_text(dst->version, sizeof(dst->version), version);
            }
            (void)fclose(f);
        }
    }
    for (uint32_t i = 0; i < out->shown_conflicts; ++i) {
        const div_vfs_conflict_t *c = &vfs->conflicts[i];
        div_mod_conflict_preview_t *d = &out->conflicts[i];
        copy_text(d->relpath, sizeof(d->relpath), c->relpath);
        copy_text(d->winner_label, sizeof(d->winner_label), c->winner_label);
        copy_text(d->overridden_label, sizeof(d->overridden_label), c->overridden_label);
        d->winner_priority = c->winner_priority; d->overridden_priority = c->overridden_priority;
    }
    return DIV_OK;
}

static bool append(char *buf, size_t cap, size_t *used, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *used, cap - *used, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - *used) return false;
    *used += (size_t)n;
    return true;
}

div_status_t div_ui_format_mod_preview(const div_mod_manager_preview_t *p, char *buf, size_t cap)
{
    size_t used = 0;
    if (!p || !buf || !cap) return DIV_ERR_INVALID;
    buf[0] = '\0';
    if (p->layer_count > DIV_UI_MAX_MOD_PREVIEWS || p->shown_conflicts > DIV_UI_MAX_MOD_CONFLICTS) return DIV_ERR_BOUNDS;
    if (!append(buf, cap, &used, "Mods: %u  Conflicts: %u\n", p->mod_count, p->total_conflicts)) return DIV_ERR_BOUNDS;
    for (uint32_t i = 0; i < p->layer_count; ++i) {
        const div_mod_layer_preview_t *l = &p->layers[i];
        if (!append(buf, cap, &used, "%.*s [%.*s] priority %d won %u lost %u\n",
                    (int)strnlen(l->label, sizeof(l->label)), l->label,
                    (int)strnlen(l->version, sizeof(l->version)), l->version,
                    l->priority, l->conflicts_won, l->conflicts_lost)) return DIV_ERR_BOUNDS;
    }
    for (uint32_t i = 0; i < p->shown_conflicts; ++i) {
        const div_mod_conflict_preview_t *c = &p->conflicts[i];
        if (!append(buf, cap, &used, "%.*s: %.*s > %.*s\n",
                    (int)strnlen(c->relpath, sizeof(c->relpath)), c->relpath,
                    (int)strnlen(c->winner_label, sizeof(c->winner_label)), c->winner_label,
                    (int)strnlen(c->overridden_label, sizeof(c->overridden_label)), c->overridden_label)) return DIV_ERR_BOUNDS;
    }
    return DIV_OK;
}

void div_photo_mode_init(div_photo_mode_t *pm)
{
    if (!pm) return;
    memset(pm, 0, sizeof(*pm));
    pm->hide_hud = true; pm->zoom_override = 1.0f; pm->exposure = 1.0f;
}

void div_photo_mode_toggle_f10(div_photo_mode_t *pm)
{
    if (pm) pm->active = !pm->active;
}

bool div_ui_should_draw_hud(const div_photo_mode_t *pm, bool show)
{
    return show && !(pm && pm->active && pm->hide_hud);
}

div_status_t div_ui_format_debug_hud(const div_debug_hud_stats_t *s, char *buf, size_t cap)
{
    if (!s || !buf || !cap) return DIV_ERR_INVALID;
    int n = snprintf(buf, cap, "FPS: %.1f  FRAME: %.2f MS\nMIN: %.2f  MAX: %.2f MS\nDRAW: %u  LIGHTS: %u  CULLED: %u\nEAX: %.*s (%u)  VOICES: %u/%u\nWET: %.2f  DECAY: %.2f S  HRTF: %s  EAX: %s",
                     (double)s->fps, (double)s->frame_ms, (double)s->min_frame_ms, (double)s->max_frame_ms,
                     s->draw_calls, s->lights_active, s->lights_culled,
                     (int)strnlen(s->eax.preset_name, sizeof(s->eax.preset_name)), s->eax.preset_name,
                     s->eax.eax_preset_id,
                     s->eax.active_voices, s->eax.max_voices, (double)s->eax.wet_mix, (double)s->eax.reverb_decay_s,
                     s->eax.hrtf_enabled ? "ON" : "OFF", s->eax.eax_active ? "ON" : "OFF");
    return n < 0 || (size_t)n >= cap ? DIV_ERR_BOUNDS : DIV_OK;
}

div_status_t div_ui_draw_debug_hud(const div_debug_hud_stats_t *s, const div_photo_mode_t *pm,
                                   const div_ui_layout_t *l, div_framebuffer_t *fb, int32_t x, int32_t y)
{
    char text[512];
    if (!s || !l || !valid_fb(fb)) return DIV_ERR_INVALID;
    if (!div_ui_should_draw_hud(pm, true)) return DIV_OK;
    div_status_t status = div_ui_format_debug_hud(s, text, sizeof(text));
    return status == DIV_OK ? div_ui_draw_text(fb, l, x, y, text, 0xffffffffu, l->font_scale_px) : status;
}
