/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "divinity/ui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#endif

#define RETAIL_PATH_CAP 4096u
#define RETAIL_FILE_CAP (8u * 1024u * 1024u)

bool div_ui_valid_save_name(const char *name)
{
    if (!name || !*name || *name == '.') return false;
    size_t n = 0;
    for (; name[n]; ++n) {
        unsigned char c = (unsigned char)name[n];
        if (n >= 47u || c < 32u || c >= 127u || strchr("/\\:*?\"<>|", c) ||
            (c == '.' && name[n + 1u] == '.')) return false;
    }
    if (name[n - 1u] == '.' || name[n - 1u] == ' ') return false;
    size_t stem = 0;
    while (stem < n && name[stem] != '.') ++stem;
    while (stem > 0 && name[stem - 1u] == ' ') --stem;
    if (stem == 3u || stem == 4u) {
        char upper[5] = {0};
        for (size_t i = 0; i < stem; ++i) upper[i] = (char)toupper((unsigned char)name[i]);
        if (stem == 3u && (!strcmp(upper, "CON") || !strcmp(upper, "PRN") ||
                           !strcmp(upper, "AUX") || !strcmp(upper, "NUL"))) return false;
        if (stem == 4u && upper[3] >= '1' && upper[3] <= '9' &&
            (!memcmp(upper, "COM", 3u) || !memcmp(upper, "LPT", 3u))) return false;
    }
    return true;
}

bool div_ui_capture_thumb_rgb(const div_framebuffer_t *fb, uint8_t out_rgb[DIV_SAVE_THUMB_BYTES])
{
    if (!fb || !fb->rgba || !fb->width || !fb->height || !out_rgb ||
        (uint64_t)fb->stride_bytes < (uint64_t)fb->width * 4u) return false;
    uint64_t row_end = (uint64_t)fb->width * 4u;
    if (row_end > fb->capacity_bytes ||
        (uint64_t)(fb->height - 1u) > (fb->capacity_bytes - row_end) / fb->stride_bytes) return false;
    for (uint32_t y = 0; y < DIV_SAVE_THUMB_H; ++y) {
        uint32_t sy = (uint32_t)((uint64_t)y * fb->height / DIV_SAVE_THUMB_H);
        for (uint32_t x = 0; x < DIV_SAVE_THUMB_W; ++x) {
            uint32_t sx = (uint32_t)((uint64_t)x * fb->width / DIV_SAVE_THUMB_W);
            const uint8_t *pixel = fb->rgba + (size_t)sy * fb->stride_bytes + (size_t)sx * 4u;
            memcpy(out_rgb + (y * DIV_SAVE_THUMB_W + x) * 3u, pixel, 3u);
        }
    }
    return true;
}

static const char *const k_stat_names[6] = { "STR", "CON", "AGI", "SPD", "SURV", "INT" };
static const char *const k_slot_names[DIV_RETAIL_EQUIP_SLOTS] = {
    "Head", "Neck", "Chest", "Belt", "Gloves", "Boots", "Ring L", "Ring R", "MAIN HAND", "OFF HAND"
};
static const char *const k_cat_names[4] = { "Warrior", "Survivor", "Mage", "Summon" };

static uint32_t retail_item_icon_id(bool is_bd, uint8_t kind)
{
    static const uint32_t dd[] = {420, 57, 59, 162, 138, 1033, 80, 58};
    static const uint32_t bd[] = {420, 56, 58, 164, 136, 420, 47, 42};
    return kind < 8u ? (is_bd ? bd[kind] : dd[kind]) : 420u;
}

enum { INV_EQUIP_SLOTS = DIV_RETAIL_EQUIP_SLOTS, INV_PAGE_SIZE = 16, INV_ROW_X = 324,
       INV_ROW_Y = 60, INV_ROW_STEP = 18, INV_ROW_H = 17,
       INV_ACTION_Y = 312, INV_RECIPE_Y = 344 };
static const char *const k_recipe_names[4] = {"HP+", "MP+", "REST", "ELIX"};
static const char *const k_doll_buttons[4] = {"WARRIOR", "MAGE", "RANGER", "ROGUE"};

static uint32_t inventory_count(const div_retail_ui_view_t *view)
{
    return view->item_count < DIV_RETAIL_MAX_ITEMS ? view->item_count : DIV_RETAIL_MAX_ITEMS;
}

static uint32_t inventory_page(const div_retail_ui_t *ui, uint32_t count, uint32_t *pages)
{
    *pages = (count + INV_PAGE_SIZE - 1u) / INV_PAGE_SIZE;
    if (*pages == 0u) *pages = 1u;
    return ui->inv_page < *pages ? ui->inv_page : *pages - 1u;
}


static void copy_str(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    if (!cap) return;
    if (src) {
        while (src[i] && i + 1u < cap) {
            unsigned char c = (unsigned char)src[i];
            dst[i++] = (c >= 32u && c <= 126u) ? (char)c : ' ';
        }
    }
    dst[i] = '\0';
}

static size_t trim_line(const char *buf, size_t len, size_t *pos, char *out, size_t cap)
{
    size_t start = *pos;
    if (start >= len) { if (cap) out[0] = '\0'; return 0; }
    size_t end = start;
    while (end < len && buf[end] != '\n' && buf[end] != '\r') ++end;
    size_t next = end;
    if (next < len && buf[next] == '\r') ++next;
    if (next < len && buf[next] == '\n') ++next;
    *pos = next;
    size_t s = start, e = end;
    while (s < e && (buf[s] == ' ' || buf[s] == '\t')) ++s;
    while (e > s && (buf[e - 1u] == ' ' || buf[e - 1u] == '\t')) --e;
    size_t n = e - s;
    if (cap) {
        if (n >= cap) n = cap - 1u;
        for (size_t i = 0; i < n; ++i) {
            unsigned char c = (unsigned char)buf[s + i];
            out[i] = (c >= 32u && c <= 126u) ? (char)c : ' ';
        }
        out[n] = '\0';
    }
    return e - s;
}

static bool extract_quoted(const char *line, char *out, size_t cap)
{
    const char *q1 = strchr(line, '"');
    if (!q1) return false;
    ++q1;
    const char *q2 = strchr(q1, '"');
    if (!q2) return false;
    size_t n = (size_t)(q2 - q1);
    if (!cap) return true;
    if (n >= cap) n = cap - 1u;
    memcpy(out, q1, n);
    out[n] = '\0';
    return true;
}

static int32_t parse_csv_i32(const char *line, int32_t vals[5])
{
    int32_t count = 0;
    const char *p = line;
    for (int i = 0; i < 5; ++i) vals[i] = 0;
    while (*p && count < 5) {
        while (*p == ' ' || *p == '\t' || *p == ',') ++p;
        if (!*p) break;
        char *end = NULL;
        long v = strtol(p, &end, 10);
        if (end == p) break;
        if (v < INT32_MIN) v = INT32_MIN;
        if (v > INT32_MAX) v = INT32_MAX;
        vals[count++] = (int32_t)v;
        p = end;
    }
    return count;
}

static bool starts_ci(const char *s, const char *prefix)
{
    while (*prefix) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) return false;
        ++s; ++prefix;
    }
    return true;
}

static bool resolve_ci(char out[RETAIL_PATH_CAP], const char *root, const char *rel)
{
    size_t n = strlen(root);
    if (!n || n >= RETAIL_PATH_CAP) return false;
    memcpy(out, root, n + 1u);
    while (*rel) {
        while (*rel == '/' || *rel == '\\') ++rel;
        if (!*rel) break;
        const char *end = rel;
        while (*end && *end != '/' && *end != '\\') ++end;
        size_t len = (size_t)(end - rel);
        if (!len || len >= RETAIL_PATH_CAP || (len == 1u && rel[0] == '.') ||
            (len == 2u && rel[0] == '.' && rel[1] == '.')) return false;
        const char *name = rel;
#ifndef _WIN32
        char found[RETAIL_PATH_CAP];
        DIR *dir = opendir(out);
        if (!dir) return false;
        bool match = false;
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (strlen(entry->d_name) != len) continue;
            size_t i = 0;
            while (i < len && tolower((unsigned char)entry->d_name[i]) ==
                              tolower((unsigned char)rel[i])) ++i;
            if (i == len) { memcpy(found, entry->d_name, len + 1u); match = true; break; }
        }
        closedir(dir);
        if (!match) return false;
        name = found;
#endif
        if (n + len + 2u > RETAIL_PATH_CAP) return false;
        if (out[n - 1u] != '/' && out[n - 1u] != '\\') out[n++] = '/';
        memcpy(out + n, name, len);
        n += len;
        out[n] = '\0';
        rel = end;
    }
    return true;
}

static char *load_text_rel(const char *root, const char *rel, size_t *out_len)
{
    char path[RETAIL_PATH_CAP];
    if (!resolve_ci(path, root, rel)) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0 || (unsigned long)sz > RETAIL_FILE_CAP || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *buf = malloc((size_t)sz + 1u);
    if (!buf) { fclose(f); return NULL; }
    if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    buf[sz] = '\0';
    if (out_len) *out_len = (size_t)sz;
    return buf;
}

static bool load_bytes_cap(const char *data_dir, const char *rel, size_t max_bytes,
                           uint8_t **out_buf, size_t *out_len)
{
    char path[RETAIL_PATH_CAP];
    int n = snprintf(path, sizeof path, "%s/%s", data_dir, rel);
    if (n < 0 || (size_t)n >= sizeof path) return false;
    FILE *f = fopen(path, "rb");
    if (!f && resolve_ci(path, data_dir, rel)) f = fopen(path, "rb");
    if (!f) return false;
    long sz = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (sz <= 0 || (unsigned long)sz > max_bytes || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }
    size_t len = (size_t)sz;
    uint8_t *buf = malloc(len);
    bool read_ok = buf && fread(buf, 1, len, f) == len;
    if (fclose(f) != 0 || !read_ok) {
        free(buf);
        return false;
    }
    *out_buf = buf;
    *out_len = len;
    return true;
}

static bool load_backdrop(const char *dir, const char *const *paths, div_tga_image_t *img)
{
    for (; *paths; ++paths) {
        uint8_t *buf;
        size_t len;
        if (!load_bytes_cap(dir, *paths, 16u * 1024u * 1024u, &buf, &len)) continue;
        div_status_t st = div_tga_decode_rgba8(buf, len, img);
        free(buf);
        if (st == DIV_OK) return true;
    }
    return false;
}

static bool load_font(const char *dir, const char *const *paths, div_ml_font_t *font)
{
    for (; *paths; ++paths) {
        uint8_t *buf;
        size_t len;
        if (!load_bytes_cap(dir, *paths, 2u * 1024u * 1024u, &buf, &len)) continue;
        div_status_t st = div_ml_font_parse(buf, len, font);
        free(buf);
        if (st == DIV_OK) return true;
        div_ml_font_free(font);
    }
    return false;
}

div_status_t div_retail_skills_parse_dd1(const char *text, size_t len, div_retail_skill_db_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    if (!text) return DIV_ERR_INVALID;
    div_retail_skill_db_t parsed = {0};
    size_t pos = 0;
    char line[512];
    while (pos < len && parsed.count < DIV_RETAIL_SKILL_MAX) {
        size_t n = trim_line(text, len, &pos, line, sizeof line);
        if (n == 0) continue;
        uint32_t idx = parsed.count;
        div_retail_skill_t *s = &parsed.skills[idx];
        copy_str(s->name, sizeof s->name, line);
        s->icon_id = idx;
        s->category = (uint8_t)(idx < 32u ? 0u : idx < 64u ? 1u : 2u);
        for (int i = 0; i < 5; ++i) s->level_cost[i] = 1;
        if (pos < len) {
            (void)trim_line(text, len, &pos, line, sizeof line);
            copy_str(s->desc, sizeof s->desc, line);
        }
        for (int lv = 0; lv < 5 && pos < len; ++lv) {
            (void)trim_line(text, len, &pos, line, sizeof line);
            copy_str(s->level_text[lv], sizeof s->level_text[lv], line);
        }
        ++parsed.count;
    }
    if (parsed.count == 0u) return DIV_ERR_INVALID;
    *out = parsed;
    return DIV_OK;
}

div_status_t div_retail_skills_parse_bd(const char *text, size_t len, div_retail_skill_db_t *out)
{
    if (!out || !text) return DIV_ERR_INVALID;
    div_retail_skill_db_t parsed = {0};
    parsed.has_costs = true;
    size_t pos = 0;
    char line[256];
    while (pos < len && parsed.count < DIV_RETAIL_SKILL_MAX) {
        size_t n = trim_line(text, len, &pos, line, sizeof line);
        if (n == 0) continue;
        uint32_t idx = parsed.count;
        div_retail_skill_t *s = &parsed.skills[idx];
        copy_str(s->name, sizeof s->name, line);
        s->category = (uint8_t)(idx < 32u ? 0u : idx < 64u ? 1u : 2u);
        for (int i = 0; i < 5; ++i) s->level_cost[i] = 1;
        if (pos < len) {
            (void)trim_line(text, len, &pos, line, sizeof line);
            long id = strtol(line, NULL, 10);
            if (id >= 0 && id < 65536) s->icon_id = (uint32_t)id;
        }
        if (pos < len) {
            (void)trim_line(text, len, &pos, line, sizeof line);
            (void)parse_csv_i32(line, s->level_cost);
        }
        if (pos < len) {
            (void)trim_line(text, len, &pos, line, sizeof line);
            (void)parse_csv_i32(line, s->level_req);
        }
        ++parsed.count;
    }
    if (parsed.count == 0u) return DIV_ERR_INVALID;
    *out = parsed;
    return DIV_OK;
}

div_status_t div_retail_charsel_parse_stats(const char *text, size_t len, div_charsel_db_t *out)
{
    if (!out || !text) return DIV_ERR_INVALID;
    div_charsel_stat_preset_t list[DIV_RETAIL_CHARSEL_MAX];
    uint32_t count = 0;
    bool in_block = false;
    div_charsel_stat_preset_t cur = {0};
    size_t pos = 0;
    char line[256];
    while (pos < len) {
        size_t n = trim_line(text, len, &pos, line, sizeof line);
        if (n == 0) continue;
        if (starts_ci(line, "Begin Statsdefinition")) {
            memset(&cur, 0, sizeof cur);
            (void)extract_quoted(line, cur.name, sizeof cur.name);
            in_block = true;
        } else if (starts_ci(line, "End Statsdefinition")) {
            if (in_block && count < DIV_RETAIL_CHARSEL_MAX) list[count++] = cur;
            in_block = false;
        } else if (in_block) {
            int32_t val = 0;
            if (sscanf(line, "PointsLeft %d", &val) == 1) cur.points_left = val;
            else if (sscanf(line, "Strength %d", &val) == 1) cur.stats[0] = val;
            else if (sscanf(line, "Constitution %d", &val) == 1) cur.stats[1] = val;
            else if (sscanf(line, "Agility %d", &val) == 1) cur.stats[2] = val;
            else if (sscanf(line, "Speed %d", &val) == 1) cur.stats[3] = val;
            else if (sscanf(line, "Survival %d", &val) == 1) cur.stats[4] = val;
            else if (sscanf(line, "Intelligence %d", &val) == 1) cur.stats[5] = val;
        }
    }
    if (!count) return DIV_ERR_INVALID;
    out->stat_count = count;
    memcpy(out->stat_presets, list, count * sizeof list[0]);
    return DIV_OK;
}

div_status_t div_retail_charsel_parse_looks(const char *text, size_t len, div_charsel_db_t *out)
{
    if (!out || !text) return DIV_ERR_INVALID;
    div_charsel_look_preset_t list[DIV_RETAIL_CHARSEL_MAX];
    uint32_t count = 0;
    bool in_block = false;
    div_charsel_look_preset_t cur = {0};
    size_t pos = 0;
    char line[256];
    while (pos < len) {
        size_t n = trim_line(text, len, &pos, line, sizeof line);
        if (n == 0) continue;
        if (starts_ci(line, "Begin Looksdefinition")) {
            memset(&cur, 0, sizeof cur);
            (void)extract_quoted(line, cur.name, sizeof cur.name);
            in_block = true;
        } else if (starts_ci(line, "End Looksdefinition")) {
            if (in_block && count < DIV_RETAIL_CHARSEL_MAX) list[count++] = cur;
            in_block = false;
        } else if (in_block) {
            int32_t val = 0;
            if (sscanf(line, "Gender %d", &val) == 1) cur.gender = val;
            else if (sscanf(line, "Body %d", &val) == 1) cur.body = val;
            else if (sscanf(line, "Head %d", &val) == 1) cur.head = val;
            else if (sscanf(line, "Hairstyle %d", &val) == 1) cur.hairstyle = val;
            else if (sscanf(line, "Hair Colour %d", &val) == 1) cur.hair_color = val;
        }
    }
    if (!count) return DIV_ERR_INVALID;
    out->look_count = count;
    memcpy(out->look_presets, list, count * sizeof list[0]);
    return DIV_OK;
}

div_status_t div_retail_charsel_parse_misc(const char *text, size_t len, div_charsel_db_t *out)
{
    if (!out || !text) return DIV_ERR_INVALID;
    size_t pos = 0;
    char line[512];
    bool found = false;
    while (pos < len) {
        size_t n = trim_line(text, len, &pos, line, sizeof line);
        if (n == 0 || starts_ci(line, "//") || starts_ci(line, "/*") || starts_ci(line, "*")) continue;
        if (starts_ci(line, "allowed name characters")) {
            if (extract_quoted(line, out->allowed_chars, sizeof out->allowed_chars)) {
                out->has_allowed = true;
                found = true;
            }
        } else if (starts_ci(line, "NOT allowed name characters")) {
            if (extract_quoted(line, out->disallowed_chars, sizeof out->disallowed_chars)) {
                out->has_disallowed = true;
                found = true;
            }
        }
    }
    return found ? DIV_OK : DIV_ERR_INVALID;
}

div_status_t div_retail_charsel_parse_headpics(const char *text, size_t len, div_charsel_db_t *out)
{
    if (!out || !text) return DIV_ERR_INVALID;
    uint32_t ids[DIV_RETAIL_HEADPIC_MAX];
    uint32_t count = 0;
    size_t pos = 0;
    char line[256];
    while (pos < len && count < DIV_RETAIL_HEADPIC_MAX) {
        size_t n = trim_line(text, len, &pos, line, sizeof line);
        if (n == 0) continue;
        if (isalpha((unsigned char)line[0])) continue;
        const char *p = line;
        while (*p && count < DIV_RETAIL_HEADPIC_MAX) {
            while (*p == ' ' || *p == '\t' || *p == ',') ++p;
            if (!*p) break;
            char *end = NULL;
            long v = strtol(p, &end, 10);
            if (end == p) break;
            if (v >= 0 && v < 65536) ids[count++] = (uint32_t)v;
            p = end;
        }
    }
    if (!count) return DIV_ERR_INVALID;
    out->headpic_count = count;
    memcpy(out->headpic_ids, ids, count * sizeof ids[0]);
    return DIV_OK;
}

bool div_retail_name_allowed(const div_charsel_db_t *db, const char *name)
{
    if (!name || !name[0]) return false;
    size_t len = strlen(name);
    if (len > 31u) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c < 32u || c > 126u) return false;
        if (db && db->has_allowed && db->allowed_chars[0]) {
            if (!strchr(db->allowed_chars, (int)c)) return false;
        } else if (db && db->has_disallowed && db->disallowed_chars[0]) {
            if (strchr(db->disallowed_chars, (int)c)) return false;
        }
    }
    return true;
}

void div_ui_text_append(char *buf, size_t cap, const char *text, const div_charsel_db_t *name_rules)
{
    if (!buf || !cap || !text) return;
    char *end = memchr(buf, '\0', cap);
    if (!end) return;
    size_t len = (size_t)(end - buf);
    for (; len < cap - 1u && *text; ++text) {
        unsigned char ch = (unsigned char)*text;
        if (ch < 0x20u || ch > 0x7Eu) continue;
        buf[len] = (char)ch;
        buf[len + 1u] = '\0';
        if (name_rules && !div_retail_name_allowed(name_rules, buf)) buf[len] = '\0';
        else ++len;
    }
}

void div_ui_text_backspace(char *buf, size_t cap)
{
    if (!buf || !cap) return;
    char *end = memchr(buf, '\0', cap);
    if (!end || end == buf) return;
    do { --end; } while (end > buf && ((unsigned char)*end & 0xC0u) == 0x80u);
    *end = '\0';
}

static void init_default_skills_and_charsel(div_retail_ui_t *ui, bool is_bd)
{
    static const char *const k_def_stats[3] = { "Warrior", "Ranger", "Mage" };
    static const int32_t k_def_vals[3][6] = {
        { 5, 3, 2, 2, 1, 1 },
        { 2, 1, 5, 3, 2, 1 },
        { 1, 1, 2, 2, 3, 5 }
    };
    ui->charsel.stat_count = 3u;
    for (uint32_t i = 0; i < 3u; ++i) {
        copy_str(ui->charsel.stat_presets[i].name, sizeof ui->charsel.stat_presets[i].name, k_def_stats[i]);
        memcpy(ui->charsel.stat_presets[i].stats, k_def_vals[i], sizeof k_def_vals[i]);
    }
    ui->charsel.look_count = 2u;
    copy_str(ui->charsel.look_presets[0].name, sizeof ui->charsel.look_presets[0].name, "Male");
    ui->charsel.look_presets[0].gender = 0;
    copy_str(ui->charsel.look_presets[1].name, sizeof ui->charsel.look_presets[1].name, "Female");
    ui->charsel.look_presets[1].gender = 1;
    copy_str(ui->charsel.allowed_chars, sizeof ui->charsel.allowed_chars,
             "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ ");
    ui->charsel.has_allowed = true;
    static const uint32_t dd_headpics[] = { 1047u, 1051u, 1053u, 1057u, 1060u, 1064u, 1068u, 1071u };
    static const uint32_t bd_headpics[] = { 1512u, 1513u, 1514u, 1515u };
    ui->charsel.headpic_count = is_bd ? 4u : 8u;
    memcpy(ui->charsel.headpic_ids, is_bd ? bd_headpics : dd_headpics,
           ui->charsel.headpic_count * sizeof ui->charsel.headpic_ids[0]);

    static const char *const k_def_skills[6] = {
        "Sword Expertise", "Augment Damage", "Whirlwind",
        "Lockpick", "Trade Mastery", "Restoration"
    };
    ui->skills.count = 6u;
    for (uint32_t i = 0; i < 6u; ++i) {
        copy_str(ui->skills.skills[i].name, sizeof ui->skills.skills[i].name, k_def_skills[i]);
        ui->skills.skills[i].category = (uint8_t)(i < 3u ? 0u : i < 5u ? 1u : 2u);
        for (int lv = 0; lv < 5; ++lv) ui->skills.skills[i].level_cost[lv] = 1 + lv;
    }
    (void)is_bd;
}

void div_retail_ui_init(div_retail_ui_t *ui, bool is_bd)
{
    if (!ui) return;
    memset(ui, 0, sizeof *ui);
    ui->screen = DIV_UI_SCREEN_GAMEPLAY;
    ui->is_bd = is_bd;
    ui->skill_points = 3;
    ui->opt_music_vol = 80;
    ui->opt_sfx_vol = 90;
    ui->opt_ui_scale = 1.0f;
    copy_str(ui->char_name, sizeof ui->char_name, is_bd ? "Champion" : "Hero");
    init_default_skills_and_charsel(ui, is_bd);
    memcpy(ui->alloc_stats, ui->charsel.stat_presets[0].stats, sizeof ui->alloc_stats);
    ui->stat_points_left = ui->charsel.stat_presets[0].points_left;
    ui->save_slot_count = 3u;
    copy_str(ui->save_slots[0], sizeof ui->save_slots[0], "Quick Save (F5)");
    copy_str(ui->save_slots[1], sizeof ui->save_slots[1], "Auto Save");
    copy_str(ui->save_slots[2], sizeof ui->save_slots[2], "Manual Slot 1");
}

void div_retail_ui_free(div_retail_ui_t *ui)
{
    if (!ui) return;
    div_tga_free(&ui->bg_menu);
    div_ml_font_free(&ui->font_title);
    div_ml_font_free(&ui->font_body);
    if (ui->has_portrait_bank) div_cpacked_bank_close(&ui->portrait_bank);
    ui->has_portrait_bank = false;
    ui->has_bg_menu = false;
    ui->has_font_title = ui->has_font_body = false;
}

div_status_t div_retail_ui_load_dir(div_retail_ui_t *ui, const char *data_dir, bool is_bd)
{
    if (!ui) return DIV_ERR_INVALID;
    div_retail_ui_free(ui);
    ui->is_bd = is_bd;
    if (!data_dir || !*data_dir) return DIV_OK;
    static const char *const dd1_menu[] = { "static/back.tga", "static/backs.tga", NULL };
    static const char *const bd_menu[] = { "Static/back.tga", "Static/backb.tga", "Static/backs.tga", NULL };
    static const char *const title_fonts[] = { "fonts/fontbig24.fnt", NULL };
    static const char *const body_fonts[] = {
        "fonts/fontn1.fnt", "fonts/dialog_white.fnt", "fonts/verdana_white_4.fnt", "fonts/dialog_yellow.fnt", NULL
    };
    ui->has_bg_menu = load_backdrop(data_dir, is_bd ? bd_menu : dd1_menu, &ui->bg_menu);
    ui->has_font_title = load_font(data_dir, title_fonts, &ui->font_title);
    ui->has_font_body = load_font(data_dir, body_fonts, &ui->font_body);
    char idx[RETAIL_PATH_CAP], blob[RETAIL_PATH_CAP];
    if (resolve_ci(idx, data_dir, is_bd ? "Static/ImageLists/CPackedi.3c" : "static/imagelists/CPackedi.3c") &&
        resolve_ci(blob, data_dir, is_bd ? "Static/ImageLists/CPackedb.3c" : "static/imagelists/CPackedb.3c"))
        ui->has_portrait_bank = div_cpacked_bank_open(&ui->portrait_bank, idx, blob, 4u << 20) == DIV_OK;
    size_t len = 0;
    char *txt = NULL;
    if (!is_bd) {
        txt = load_text_rel(data_dir, "localizations/english/skills.txt", &len);
        if (txt) { (void)div_retail_skills_parse_dd1(txt, len, &ui->skills); free(txt); }
    } else {
        txt = load_text_rel(data_dir, "Common/skillcosts.txt", &len);
        if (txt) { (void)div_retail_skills_parse_bd(txt, len, &ui->skills); free(txt); }
        txt = load_text_rel(data_dir, "Common/CharSelStats.dat", &len);
        if (txt) {
            if (div_retail_charsel_parse_stats(txt, len, &ui->charsel) == DIV_OK && ui->charsel.stat_count) {
                memcpy(ui->alloc_stats, ui->charsel.stat_presets[0].stats, sizeof ui->alloc_stats);
                ui->stat_points_left = ui->charsel.stat_presets[0].points_left;
            }
            free(txt);
        }
        txt = load_text_rel(data_dir, "Common/CharSelLooks.dat", &len);
        if (txt) { (void)div_retail_charsel_parse_looks(txt, len, &ui->charsel); free(txt); }
        txt = load_text_rel(data_dir, "Common/CharSelMisc.dat", &len);
        if (txt) { (void)div_retail_charsel_parse_misc(txt, len, &ui->charsel); free(txt); }
        txt = load_text_rel(data_dir, "Common/Headpics.dat", &len);
        if (txt) { (void)div_retail_charsel_parse_headpics(txt, len, &ui->charsel); free(txt); }
    }
    return DIV_OK;
}

void div_retail_ui_set_screen(div_retail_ui_t *ui, div_ui_screen_t screen)
{
    if (!ui) return;
    ui->screen = screen;
    ui->selected_idx = 0u;
    ui->scroll_offset = 0u;
}

/* --- Drawing helpers (medieval parchment & bronze palette) --- */

static void blit_rgba_scaled(const uint8_t *rgba, uint32_t src_w, uint32_t src_h,
                             div_framebuffer_t *fb, int64_t left, int64_t top, uint32_t w, uint32_t h)
{
    int64_t x0 = left < 0 ? 0 : left, y0 = top < 0 ? 0 : top;
    int64_t x1 = left + w, y1 = top + h;
    if (x1 > fb->width) x1 = fb->width;
    if (y1 > fb->height) y1 = fb->height;
    if (x0 >= x1 || y0 >= y1) return;
    if (fb->stride_bytes == 0u || (uint64_t)fb->width * 4u > fb->stride_bytes) return;
    uint64_t row_end = (uint64_t)x1 * 4u;
    if (row_end > fb->capacity_bytes ||
        (uint64_t)(y1 - 1) > (fb->capacity_bytes - row_end) / fb->stride_bytes) return;
    for (int64_t y = y0; y < y1; ++y) {
        size_t sy = (uint64_t)(y - top) * src_h / h;
        const uint8_t *row = rgba + sy * src_w * 4u;
        uint8_t *dst = fb->rgba + (size_t)y * fb->stride_bytes + (size_t)x0 * 4u;
        for (int64_t x = x0; x < x1; ++x, dst += 4) {
            size_t sx = (uint64_t)(x - left) * src_w / w;
            const uint8_t *src = row + sx * 4u;
            uint32_t sa = src[3];
            if (sa == 0u) continue;
            if (sa == 255u) { memcpy(dst, src, 4u); continue; }

            uint32_t da = dst[3];
            uint32_t out_a_255 = sa * 255u + da * (255u - sa);
            uint32_t out_a = (out_a_255 + 127u) / 255u;
            if (out_a == 0u) {
                dst[0] = dst[1] = dst[2] = dst[3] = 0u;
            } else {
                for (int c = 0; c < 3; ++c) {
                    uint32_t num = (uint32_t)src[c] * sa * 255u + (uint32_t)dst[c] * da * (255u - sa);
                    dst[c] = (uint8_t)((num + out_a_255 / 2u) / out_a_255);
                }
                dst[3] = (uint8_t)out_a;
            }
        }
    }
}

static void blit_tga_scaled(const div_tga_image_t *img, div_framebuffer_t *fb)
{
    if (!img || !img->rgba || !img->width || !img->height || !fb || !fb->rgba) return;
    blit_rgba_scaled(img->rgba, img->width, img->height, fb, 0, 0, fb->width, fb->height);
}

void div_ui_blit_sprite_fit(const div_sprite_rgba_t *sp, div_framebuffer_t *fb,
                           int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (!sp || !sp->rgba || !sp->width || !sp->height || !fb || !fb->rgba || w <= 0 || h <= 0) return;
    if ((uint64_t)sp->width * (uint64_t)sp->height > sp->rgba_size / 4u) return;
    uint32_t dw = (uint32_t)w, dh = (uint32_t)h;
    if ((uint64_t)dw * sp->height > (uint64_t)dh * sp->width)
        dw = (uint32_t)((uint64_t)dh * sp->width / sp->height);
    else
        dh = (uint32_t)((uint64_t)dw * sp->height / sp->width);
    if (!dw) dw = 1u;
    if (!dh) dh = 1u;
    int64_t left = (int64_t)x + ((uint32_t)w - dw) / 2u;
    int64_t top = (int64_t)y + ((uint32_t)h - dh) / 2u;
    blit_rgba_scaled(sp->rgba, sp->width, sp->height, fb, left, top, dw, dh);
}

static void blend_px(div_framebuffer_t *fb, int32_t x, int32_t y, uint32_t rgb, uint8_t alpha)
{
    if (x < 0 || y < 0 || (uint32_t)x >= fb->width || (uint32_t)y >= fb->height) return;
    uint8_t *p = fb->rgba + (size_t)y * fb->stride_bytes + (size_t)x * 4u;
    uint32_t inv = 255u - alpha;
    p[0] = (uint8_t)(((rgb >> 16) & 255u) * alpha / 255u + p[0] * inv / 255u);
    p[1] = (uint8_t)(((rgb >> 8) & 255u) * alpha / 255u + p[1] * inv / 255u);
    p[2] = (uint8_t)((rgb & 255u) * alpha / 255u + p[2] * inv / 255u);
    p[3] = 255u;
}

static void fill_rect(div_framebuffer_t *fb, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgb, uint8_t alpha)
{
    int32_t x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int32_t x1 = x + w > (int32_t)fb->width ? (int32_t)fb->width : x + w;
    int32_t y1 = y + h > (int32_t)fb->height ? (int32_t)fb->height : y + h;
    for (int32_t py = y0; py < y1; ++py)
        for (int32_t px = x0; px < x1; ++px)
            blend_px(fb, px, py, rgb, alpha);
}

static void draw_box(div_framebuffer_t *fb, int32_t x, int32_t y, int32_t w, int32_t h,
                     uint32_t fill, uint32_t border, uint8_t alpha)
{
    fill_rect(fb, x, y, w, h, fill, alpha);
    fill_rect(fb, x, y, w, 2, border, 255);
    fill_rect(fb, x, y + h - 2, w, 2, border, 255);
    fill_rect(fb, x, y, 2, h, border, 255);
    fill_rect(fb, x + w - 2, y, 2, h, border, 255);
}

static bool has_all_ml_glyphs(const div_ml_font_t *f, const char *text)
{
    if (!f || !text || !text[0]) return false;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p)
        if (*p < 32u || *p >= 127u || (*p != ' ' && f->glyphs[*p].width == 0u)) return false;
    return true;
}

static int32_t measure_ui_text(const div_ml_font_t *f, const char *text, uint32_t scale)
{
    return f ? div_ml_font_measure(f, text) : (int32_t)div_ui_measure_text_w(text, scale);
}

static void draw_ui_text(div_framebuffer_t *fb, const div_ui_layout_t *ly,
                         const div_ml_font_t *f, int32_t x, int32_t y, int32_t w, int32_t h,
                         const char *text, uint32_t rgba, uint32_t scale, bool centered)
{
    if (f && f->raw && fb->stride_bytes <= UINT32_MAX && has_all_ml_glyphs(f, text)) {
        int32_t tw = measure_ui_text(f, text, scale), th = 0;
        for (const unsigned char *p = (const unsigned char *)text; *p; ++p)
            if (*p != ' ' && f->glyphs[*p].height > th) th = f->glyphs[*p].height;
        if (tw <= w && th <= h) {
            (void)div_ml_font_draw_rgba(f, fb->rgba, fb->width, fb->height,
                                      (uint32_t)fb->stride_bytes, centered ? x + (w - tw) / 2 : x,
                                      y + (h - (int32_t)f->line_height) / 2 < y ? y :
                                      y + (h - (int32_t)f->line_height) / 2, text, rgba >> 8);
            return;
        }
    }
    int32_t tw = measure_ui_text(NULL, text, scale);
    if (centered && tw < w) x += (w - tw) / 2;
    (void)div_ui_draw_text(fb, ly, x, y + (h - (int32_t)(DIV_UI_FONT_BASE_H * scale)) / 2,
                           text, rgba, scale);
}

static void draw_btn(div_framebuffer_t *fb, const div_ui_layout_t *ly, const div_ml_font_t *font,
                     int32_t x, int32_t y, int32_t w, int32_t h,
                     const char *label, bool active)
{
    uint32_t bg = active ? 0x4c351eu : 0x261c12u;
    uint32_t bd = active ? 0xe0b868u : 0x8f6f3eu;
    draw_box(fb, x, y, w, h, bg, bd, 245);
    draw_ui_text(fb, ly, font, x + 4, y + 2, w - 8, h - 4, label,
                 active ? 0xfff0c0ffu : 0xe0d0b0ffu, 1, true);
}

static void panel_rect(uint32_t fw, uint32_t fh, int32_t *ox, int32_t *oy, int32_t *ow, int32_t *oh)
{
    int32_t w = (int32_t)fw > 760 ? 720 : (int32_t)fw - 24;
    int32_t h = (int32_t)fh > 520 ? 480 : (int32_t)fh - 24;
    if (w < 320) w = (int32_t)fw;
    if (h < 220) h = (int32_t)fh;
    *ox = ((int32_t)fw - w) / 2;
    *oy = ((int32_t)fh - h) / 2;
    *ow = w;
    *oh = h;
}

static void esc_position(bool art_title, uint32_t fw, int32_t l, int32_t t, int32_t w,
                         int32_t *x, int32_t *y)
{
    *x = art_title ? (int32_t)fw - 68 : l + w - 62;
    *y = art_title ? 12 : t + 6;
}

static void load_slot_rect(int32_t l, int32_t t, int32_t w, int32_t h, uint32_t i,
                           int32_t *x, int32_t *y, int32_t *width, int32_t *height)
{
    int32_t avail = h - 72;
    int32_t step = avail >= (int32_t)(DIV_RETAIL_MAX_SAVES * 38u) ? 38 :
                   (avail > (int32_t)DIV_RETAIL_MAX_SAVES ? avail / (int32_t)DIV_RETAIL_MAX_SAVES : 1);
    int32_t rh = step > 6 ? step - 6 : step;
    int32_t rw = (w > 280 && h >= 190) ? w - 216 : (w > 40 ? w - 40 : (w > 2 ? w - 2 : 1));
    *x = w > 40 ? l + 20 : l + 1;
    *y = t + 56 + (int32_t)i * step;
    *width = rw;
    *height = rh;
}

static bool hit(int32_t px, int32_t py, int32_t x, int32_t y, int32_t w, int32_t h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

div_status_t div_retail_ui_draw(const div_retail_ui_t *ui, const div_retail_ui_view_t *view,
                                div_framebuffer_t *fb, const div_ui_layout_t *layout)
{
    if (!ui || !fb || !fb->rgba || !layout || ui->screen == DIV_UI_SCREEN_GAMEPLAY) return DIV_OK;
    int32_t l = 0, t = 0, w = 0, h = 0;
    panel_rect(fb->width, fb->height, &l, &t, &w, &h);
    char line[160];
    const div_ml_font_t *title_font = ui->has_font_title ? &ui->font_title : NULL;
    const div_ml_font_t *body_font = ui->has_font_body ? &ui->font_body : NULL;

    bool menu_screen = ui->screen == DIV_UI_SCREEN_TITLE || ui->screen == DIV_UI_SCREEN_CHARGEN ||
                       ui->screen == DIV_UI_SCREEN_LOAD || ui->screen == DIV_UI_SCREEN_OPTIONS;
    bool art_title = ui->screen == DIV_UI_SCREEN_TITLE && ui->has_bg_menu;
    if (menu_screen && ui->has_bg_menu)
        blit_tga_scaled(&ui->bg_menu, fb);
    if (!art_title) {
    fill_rect(fb, 0, 0, (int32_t)fb->width, (int32_t)fb->height, 0x090705u, 150);
    /* Double-beveled bronze/parchment ornamental frame with corner rivets. */
    draw_box(fb, l - 2, t - 2, w + 4, h + 4, 0x100c08u, 0x5c4220u, 250);
    draw_box(fb, l, t, w, h, 0x1a140eu, 0xc8a258u, 248);
    draw_box(fb, l + 3, t + 3, w - 6, h - 6, 0x1c150fu, 0x705428u, 255);
    fill_rect(fb, l + 4, t + 4, w - 8, 28, 0x332417u, 255);
    fill_rect(fb, l + 4, t + 31, w - 8, 1, 0xd8b264u, 255);
    /* Corner brass rivets */
    fill_rect(fb, l + 5, t + 5, 3, 3, 0xe8c878u, 255);
    fill_rect(fb, l + w - 8, t + 5, 3, 3, 0xe8c878u, 255);
    fill_rect(fb, l + 5, t + h - 8, 3, 3, 0xe8c878u, 255);
    fill_rect(fb, l + w - 8, t + h - 8, 3, 3, 0xe8c878u, 255);

    static const char *const k_titles[] = {
        "", "DIVINITY REBORN - MAIN MENU", "CHARACTER CREATION",
        "LOAD GAME", "OPTIONS", "INVENTORY & EQUIPMENT",
        "SKILL TREE", "MERCHANT TRADE & BARTER"
    };
    const char *title = ui->screen <= DIV_UI_SCREEN_TRADE ? k_titles[ui->screen] : "MENU";
    draw_ui_text(fb, layout, title_font, l + 14, t + 6, w - 80, 20, title, 0xf2d088ffu, 1, false);
    }
    int32_t esc_x, esc_y;
    esc_position(art_title, fb->width, l, t, w, &esc_x, &esc_y);
    draw_btn(fb, layout, body_font, esc_x, esc_y, 52, 20, "ESC", false);

    if (ui->screen == DIV_UI_SCREEN_TITLE) {
        if (!art_title) {
        const char *game = ui->is_bd ? "BEYOND DIVINITY (v1.4.9 DATA)" : "DIVINE DIVINITY (v2.0.0.21 DATA)";
        draw_ui_text(fb, layout, title_font, l + 10, t + 46, w - 20, 30, game, 0xf5d996ffu, 2, true);
        const char *sub = "CLEAN-ROOM NATIVE C23 + ADA 2022 ENGINE";
        uint32_t sw = div_ui_measure_text_w(sub, 1);
        (void)div_ui_draw_text(fb, layout, l + (w - (int32_t)sw) / 2, t + 78, sub, 0xcab48affu, 1);
        }

        int32_t bw = 240, bx = l + (w - bw) / 2, by = t + 126;
        if (art_title) fill_rect(fb, bx - 18, by - 14, bw + 36, 276, 0x090705u, 155);
        draw_btn(fb, layout, body_font, bx, by,       bw, 34, "NEW GAME", ui->selected_idx == 0);
        draw_btn(fb, layout, body_font, bx, by + 44,  bw, 34, "CHARACTER CREATION", ui->selected_idx == 1);
        draw_btn(fb, layout, body_font, bx, by + 88,  bw, 34, "CONTINUE / LOAD", ui->selected_idx == 2);
        draw_btn(fb, layout, body_font, bx, by + 132, bw, 34, "OPTIONS", ui->selected_idx == 3);
        draw_btn(fb, layout, body_font, bx, by + 176, bw, 34, ui->is_bd ? "SWITCH TO DIVINE DIVINITY" : "SWITCH TO BEYOND DIVINITY", false);
        draw_btn(fb, layout, body_font, bx, by + 220, bw, 34, "QUIT", ui->selected_idx == 4);
    } else if (ui->screen == DIV_UI_SCREEN_CHARGEN) {
        const char *pname = ui->charsel.stat_count ? ui->charsel.stat_presets[ui->preset_stat_idx % ui->charsel.stat_count].name : "Custom";
        const char *lname = ui->charsel.look_count ? ui->charsel.look_presets[ui->preset_look_idx % ui->charsel.look_count].name : "Male";
        uint32_t hpic = ui->charsel.headpic_count ? ui->charsel.headpic_ids[ui->headpic_idx % ui->charsel.headpic_count] : 0u;
        bool valid_name = div_retail_name_allowed(&ui->charsel, ui->char_name);

        snprintf(line, sizeof line, "NAME: %s %s", ui->char_name, valid_name ? "(VALID)" : "(INVALID CHAR)");
        (void)div_ui_draw_text(fb, layout, l + 20, t + 48, line, valid_name ? 0xf2e2c2ffu : 0xff6060ffu, 1);

        draw_box(fb, l + 20, t + 72, 110, 120, 0x261b10u, 0xc8a056u, 255);
        div_cpacked_bank_t bank = ui->portrait_bank;
        const div_sprite_rgba_t *sp = ui->has_portrait_bank ? div_cpacked_bank_get(&bank, hpic) : NULL;
        bool has_portrait = sp && sp->rgba && sp->width && sp->height;
        if (has_portrait) {
            div_ui_blit_sprite_fit(sp, fb, l + 24, t + 76, 102, 94);
            fill_rect(fb, l + 22, t + 172, 106, 18, 0x261b10u, 255);
        } else {
            snprintf(line, sizeof line, "PORTRAIT #%u", hpic);
            (void)div_ui_draw_text(fb, layout, l + 32, t + 122, line, 0xe8d0a0ffu, 1);
        }
        (void)div_ui_draw_text(fb, layout, l + 32, has_portrait ? t + 174 : t + 140, lname, 0xc4aa78ffu, 1);
        draw_btn(fb, layout, body_font, l + 20, t + 200, 110, 24, "NEXT LOOK", false);
        draw_btn(fb, layout, body_font, l + 20, t + 230, 110, 24, "NEXT FACE", false);

        snprintf(line, sizeof line, "CLASS: %s   POINTS LEFT: %d", pname, ui->stat_points_left);
        (void)div_ui_draw_text(fb, layout, l + 160, t + 72, line, 0xffd888ffu, 1);
        for (uint32_t p = 0; p < ui->charsel.stat_count && p < 4u; ++p) {
            draw_btn(fb, layout, body_font, l + 160 + (int32_t)p * 124, t + 92, 114, 24,
                     ui->charsel.stat_presets[p].name, p == (ui->preset_stat_idx % ui->charsel.stat_count));
        }
        for (int i = 0; i < 6; ++i) {
            int32_t ry = t + 132 + i * 32;
            snprintf(line, sizeof line, "%-5s  %2d", k_stat_names[i], ui->alloc_stats[i]);
            (void)div_ui_draw_text(fb, layout, l + 160, ry + 8, line, 0xf0e0c0ffu, 1);
            draw_btn(fb, layout, body_font, l + 250, ry, 28, 22, "-", false);
            draw_btn(fb, layout, body_font, l + 286, ry, 28, 22, "+", ui->stat_points_left > 0);
        }
        draw_btn(fb, layout, body_font, l + w - 180, t + h - 46, 156, 30, "BEGIN ADVENTURE", valid_name);
    } else if (ui->screen == DIV_UI_SCREEN_LOAD) {
        for (uint32_t i = 0; i < ui->save_slot_count && i < DIV_RETAIL_MAX_SAVES; ++i) {
            int32_t sx, sy, sw, sh;
            load_slot_rect(l, t, w, h, i, &sx, &sy, &sw, &sh);
            draw_btn(fb, layout, body_font, sx, sy, sw, sh, ui->save_slots[i], i == ui->selected_idx);
        }
        if (w > 280 && h >= 190) {
            int32_t x = l + w - 184, y = t + 56;
            draw_box(fb, x, y, 164, 124, 0x100c08u, 0xc8a258u, 255);
            bool drew_thumb = false;
            if (view && view->has_load_thumb && view->load_thumb_rgb) {
                int32_t dx = x + 2, dy = y + 2;
                if (dx >= 0 && dy >= 0 && (uint64_t)dx + DIV_SAVE_THUMB_W <= fb->width &&
                    (uint64_t)dy + DIV_SAVE_THUMB_H <= fb->height &&
                    (uint64_t)fb->stride_bytes >= (uint64_t)fb->width * 4u) {
                    uint64_t end = ((uint64_t)dx + DIV_SAVE_THUMB_W) * 4u;
                    uint64_t last = (uint64_t)dy + DIV_SAVE_THUMB_H - 1u;
                    if (end <= fb->capacity_bytes && last <= (fb->capacity_bytes - end) / fb->stride_bytes) {
                        drew_thumb = true;
                        for (uint32_t yy = 0; yy < DIV_SAVE_THUMB_H; ++yy)
                            for (uint32_t xx = 0; xx < DIV_SAVE_THUMB_W; ++xx) {
                                uint8_t *dst = fb->rgba + ((size_t)dy + yy) * fb->stride_bytes + ((size_t)dx + xx) * 4u;
                                const uint8_t *src = view->load_thumb_rgb + (yy * DIV_SAVE_THUMB_W + xx) * 3u;
                                memcpy(dst, src, 3u); dst[3] = 255u;
                            }
                    }
                }
            }
            if (!drew_thumb) {
                (void)div_ui_draw_text(fb, layout, x + 42, y + 58, "NO PREVIEW", 0xf0e0c0ffu, 1);
            }
        }
    } else if (ui->screen == DIV_UI_SCREEN_OPTIONS) {
        int32_t ox = l + 40, oy = t + 60;
        draw_btn(fb, layout, body_font, ox, oy,       320, 30, ui->opt_aspect_4_3 ? "ASPECT: 4:3 CLASSIC" : "ASPECT: 16:9 WIDESCREEN", ui->opt_aspect_4_3);
        draw_btn(fb, layout, body_font, ox, oy + 42,  320, 30, ui->opt_hd2d ? "RENDERER: HD-2D ENHANCED" : "RENDERER: CLASSIC PIXEL", ui->opt_hd2d);
        snprintf(line, sizeof line, "BORDERS MODE: %u", (unsigned)ui->opt_borders_mode);
        draw_btn(fb, layout, body_font, ox, oy + 84,  320, 30, line, false);
        snprintf(line, sizeof line, "MUSIC VOL: %3u%%", (unsigned)ui->opt_music_vol);
        (void)div_ui_draw_text(fb, layout, ox, oy + 138, line, 0xf0e0c0ffu, 1);
        draw_btn(fb, layout, body_font, ox + 170, oy + 128, 34, 26, "-", false);
        draw_btn(fb, layout, body_font, ox + 212, oy + 128, 34, 26, "+", false);
        snprintf(line, sizeof line, "SFX VOL:   %3u%%", (unsigned)ui->opt_sfx_vol);
        (void)div_ui_draw_text(fb, layout, ox, oy + 176, line, 0xf0e0c0ffu, 1);
        draw_btn(fb, layout, body_font, ox + 170, oy + 166, 34, 26, "-", false);
        draw_btn(fb, layout, body_font, ox + 212, oy + 166, 34, 26, "+", false);
        snprintf(line, sizeof line, "UI SCALE:  %.1fx", (double)ui->opt_ui_scale);
        (void)div_ui_draw_text(fb, layout, ox, oy + 214, line, 0xf0e0c0ffu, 1);
        draw_btn(fb, layout, body_font, ox + 170, oy + 204, 34, 26, "-", false);
        draw_btn(fb, layout, body_font, ox + 212, oy + 204, 34, 26, "+", false);
    } else if (ui->screen == DIV_UI_SCREEN_INVENTORY && view) {
        /* Left column: equipment and character stats. */
        (void)div_ui_draw_text(fb, layout, l + 16, t + 42, "EQUIPMENT (10 SLOTS)", 0xffd888ffu, 1);
        for (uint32_t s = 0; s < INV_EQUIP_SLOTS; ++s) {
            int32_t col = (int32_t)(s % 2u), row = (int32_t)(s / 2u);
            int32_t bx = l + 16 + col * 144, by = t + 56 + row * 42;
            draw_box(fb, bx, by, 136, 39, 0x241a10u, view->equip_names[s][0] ? 0xd8b060u : 0x6c5434u, 245);
            (void)div_ui_draw_text(fb, layout, bx + 6, by + 3, k_slot_names[s], 0xc8ae80ffu, 1);
            const char *en = view->equip_names[s][0] ? view->equip_names[s] : "(empty)";
            (void)div_ui_draw_text(fb, layout, bx + 6, by + 15, en, 0xf4e8d0ffu, 1);
            if (view->equip_names[s][0] && view->equip_max_dur[s] > 0) {
                snprintf(line, sizeof line, "DUR %d/%d", view->equip_dur[s], view->equip_max_dur[s]);
                (void)div_ui_draw_text(fb, layout, bx + 6, by + 27, line,
                                       view->equip_dur[s] < view->equip_max_dur[s] / 3 ? 0xff7050ffu : 0x90d890ffu, 1);
            }
        }
        snprintf(line, sizeof line, "LVL %d  HP %d/%d  MP %d/%d", view->level, view->hp, view->max_hp, view->mp, view->max_mp);
        (void)div_ui_draw_text(fb, layout, l + 16, t + 272, line, 0xf2e0c0ffu, 1);
        snprintf(line, sizeof line, "ATK %d  DEF %d  GOLD %d  WT %d/%d", view->atk, view->def, view->gold, view->weight, view->max_weight);
        (void)div_ui_draw_text(fb, layout, l + 16, t + 288, line, 0xe8c878ffu, 1);
        draw_btn(fb, layout, body_font, l + 16, t + INV_ACTION_Y, 104, 26, "REPAIR ALL", view->repair_all_cost > 0);
        draw_btn(fb, layout, body_font, l + 126, t + INV_ACTION_Y, 78, 26, "CHARM", true);
        draw_btn(fb, layout, body_font, l + 210, t + INV_ACTION_Y, 88, 26, "ENCHANT", true);
        for (int32_t r = 0; r < 4; ++r)
            draw_btn(fb, layout, body_font, l + 16 + r * 72, t + INV_RECIPE_Y, 66, 24, k_recipe_names[r], true);
        draw_btn(fb, layout, body_font, l + 16, t + 374, 90, 24, "IDENT", true);
        draw_btn(fb, layout, body_font, l + 112, t + 374, 90, 24, "SPLIT", true);

        uint32_t count = inventory_count(view), pages;
        uint32_t page = inventory_page(ui, count, &pages);
        snprintf(line, sizeof line, "BACKPACK P%u/%u", (unsigned)(page + 1u), (unsigned)pages);
        (void)div_ui_draw_text(fb, layout, l + INV_ROW_X, t + 40, line, 0xffd888ffu, 1);
        draw_btn(fb, layout, body_font, l + w - 64, t + 38, 22, 18, "<", false);
        draw_btn(fb, layout, body_font, l + w - 38, t + 38, 22, 18, ">", false);
        for (uint32_t row = 0; row < INV_PAGE_SIZE; ++row) {
            uint32_t i = page * INV_PAGE_SIZE + row;
            if (i >= count) break;
            int32_t iy = t + INV_ROW_Y + (int32_t)row * INV_ROW_STEP;
            const div_retail_ui_item_t *it = &view->items[i];
            draw_box(fb, l + INV_ROW_X, iy, w - 340, INV_ROW_H,
                     it->equipped ? 0x4c351eu : 0x261c12u, it->equipped ? 0xe0b868u : 0x8f6f3eu, 245);
            if (ui->has_portrait_bank) {
                div_cpacked_bank_t bank = ui->portrait_bank;
                const div_sprite_rgba_t *sp = div_cpacked_bank_get(&bank, retail_item_icon_id(ui->is_bd, it->kind));
                if (sp) div_ui_blit_sprite_fit(sp, fb, l + 326, iy + 1, 15, 15);
            }
            if (it->qty <= 0) snprintf(line, sizeof line, "(empty)");
            else snprintf(line, sizeof line, "%s x%d%s%s", it->name, it->qty,
                          it->equipped ? " [E]" : "", view->item_unidentified[i] ? " [?]" : "");
            uint32_t color = view->item_rarity[i] == 1u ? 0x6098ffffu :
                             view->item_rarity[i] == 2u ? 0xffd060ffu :
                             view->item_rarity[i] == 3u ? 0x70d878ffu : 0xf4e8d0ffu;
            (void)div_ui_draw_text(fb, layout, l + 344, iy + 4, line, color, 1);
        }
        if (count > 0u) {
            uint32_t tip_idx = ui->selected_idx < count ? ui->selected_idx : 0u;
            const div_retail_ui_item_t *tip = &view->items[tip_idx];
            uint32_t dur_col = (tip->max_durability > 0 && tip->durability < tip->max_durability / 3) ? 0xff6050ffu
                             : (tip->max_durability > 0 && tip->durability < (tip->max_durability * 2) / 3) ? 0xffd060ffu
                             : 0xd8c898ffu;
            snprintf(line, sizeof line, "ITEM: %s | PWR %d (+%u charm) | DUR %d/%d | WT %d | VAL %dg",
                     tip->name, tip->power, (unsigned)tip->charm_bonus, tip->durability, tip->max_durability, tip->weight, tip->value);
            (void)div_ui_draw_text(fb, layout, l + 16, t + h - 40, line, dur_col, 1);
        }
        if (view->book_count > 0u) {
            snprintf(line, sizeof line, "LORE BOOKS: %u loaded (active #%u)", view->book_count, view->active_book_id);
            (void)div_ui_draw_text(fb, layout, l + 324, t + h - 24, line, 0xc8b8e8ffu, 1);
        }
        if (view->status_line[0])
            (void)div_ui_draw_text(fb, layout, l + 16, t + h - 24, view->status_line, 0xfff0a0ffu, 1);
        if (view->hover_tooltip[0]) {
            draw_box(fb, l + 16, t + h - 62, w - 32, 18, 0x241a10u, 0xc8a056u, 245);
            (void)div_ui_draw_text(fb, layout, l + 20, t + h - 58, view->hover_tooltip, 0xf4e8d0ffu, 1);
        }
    } else if (ui->screen == DIV_UI_SCREEN_SKILLS) {
        for (int c = 0; c < (ui->is_bd ? 4 : 3); ++c) {
            draw_btn(fb, layout, body_font, l + 16 + c * 116, t + 40, 108, 24, k_cat_names[c], ui->skill_category == c);
        }
        snprintf(line, sizeof line, "SKILL POINTS: %d   LOADED: %u", ui->skill_points, ui->skills.count);
        (void)div_ui_draw_text(fb, layout, l + w - 210, t + 48, line, 0xffd888ffu, 1);
        if (ui->is_bd && ui->skill_category == 3) {
            draw_box(fb, l + 20, t + 78, w - 40, 150, 0x241a10u, 0xc8a056u, 245);
            (void)div_ui_draw_text(fb, layout, l + 34, t + 94, "SUMMONING DOLL (BEYOND DIVINITY)", 0xffd888ffu, 1);
            if (view) {
                static const char *const k_doll_cls[4] = {"Warrior", "Mage", "Ranger", "Rogue"};
                const char *dc = view->doll_class < 4u ? k_doll_cls[view->doll_class] : "Warrior";
                snprintf(line, sizeof line, "STATUS: %s  CLASS: %s  HP %d/%d",
                         view->doll_active ? "ACTIVE" : "DISMISSED", dc, view->doll_hp, view->doll_max_hp);
                (void)div_ui_draw_text(fb, layout, l + 34, t + 120, line, 0xf2e2c2ffu, 1);
            }
            for (int32_t c = 0; c < 4; ++c)
                draw_btn(fb, layout, body_font, l + 34 + c * 104, t + 142, 98, 22, k_doll_buttons[c], view && view->doll_class == c);
            draw_btn(fb, layout, body_font, l + 34, t + 176, 180, 28, view && view->doll_active ? "DISMISS DOLL" : "SUMMON DOLL", true);
            draw_btn(fb, layout, body_font, l + 224, t + 176, 120, 28, "EQUIP DOLL", true);
            draw_btn(fb, layout, body_font, l + 354, t + 176, 112, 28,
                     view && view->dk_stance == 1u ? "DK: DEF" :
                     view && view->dk_stance == 2u ? "DK: PASS" : "DK: AGGR", true);
            if (view) {
                snprintf(line, sizeof line, "DOLL ATK %d  DEF %d", view->doll_atk, view->doll_def);
                (void)div_ui_draw_text(fb, layout, l + 34, t + 212, line, 0xf2e2c2ffu, 1);
            }
            draw_box(fb, l + 20, t + 240, w - 40, 128, 0x241a10u, 0xc8a056u, 245);
            (void)div_ui_draw_text(fb, layout, l + 34, t + 256, "BATTLEFIELDS (ENDLESS RIFT FLOORS)", 0xffd888ffu, 1);
            if (view && view->in_battlefield) {
                snprintf(line, sizeof line, "STATUS: IN BATTLEFIELD - FLOOR %u", (unsigned)view->bf_floor);
                (void)div_ui_draw_text(fb, layout, l + 34, t + 282, line, 0x90f0a0ffu, 1);
                draw_btn(fb, layout, body_font, l + 34, t + 314, 180, 32, "NEXT FLOOR", true);
                draw_btn(fb, layout, body_font, l + 230, t + 314, 180, 32, "EXIT BATTLEFIELD", true);
            } else {
                (void)div_ui_draw_text(fb, layout, l + 34, t + 282, "STATUS: READY TO ENTER RIFT", 0xf2e2c2ffu, 1);
                draw_btn(fb, layout, body_font, l + 34, t + 314, 180, 32, "ENTER BATTLEFIELD", true);
            }
        } else {
            uint32_t shown = 0;
            for (uint32_t i = 0; i < ui->skills.count && shown < 10u; ++i) {
                const div_retail_skill_t *sk = &ui->skills.skills[i];
                if (sk->category != ui->skill_category) continue;
                int32_t ry = t + 74 + (int32_t)shown * 36;
                uint8_t lv = ui->skill_levels[i];
                int32_t cost = lv < 5u ? sk->level_cost[lv] : 0;
                draw_box(fb, l + 16, ry, w - 32, 32, 0x221910u, lv ? 0xd8b060u : 0x6a5434u, 245);
                snprintf(line, sizeof line, "%s [LV %u/5]  COST %d", sk->name, (unsigned)lv, cost);
                (void)div_ui_draw_text(fb, layout, l + 24, ry + 6, line, 0xf6e6c4ffu, 1);
                if (sk->desc[0]) {
                    char desc_clip[96];
                    size_t di = 0, oi = 0;
                    while (sk->desc[di] && oi + 1u < sizeof desc_clip) {
                        if (sk->desc[di] == '\\' && (sk->desc[di + 1u] == 'n' || sk->desc[di + 1u] == 'r')) {
                            if (oi && desc_clip[oi - 1u] != ' ') desc_clip[oi++] = ' ';
                            di += 2u;
                            continue;
                        }
                        unsigned char ch = (unsigned char)sk->desc[di++];
                        desc_clip[oi++] = (ch >= 32u && ch <= 126u) ? (char)ch : ' ';
                    }
                    desc_clip[oi] = '\0';
                    if (sk->desc[di]) {
                        char *sp = strrchr(desc_clip, ' ');
                        if (sp && (size_t)(sp - desc_clip) > 20u) *sp = '\0';
                    }
                    (void)div_ui_draw_text(fb, layout, l + 24, ry + 19, desc_clip, 0xbaa47cffu, 1);
                }
                int32_t req_cost = cost > 0 ? cost : 1;
                if (lv > 0u) draw_btn(fb, layout, body_font, l + w - 166, ry + 5, 58, 22, "CAST", true);
                draw_btn(fb, layout, body_font, l + w - 102, ry + 5, 76, 22, lv < 5u ? "LEARN" : "MAX", ui->skill_points >= req_cost && lv < 5u);
                ++shown;
            }
        }
    } else if (ui->screen == DIV_UI_SCREEN_TRADE && view) {
        int32_t half = (w - 48) / 2;
        snprintf(line, sizeof line, "PLAYER (GOLD: %d)  SELL %d%%", view->gold, view->barter_sell_pct);
        (void)div_ui_draw_text(fb, layout, l + 16, t + 42, line, 0xffd888ffu, 1);
        snprintf(line, sizeof line, "%s  BUY %d%%", view->merchant_name[0] ? view->merchant_name : "MERCHANT", view->barter_buy_pct);
        (void)div_ui_draw_text(fb, layout, l + 32 + half, t + 42, line, 0xffd888ffu, 1);

        for (uint32_t i = 0; i < view->item_count && i < 12u; ++i) {
            const div_retail_ui_item_t *it = &view->items[i];
            int32_t sp = (int32_t)((int64_t)it->value * view->barter_sell_pct / 100);
            if (sp < 1) sp = 1;
            bool sellable = !it->equipped && it->kind != 5u && it->qty > 0;
            if (it->equipped)
                snprintf(line, sizeof line, "%s x%d [E]", it->name, it->qty);
            else if (it->kind == 5u)
                snprintf(line, sizeof line, "%s x%d [KEY]", it->name, it->qty);
            else
                snprintf(line, sizeof line, "%s x%d (+%dg)", it->name, it->qty, sp);
            draw_btn(fb, layout, body_font, l + 16, t + 60 + (int32_t)i * 28, half, 24, line, sellable);
        }
        for (uint32_t i = 0; i < view->merchant_count && i < 12u; ++i) {
            const div_retail_ui_item_t *it = &view->merchant_items[i];
            int32_t bp = (int32_t)((int64_t)it->value * view->barter_buy_pct / 100);
            if (bp < 1) bp = 1;
            snprintf(line, sizeof line, "%s x%d (-%dg)", it->name, it->qty, bp);
            draw_btn(fb, layout, body_font, l + 32 + half, t + 60 + (int32_t)i * 28, half, 24, line, view->gold >= bp);
        }
        snprintf(line, sizeof line, "REPAIR ALL (%dg)", view->repair_all_cost);
        draw_btn(fb, layout, body_font, l + 16, t + h - 46, 190, 28, line, view->repair_all_cost > 0 && view->gold >= view->repair_all_cost);
        draw_btn(fb, layout, body_font, l + 220, t + h - 46, 110, 28, "GIFT 25g", view->gold >= 25);
        snprintf(line, sizeof line, "MERCHANT GOLD: %d  ATTITUDE: %d", view->merchant_gold, view->merchant_attitude);
        (void)div_ui_draw_text(fb, layout, l + 32 + half, t + h - 64, line, 0xc8b488ffu, 1);
        snprintf(line, sizeof line, "BARTER: SELL %d%% / BUY %d%%", view->barter_sell_pct, view->barter_buy_pct);
        (void)div_ui_draw_text(fb, layout, l + w - 220, t + h - 36, line, 0xc8b488ffu, 1);
        if (view->status_line[0])
            (void)div_ui_draw_text(fb, layout, l + 16, t + h - 80, view->status_line, 0xfff0a0ffu, 1);
    }
    return DIV_OK;
}

div_retail_ui_action_t div_retail_ui_hit_test(const div_retail_ui_t *ui, const div_retail_ui_view_t *view,
                                              uint32_t fb_w, uint32_t fb_h, int32_t px, int32_t py,
                                              int32_t *out_index)
{
    if (out_index) *out_index = -1;
    if (!ui || ui->screen == DIV_UI_SCREEN_GAMEPLAY) return DIV_UI_ACT_NONE;
    int32_t l = 0, t = 0, w = 0, h = 0;
    panel_rect(fb_w, fb_h, &l, &t, &w, &h);
    bool art_title = ui->screen == DIV_UI_SCREEN_TITLE && ui->has_bg_menu;
    int32_t esc_x, esc_y;
    esc_position(art_title, fb_w, l, t, w, &esc_x, &esc_y);
    if (hit(px, py, esc_x, esc_y, 52, 20)) return DIV_UI_ACT_CLOSE;

    if (ui->screen == DIV_UI_SCREEN_TITLE) {
        int32_t bw = 240, bx = l + (w - bw) / 2, by = t + 126;
        if (hit(px, py, bx, by,       bw, 34)) return DIV_UI_ACT_NEW_GAME;
        if (hit(px, py, bx, by + 44,  bw, 34)) return DIV_UI_ACT_OPEN_CHARGEN;
        if (hit(px, py, bx, by + 88,  bw, 34)) return DIV_UI_ACT_OPEN_LOAD;
        if (hit(px, py, bx, by + 132, bw, 34)) return DIV_UI_ACT_OPEN_OPTIONS;
        if (hit(px, py, bx, by + 176, bw, 34)) return DIV_UI_ACT_TOGGLE_CAMPAIGN;
        if (hit(px, py, bx, by + 220, bw, 34)) return DIV_UI_ACT_QUIT;
    } else if (ui->screen == DIV_UI_SCREEN_CHARGEN) {
        if (hit(px, py, l + 20, t + 200, 110, 24)) return DIV_UI_ACT_NEXT_LOOK;
        if (hit(px, py, l + 20, t + 230, 110, 24)) return DIV_UI_ACT_NEXT_HEADPIC;
        for (uint32_t p = 0; p < ui->charsel.stat_count && p < 4u; ++p) {
            if (hit(px, py, l + 160 + (int32_t)p * 124, t + 92, 114, 24)) {
                if (out_index) *out_index = (int32_t)p;
                return DIV_UI_ACT_SELECT_PRESET;
            }
        }
        for (int i = 0; i < 6; ++i) {
            int32_t ry = t + 132 + i * 32;
            if (hit(px, py, l + 250, ry, 28, 22)) { if (out_index) *out_index = i; return DIV_UI_ACT_STAT_DEC; }
            if (hit(px, py, l + 286, ry, 28, 22)) { if (out_index) *out_index = i; return DIV_UI_ACT_STAT_INC; }
        }
        if (hit(px, py, l + w - 180, t + h - 46, 156, 30)) return DIV_UI_ACT_CONFIRM_CHARGEN;
    } else if (ui->screen == DIV_UI_SCREEN_LOAD) {
        for (uint32_t i = 0; i < ui->save_slot_count && i < DIV_RETAIL_MAX_SAVES; ++i) {
            int32_t sx, sy, sw, sh;
            load_slot_rect(l, t, w, h, i, &sx, &sy, &sw, &sh);
            if (hit(px, py, sx, sy, sw, sh)) {
                if (out_index) *out_index = (int32_t)i;
                return DIV_UI_ACT_LOAD_SLOT;
            }
        }
    } else if (ui->screen == DIV_UI_SCREEN_OPTIONS) {
        int32_t ox = l + 40, oy = t + 60;
        if (hit(px, py, ox, oy, 320, 30)) return DIV_UI_ACT_OPT_TOGGLE_ASPECT;
        if (hit(px, py, ox, oy + 42, 320, 30)) return DIV_UI_ACT_OPT_TOGGLE_HD2D;
        if (hit(px, py, ox, oy + 84, 320, 30)) return DIV_UI_ACT_OPT_CYCLE_BORDERS;
        if (hit(px, py, ox + 170, oy + 128, 34, 26)) { if (out_index) *out_index = -10; return DIV_UI_ACT_OPT_MUSIC_DELTA; }
        if (hit(px, py, ox + 212, oy + 128, 34, 26)) { if (out_index) *out_index = 10; return DIV_UI_ACT_OPT_MUSIC_DELTA; }
        if (hit(px, py, ox + 170, oy + 166, 34, 26)) { if (out_index) *out_index = -10; return DIV_UI_ACT_OPT_SFX_DELTA; }
        if (hit(px, py, ox + 212, oy + 166, 34, 26)) { if (out_index) *out_index = 10; return DIV_UI_ACT_OPT_SFX_DELTA; }
        if (hit(px, py, ox + 170, oy + 204, 34, 26)) { if (out_index) *out_index = -1; return DIV_UI_ACT_OPT_SCALE_DELTA; }
        if (hit(px, py, ox + 212, oy + 204, 34, 26)) { if (out_index) *out_index = 1; return DIV_UI_ACT_OPT_SCALE_DELTA; }
    } else if (ui->screen == DIV_UI_SCREEN_INVENTORY && view) {
        for (uint32_t s = 0; s < INV_EQUIP_SLOTS; ++s) {
            int32_t bx = l + 16 + (int32_t)(s % 2u) * 144, by = t + 56 + (int32_t)(s / 2u) * 42;
            if (hit(px, py, bx, by, 136, 39)) { if (out_index) *out_index = (int32_t)s; return DIV_UI_ACT_INV_UNEQUIP; }
        }
        if (hit(px, py, l + 16, t + INV_ACTION_Y, 104, 26)) return DIV_UI_ACT_INV_REPAIR_ALL;
        if (hit(px, py, l + 126, t + INV_ACTION_Y, 78, 26)) return DIV_UI_ACT_SOCKET_CHARM;
        if (hit(px, py, l + 210, t + INV_ACTION_Y, 88, 26)) return DIV_UI_ACT_ENCHANT;
        if (hit(px, py, l + 16, t + 374, 90, 24)) return DIV_UI_ACT_INV_IDENTIFY;
        if (hit(px, py, l + 112, t + 374, 90, 24)) return DIV_UI_ACT_INV_SPLIT;
        for (int32_t r = 0; r < 4; ++r) {
            if (hit(px, py, l + 16 + r * 72, t + INV_RECIPE_Y, 66, 24)) {
                if (out_index) *out_index = r;
                return DIV_UI_ACT_ALCHEMY_RECIPE;
            }
        }
        if (hit(px, py, l + w - 64, t + 38, 22, 18)) { if (out_index) *out_index = -1; return DIV_UI_ACT_INV_PAGE; }
        if (hit(px, py, l + w - 38, t + 38, 22, 18)) { if (out_index) *out_index = 1; return DIV_UI_ACT_INV_PAGE; }
        uint32_t count = inventory_count(view), pages;
        uint32_t page = inventory_page(ui, count, &pages);
        for (uint32_t row = 0; row < INV_PAGE_SIZE; ++row) {
            uint32_t i = page * INV_PAGE_SIZE + row;
            if (i >= count) break;
            if (hit(px, py, l + INV_ROW_X, t + INV_ROW_Y + (int32_t)row * INV_ROW_STEP, w - 340, INV_ROW_H)) {
                if (out_index) *out_index = (int32_t)i;
                return DIV_UI_ACT_INV_USE_OR_EQUIP;
            }
        }
    } else if (ui->screen == DIV_UI_SCREEN_SKILLS) {
        for (int c = 0; c < (ui->is_bd ? 4 : 3); ++c) {
            if (hit(px, py, l + 16 + c * 116, t + 40, 108, 24)) {
                if (out_index) *out_index = c;
                return DIV_UI_ACT_SKILL_CATEGORY;
            }
        }
        if (ui->is_bd && ui->skill_category == 3) {
            for (int32_t c = 0; c < 4; ++c) {
                if (hit(px, py, l + 34 + c * 104, t + 142, 98, 22)) {
                    if (out_index) *out_index = c;
                    return DIV_UI_ACT_DOLL_CLASS;
                }
            }
            if (hit(px, py, l + 34, t + 176, 180, 28)) return DIV_UI_ACT_SKILL_SUMMON_DOLL;
            if (hit(px, py, l + 224, t + 176, 120, 28)) return DIV_UI_ACT_DOLL_EQUIP;
            if (hit(px, py, l + 354, t + 176, 112, 28)) return DIV_UI_ACT_DK_STANCE;
            if (hit(px, py, l + 34, t + 314, 180, 32)) {
                if (out_index) *out_index = 0;
                return DIV_UI_ACT_BATTLEFIELD_TOGGLE;
            }
            if (view && view->in_battlefield && hit(px, py, l + 230, t + 314, 180, 32)) {
                if (out_index) *out_index = 1;
                return DIV_UI_ACT_BATTLEFIELD_TOGGLE;
            }
        } else {
            uint32_t shown = 0;
            for (uint32_t i = 0; i < ui->skills.count && shown < 10u; ++i) {
                if (ui->skills.skills[i].category != ui->skill_category) continue;
                int32_t ry = t + 74 + (int32_t)shown * 36;
                if (ui->skill_levels[i] > 0u && hit(px, py, l + w - 166, ry + 5, 58, 22)) {
                    if (out_index) *out_index = (int32_t)i;
                    return DIV_UI_ACT_SKILL_USE;
                }
                if (hit(px, py, l + w - 102, ry + 5, 76, 22)) {
                    if (out_index) *out_index = (int32_t)i;
                    return DIV_UI_ACT_SKILL_LEARN;
                }
                ++shown;
            }
        }
    } else if (ui->screen == DIV_UI_SCREEN_TRADE && view) {
        int32_t half = (w - 48) / 2;
        for (uint32_t i = 0; i < view->item_count && i < 12u; ++i) {
            if (hit(px, py, l + 16, t + 60 + (int32_t)i * 28, half, 24)) {
                if (out_index) *out_index = (int32_t)i;
                return DIV_UI_ACT_TRADE_SELL;
            }
        }
        for (uint32_t i = 0; i < view->merchant_count && i < 12u; ++i) {
            if (hit(px, py, l + 32 + half, t + 60 + (int32_t)i * 28, half, 24)) {
                if (out_index) *out_index = (int32_t)i;
                return DIV_UI_ACT_TRADE_BUY;
            }
        }
        if (hit(px, py, l + 16, t + h - 46, 190, 28)) return DIV_UI_ACT_TRADE_REPAIR;
        if (hit(px, py, l + 220, t + h - 46, 110, 28)) return DIV_UI_ACT_TRADE_GIFT;
    }
    return DIV_UI_ACT_NONE;
}
