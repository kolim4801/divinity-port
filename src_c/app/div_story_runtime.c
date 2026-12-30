/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "div_story_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <inttypes.h>
#include <math.h>
#include <errno.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#define PATH_CAP 4096u
#define FILE_CAP (64u * 1024u * 1024u)

static void copy_text(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    if (!cap) return;
    if (src) while (src[i] && i + 1u < cap) {
        unsigned char c = (unsigned char)src[i];
        dst[i++] = (c >= 32u && c <= 126u && c != '|') ? (char)c : ' ';
    }
    dst[i] = '\0';
}

static bool resolve(char out[PATH_CAP], const char *root, const char *rel)
{
    size_t n = strlen(root);
    if (!n || n >= PATH_CAP) return false;
    memcpy(out, root, n + 1u);
    while (*rel) {
        while (*rel == '/' || *rel == '\\') ++rel;
        if (!*rel) break;
        const char *end = rel;
        while (*end && *end != '/' && *end != '\\') ++end;
        size_t len = (size_t)(end - rel);
        if (!len || len >= PATH_CAP || (len == 1u && rel[0] == '.') ||
            (len == 2u && rel[0] == '.' && rel[1] == '.')) return false;
        const char *name = rel;
#ifndef _WIN32
        char found[PATH_CAP];
        DIR *dir = opendir(out);
        if (!dir) return false;
        bool match = false;
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            size_t i = 0;
            if (strlen(entry->d_name) != len) continue;
            while (i < len && tolower((unsigned char)entry->d_name[i]) ==
                              tolower((unsigned char)rel[i])) ++i;
            if (i == len) { memcpy(found, entry->d_name, len + 1u); match = true; break; }
        }
        closedir(dir);
        if (!match) return false;
        name = found;
#endif
        if (n + len + 2u > PATH_CAP) return false;
        if (out[n - 1u] != '/' && out[n - 1u] != '\\') out[n++] = '/';
        memcpy(out + n, name, len); n += len; out[n] = '\0';
        rel = end;
    }
    return true;
}

static uint8_t *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long size = ftell(f);
    if (size < 0 || (unsigned long)size > FILE_CAP || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *p = malloc((size_t)size + 1u);
    if (!p) { fclose(f); return NULL; }
    if (fread(p, 1, (size_t)size, f) != (size_t)size) { free(p); fclose(f); return NULL; }
    fclose(f); p[size] = 0; *len = (size_t)size; return p;
}
static uint8_t *load(const char *root, const char *rel, size_t *len)
{
    char path[PATH_CAP];
    return resolve(path, root, rel) ? read_file(path, len) : NULL;
}
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void clean_quest_name(char *dst, size_t cap, const char *src)
{
    const char *end;
    if (!cap) return;
    while (isspace((unsigned char)*src)) ++src;
    end = src + strlen(src);
    while (end > src && isspace((unsigned char)end[-1])) --end;
    if (end - src >= 2 && *src == '"' && end[-1] == '"') {
        ++src; --end;
        while (src < end && isspace((unsigned char)*src)) ++src;
        while (end > src && isspace((unsigned char)end[-1])) --end;
    }
    size_t len = (size_t)(end - src);
    if (len >= cap) len = cap - 1u;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static bool is_digits_only(const char *s)
{
    if (!*s) return false;
    for (; *s; ++s) if (*s < '0' || *s > '9') return false;
    return true;
}

static bool suffix(const char *name, const char *ext)
{
    size_t n = strlen(name), e = strlen(ext);
    if (n < e) return false;
    for (size_t i = 0; i < e; ++i)
        if (tolower((unsigned char)name[n-e+i]) != tolower((unsigned char)ext[i])) return false;
    return true;
}

static int compare_entry_names(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

typedef struct { int v[4]; } dialog_ref_t;
typedef struct { dialog_ref_t id, target; int kind, index; bool has_id, has_target; } dialog_node_t;

static bool size_mul_ok(size_t a, size_t b, size_t *out)
{
    if (b != 0u && a > SIZE_MAX / b) return false;
    *out = a * b;
    return true;
}

static bool grow_array(void **ptr, uint32_t *cap, uint32_t needed, size_t elem_size)
{
    if (needed <= *cap) return true;
    uint32_t next = *cap ? *cap : 16u;
    while (next < needed) {
        if (next > UINT32_MAX / 2u) { next = needed; break; }
        next *= 2u;
    }
    size_t bytes;
    if (!size_mul_ok(next, elem_size, &bytes)) return false;
    void *p = realloc(*ptr, bytes);
    if (!p) return false;
    *ptr = p;
    *cap = next;
    return true;
}

static bool grow_quests(div_story_runtime_t *rt)
{
    if (rt->all_quest_count < rt->all_quest_cap) return true;
    if (rt->all_quest_cap > UINT32_MAX / 2u) return false;
    uint32_t next = rt->all_quest_cap ? rt->all_quest_cap * 2u : 16u;
    size_t bytes = 0;
    if (!size_mul_ok((size_t)next, sizeof *rt->all_quests, &bytes)) return false;
    div_story_quest_t *p = realloc(rt->all_quests, bytes);
    if (!p) return false;
    rt->all_quests = p; rt->all_quest_cap = next;
    return true;
}

static bool grow_bd_dialogs(div_story_runtime_t *rt)
{
    if (rt->all_bd_dialog_count < rt->all_bd_dialog_cap) return true;
    if (rt->all_bd_dialog_cap > UINT32_MAX / 2u) return false;
    uint32_t next = rt->all_bd_dialog_cap ? rt->all_bd_dialog_cap * 2u : 16u;
    size_t bytes = 0;
    if (!size_mul_ok((size_t)next, sizeof *rt->all_bd_dialogs, &bytes)) return false;
    div_story_bd_dialog_t *p = realloc(rt->all_bd_dialogs, bytes);
    if (!p) return false;
    rt->all_bd_dialogs = p; rt->all_bd_dialog_cap = next;
    return true;
}

static void free_bd_dialog(div_story_bd_dialog_t *d)
{
    if (!d) return;
    free(d->npc_lines);
    free(d->npc_voice_names);
    free(d->hero_choices);
    free(d->hero_reply_stage);
    d->npc_lines = NULL;
    d->npc_voice_names = NULL;
    d->hero_choices = NULL;
    d->hero_reply_stage = NULL;
    d->npc_line_count = d->npc_line_cap = 0;
    d->hero_choice_count = d->hero_choice_cap = 0;
}

static bool grow_u32_refs(dialog_ref_t **arr, uint32_t *cap, uint32_t need)
{
    if (need <= *cap) return true;
    uint32_t next = *cap ? *cap * 2u : 16u;
    while (next < need) {
        if (next > UINT32_MAX / 2u) return false;
        next *= 2u;
    }
    size_t bytes = 0;
    if (!size_mul_ok((size_t)next, sizeof **arr, &bytes)) return false;
    dialog_ref_t *p = realloc(*arr, bytes);
    if (!p) return false;
    *arr = p;
    *cap = next;
    return true;
}

static bool grow_nodes(dialog_node_t **arr, uint32_t *cap, uint32_t need)
{
    if (need <= *cap) return true;
    uint32_t next = *cap ? *cap * 2u : 64u;
    while (next < need) {
        if (next > UINT32_MAX / 2u) return false;
        next *= 2u;
    }
    size_t bytes = 0;
    if (!size_mul_ok((size_t)next, sizeof **arr, &bytes)) return false;
    dialog_node_t *p = realloc(*arr, bytes);
    if (!p) return false;
    *arr = p;
    *cap = next;
    return true;
}

static bool parse_i32_token(const char **pp, int32_t *out)
{
    char *end;
    errno = 0;
    long value = strtol(*pp, &end, 10);
    if (errno != 0 || end == *pp || value < INT32_MIN || value > INT32_MAX) return false;
    *pp = end;
    *out = (int32_t)value;
    return true;
}

static bool parse_ref_tokens(const char **pp, int32_t *values, unsigned count, bool trailing_comma)
{
    for (unsigned i = 0; i < count; ++i) {
        if (!parse_i32_token(pp, &values[i])) return false;
        while (isspace((unsigned char)**pp)) ++*pp;
        if (i + 1u < count || trailing_comma) {
            if (**pp != ',') return false;
            ++*pp;
        }
    }
    return true;
}

static div_status_t scan_bd_dialog(div_story_runtime_t *rt, const char *path, const char *name, bool populate_preview)
{
    char file[PATH_CAP];
    int n = snprintf(file, sizeof file, "%s/%s", path, name);
    if (n < 0 || (size_t)n >= sizeof file) return DIV_OK;
    size_t len;
    uint8_t *buf = read_file(file, &len);
    if (!buf) return DIV_OK;
    div_status_t status = DIV_OK;
    div_story_bd_dialog_t dlg = {0};
    uint32_t act_id = 1u;
    for (const char *p = path; *p; ++p) {
        if ((p == path || p[-1] == '/' || p[-1] == '\\') &&
            tolower((unsigned char)p[0]) == 'a' && p[1] && p[2] && p[3] &&
            tolower((unsigned char)p[1]) == 'c' && tolower((unsigned char)p[2]) == 't' &&
            p[3] >= '1' && p[3] <= '5' && (p[4] == '/' || p[4] == '\\' || p[4] == '\0')) {
            act_id = (uint32_t)(p[3] - '0');
            break;
        }
    }
    dlg.act_id = act_id; dlg.dlg_id = -1;
    copy_text(dlg.filename, sizeof dlg.filename, name);
    char *fdot = strrchr(dlg.filename, '.');
    if (fdot) *fdot = '\0';
    copy_text(dlg.speaker, sizeof dlg.speaker, dlg.filename);
    dialog_ref_t *npc = NULL, *hero = NULL;
    uint32_t nc = 0, npc_cap = 0, hc = 0, hero_cap = 0;
    dialog_node_t *nodes = NULL;
    uint32_t node_count = 0, node_cap = 0;
    int32_t current_idx = -1;
    uint8_t *npc_map = NULL;
    int kind = 0;
    for (char *line = strtok((char *)buf, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        while (isspace((unsigned char)*line)) ++line;
        if (strncmp(line, "name", 4) == 0 && isspace((unsigned char)line[4])) {
            char *start = strchr(line, '"');
            if (start) { char *end = strchr(++start, '"'); if (end) { *end = '\0'; copy_text(dlg.speaker, sizeof dlg.speaker, start); } }
        } else if (current_idx < 0 && strncmp(line, "id", 2) == 0 && isspace((unsigned char)line[2])) {
            int32_t values[4];
            const char *id = line + 2;
            while (isspace((unsigned char)*id) || *id == '<') ++id;
            if (parse_ref_tokens(&id, values, 4u, false)) dlg.dlg_id = values[3];
        } else if (strncmp(line, "node", 4) == 0 && isspace((unsigned char)line[4])) {
            char node[32];
            kind = 0;
            current_idx = -1;
            if (!grow_nodes(&nodes, &node_cap, node_count + 1u)) { status = DIV_ERR_INTERNAL; break; }
            dialog_node_t *cur = &nodes[node_count];
            memset(cur, 0, sizeof *cur);
            cur->index = -1;
            current_idx = (int32_t)node_count++;
            if (sscanf(line, "node %31s", node) == 1) {
                if (strcmp(node, "TEXT_NPC") == 0) kind = 1;
                else if (strcmp(node, "TEXT_HERO") == 0) kind = 2;
                else if (strncmp(node, "BLOCK_", 6) == 0) kind = 3;
                else if (strcmp(node, "MONO") == 0) kind = 4;
                cur->kind = kind == 4 ? 1 : kind;
                const char *id = line + 4;
                while (isspace((unsigned char)*id)) ++id;
                while (*id && !isspace((unsigned char)*id)) ++id;
                while (isspace((unsigned char)*id) || *id == '<') ++id;
                cur->has_id = parse_ref_tokens(&id, cur->id.v, 4u, false);
            }
        } else if (current_idx >= 0 && strncmp(line, "connected to", 12) == 0) {
            dialog_node_t *cur = &nodes[current_idx];
            const char *id = line + 12;
            while (isspace((unsigned char)*id) || *id == '<') ++id;
            if (!cur->has_target) cur->has_target = parse_ref_tokens(&id, cur->target.v, 4u, false);
        } else if (current_idx >= 0 && strncmp(line, "id", 2) == 0 && isspace((unsigned char)line[2])) {
            dialog_node_t *cur = &nodes[current_idx];
            const char *id = line + 2;
            while (isspace((unsigned char)*id) || *id == '<') ++id;
            cur->has_id = parse_ref_tokens(&id, cur->id.v, 4u, false);
        } else if (kind == 4 && strncmp(line, "mono ", 5) == 0) {
            int32_t spk;
            const char *p = line + 5;
            dialog_ref_t ref;
            if (parse_i32_token(&p, &spk) && isspace((unsigned char)*p) && parse_ref_tokens(&p, ref.v, 4u, false)) {
                if (!grow_u32_refs(&npc, &npc_cap, nc + 1u)) { status = DIV_ERR_INTERNAL; break; }
                npc[nc++] = ref;
                if (current_idx >= 0 && nodes[current_idx].index < 0) nodes[current_idx].index = (int)(nc - 1u);
            }
        } else if (strncmp(line, "text", 4) == 0 && isspace((unsigned char)line[4])) {
            dialog_ref_t ref;
            const char *p = line + 4;
            if (parse_ref_tokens(&p, ref.v, 4u, false)) {
                if (kind == 1) {
                    if (!grow_u32_refs(&npc, &npc_cap, nc + 1u)) { status = DIV_ERR_INTERNAL; break; }
                    if (current_idx >= 0) nodes[current_idx].index = (int)nc;
                    npc[nc++] = ref;
                } else if (kind == 2) {
                    if (!grow_u32_refs(&hero, &hero_cap, hc + 1u)) { status = DIV_ERR_INTERNAL; break; }
                    if (current_idx >= 0) nodes[current_idx].index = (int)hc;
                    hero[hc++] = ref;
                }
            }
        }
    }
    free(buf);
    buf = NULL;
    if (status != DIV_OK) goto cleanup;
    if (nc > 0u) {
        dlg.npc_lines = calloc(nc, sizeof(*dlg.npc_lines));
        dlg.npc_voice_names = calloc(nc, sizeof(*dlg.npc_voice_names));
        npc_map = malloc(nc);
        if (!dlg.npc_lines || !dlg.npc_voice_names || !npc_map) { status = DIV_ERR_INTERNAL; goto cleanup; }
        dlg.npc_line_cap = nc;
        memset(npc_map, UINT8_MAX, nc);
    }
    if (hc > 0u) {
        dlg.hero_choices = calloc(hc, sizeof(*dlg.hero_choices));
        dlg.hero_reply_stage = calloc(hc, sizeof(*dlg.hero_reply_stage));
        if (!dlg.hero_choices || !dlg.hero_reply_stage) { status = DIV_ERR_INTERNAL; goto cleanup; }
        dlg.hero_choice_cap = hc;
    }
    if (n >= 4) {
        memcpy(file + n - 4, ".gsm", 5);
        buf = read_file(file, &len);
        if (buf) {
            for (char *line = strtok((char *)buf, "\r\n"); line; line = strtok(NULL, "\r\n")) {
                int32_t values[5];
                const char *p = line;
                if (!parse_ref_tokens(&p, values, 5u, true)) continue;
                while (isspace((unsigned char)*p)) ++p;
                int32_t a = values[1], b = values[2], c = values[3], d = values[4];
                char *text = line + (p - line);
                if (*text++ != '"') continue;
                char *end = strrchr(text, '"');
                if (!end || end == text) continue;
                *end = '\0';
                for (uint32_t i = 0; i < nc; ++i)
                    if (npc[i].v[0] == a && npc[i].v[1] == b && npc[i].v[2] == c && npc[i].v[3] == d) {
                        copy_text(dlg.npc_lines[i], sizeof dlg.npc_lines[i], text);
                        if (dlg.npc_voice_names && dlg.act_id >= 1u && dlg.act_id <= 4u && dlg.dlg_id >= 0)
                            snprintf(dlg.npc_voice_names[i], sizeof dlg.npc_voice_names[i], "voice_%u_%d_%d_%d_%d_%d.ogg", dlg.act_id, dlg.dlg_id, a, b, c, d);
                    }
                for (uint32_t i = 0; i < hc; ++i)
                    if (hero[i].v[0] == a && hero[i].v[1] == b && hero[i].v[2] == c && hero[i].v[3] == d)
                        copy_text(dlg.hero_choices[i], sizeof dlg.hero_choices[i], text);
            }
            free(buf);
            buf = NULL;
        }
    }
    for (uint32_t i = 0; i < nc; ++i) {
        if (dlg.npc_lines[i][0]) {
            npc_map[i] = (uint8_t)(dlg.npc_line_count < 255u ? dlg.npc_line_count : 254u);
            if (i != dlg.npc_line_count) {
                memcpy(dlg.npc_lines[dlg.npc_line_count], dlg.npc_lines[i], sizeof dlg.npc_lines[i]);
                memcpy(dlg.npc_voice_names[dlg.npc_line_count], dlg.npc_voice_names[i], sizeof dlg.npc_voice_names[i]);
            }
            ++dlg.npc_line_count;
        }
    }
    for (uint32_t i = 0; i < hc; ++i) {
        if (dlg.hero_choices[i][0]) {
            uint32_t h = dlg.hero_choice_count;
            if (i != h) memcpy(dlg.hero_choices[h], dlg.hero_choices[i], sizeof dlg.hero_choices[i]);
            uint8_t reply = dlg.npc_line_count ? (uint8_t)(h % dlg.npc_line_count) : 0;
            for (uint32_t j = 0; j < node_count; ++j) if (nodes[j].kind == 2 && nodes[j].index == (int)i) {
                dialog_node_t *cur = &nodes[j];
                for (unsigned hop = 0; hop < 32u && cur->has_target; ++hop) {
                    dialog_node_t *next = NULL;
                    for (uint32_t k = 0; k < node_count; ++k)
                        if (nodes[k].has_id && memcmp(nodes[k].id.v, cur->target.v, sizeof cur->target.v) == 0) { next = &nodes[k]; break; }
                    if (!next) break;
                    if (next->kind == 1) { if (next->index >= 0 && (uint32_t)next->index < nc && npc_map[next->index] != UINT8_MAX) reply = npc_map[next->index]; break; }
                    if (next->kind != 3) break;
                    cur = next;
                }
                break;
            }
            dlg.hero_reply_stage[h] = reply;
            ++dlg.hero_choice_count;
        }
    }
    if (!grow_bd_dialogs(rt)) { status = DIV_ERR_INTERNAL; goto cleanup; }
    rt->all_bd_dialogs[rt->all_bd_dialog_count++] = dlg;
    ++rt->dialog_id_count;
    if (populate_preview && rt->bd_dialog_count < 8u) rt->bd_dialogs[rt->bd_dialog_count++] = dlg;
    else if (populate_preview && dlg.npc_line_count && dlg.hero_choice_count)
        for (uint32_t i = 0; i < 8u; ++i) if (!rt->bd_dialogs[i].hero_choice_count) { rt->bd_dialogs[i] = dlg; break; }
    /* Ownership transferred to rt->all_bd_dialogs; clear local copy to avoid double-free. */
    memset(&dlg, 0, sizeof dlg);
cleanup:
    free(buf);
    free(npc);
    free(hero);
    free(nodes);
    free(npc_map);
    free_bd_dialog(&dlg);
    return status;
}

static bool quest_id_used(const div_story_runtime_t *rt, uint32_t id)
{
    for (uint32_t i = 0; i < rt->quest_count; ++i)
        if (rt->quests[i].id == id) return true;
    for (uint32_t i = 0; i < rt->all_quest_count; ++i)
        if (rt->all_quests[i].id == id) return true;
    return false;
}

static uint32_t unique_quest_id(div_story_runtime_t *rt, uint32_t preferred)
{
    if (preferred != 0u && !quest_id_used(rt, preferred)) return preferred;
    uint32_t id = rt->next_quest_id ? rt->next_quest_id : 1u;
    uint32_t start = id;
    while (quest_id_used(rt, id)) {
        id = (id == UINT32_MAX) ? 1u : (id + 1u);
        if (id == start) return 0u;
    }
    rt->next_quest_id = (id == UINT32_MAX) ? 1u : (id + 1u);
    return id;
}

static bool classify_scan_entry(const char *child_path, bool *out_is_dir)
{
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(child_path);
    if (attr == INVALID_FILE_ATTRIBUTES) return false;
    *out_is_dir = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    return !*out_is_dir || (attr & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
#else
    struct stat lst, st;
    if (lstat(child_path, &lst) != 0) return false;
    if (S_ISLNK(lst.st_mode)) {
        *out_is_dir = false;
        return stat(child_path, &st) == 0 && S_ISREG(st.st_mode);
    }
    *out_is_dir = S_ISDIR(lst.st_mode);
    return *out_is_dir || S_ISREG(lst.st_mode);
#endif
}

static div_status_t scan_dir_recursive(div_story_runtime_t *rt, const char *root, const char *rel, bool quests, bool populate_preview, const char *skip_subdir, unsigned depth)
{
    div_status_t status = DIV_OK;
    char path[PATH_CAP];
    if (depth > 6u || !resolve(path, root, rel)) return DIV_OK;
    char **names = NULL;
    size_t count = 0, capacity = 0;
    bool collected = true;
#ifdef _WIN32
    char pattern[PATH_CAP];
    int pattern_len = snprintf(pattern, sizeof(pattern), "%s\\*", path);
    if (pattern_len < 0 || (size_t)pattern_len >= sizeof(pattern)) return DIV_OK;
    WIN32_FIND_DATAA entry;
    HANDLE dir = FindFirstFileA(pattern, &entry);
    if (dir == INVALID_HANDLE_VALUE) return DIV_OK;
    do {
        const char *entry_name = entry.cFileName;
#else
    DIR *dir = opendir(path);
    if (!dir) return DIV_OK;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        const char *entry_name = entry->d_name;
#endif
        if (strcmp(entry_name, ".") == 0 || strcmp(entry_name, "..") == 0) continue;
        char child_path[PATH_CAP];
        int child_len = snprintf(child_path, sizeof child_path, "%s/%s", path, entry_name);
        if (child_len < 0 || (size_t)child_len >= sizeof child_path) continue;
        bool is_dir;
        if (!classify_scan_entry(child_path, &is_dir)) continue;
        if (!is_dir && !suffix(entry_name, quests ? ".qst" : ".dlg")) continue;
        if (count == capacity) {
            if (capacity > SIZE_MAX / sizeof *names / 2) {
                collected = false;
                break;
            }
            size_t next_capacity = capacity ? capacity * 2 : 16;
            char **next = realloc(names, next_capacity * sizeof *names);
            if (!next) {
                collected = false;
                break;
            }
            names = next;
            capacity = next_capacity;
        }
        size_t len = strlen(entry_name) + 1;
        names[count] = malloc(len);
        if (!names[count]) {
            collected = false;
            break;
        }
        memcpy(names[count++], entry_name, len);
#ifdef _WIN32
    } while (FindNextFileA(dir, &entry));
    FindClose(dir);
#else
    }
    closedir(dir);
#endif
    if (!collected) { status = DIV_ERR_INTERNAL; goto done; }
    if (count > 1) qsort(names, count, sizeof *names, compare_entry_names);
    for (size_t i = 0; i < count; ++i) {
        const char *entry_name = names[i];
        char child_rel[PATH_CAP], child_path[PATH_CAP];
        int rn = snprintf(child_rel, sizeof child_rel, "%s/%s", rel, entry_name);
        int pn = snprintf(child_path, sizeof child_path, "%s/%s", path, entry_name);
        if (rn < 0 || (size_t)rn >= sizeof child_rel || pn < 0 || (size_t)pn >= sizeof child_path) continue;
        bool is_dir;
        if (!classify_scan_entry(child_path, &is_dir)) continue;
        if (is_dir) {
            if (depth == 0u && skip_subdir && strlen(entry_name) == strlen(skip_subdir) && suffix(entry_name, skip_subdir)) continue;
            div_status_t st = scan_dir_recursive(rt, root, child_rel, quests, populate_preview, NULL, depth + 1u);
            if (st != DIV_OK) { status = st; goto done; }
            continue;
        }
        if (!quests) {
            div_status_t st = scan_bd_dialog(rt, path, entry_name, populate_preview);
            if (st != DIV_OK) { status = st; goto done; }
            if (populate_preview && rt->npc_dlg_count < 8u) {
                char *name = rt->npc_dlg_names[rt->npc_dlg_count++];
                copy_text(name, 64u, entry_name);
                char *dot = strrchr(name, '.');
                if (dot) *dot = '\0';
            }
        } else {
            char file[PATH_CAP];
            int n = snprintf(file, sizeof(file), "%s/%s", path, entry_name);
            if (n < 0 || (size_t)n >= sizeof(file)) continue;
            size_t len; uint8_t *buf = read_file(file, &len);
            if (!buf) continue;
            div_qst_quest_t q;
            if (div_qst_parse((const char *)buf, len, &q) == DIV_OK) {
                uint32_t id = unique_quest_id(rt, q.has_id ? q.quest_id : 0u);
                div_story_quest_t quest = {0};
                div_story_quest_t *dst = &quest;
                dst->id = id;
                char title[PATH_CAP];
                clean_quest_name(title, sizeof(title), q.name);
                if (!title[0] || is_digits_only(title)) {
                    clean_quest_name(title, sizeof(title), q.title);
                    if (!title[0] || is_digits_only(title)) {
                        copy_text(title, sizeof(title), entry_name);
                        title[strlen(title) - 4u] = '\0';
                    }
                }
                copy_text(dst->title, sizeof(dst->title), title);
                copy_text(dst->description, sizeof(dst->description), q.description);
                copy_text(dst->reward, sizeof(dst->reward), q.reward);
                dst->morality = q.deed_morality; dst->state = DIV_QUEST_ACTIVE;
                if (!grow_quests(rt)) { free(buf); status = DIV_ERR_INTERNAL; goto done; }
                if (populate_preview && rt->quest_count < 12u) rt->quests[rt->quest_count++] = quest;
                rt->all_quests[rt->all_quest_count++] = quest;
            }
            free(buf);
        }
    }
done:
    for (size_t i = 0; i < count; ++i) free(names[i]);
    free(names);
    return status;
}

static bool ci_eq(const char *a, const char *b);
static bool ci_prefix(const char *s, const char *p);
static void seed_dd1_quests_from_story(div_story_runtime_t *rt);

bool div_story_runtime_reload_bd_act_story(div_story_runtime_t *rt, const char *data_dir, uint32_t act)
{
    if (!rt || !data_dir || !*data_dir) return false;
    memset(rt->timers, 0, sizeof rt->timers);
    /* The first catalog entry records the preferred act without changing the ABI. */
    for (uint32_t i = 0; i < rt->all_bd_dialog_count; ++i) {
        if (rt->all_bd_dialogs[i].act_id == act) {
            div_story_bd_dialog_t tmp = rt->all_bd_dialogs[0];
            rt->all_bd_dialogs[0] = rt->all_bd_dialogs[i];
            rt->all_bd_dialogs[i] = tmp;
            break;
        }
    }
    static const char *const paths[] = {
        "Acts/Act%" PRIu32 "/Dynamic/story.000",
        "savegames/BD_ACT%" PRIu32 "_START/story.000"
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        char rel[64];
        (void)snprintf(rel, sizeof rel, paths[i], act);
        size_t len;
        uint8_t *buf = load(data_dir, rel, &len);
        if (!buf) continue;
        div_osiris_story_db_t db = {0};
        div_status_t st = div_story000_parse_full(buf, len, &db);
        free(buf);
        if (st != DIV_OK) {
            div_story000_db_free(&db);
            continue;
        }
        if (rt->has_story_db) div_story000_db_free(&rt->story_db);
        rt->story_db = db;
        rt->has_story_db = true;
        rt->is_bd_story_loaded = true;
        rt->compiled_func_count = db.func_count;
        rt->compiled_rete_count = db.rete_node_count;
        rt->init_meta_count = db.func_count < 256u ? db.func_count : 256u;
        memset(rt->init_meta_a, 0, sizeof(rt->init_meta_a));
        memset(rt->init_meta_b, 0, sizeof(rt->init_meta_b));
        return true;
    }
    if (rt->has_story_db) {
        div_story000_db_free(&rt->story_db);
        memset(&rt->story_db, 0, sizeof(rt->story_db));
        rt->has_story_db = false;
        rt->is_bd_story_loaded = false;
    }
    return false;
}

/* Caller must pass uninitialized/zeroed *rt; call div_story_runtime_free() before reusing. */
div_status_t div_story_runtime_load(div_story_runtime_t *rt, const char *data_dir, bool is_bd)
{
    if (!rt) return DIV_ERR_INVALID;
    memset(rt, 0, sizeof(*rt));
    rt->is_bd = is_bd;
    rt->next_quest_id = 1u;
    if (data_dir && *data_dir) {
        size_t len; uint8_t *buf = load(data_dir, is_bd ? "Acts/Act1/Localizations/text.cmp" : "localizations/english/text.cmp", &len);
        if (buf) { (void)div_text_cmp_parse(buf, len, &rt->text_table); free(buf); }
        buf = load(data_dir, is_bd ? "Acts/Act1/Dynamic/osinames.000" : "main/startup/story.000", &len);
        if (buf) {
            div_osiris_story_info_t info;
            if (is_bd) {
                size_t count = len >= 4u ? le32(buf) : 0u;
                if (count <= (len >= 4u ? (len - 4u) / 36u : 0u) && count <= FILE_CAP / sizeof(div_osiris_string_t)) {
                    div_osiris_string_t *strings = count ? calloc(count, sizeof(*strings)) : NULL;
                    if (!count || strings) {
                        if (div_osinames000_parse(buf, len, &info, strings, (uint32_t)count) == DIV_OK) rt->osiris_string_count = info.string_count;
                        free(strings);
                    }
                }
            } else {
                div_osiris_story_db_t db = {0};
                if (div_story000_parse_full(buf, len, &db) == DIV_OK) {
                    rt->story_db = db;
                    rt->has_story_db = true;
                    rt->compiled_func_count = db.func_count;
                    rt->compiled_rete_count = db.rete_node_count;
                    rt->osiris_string_count = db.info.section_word1;
                    for (uint32_t i = 0; i < db.func_count && i < 256u; ++i) {
                        rt->init_meta_a[i] = 0u; rt->init_meta_b[i] = 0u; rt->init_meta_count = i + 1u;
                    }
                    seed_dd1_quests_from_story(rt);
                } else {
                    div_osiris_compiled_story_t cs = {0};
                    if (div_story000_parse_compiled(buf, len, &cs) == DIV_OK) {
                        rt->compiled_func_count = cs.func_count; rt->compiled_rete_count = cs.rete_node_count;
                        rt->osiris_string_count = cs.info.section_word1;
                        for (uint32_t i = 0; i < cs.stored_func_count && i < 256u; ++i) {
                            rt->init_meta_a[i] = cs.funcs[i].arity; rt->init_meta_b[i] = cs.funcs[i].tail_count; rt->init_meta_count = i + 1u;
                        }
                        div_story000_compiled_free(&cs);
                    } else if (div_story000_parse(buf, len, &info, NULL, 0) == DIV_OK) rt->osiris_string_count = info.section_word1;
                }
            }
            free(buf);
        }
        if (!is_bd) {
            buf = load(data_dir, "localizations/english/dialogids.dat", &len);
            bool ids_ok = buf && div_dd1_dialog_ids_parse(buf, len, &rt->dd1_ids) == DIV_OK;
            free(buf);
            buf = load(data_dir, "localizations/english/dialogtxt.dat", &len);
            bool txt_ok = buf && div_dd1_dialog_txt_parse(buf, len, &rt->dd1_txt) == DIV_OK;
            free(buf);
            buf = load(data_dir, "localizations/english/dialogs.div", &len);
            bool div_ok = buf && div_dd1_dialogs_div_parse(buf, len, &rt->dd1_div) == DIV_OK;
            free(buf);
            if (ids_ok) rt->dialog_id_count = rt->dd1_ids.dialog_count;
            if (ids_ok && txt_ok && div_ok) {
                rt->has_dd1_dialogs = true;
            } else {
                div_dd1_dialog_ids_free(&rt->dd1_ids); div_dd1_dialog_txt_free(&rt->dd1_txt);
                div_dd1_dialogs_div_free(&rt->dd1_div);
            }
            buf = load(data_dir, "localizations/english/hints.txt", &len);
            if (buf) {
                size_t pos = 0;
                while (pos < len && rt->hint_count < 8u) {
                    size_t start = pos;
                    while (pos < len && buf[pos] != '\n' && buf[pos] != '\r') ++pos;
                    size_t end = pos, n = end - start;
                    if (n > 120u) n = 120u;
                    char line[121]; memcpy(line, buf + start, n); line[n] = '\0';
                    copy_text(rt->hint_lines[rt->hint_count++], 128u, line);
                    if (pos < len && buf[pos] == '\r') ++pos;
                    if (pos < len && buf[pos] == '\n') ++pos;
                }
                free(buf);
            }
        }
        else {
            buf = div_story_runtime_reload_bd_act_story(rt, data_dir, 1u) ? NULL :
                  load(data_dir, "savegames/BD_ACT1_START/story.000", &len);
            if (buf) {
                div_osiris_compiled_story_t cs = {0};
                if (div_story000_parse_compiled(buf, len, &cs) == DIV_OK) {
                    rt->compiled_func_count = cs.func_count; rt->compiled_rete_count = cs.rete_node_count;
                    for (uint32_t i = 0; i < cs.stored_func_count && i < 256u; ++i) {
                        rt->init_meta_a[i] = cs.funcs[i].arity; rt->init_meta_b[i] = cs.funcs[i].tail_count; rt->init_meta_count = i + 1u;
                    }
                    div_story000_compiled_free(&cs);
                }
                free(buf);
            }
            for (unsigned act = 1; act <= 5u; ++act) {
                char rel[64];
                (void)snprintf(rel, sizeof rel, "Acts/Act%u/Quests", act);
                div_status_t st = scan_dir_recursive(rt, data_dir, rel, true, act == 1u, NULL, 0);
                if (st != DIV_OK) { div_story_runtime_free(rt); return st; }
                if (act == 1u) {
                    st = scan_dir_recursive(rt, data_dir, "Acts/Act1/Dialogs/01 Torture Level", false, true, NULL, 0);
                    if (st != DIV_OK) { div_story_runtime_free(rt); return st; }
                }
                (void)snprintf(rel, sizeof rel, "Acts/Act%u/Dialogs", act);
                st = scan_dir_recursive(rt, data_dir, rel, false, act == 1u && rt->bd_dialog_count == 0u, act == 1u ? "01 Torture Level" : NULL, 0);
                if (st != DIV_OK) { div_story_runtime_free(rt); return st; }
            }
        }
    }
    static const char *const dd[] = { "Aleroth Tavern Rumors", "Clear the South Road", "Speak with the Elder Healer", "Recover the Supply Chest" };
    static const char *const bd[] = { "Escape the Torture Cell", "Defeat the Imp Jailer", "Seek the Soul-Forged Knight", "Search the Footlocker" };
    while (rt->quest_count < 4u) {
        uint32_t i = rt->quest_count;
        uint32_t id = unique_quest_id(rt, i + 1u);
        ++rt->quest_count;
        div_story_quest_t *q = &rt->quests[i]; q->id = id; q->state = DIV_QUEST_ACTIVE;
        if (i == 1u) rt->kill_quest_id = q->id;
        copy_text(q->title, sizeof(q->title), is_bd ? bd[i] : dd[i]);
    }
    if (rt->kill_quest_id == 0 && rt->quest_count < DIV_STORY_MAX_QUESTS) {
        div_story_quest_t *q = &rt->quests[rt->quest_count];
        q->id = unique_quest_id(rt, 2u); q->state = DIV_QUEST_ACTIVE;
        copy_text(q->title, sizeof q->title, is_bd ? "Defeat the Imp Jailer" : "Clear the South Road");
        ++rt->quest_count; rt->kill_quest_id = q->id;
    }
    rt->kill_enemy_exact = is_bd;
    rt->kill_enemy_kind = is_bd ? 10u : 0u;
    return DIV_OK;
}

void div_story_runtime_sync_ada(const div_story_runtime_t *rt)
{
    if (!rt) return;
    div_ada_osiris_reset(); div_ada_quest_reset();
    for (uint32_t i = 1; i <= 4u; ++i) (void)div_ada_osiris_register_goal(i, 0);
    (void)div_ada_osiris_register_rule(1, 10, DIV_OSIRIS_ACT_ASSERT_FACT, 11, 0, 0);
    (void)div_ada_osiris_register_rule(2, 12, DIV_OSIRIS_ACT_COMPLETE_GOAL, 2, 0, 0);
    (void)div_ada_osiris_register_rule(3, 13, DIV_OSIRIS_ACT_COMPLETE_GOAL, 1, 0, 0);
    (void)div_ada_osiris_register_rule(4, 14, DIV_OSIRIS_ACT_COMPLETE_GOAL, 3, 0, 0);
    for (uint32_t i = 0u; i < rt->init_meta_count && i < 256u; ++i)
        (void)div_ada_osiris_assert_fact(1000u + i, rt->init_meta_a[i], rt->init_meta_b[i]);
    for (uint32_t i = 0u; i < rt->quest_count; ++i)
        if (rt->quests[i].state == DIV_QUEST_ACTIVE) (void)div_ada_quest_open(i + 1u);
}

div_status_t div_story_runtime_init(div_story_runtime_t *rt, const char *data_dir, bool is_bd)
{
    div_status_t st = div_story_runtime_load(rt, data_dir, is_bd);
    if (st == DIV_OK) div_story_runtime_sync_ada(rt);
    return st;
}

void div_story_runtime_set_dd1_flag(div_story_runtime_t *rt, uint32_t flag_id, bool value)
{
    if (!rt || flag_id >= 2048u) return;
    uint64_t mask = UINT64_C(1) << (flag_id % 64u);
    if (value) rt->dd1_flags[flag_id / 64u] |= mask;
    else rt->dd1_flags[flag_id / 64u] &= ~mask;
}

bool div_story_runtime_get_dd1_flag(const div_story_runtime_t *rt, uint32_t flag_id)
{
    return rt && flag_id < 2048u && (rt->dd1_flags[flag_id / 64u] & (UINT64_C(1) << (flag_id % 64u))) != 0;
}

static bool dd1_read_text(const div_dd1_dialog_txt_t *txt, uint32_t gidx, char *out, size_t cap)
{
    if (!txt || !out || cap == 0u) return false;
    out[0] = '\0';
    if (gidx >= txt->count || !txt->pool) return false;
    const div_dd1_dialog_txt_entry_t *e = &txt->entries[gidx];
    if ((e->byte_length % 2u) != 0u ||
        (size_t)e->byte_offset > txt->pool_size ||
        (size_t)e->byte_length > txt->pool_size - (size_t)e->byte_offset) return false;
    div_status_t st = div_dd1_dialog_txt_get(txt, gidx, out, cap);
    return st == DIV_OK || (st == DIV_ERR_BOUNDS && out[0] != '\0');
}

static bool dd1_node_allowed(const div_story_runtime_t *rt, const div_dd1_dialog_node_t *node)
{
    div_dd1_u32_span_t span = node->cond_flags;
    if (span.offset > rt->dd1_div.flag_pool_count || span.count > rt->dd1_div.flag_pool_count - span.offset) return false;
    for (uint32_t i = 0; i < span.count; ++i)
        if (!div_story_runtime_get_dd1_flag(rt, rt->dd1_div.flag_pool[span.offset + i])) return false;
    return true;
}

static void dd1_node_apply_flags(div_story_runtime_t *rt, const div_dd1_dialog_node_t *node)
{
    div_dd1_u32_span_t spans[2] = {node->set_flags, node->clear_flags};
    for (unsigned j = 0; j < 2; ++j)
        if (spans[j].offset <= rt->dd1_div.flag_pool_count && spans[j].count <= rt->dd1_div.flag_pool_count - spans[j].offset)
            for (uint32_t i = 0; i < spans[j].count; ++i)
                div_story_runtime_set_dd1_flag(rt, rt->dd1_div.flag_pool[spans[j].offset + i], j == 0);
}

bool div_story_runtime_build_dd1_tree(div_story_runtime_t *rt, uint32_t dialog_id, uint32_t node_gidx, div_story_dialog_t *out_dlg)
{
    if (!out_dlg) return false;
    memset(out_dlg, 0, sizeof *out_dlg);
    if (!rt || !rt->has_dd1_dialogs) return false;
    const div_dd1_dialog_tree_t *tree = NULL;
    for (uint32_t i = 0; i < rt->dd1_div.dialog_count; ++i)
        if (rt->dd1_div.dialogs[i].dialog_id == dialog_id) { tree = &rt->dd1_div.dialogs[i]; break; }
    if (!tree || tree->node_offset > rt->dd1_div.node_count || tree->node_count == 0 ||
        tree->node_count > rt->dd1_div.node_count - tree->node_offset) {
        if (node_gidx == UINT32_MAX) { rt->current_dd1_open = false; rt->dd1_choice_page = 0u; }
        return false;
    }
    const div_dd1_dialog_node_t *node = NULL;
    bool is_current = false;
    if (node_gidx != UINT32_MAX) {
        if (!rt->current_dd1_open || rt->current_dd1_dialog_id != dialog_id ||
            rt->current_dd1_node_gidx != node_gidx) return false;
        is_current = true;
        for (uint32_t i = 0; i < tree->node_count; ++i) {
            const div_dd1_dialog_node_t *candidate = &rt->dd1_div.nodes[tree->node_offset + i];
            if (candidate->global_index == node_gidx) { node = candidate; break; }
        }
    } else {
        if (rt->current_dd1_open && rt->current_dd1_dialog_id == dialog_id) {
            for (uint32_t i = 0; i < tree->node_count; ++i) {
                const div_dd1_dialog_node_t *cur = &rt->dd1_div.nodes[tree->node_offset + i];
                if (cur->global_index == rt->current_dd1_node_gidx && cur->is_root) {
                    node = cur; is_current = true; break;
                }
            }
        }
        for (uint32_t i = 0; !node && i < tree->node_count; ++i) {
            const div_dd1_dialog_node_t *candidate = &rt->dd1_div.nodes[tree->node_offset + i];
            if (candidate->global_index != UINT32_MAX && candidate->is_root && dd1_node_allowed(rt, candidate)) { node = candidate; break; }
        }
    }
    if (!node) {
        if (node_gidx == UINT32_MAX) { rt->current_dd1_open = false; rt->dd1_choice_page = 0u; }
        return false;
    }
    if (!is_current) {
        rt->dd1_choice_page = 0u;
        dd1_node_apply_flags(rt, node);
        rt->current_dd1_open = true; rt->current_dd1_dialog_id = dialog_id; rt->current_dd1_node_gidx = node->global_index;
    }
    out_dlg->dialog_id = dialog_id; out_dlg->voice_cue_id = node->text_or_voice_id;
    out_dlg->voice_cue_name[0] = '\0';
    if (node->text_or_voice_id > 0u)
        snprintf(out_dlg->voice_cue_name, sizeof out_dlg->voice_cue_name, "voice\\mv_%u.ogg", node->text_or_voice_id);
    const char *name = div_dd1_dialog_ids_find_dialog(&rt->dd1_ids, dialog_id);
    copy_text(out_dlg->speaker, sizeof out_dlg->speaker, name ? name : "NPC");
    if (!dd1_read_text(&rt->dd1_txt, node->global_index, out_dlg->body, sizeof out_dlg->body) || !out_dlg->body[0])
        copy_text(out_dlg->body, sizeof out_dlg->body, node->label[0] ? node->label : "...");
    uint32_t eligible_count = 0, ordinal = 0, start = 0, page_count = 0, page = 0;
    bool valid_links = node->link_offset <= rt->dd1_div.link_count && node->link_count <= rt->dd1_div.link_count - node->link_offset;
    for (unsigned pass = 0; pass < 2; ++pass) {
        if (pass == 1 && eligible_count > 5u) {
            page_count = eligible_count / 4u + (eligible_count % 4u != 0u);
            page = rt->dd1_choice_page % page_count;
            start = page * 4u;
        }
        for (uint32_t i = 0; valid_links && i < node->link_count; ++i) {
            const div_dd1_dialog_link_t *link = &rt->dd1_div.links[node->link_offset + i];
            for (uint32_t j = 0; j < tree->node_count; ++j) {
                const div_dd1_dialog_node_t *target = &rt->dd1_div.nodes[tree->node_offset + j];
                if (target->tag != link->target_tag) continue;
                if (target->global_index != UINT32_MAX && dd1_node_allowed(rt, target)) {
                    if (pass == 0) ++eligible_count;
                    else {
                        if (eligible_count <= 5u || (ordinal >= start && ordinal - start < 4u)) {
                            char choice_buf[128];
                            bool txt_ok = dd1_read_text(&rt->dd1_txt, target->global_index, choice_buf, sizeof choice_buf);
                            div_story_dialog_choice_t *c = &out_dlg->choices[out_dlg->choice_count++];
                            c->effect = DIV_DLG_EFF_NEXT; c->dialog_id = dialog_id; c->node_gidx = target->global_index; c->is_dd1 = true;
                            c->next_stage = target->global_index + 1u;
                            copy_text(c->text, sizeof c->text, (txt_ok && choice_buf[0]) ? choice_buf : (target->label[0] ? target->label : "Continue"));
                        }
                        ++ordinal;
                    }
                }
                break;
            }
        }
    }
    if (eligible_count > 5u) {
        div_story_dialog_choice_t *c = &out_dlg->choices[out_dlg->choice_count++];
        copy_text(c->text, sizeof c->text, page + 1u < page_count ? "More options..." : "First options...");
        c->effect = DIV_DLG_EFF_NEXT; c->is_dd1 = true; c->is_page_turn = true;
        c->dialog_id = dialog_id; c->node_gidx = node->global_index;
        c->next_stage = node->global_index < UINT32_MAX ? node->global_index + 1u : UINT32_MAX;
        c->choice_page = (page + 1u) % page_count;
    }
    if (!out_dlg->choice_count) {
        copy_text(out_dlg->choices[0].text, sizeof out_dlg->choices[0].text, "Farewell");
        out_dlg->choices[0].effect = DIV_DLG_EFF_CLOSE; out_dlg->choices[0].is_dd1 = true;
        out_dlg->choices[0].dialog_id = dialog_id; out_dlg->choices[0].node_gidx = node->global_index;
        out_dlg->choice_count = 1;
    }
    return true;
}

static bool ci_eq(const char *a, const char *b);
static void apply_dd1_quest_events(div_story_runtime_t *rt, const char *dialog_name)
{
    if (!rt || !rt->has_story_db || !dialog_name || !dialog_name[0]) return;
    for (uint32_t i = 0; i < rt->story_db.quest_event_count; ++i) {
        const div_osiris_quest_event_bind_t *qe = &rt->story_db.quest_events[i];
        if (!ci_eq(qe->dialog_name, dialog_name)) continue;
        uint8_t st = qe->status >= 2 ? DIV_QUEST_COMPLETED : (qe->status == 1 ? DIV_QUEST_ACTIVE : DIV_QUEST_INACTIVE);
        for (uint32_t q = 0; q < rt->all_quest_count; ++q) {
            if (ci_eq(rt->all_quests[q].title, qe->quest_name))
                rt->all_quests[q].state = st;
        }
        for (uint32_t q = 0; q < rt->quest_count; ++q) {
            if (ci_eq(rt->quests[q].title, qe->quest_name)) {
                rt->quests[q].state = st;
                if (st == DIV_QUEST_COMPLETED) (void)div_ada_quest_complete(q + 1u);
            }
        }
    }
}

static void seed_dd1_quests_from_story(div_story_runtime_t *rt)
{
    if (!rt || !rt->has_story_db) return;
    for (uint32_t i = 0; i < rt->story_db.quest_event_count; ++i) {
        const char *qname = rt->story_db.quest_events[i].quest_name;
        if (!qname || !qname[0]) continue;
        bool exists = false;
        for (uint32_t j = 0; j < rt->all_quest_count; ++j) {
            if (ci_eq(rt->all_quests[j].title, qname)) { exists = true; break; }
        }
        if (exists) continue;
        if (!grow_quests(rt)) break;
        div_story_quest_t q = {0};
        q.id = unique_quest_id(rt, 0u);
        copy_text(q.title, sizeof q.title, qname);
        copy_text(q.description, sizeof q.description, rt->story_db.quest_events[i].dialog_name[0] ? rt->story_db.quest_events[i].dialog_name : "Story objective");
        copy_text(q.reward, sizeof q.reward, "XP & Reputation");
        q.state = rt->story_db.quest_events[i].status >= 2 ? DIV_QUEST_COMPLETED : DIV_QUEST_ACTIVE;
        rt->all_quests[rt->all_quest_count++] = q;
    }
}

static void choice(div_story_dialog_t *d, uint32_t i, const char *text, uint32_t fact, uint32_t quest, uint8_t effect)
{
    copy_text(d->choices[i].text, sizeof(d->choices[i].text), text);
    d->choices[i].osiris_fact_id = fact; d->choices[i].quest_id = quest; d->choices[i].effect = effect;
}
static bool mentions_death_knight(const char *text)
{
    for (; *text; ++text)
        if (ci_prefix(text, "Deathknight") || ci_prefix(text, "Death Knight")) return true;
    return false;
}

static void fill_bd_dialog(div_story_runtime_t *rt, const div_story_bd_dialog_t *dlg, uint32_t stage, const char *fallback_body, div_story_dialog_t *d)
{
    d->voice_cue_name[0] = '\0';
    if (dlg->npc_line_count > 0u && dlg->npc_voice_names)
        copy_text(d->voice_cue_name, sizeof d->voice_cue_name, dlg->npc_voice_names[stage % dlg->npc_line_count]);
    if (rt && dlg && dlg->filename[0])
        copy_text(rt->current_dialog_name, sizeof(rt->current_dialog_name), dlg->filename);
    copy_text(d->speaker, sizeof d->speaker, dlg->speaker);
    d->choice_count = 0;
    uint32_t total = dlg->hero_choice_count;
    if (total > 3u) {
        uint32_t per_page = 2u;
        uint32_t pages = (total + per_page - 1u) / per_page;
        uint32_t page = rt->bd_choice_page % pages;
        uint32_t start = page * per_page;
        for (uint32_t i = start; i < total && i < start + per_page && d->choice_count < 2u; ++i) {
            choice(d, d->choice_count, dlg->hero_choices[i], 10, 0, DIV_DLG_EFF_NEXT);
            d->choices[d->choice_count++].next_stage = dlg->hero_reply_stage[i];
        }
        choice(d, d->choice_count, page + 1u < pages ? "More options..." : "First options...", 0, 0, DIV_DLG_EFF_NEXT);
        d->choices[d->choice_count].is_page_turn = true;
        d->choices[d->choice_count].next_stage = stage;
        d->choices[d->choice_count++].choice_page = (page + 1u) % pages;
    } else {
        for (uint32_t i = 0; i < total && i < 3u; ++i) {
            choice(d, d->choice_count, dlg->hero_choices[i], 10, 0, DIV_DLG_EFF_NEXT);
            d->choices[d->choice_count++].next_stage = dlg->hero_reply_stage[i];
        }
    }
    if (!rt->has_story_db || mentions_death_knight(dlg->filename) || mentions_death_knight(dlg->speaker))
        choice(d, d->choice_count++, "Bind the Death Knight ally", 14, 0, DIV_DLG_EFF_UNLOCK_DK);
    if (total == 0u && stage < dlg->npc_line_count && dlg->npc_line_count - stage > 1u) {
        choice(d, d->choice_count, "Continue", 0, 0, DIV_DLG_EFF_NEXT);
        d->choices[d->choice_count++].next_stage = stage + 1u;
    }
    choice(d, d->choice_count++, "Farewell", 0, 0, DIV_DLG_EFF_CLOSE);
    copy_text(d->body, sizeof d->body, dlg->npc_line_count ? dlg->npc_lines[stage % dlg->npc_line_count] : fallback_body);
}

static bool dd1_dialog_id_defined(const div_story_runtime_t *rt, uint32_t dialog_id)
{
    if (!rt || !rt->has_dd1_dialogs) return false;
    const div_dd1_dialog_tree_t *tree = NULL;
    for (uint32_t i = 0u; i < rt->dd1_div.dialog_count; ++i) {
        if (rt->dd1_div.dialogs[i].dialog_id == dialog_id) { tree = &rt->dd1_div.dialogs[i]; break; }
    }
    if (!tree || tree->node_offset > rt->dd1_div.node_count || tree->node_count == 0u ||
        tree->node_count > rt->dd1_div.node_count - tree->node_offset) return false;
    for (uint32_t i = 0u; i < tree->node_count; ++i) {
        const div_dd1_dialog_node_t *candidate = &rt->dd1_div.nodes[tree->node_offset + i];
        if (candidate->global_index != UINT32_MAX && candidate->is_root) return true;
    }
    return false;
}

static bool dd1_dialog_id_buildable(const div_story_runtime_t *rt, uint32_t dialog_id)
{
    if (!rt || !rt->has_dd1_dialogs) return false;
    const div_dd1_dialog_tree_t *tree = NULL;
    for (uint32_t i = 0u; i < rt->dd1_div.dialog_count; ++i) {
        if (rt->dd1_div.dialogs[i].dialog_id == dialog_id) { tree = &rt->dd1_div.dialogs[i]; break; }
    }
    if (!tree || tree->node_offset > rt->dd1_div.node_count || tree->node_count == 0u ||
        tree->node_count > rt->dd1_div.node_count - tree->node_offset) return false;
    for (uint32_t i = 0u; i < tree->node_count; ++i) {
        const div_dd1_dialog_node_t *candidate = &rt->dd1_div.nodes[tree->node_offset + i];
        if (candidate->global_index != UINT32_MAX && candidate->is_root && dd1_node_allowed(rt, candidate)) return true;
    }
    return false;
}

static bool find_dd1_buildable_dialog_id(const div_story_runtime_t *rt, const char *dialog_name, uint32_t *out_id)
{
    if (!rt || !rt->has_dd1_dialogs || !dialog_name || !dialog_name[0]) return false;
    for (uint32_t k = 0u; k < rt->dd1_ids.dialog_count; ++k) {
        if (rt->dd1_ids.dialogs[k].name[0] && ci_eq(rt->dd1_ids.dialogs[k].name, dialog_name) &&
            dd1_dialog_id_buildable(rt, rt->dd1_ids.dialogs[k].id)) {
            if (out_id) *out_id = rt->dd1_ids.dialogs[k].id;
            return true;
        }
    }
    return false;
}

static bool find_dd1_defined_dialog_id(const div_story_runtime_t *rt, const char *dialog_name, uint32_t *out_id)
{
    if (!rt || !rt->has_dd1_dialogs || !dialog_name || !dialog_name[0]) return false;
    for (uint32_t k = 0u; k < rt->dd1_ids.dialog_count; ++k) {
        if (rt->dd1_ids.dialogs[k].name[0] && ci_eq(rt->dd1_ids.dialogs[k].name, dialog_name) &&
            dd1_dialog_id_defined(rt, rt->dd1_ids.dialogs[k].id)) {
            if (out_id) *out_id = rt->dd1_ids.dialogs[k].id;
            return true;
        }
    }
    return false;
}

static const div_story_bd_dialog_t *find_bd_dialog_by_name(const div_story_runtime_t *rt, const char *name)
{
    uint32_t active_act = rt->all_bd_dialog_count ? rt->all_bd_dialogs[0].act_id : 0u;
    for (unsigned int scope = 0u; scope < 2u; ++scope) {
      for (unsigned int pass = 0u; pass < 2u; ++pass) {
        const div_story_bd_dialog_t *hit = NULL;
        for (uint32_t i = 0u; i < rt->all_bd_dialog_count; ++i) {
            const div_story_bd_dialog_t *d = &rt->all_bd_dialogs[i];
            if ((d->act_id == active_act) != (scope == 0u)) continue;
            if ((d->npc_line_count || d->hero_choice_count) &&
                ci_eq(pass == 0u ? d->filename : d->speaker, name)) {
                if (pass == 0u) return d;
                if (hit) return NULL;
                hit = d;
            }
        }
        if (hit) return hit;
      }
    }
    return NULL;
}

static bool ptr_in_buf(const char *p, const char *buf, size_t n)
{
    if (!p || !buf) return false;
    for (size_t i = 0u; i < n; ++i)
        if (p == buf + i) return true;
    return false;
}

static uint32_t resolve_dd1_npc_dialog_id(const div_story_runtime_t *rt, const char *npc_name, uint32_t npc_index)
{
    uint32_t indexed_id = rt->dd1_div.dialogs[npc_index % rt->dd1_div.dialog_count].dialog_id;
    const char *dyn = (npc_name && npc_name[0]) ? div_osiris_rt_get_default_dialog(&rt->osiris_rt, npc_name) : NULL;
    const div_osiris_npc_dialog_bind_t *bind = (npc_name && npc_name[0]) ?
        div_story_runtime_find_npc_dialog(rt, npc_name) : NULL;
    const char *alias_dyn = (bind && bind->npc_name[0]) ?
        div_osiris_rt_get_default_dialog(&rt->osiris_rt, bind->npc_name) : NULL;
    const char *targets[3] = { dyn, alias_dyn, bind ? bind->dialog_name : NULL };
    uint32_t dialog_id = indexed_id;
    for (unsigned int t = 0u; t < 3u; ++t)
        if (find_dd1_buildable_dialog_id(rt, targets[t], &dialog_id)) return dialog_id;
    /* Preserve a flag-gated static story.000 binding instead of opening an unrelated indexed dialog. */
    uint32_t bound_id = 0u;
    if (bind && find_dd1_defined_dialog_id(rt, bind->dialog_name, &bound_id)) {
        if (find_dd1_defined_dialog_id(rt, dyn, &dialog_id)) return dialog_id;
        if (find_dd1_defined_dialog_id(rt, alias_dyn, &dialog_id)) return dialog_id;
        return bound_id;
    }
    /* With no static binding, prefer the NPC's buildable indexed dialog over a flag-gated default. */
    if (dd1_dialog_id_buildable(rt, indexed_id)) return indexed_id;
    for (unsigned int t = 0u; t < 3u; ++t)
        if (find_dd1_defined_dialog_id(rt, targets[t], &dialog_id)) return dialog_id;
    return indexed_id;
}

void div_story_runtime_build_dialog_for_npc(div_story_runtime_t *rt, bool is_bd, const char *npc_name, uint32_t npc_index, uint32_t stage, div_story_dialog_t *d)
{
    char npc_copy[sizeof(*d)];
    if ((d && ptr_in_buf(npc_name, (const char *)d, sizeof(*d))) ||
        (rt && ptr_in_buf(npc_name, rt->current_dialog_name, sizeof(rt->current_dialog_name)))) {
        size_t n = strlen(npc_name);
        if (n >= sizeof(npc_copy)) n = sizeof(npc_copy) - 1u;
        memcpy(npc_copy, npc_name, n);
        npc_copy[n] = '\0';
        npc_name = npc_copy;
    }
    if (rt) rt->current_dialog_name[0] = '\0';
    if (!d) return;
    memset(d, 0, sizeof(*d)); d->choice_count = 3;
    if (!is_bd && rt && rt->has_dd1_dialogs && rt->dd1_div.dialog_count > 0) {
        uint32_t dialog_id = resolve_dd1_npc_dialog_id(rt, npc_name, npc_index);
        uint32_t node_gidx = stage == 0u ? UINT32_MAX : stage - 1u;
        if (div_story_runtime_build_dd1_tree(rt, dialog_id, node_gidx, d)) {
            const char *dd1_name = div_dd1_dialog_ids_find_dialog(&rt->dd1_ids, dialog_id);
            if (dd1_name && dd1_name[0])
                copy_text(rt->current_dialog_name, sizeof(rt->current_dialog_name), dd1_name);
            apply_dd1_quest_events(rt, d->speaker);
            return;
        }
        rt->current_dd1_open = false; rt->dd1_choice_page = 0u;
        const char *name = div_dd1_dialog_ids_find_dialog(&rt->dd1_ids, dialog_id);
        d->dialog_id = dialog_id;
        copy_text(d->speaker, sizeof d->speaker, name ? name : "NPC");
        copy_text(d->body, sizeof d->body, "No dialogue available.");
        choice(d, 0, "Farewell", 0, 0, DIV_DLG_EFF_CLOSE);
        d->choice_count = 1;
        return;
    }
    if (rt) { rt->current_dd1_open = false; rt->dd1_choice_page = 0u; }
    const char *body;
    if (is_bd) {
        body = "No dialogue available.";
        if (!rt || !rt->has_story_db) {
            copy_text(d->speaker, sizeof(d->speaker), rt && rt->npc_dlg_count ? rt->npc_dlg_names[0] : "Bound Spirit");
            body = stage ? "We must escape this cell and discover the truth of the Soul-Forge." : "You are bound here, as I am. Escape the prison cell, and seek the Soul-Forge beyond.";
            choice(d, 0, "Help me escape this cell", 14, 1, DIV_DLG_EFF_COMPLETE_QUEST);
            choice(d, 1, "Bind the Death Knight ally", 14, 3, DIV_DLG_EFF_UNLOCK_DK);
            choice(d, 2, "Restore my strength", 10, 0, DIV_DLG_EFF_HEAL);
        }
        const div_story_bd_dialog_t *dlg = NULL;
        if (rt && npc_name && npc_name[0] && rt->all_bd_dialog_count > 0u) {
            const char *dyn = div_osiris_rt_get_default_dialog(&rt->osiris_rt, npc_name);
            if (dyn && dyn[0]) dlg = find_bd_dialog_by_name(rt, dyn);
            if (!dlg) {
                const div_osiris_npc_dialog_bind_t *bind = div_story_runtime_find_npc_dialog(rt, npc_name);
                if (bind) {
                    const char *alias_dyn = bind->npc_name[0] ? div_osiris_rt_get_default_dialog(&rt->osiris_rt, bind->npc_name) : NULL;
                    if (alias_dyn && alias_dyn[0]) dlg = find_bd_dialog_by_name(rt, alias_dyn);
                    if (!dlg && bind->dialog_name[0]) dlg = find_bd_dialog_by_name(rt, bind->dialog_name);
                }
                if (!dlg) dlg = find_bd_dialog_by_name(rt, npc_name);
            }
        }
        if (!dlg && rt && !rt->has_story_db && rt->bd_dialog_count) {
            uint32_t selected = npc_index % rt->bd_dialog_count;
            if (npc_index == 0u)
                for (uint32_t i = 0; i < rt->bd_dialog_count; ++i)
                    if (rt->bd_dialogs[i].hero_choice_count) { selected = i; break; }
            dlg = &rt->bd_dialogs[selected];
        }
        if (dlg && (dlg->npc_line_count || dlg->hero_choice_count)) {
            fill_bd_dialog(rt, dlg, stage, body, d);
            return;
        }
        if (rt && rt->has_story_db) {
            copy_text(d->speaker, sizeof d->speaker, npc_name && npc_name[0] ? npc_name : "NPC");
            copy_text(d->body, sizeof d->body, "No dialogue available.");
            choice(d, 0, "Farewell", 0, 0, DIV_DLG_EFF_CLOSE);
            d->choice_count = 1;
            return;
        }
    } else if (npc_index == 1u) {
        copy_text(d->speaker, sizeof(d->speaker), "Elder Healer");
        body = stage ? "May your strength return, and may Rivellon find peace." : "Welcome, traveler. I can tend your wounds and share what I know of Rivellon and Aleroth.";
        choice(d, 0, "Please heal my wounds", 10, 3, DIV_DLG_EFF_HEAL);
        choice(d, 1, "What troubles Aleroth?", 10, 3, DIV_DLG_EFF_COMPLETE_QUEST);
        choice(d, 2, "Farewell", 0, 0, DIV_DLG_EFF_CLOSE);
    } else if (npc_index == 2u) {
        copy_text(d->speaker, sizeof(d->speaker), "Aleroth Watchman");
        body = stage ? "Keep your guard up on the roads, friend." : "An Orc Raider and a Skeleton Marauder threaten the south and east roads. Travel carefully.";
        choice(d, 0, "I will clear the road", 10, 2, DIV_DLG_EFF_NEXT);
        choice(d, 1, "Any spare supplies?", 10, 0, DIV_DLG_EFF_GIVE_POTION);
        choice(d, 2, "Farewell", 0, 0, DIV_DLG_EFF_CLOSE);
    } else {
        copy_text(d->speaker, sizeof(d->speaker), "Elora the Barmaid");
        body = stage ? "Take care out there, Hero. The roads are still dangerous." : "Welcome, Hero. Rest a while, but beware the raiders south of the tavern.";
        choice(d, 0, "Tell me about the raiders", 10, 1, DIV_DLG_EFF_COMPLETE_QUEST);
        choice(d, 1, "May I have a healing potion?", 10, 0, DIV_DLG_EFF_GIVE_POTION);
        choice(d, 2, "Farewell", 0, 0, DIV_DLG_EFF_CLOSE);
    }
    for (uint32_t i = 0; i < d->choice_count; ++i)
        if (d->choices[i].effect == DIV_DLG_EFF_NEXT) d->choices[i].next_stage = stage + 1u;
    copy_text(d->body, sizeof(d->body), body);
    if (rt && rt->text_table.sections) {
        for (uint32_t s = 0; s < rt->text_table.section_count; ++s) {
            const div_text_section_t *section = &rt->text_table.sections[s];
            if (!section->entries) continue;
            for (uint32_t i = 0; i < section->count; ++i) {
                const div_text_entry_t *e = &section->entries[i];
                if (!e->text || e->text_len < 20u || e->text_len > 100u) continue;
                bool valid = true;
                for (uint32_t j = 0; j < e->text_len; ++j) {
                    unsigned char c = (unsigned char)e->text[j];
                    if (c < 32u || c > 126u || c == '|') { valid = false; break; }
                }
                if (valid && strlen(d->body) + e->text_len + 2u <= 280u) {
                    size_t n = strlen(d->body); d->body[n++] = ' ';
                    memcpy(d->body + n, e->text, e->text_len); d->body[n + e->text_len] = '\0';
                    return;
                }
            }
        }
    }
}

bool div_story_runtime_build_dialog_by_name(div_story_runtime_t *rt, bool is_bd, const char *dialog_name, uint32_t stage, div_story_dialog_t *d)
{
    if (!d) return false;
    char name_copy[sizeof(*d)];
    if (ptr_in_buf(dialog_name, (const char *)d, sizeof(*d)) ||
        (rt && ptr_in_buf(dialog_name, rt->current_dialog_name, sizeof(rt->current_dialog_name)))) {
        size_t n = strlen(dialog_name);
        if (n >= sizeof(name_copy)) n = sizeof(name_copy) - 1u;
        memcpy(name_copy, dialog_name, n);
        name_copy[n] = '\0';
        dialog_name = name_copy;
    }
    memset(d, 0, sizeof(*d));
    if (!rt || !dialog_name || !dialog_name[0]) {
        if (rt) rt->current_dialog_name[0] = '\0';
        return false;
    }
    rt->current_dialog_name[0] = '\0';
    if (!is_bd) {
        if (!rt->has_dd1_dialogs) return false;
        for (uint32_t k = 0; k < rt->dd1_ids.dialog_count; ++k) {
            if (ci_eq(rt->dd1_ids.dialogs[k].name, dialog_name) &&
                div_story_runtime_build_dd1_tree(rt, rt->dd1_ids.dialogs[k].id, stage == 0u ? UINT32_MAX : stage - 1u, d)) {
                copy_text(rt->current_dialog_name, sizeof(rt->current_dialog_name), dialog_name);
                apply_dd1_quest_events(rt, d->speaker);
                return true;
            }
        }
        return false;
    }
    const div_story_bd_dialog_t *dlg = find_bd_dialog_by_name(rt, dialog_name);
    if (dlg) {
        rt->current_dd1_open = false;
        rt->dd1_choice_page = 0u;
        fill_bd_dialog(rt, dlg, stage, "You are bound here, as I am. Escape the prison cell, and seek the Soul-Forge beyond.", d);
        return true;
    }
    return false;
}

bool div_story_runtime_dialog_exists(const div_story_runtime_t *rt, bool is_bd, const char *dialog_name)
{
    if (!rt || !dialog_name || !dialog_name[0]) return false;
    if (!is_bd) return find_dd1_buildable_dialog_id(rt, dialog_name, NULL);
    return find_bd_dialog_by_name(rt, dialog_name) != NULL;
}

bool div_story_runtime_dialog_defined(const div_story_runtime_t *rt, bool is_bd, const char *dialog_name)
{
    if (!rt || !dialog_name || !dialog_name[0]) return false;
    if (!is_bd) return find_dd1_defined_dialog_id(rt, dialog_name, NULL);
    return find_bd_dialog_by_name(rt, dialog_name) != NULL;
}

const char *div_story_runtime_canonical_dialog_name(const div_story_runtime_t *rt, bool is_bd,
                                                    const char *dialog_name)
{
    if (!dialog_name || !dialog_name[0]) return dialog_name;
    if (rt && is_bd && rt->all_bd_dialog_count > 0u) {
        const div_story_bd_dialog_t *dlg = find_bd_dialog_by_name(rt, dialog_name);
        if (dlg && dlg->filename[0]) return dlg->filename;
    }
    return dialog_name;
}

bool div_story_runtime_resolve_npc_dialog_name(const div_story_runtime_t *rt, bool is_bd,
                                               const char *npc_name, uint32_t npc_index,
                                               char *out_name, size_t cap)
{
    if (!out_name || cap == 0u) return false;
    out_name[0] = '\0';
    if (!rt) return false;
    if (!is_bd && rt->has_dd1_dialogs && rt->dd1_div.dialog_count > 0u) {
        uint32_t dialog_id = resolve_dd1_npc_dialog_id(rt, npc_name, npc_index);
        if (!dd1_dialog_id_buildable(rt, dialog_id)) return false;
        const char *dd1_name = div_dd1_dialog_ids_find_dialog(&rt->dd1_ids, dialog_id);
        if (!dd1_name || !dd1_name[0]) return false;
        copy_text(out_name, cap, dd1_name);
        return out_name[0] != '\0';
    }
    if (is_bd) {
        const div_story_bd_dialog_t *dlg = NULL;
        if (npc_name && npc_name[0] && rt->all_bd_dialog_count > 0u) {
            const char *dyn = div_osiris_rt_get_default_dialog(&rt->osiris_rt, npc_name);
            if (dyn && dyn[0]) dlg = find_bd_dialog_by_name(rt, dyn);
            if (!dlg) {
                const div_osiris_npc_dialog_bind_t *bind = div_story_runtime_find_npc_dialog(rt, npc_name);
                if (bind) {
                    const char *alias_dyn = bind->npc_name[0] ? div_osiris_rt_get_default_dialog(&rt->osiris_rt, bind->npc_name) : NULL;
                    if (alias_dyn && alias_dyn[0]) dlg = find_bd_dialog_by_name(rt, alias_dyn);
                    if (!dlg && bind->dialog_name[0]) dlg = find_bd_dialog_by_name(rt, bind->dialog_name);
                }
                if (!dlg) dlg = find_bd_dialog_by_name(rt, npc_name);
            }
        }
        if (!dlg && rt->bd_dialog_count) {
            uint32_t selected = npc_index % rt->bd_dialog_count;
            if (npc_index == 0u)
                for (uint32_t i = 0u; i < rt->bd_dialog_count; ++i)
                    if (rt->bd_dialogs[i].hero_choice_count) { selected = i; break; }
            dlg = &rt->bd_dialogs[selected];
        }
        if (dlg && (dlg->npc_line_count || dlg->hero_choice_count) && dlg->filename[0]) {
            copy_text(out_name, cap, dlg->filename);
            return out_name[0] != '\0';
        }
    }
    return false;
}

void div_story_runtime_build_dialog(div_story_runtime_t *rt, bool is_bd, uint32_t npc_index, uint32_t stage, div_story_dialog_t *d)
{
    div_story_runtime_build_dialog_for_npc(rt, is_bd, NULL, npc_index, stage, d);
}

uint32_t div_story_runtime_journal_count(const div_story_runtime_t *rt)
{
    if (!rt) return 0u;
    return rt->all_quest_count > 0u ? rt->all_quest_count : rt->quest_count;
}

const div_story_quest_t *div_story_runtime_journal_get(const div_story_runtime_t *rt, uint32_t index)
{
    if (!rt) return NULL;
    if (rt->all_quest_count > 0u)
        return index < rt->all_quest_count ? &rt->all_quests[index] : NULL;
    return index < rt->quest_count ? &rt->quests[index] : NULL;
}
static void step(div_story_runtime_t *rt)
{
    uint32_t exec = 0, hit = 0;
    (void)div_ada_osiris_step(DIV_OSIRIS_WORK_BUDGET, &exec, &hit);
    rt->osiris_rules_executed += exec; rt->osiris_goals_completed = 0;
    for (uint32_t i = 1; i <= 4u; ++i) {
        uint32_t state = 0;
        if (div_ada_osiris_goal_state(i, &state) == DIV_OK && state == DIV_OSIRIS_GOAL_COMPLETED) ++rt->osiris_goals_completed;
    }
}
static bool complete(div_story_runtime_t *rt, uint32_t i)
{
    if (i < rt->quest_count && rt->quests[i].state == DIV_QUEST_ACTIVE) {
        rt->quests[i].state = DIV_QUEST_COMPLETED; (void)div_ada_quest_complete(i + 1u);
        for (uint32_t k = 0; k < rt->all_quest_count; ++k)
            if (rt->all_quests[k].id == rt->quests[i].id) rt->all_quests[k].state = DIV_QUEST_COMPLETED;
        return true;
    }
    return false;
}
div_status_t div_story_runtime_choose(div_story_runtime_t *rt, const div_story_dialog_choice_t *c, char *out_msg, size_t cap)
{
    if (!rt || !c || (!out_msg && cap)) return DIV_ERR_INVALID;
    if (c->is_dd1) {
        if (!rt->has_dd1_dialogs || !rt->current_dd1_open || rt->current_dd1_dialog_id != c->dialog_id) return DIV_ERR_INVALID;
        const div_dd1_dialog_node_t *found = NULL, *cur = NULL;
        for (uint32_t t = 0; t < rt->dd1_div.dialog_count; ++t) {
            const div_dd1_dialog_tree_t *tree = &rt->dd1_div.dialogs[t];
            if (tree->dialog_id != c->dialog_id) continue;
            if (tree->node_offset > rt->dd1_div.node_count || tree->node_count > rt->dd1_div.node_count - tree->node_offset) break;
            for (uint32_t n = 0; n < tree->node_count; ++n) {
                const div_dd1_dialog_node_t *node = &rt->dd1_div.nodes[tree->node_offset + n];
                if (node->global_index == c->node_gidx) found = node;
                if (node->global_index == rt->current_dd1_node_gidx) cur = node;
            }
            break;
        }
        if (!found || !cur) return DIV_ERR_INVALID;
        if (c->effect == DIV_DLG_EFF_CLOSE && !c->is_page_turn) {
            if (c->node_gidx != rt->current_dd1_node_gidx) return DIV_ERR_INVALID;
            rt->current_dd1_open = false; rt->dd1_choice_page = 0u;
            if (cap) copy_text(out_msg, cap, "Farewell.");
            return DIV_OK;
        }
        if (c->is_page_turn) {
            if (c->effect != DIV_DLG_EFF_NEXT || rt->current_dd1_node_gidx != c->node_gidx) return DIV_ERR_INVALID;
            rt->dd1_choice_page = c->choice_page;
            if (cap) copy_text(out_msg, cap, "Showing more options.");
            return DIV_OK;
        }
        if (c->effect != DIV_DLG_EFF_NEXT) return DIV_ERR_INVALID;
        if (cur->link_offset > rt->dd1_div.link_count ||
            cur->link_count > rt->dd1_div.link_count - cur->link_offset) return DIV_ERR_INVALID;
        bool linked = false;
        for (uint32_t k = 0; k < cur->link_count; ++k)
            if (rt->dd1_div.links[cur->link_offset + k].target_tag == found->tag) { linked = true; break; }
        if (!linked || found->global_index == UINT32_MAX || !dd1_node_allowed(rt, found)) return DIV_ERR_INVALID;
        dd1_node_apply_flags(rt, found);
        apply_dd1_quest_events(rt, div_dd1_dialog_ids_find_dialog(&rt->dd1_ids, c->dialog_id));
        rt->dd1_choice_page = 0u;
        rt->current_dd1_open = true; rt->current_dd1_dialog_id = c->dialog_id; rt->current_dd1_node_gidx = c->node_gidx;
        if (cap) copy_text(out_msg, cap, "The conversation continues.");
        return DIV_OK;
    }
    if (c->is_page_turn) {
        rt->bd_choice_page = c->choice_page;
        if (cap) copy_text(out_msg, cap, "Showing more options.");
        return DIV_OK;
    }
    if (c->osiris_fact_id) { (void)div_ada_osiris_assert_fact(c->osiris_fact_id, c->quest_id, c->effect); step(rt); }
    bool completed = false;
    if (c->effect == DIV_DLG_EFF_COMPLETE_QUEST && c->quest_id) {
        uint32_t i = 0;
        while (i < rt->quest_count && rt->quests[i].id != c->quest_id) ++i;
        if (i == rt->quest_count && c->quest_id <= rt->quest_count) i = c->quest_id - 1u;
        completed = complete(rt, i);
    }
    static const char *const messages[] = { "Farewell.", "The conversation continues.", "Your wounds are tended.", "You receive a healing potion.", "The Death Knight joins you.", "Quest completed." };
    if (cap) {
        const char *message = c->effect <= DIV_DLG_EFF_COMPLETE_QUEST ? messages[c->effect] : "Choice recorded.";
        if (c->effect == DIV_DLG_EFF_COMPLETE_QUEST && !completed) message = "Quest already completed.";
        copy_text(out_msg, cap, message);
    }
    return DIV_OK;
}
void div_story_runtime_on_enemy_killed(div_story_runtime_t *rt, uint32_t enemy_kind)
{
    if (!rt) return;
    (void)div_ada_osiris_assert_fact(12, enemy_kind, 1); step(rt);
    if (rt->kill_quest_id != 0u && (!rt->kill_enemy_exact || enemy_kind == rt->kill_enemy_kind))
        for (uint32_t i = 0; i < rt->quest_count; ++i)
            if (rt->quests[i].id == rt->kill_quest_id) { complete(rt, i); break; }
}
uint32_t div_story_runtime_completed_count(const div_story_runtime_t *rt)
{
    uint32_t n = 0;
    if (rt) for (uint32_t i = 0; i < rt->quest_count; ++i) if (rt->quests[i].state == DIV_QUEST_COMPLETED) ++n;
    return n;
}

static bool ci_eq(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        ++a; ++b;
    }
    return *a == '\0' && *b == '\0';
}

const div_osiris_npc_dialog_bind_t *div_story_runtime_find_npc_dialog(const div_story_runtime_t *rt, const char *npc_name)
{
    if (!rt || !rt->has_story_db || !npc_name || !npc_name[0]) return NULL;
    const char *dyn = div_osiris_rt_get_default_dialog(&rt->osiris_rt, npc_name);
    if (dyn && dyn[0]) {
        for (uint32_t i = 0; i < rt->story_db.npc_dialog_count; ++i) {
            if (ci_eq(rt->story_db.npc_dialogs[i].dialog_name, dyn))
                return &rt->story_db.npc_dialogs[i];
        }
    }
    for (uint32_t i = 0; i < rt->story_db.npc_dialog_count; ++i) {
        if (ci_eq(rt->story_db.npc_dialogs[i].npc_name, npc_name))
            return &rt->story_db.npc_dialogs[i];
    }
    /* Aleroth opening NPC alias fallback for retail story.000 actor identifiers. */
    static const char *const k_alias[][2] = {
        { "Elora the Barmaid", "Elora" },
        { "Elder Healer", "Mardaneus" },
        { "Elder Healer", "Lanilor" },
        { "Aleroth Watchman", "Guard" }
    };
    for (size_t a = 0; a < sizeof(k_alias) / sizeof(k_alias[0]); ++a) {
        if (!ci_eq(npc_name, k_alias[a][0])) continue;
        for (uint32_t i = 0; i < rt->story_db.npc_dialog_count; ++i) {
            if (rt->story_db.npc_dialogs[i].npc_name[0] &&
                strstr(rt->story_db.npc_dialogs[i].npc_name, k_alias[a][1]) != NULL)
                return &rt->story_db.npc_dialogs[i];
        }
    }
    const div_osiris_npc_dialog_bind_t *match = NULL;
    size_t name_len = strlen(npc_name);
    if (!strchr(npc_name, '_') && name_len >= 3u) {
        for (uint32_t i = 0u; i < rt->story_db.npc_dialog_count; ++i) {
            const char *name = rt->story_db.npc_dialogs[i].npc_name;
            for (size_t p = 0u; name[p]; ++p) {
                if (p > 0u && isalnum((unsigned char)name[p - 1u])) continue;
                size_t j = 0u;
                while (j < name_len && name[p + j] &&
                       tolower((unsigned char)name[p + j]) == tolower((unsigned char)npc_name[j])) ++j;
                if (j == name_len && !isalnum((unsigned char)name[p + j])) {
                    if (match) return NULL;
                    match = &rt->story_db.npc_dialogs[i];
                    break;
                }
            }
        }
    }
    return match;
}

const div_osiris_trade_bind_t *div_story_runtime_find_trader(const div_story_runtime_t *rt, const char *npc_name)
{
    if (!rt || !rt->has_story_db || !npc_name || !npc_name[0]) return NULL;
    for (uint32_t i = 0; i < rt->story_db.trader_count; ++i) {
        if (ci_eq(rt->story_db.traders[i].npc_name, npc_name))
            return &rt->story_db.traders[i];
    }
    return NULL;
}

static bool story_loaded_dialog_exists(const div_story_runtime_t *rt, const char *dialog_name)
{
    if (!dialog_name || !dialog_name[0] ||
        strlen(dialog_name) >= sizeof(((div_story_pending_dialog_t *)0)->dialog_name))
        return false;
    if (!rt) return true;
    if (rt->is_bd) {
        if (rt->all_bd_dialog_count == 0u) return !rt->has_dd1_dialogs;
        return div_story_runtime_dialog_defined(rt, true, dialog_name);
    }
    if (!rt->has_dd1_dialogs) return rt->all_bd_dialog_count == 0u;
    return div_story_runtime_dialog_defined(rt, false, dialog_name);
}

static bool pending_dialog_entity_eq(uint32_t a_map, uint32_t a_eid, uint64_t a_wid, uint32_t a_nidx,
                                     uint32_t b_map, uint32_t b_eid, uint64_t b_wid, uint32_t b_nidx)
{
    return a_map == b_map &&
           (a_wid == 0u ? a_eid : 0u) == (b_wid == 0u ? b_eid : 0u) &&
           a_wid == b_wid && a_nidx == b_nidx;
}

static bool pending_is_unresolved(uint64_t wid, uint32_t nidx)
{
    return wid == 0u && nidx == DIV_STORY_PENDING_UNRESOLVED_NPC;
}

static void append_pending_dialog_bounded(div_story_runtime_t *rt, const div_story_pending_dialog_t *req)
{
    if (!rt || !req || !rt->pending_dialogs || rt->pending_dialog_cap == 0u) return;
    if (rt->pending_dialog_count >= DIV_STORY_MAX_PENDING_DIALOGS) {
        if (rt->pending_dialog_cap < DIV_STORY_MAX_PENDING_DIALOGS) return;
        memmove(&rt->pending_dialogs[0], &rt->pending_dialogs[1],
                (size_t)(DIV_STORY_MAX_PENDING_DIALOGS - 1u) * sizeof(rt->pending_dialogs[0]));
        rt->pending_dialogs[DIV_STORY_MAX_PENDING_DIALOGS - 1u] = *req;
    } else if (rt->pending_dialog_count < rt->pending_dialog_cap) {
        rt->pending_dialogs[rt->pending_dialog_count++] = *req;
    } else {
        return;
    }
    ++rt->pending_dialog_gen;
}

static bool apply_resolved_start_dialog(div_story_runtime_t *rt, const div_story_callbacks_t *cbs,
                                        void *user, const char *npc_name, const char *dialog_name, bool set_default)
{
    if (!(cbs && cbs->on_start_dialog && cbs->on_resolve_dialog_target)) {
        if (set_default && !div_osiris_rt_set_default_dialog(&rt->osiris_rt, npc_name, dialog_name)) {
            fprintf(stderr, "osiris rt: failed to set default dialog for %s\n", npc_name);
            return false;
        }
        if (cbs && cbs->on_start_dialog) cbs->on_start_dialog(user, npc_name, dialog_name);
        return true;
    }
    const char *canon = div_story_runtime_canonical_dialog_name(rt, rt->is_bd, dialog_name);
    uint32_t map_id = 0u, eid = 0u, nidx = 0u;
    uint64_t wid = 0u;
    bool active = false, needs_alias = false, already_queued = false;
    uint32_t upgrade_idx = UINT32_MAX;
    if (!npc_name || !npc_name[0] || !dialog_name || !dialog_name[0] || !canon ||
        strlen(npc_name) >= sizeof(((div_story_pending_dialog_t *)0)->npc_name) ||
        strlen(dialog_name) >= sizeof(((div_story_pending_dialog_t *)0)->dialog_name) ||
        strlen(canon) >= sizeof(((div_story_pending_dialog_t *)0)->dialog_name)) return false;
    bool resolved = cbs->on_resolve_dialog_target(user, npc_name, dialog_name, &map_id, &eid, &wid, &nidx, &active, &needs_alias);
    if (resolved && active) already_queued = true;
    for (uint32_t i = 0u; !already_queued && i < rt->pending_dialog_count; ++i) {
        const div_story_pending_dialog_t *e = &rt->pending_dialogs[i];
        bool entry_unres = pending_is_unresolved(e->world_instance_id, e->npc_index);
        const char *entry_canon = div_story_runtime_canonical_dialog_name(rt, rt->is_bd, e->dialog_name);
        if (!ci_eq(entry_canon, canon)) continue;
        if (resolved && !entry_unres &&
            pending_dialog_entity_eq(map_id, eid, wid, nidx, e->map_id, e->entity_id, e->world_instance_id, e->npc_index))
            already_queued = true;
        else if (entry_unres && ci_eq(e->npc_name, npc_name)) {
            if (!resolved) already_queued = true;
            else if (upgrade_idx == UINT32_MAX) upgrade_idx = i;
        }
    }
    if (!already_queued && upgrade_idx == UINT32_MAX) {
        if (rt->pending_dialog_count < DIV_STORY_MAX_PENDING_DIALOGS) {
            if (!div_story_runtime_reserve_pending_dialogs(rt, 1u)) return false;
        } else if (!rt->pending_dialogs || rt->pending_dialog_cap < DIV_STORY_MAX_PENDING_DIALOGS) return false;
    }
    if (set_default && !div_osiris_rt_set_default_dialog(&rt->osiris_rt, npc_name, dialog_name)) {
        fprintf(stderr, "osiris rt: failed to set default dialog for %s\n", npc_name);
        return false;
    }
    if (!already_queued) {
        if (upgrade_idx != UINT32_MAX) {
            div_story_pending_dialog_t *e = &rt->pending_dialogs[upgrade_idx];
            e->map_id = map_id; e->entity_id = eid; e->world_instance_id = wid; e->npc_index = nidx;
            memcpy(e->dialog_name, canon, strlen(canon) + 1u);
            ++rt->pending_dialog_gen;
        } else {
            div_story_pending_dialog_t req = {0};
            req.map_id = resolved ? map_id : 0u;
            req.entity_id = resolved ? eid : 0u;
            req.world_instance_id = resolved ? wid : 0u;
            req.npc_index = resolved ? nidx : DIV_STORY_PENDING_UNRESOLVED_NPC;
            memcpy(req.npc_name, npc_name, strlen(npc_name) + 1u);
            memcpy(req.dialog_name, canon, strlen(canon) + 1u);
            append_pending_dialog_bounded(rt, &req);
        }
    }
    if (resolved && needs_alias && !div_story_runtime_set_alias(rt, map_id, eid, wid, nidx, npc_name))
        fprintf(stderr, "story alias storage failed for %s\n", npc_name);
    cbs->on_start_dialog(user, npc_name, dialog_name);
    return true;
}

static bool pending_effect_exists(const div_story_runtime_t *rt, uint32_t map_id, uint8_t kind, uint64_t world_instance_id)
{
    for (uint32_t i = 0u; i < rt->pending_effect_count; ++i)
        if (rt->pending_effects[i].map_id == map_id && rt->pending_effects[i].kind == kind &&
            rt->pending_effects[i].world_instance_id == world_instance_id) return true;
    return false;
}

typedef struct {
    uint8_t kind;
    uint32_t map_id;
    uint64_t wid;
    uint32_t pending_uses;
} active_effect_key_t;

typedef struct active_effect_plan {
    active_effect_key_t *keys;
    uint32_t key_count;
    struct active_effect_plan *next;
} active_effect_plan_t;

static bool active_plans_contain_key(const div_story_runtime_t *rt, uint32_t map_id, uint8_t kind, uint64_t wid)
{
    for (const active_effect_plan_t *p = rt->active_effect_plans; p; p = p->next)
        for (uint32_t i = 0u; i < p->key_count; ++i)
            if (p->keys[i].pending_uses > 0u && p->keys[i].kind == kind &&
                p->keys[i].map_id == map_id && p->keys[i].wid == wid) return true;
    return false;
}

static bool key_in_earlier_plans(const active_effect_plan_t *head, const active_effect_plan_t *stop_plan,
                                 uint32_t stop_idx, uint32_t map_id, uint8_t kind, uint64_t wid)
{
    for (const active_effect_plan_t *p = head; p; p = p->next) {
        uint32_t limit = p == stop_plan ? stop_idx : p->key_count;
        for (uint32_t i = 0u; i < limit; ++i)
            if (p->keys[i].pending_uses > 0u && p->keys[i].kind == kind &&
                p->keys[i].map_id == map_id && p->keys[i].wid == wid) return true;
        if (p == stop_plan) break;
    }
    return false;
}

static uint32_t active_plans_unbacked_count(const div_story_runtime_t *rt)
{
    if (!rt || !rt->active_effect_plans) return 0u;
    const active_effect_plan_t *head = rt->active_effect_plans;
    uint32_t count = 0u;
    for (const active_effect_plan_t *p = head; p; p = p->next)
        for (uint32_t i = 0u; i < p->key_count; ++i) {
            const active_effect_key_t *k = &p->keys[i];
            if (k->pending_uses > 0u && !pending_effect_exists(rt, k->map_id, k->kind, k->wid) &&
                !key_in_earlier_plans(head, p, i, k->map_id, k->kind, k->wid)) ++count;
        }
    return count;
}

static bool effect_target_valid(const div_story_runtime_t *rt, const div_story_effect_target_t *t)
{
    return rt && t && t->world_instance_id != 0u && t->map_id <= DIV_STORY_EFFECT_ANY_MAP &&
        !(rt->is_bd && t->map_id == DIV_STORY_EFFECT_ANY_MAP);
}

static bool story_dispatch_effect(div_story_runtime_t *rt, const div_story_callbacks_t *cbs,
                                  void *user, uint8_t kind, const char *target, int32_t value)
{
    if (!rt || !cbs || !cbs->on_collect_effect_targets || !cbs->on_apply_loaded_effect ||
        !target || !target[0] || (kind == DIV_STORY_EFFECT_SET_HP && value <= 0)) return false;
    div_story_effect_target_t *buf = malloc((size_t)DIV_STORY_MAX_PENDING_EFFECTS * sizeof *buf);
    if (!buf) return false;
    uint32_t loaded_ids[DIV_STORY_MAX_LOADED_EFFECT_TARGETS], loaded_count = 0u;
    uint32_t total = cbs->on_collect_effect_targets(user, kind, target, loaded_ids,
        DIV_STORY_MAX_LOADED_EFFECT_TARGETS, &loaded_count, buf, DIV_STORY_MAX_PENDING_EFFECTS);
    if (loaded_count > DIV_STORY_MAX_LOADED_EFFECT_TARGETS || total > DIV_STORY_MAX_PENDING_EFFECTS) {
        free(buf); return false;
    }
    active_effect_key_t *plan_keys = total > 0u ? malloc((size_t)total * sizeof *plan_keys) : NULL;
    if (total > 0u && !plan_keys) { free(buf); return false; }
    uint32_t plan_key_count = 0u, unique_need = 0u;
    uint32_t unbacked = active_plans_unbacked_count(rt);
    if (rt->pending_effect_count > DIV_STORY_MAX_PENDING_EFFECTS ||
        unbacked > DIV_STORY_MAX_PENDING_EFFECTS - rt->pending_effect_count) {
        free(plan_keys); free(buf); return false;
    }
    uint32_t used = rt->pending_effect_count + unbacked;
    for (uint32_t i = 0u; i < total; ++i) {
        if (!effect_target_valid(rt, &buf[i])) continue;
        bool duplicate = false;
        for (uint32_t j = 0u; j < plan_key_count; ++j)
            if (plan_keys[j].map_id == buf[i].map_id && plan_keys[j].wid == buf[i].world_instance_id) { duplicate = true; break; }
        if (duplicate) continue;
        plan_keys[plan_key_count++] = (active_effect_key_t){kind, buf[i].map_id, buf[i].world_instance_id, 1u};
        if (!pending_effect_exists(rt, buf[i].map_id, kind, buf[i].world_instance_id) &&
            !active_plans_contain_key(rt, buf[i].map_id, kind, buf[i].world_instance_id)) {
            if (unique_need >= DIV_STORY_MAX_PENDING_EFFECTS - used) { free(plan_keys); free(buf); return false; }
            ++unique_need;
        }
    }
    if (plan_key_count > 0u && !div_story_runtime_reserve_pending_effects(rt, unique_need)) {
        fprintf(stderr, "story effect queue full or OOM: kind=%u target=%s\n", (unsigned)kind, target);
        free(plan_keys); free(buf); return false;
    }
    active_effect_plan_t active_plan = {plan_keys, plan_key_count, rt->active_effect_plans};
    if (plan_key_count > 0u) rt->active_effect_plans = &active_plan;
    if (loaded_count > 0u) cbs->on_apply_loaded_effect(user, kind, loaded_ids, loaded_count, value);
    bool pushed_ok = true;
    for (uint32_t k = 0u; k < plan_key_count; ++k) {
        active_effect_key_t *pk = &plan_keys[k];
        if (!div_story_runtime_push_pending_effect(rt, pk->map_id, pk->kind, pk->wid, value)) {
            fprintf(stderr, "story effect: failed to enqueue kind=%u map=%u wid=%llu\n",
                    (unsigned)kind, (unsigned)pk->map_id, (unsigned long long)pk->wid);
            pushed_ok = false;
        }
        pk->pending_uses = 0u;
    }
    if (plan_key_count > 0u) rt->active_effect_plans = active_plan.next;
    free(plan_keys); free(buf);
    return pushed_ok;

}

uint32_t div_story_runtime_execute_init_goals(div_story_runtime_t *rt, const div_story_callbacks_t *cbs, void *user)
{
    if (!rt || !rt->has_story_db) return 0u;
    bool paired_effects = (cbs && cbs->on_collect_effect_targets && cbs->on_apply_loaded_effect);
    uint32_t dispatched = 0u;
    /* Register parsed goals into Ada Osiris VM (up to arena capacity). */
    for (uint32_t g = 0; g < rt->story_db.goal_count && g < DIV_OSIRIS_MAX_GOALS; ++g) {
        const div_osiris_goal_record_t *gr = &rt->story_db.goals[g];
        uint32_t parent_id = gr->parent_count ? gr->parent_ids[0] : 0u;
        uint32_t gid = 1000u + gr->id;
        (void)div_ada_osiris_register_goal(gid, parent_id ? 1000u + parent_id : 0u);
        if (gr->completed) (void)div_ada_osiris_assert_fact(3000u + gr->id, gid, 1u);
    }
    for (uint32_t i = 0; i < rt->story_db.call_count; ++i) {
        const div_osiris_call_t *c = &rt->story_db.calls[i];
        if (c->is_marker || c->is_exit) continue;
        if (strcmp(c->name, "SetHitpoints") == 0 && c->argc >= 2u && c->args[0].str_val[0]) {
            if (paired_effects) {
                if (!story_dispatch_effect(rt, cbs, user, DIV_STORY_EFFECT_SET_HP, c->args[0].str_val, c->args[1].int_val)) continue;
            } else if (cbs && cbs->on_set_hp) {
                cbs->on_set_hp(user, c->args[0].str_val, c->args[1].int_val);
            }
            ++dispatched;
        } else if (strcmp(c->name, "Resurrect") == 0 && c->argc >= 1u && c->args[0].str_val[0]) {
            if (paired_effects) {
                if (!story_dispatch_effect(rt, cbs, user, DIV_STORY_EFFECT_RESURRECT, c->args[0].str_val, 0)) continue;
            } else if (cbs && cbs->on_resurrect) {
                cbs->on_resurrect(user, c->args[0].str_val);
            }
            ++dispatched;
        } else if (strcmp(c->name, "SetQuestStatus") == 0 && c->argc >= 2u && c->args[0].str_val[0]) {
            if (cbs && cbs->on_quest_update) cbs->on_quest_update(user, c->args[0].str_val, c->args[1].int_val);
            ++dispatched;
        } else if ((strcmp(c->name, "DefaultDialog") == 0 || strcmp(c->name, "DefaultNpcDialog") == 0) &&
                   c->argc >= 2u && c->args[0].str_val[0] && story_loaded_dialog_exists(rt, c->args[1].str_val)) {
            if (!div_osiris_rt_set_default_dialog(&rt->osiris_rt, c->args[0].str_val, c->args[1].str_val))
                fprintf(stderr, "osiris rt: failed to set default dialog for %s\n", c->args[0].str_val);
            else {
                if (cbs && cbs->on_set_default_dialog) cbs->on_set_default_dialog(user, c->args[0].str_val, c->args[1].str_val);
                ++dispatched;
            }
        } else if ((strcmp(c->name, "StartDialog") == 0 || strcmp(c->name, "SetAndStartDialog") == 0 ||
                    strcmp(c->name, "StartDialogForNpc") == 0) && c->argc >= 2u && c->args[0].str_val[0] &&
                   story_loaded_dialog_exists(rt, c->args[1].str_val)) {
            if (!apply_resolved_start_dialog(rt, cbs, user, c->args[0].str_val, c->args[1].str_val,
                                             strcmp(c->name, "SetAndStartDialog") == 0)) continue;
            ++dispatched;
        } else if (strcmp(c->name, "SetAlignmentRelation") == 0 && c->argc >= 3u && c->args[2].int_val < 0) {
            if (paired_effects) {
                if (!story_dispatch_effect(rt, cbs, user, DIV_STORY_EFFECT_SET_ENEMY, c->args[0].str_val, 0)) continue;
            } else if (cbs && cbs->on_set_enemy) {
                cbs->on_set_enemy(user, c->args[0].str_val, c->args[1].str_val);
            }
            ++dispatched;
        } else if (strcmp(c->name, "Trader") == 0 || strcmp(c->name, "IsTrader") == 0) {
            const div_osiris_trade_bind_t *tr = div_story_runtime_find_trader(rt, c->args[0].str_val);
            if (tr && paired_effects) {
                if (!story_dispatch_effect(rt, cbs, user, DIV_STORY_EFFECT_SET_TRADER, tr->npc_name, 0)) continue;
            } else if (tr && cbs && cbs->on_set_trader) {
                cbs->on_set_trader(user, tr->npc_name, tr->table_name, tr->buy_pct, tr->sell_pct, tr->gold);
            }
            ++dispatched;
        }
    }
    step(rt);
    rt->init_calls_dispatched += dispatched;
    return dispatched;
}

static bool is_player_actor(const char *s)
{
    return ci_eq(s, "PLAYER") || ci_eq(s, "HERO") || ci_eq(s, "CHARACTER_Player") ||
           ci_eq(s, "CHARACTER_Hero") || ci_eq(s, "NPC_Hero");
}

static bool ci_prefix(const char *s, const char *p)
{
    while (*p) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*p)) return false;
        ++s; ++p;
    }
    return true;
}

static bool is_actor_identifier(const char *s)
{
    return is_player_actor(s) || ci_prefix(s, "NPC_") || ci_prefix(s, "CHARACTER_");
}

static bool action_is_start_dialog(const div_story_runtime_t *rt, const div_osi_rt_action_t *act)
{
    if (!act || !act->action_name[0] || !act->arg0[0] || !act->arg1[0]) return false;
    const char *nm = act->action_name;
    return (ci_eq(nm, "StartDialog") || ci_eq(nm, "SetAndStartDialog") ||
            ci_eq(nm, "StartDialogForNpc")) && story_loaded_dialog_exists(rt, act->arg1);
}

typedef struct {
    uint8_t kind;
    uint32_t step_idx, loaded_off, loaded_count, unloaded_off, unloaded_count;
} planned_effect_step_t;
typedef struct { uint32_t key_idx; } planned_unloaded_t;
typedef struct {
    const planned_effect_step_t *steps;
    uint32_t step_count, cursor;
    const uint32_t *loaded_ids;
    const planned_unloaded_t *unloaded;
    active_effect_key_t *keys;
    uint32_t key_count;
    bool failed;
} planned_effect_exec_t;

static void apply_planned_effect_step(div_story_runtime_t *rt, const div_story_callbacks_t *cbs,
                                      void *user, uint32_t step_idx, planned_effect_exec_t *plan)
{
    if (!plan || plan->cursor >= plan->step_count || plan->steps[plan->cursor].step_idx != step_idx) return;
    const planned_effect_step_t *st = &plan->steps[plan->cursor++];
    if (st->loaded_count > 0u)
        cbs->on_apply_loaded_effect(user, st->kind, &plan->loaded_ids[st->loaded_off], st->loaded_count, 0);
    for (uint32_t k = 0u; k < st->unloaded_count; ++k) {
        active_effect_key_t *ak = &plan->keys[plan->unloaded[st->unloaded_off + k].key_idx];
        if (!div_story_runtime_push_pending_effect(rt, ak->map_id, ak->kind, ak->wid, 0)) {
            fprintf(stderr, "osiris rete: failed to enqueue planned effect kind=%u map=%u wid=%llu\n",
                    (unsigned)ak->kind, (unsigned)ak->map_id, (unsigned long long)ak->wid);
            plan->failed = true;
        }
        if (ak->pending_uses > 0u) --ak->pending_uses;
    }
}

static bool dispatch_rete_action_impl(div_story_runtime_t *rt, const div_osi_rt_action_t *act,
                                      const div_story_callbacks_t *cbs, void *user, uint32_t step_idx, planned_effect_exec_t *plan)
{
    if (!act || !act->action_name[0]) return true;
    const char *nm = act->action_name;
    if (ci_eq(nm, "Open")) {
        if (act->arg0[0] && cbs) {
            if (plan) {
                apply_planned_effect_step(rt, cbs, user, step_idx, plan);
                if (plan->failed) return false;
            } else if (cbs->on_collect_effect_targets && cbs->on_apply_loaded_effect) {
                if (!story_dispatch_effect(rt, cbs, user, DIV_STORY_EFFECT_OPEN_DOOR, act->arg0, 0)) return false;
            } else if (cbs->on_open_door) cbs->on_open_door(user, act->arg0);
        }
    } else if (ci_eq(nm, "GlobalFlagSet") || ci_eq(nm, "SetFlag") ||
               ci_eq(nm, "SetDialogEvent") || ci_eq(nm, "SetAndRememberDialogEvent")) {
        bool dialog_event = ci_eq(nm, "SetDialogEvent") || ci_eq(nm, "SetAndRememberDialogEvent");
        if (act->arg0[0]) {
            const char *flag = dialog_event && act->arg1[0] ? act->arg1 : act->arg0;
            int32_t val = act->has_iarg ? act->iarg : 1;
            if (rt && !div_osiris_rt_set_flag(&rt->osiris_rt, flag, val)) {
                fprintf(stderr, "osiris rt: failed to set flag %s\n", flag);
                return false;
            }
            if (cbs && cbs->on_set_flag) cbs->on_set_flag(user, flag, val);
            if (dialog_event && act->arg1[0] && rt && rt->has_story_db && cbs && cbs->on_quest_update) {
                for (uint32_t i = 0; i < rt->story_db.quest_event_count; ++i) {
                    const div_osiris_quest_event_bind_t *q = &rt->story_db.quest_events[i];
                    if (ci_eq(q->dialog_name, act->arg0) && ci_eq(q->event_name, act->arg1))
                        cbs->on_quest_update(user, q->quest_name, q->status);
                }
            }
        }
    } else if (ci_eq(nm, "TeleportToLocation") || ci_eq(nm, "SetLocation") || ci_eq(nm, "Teleport")) {
        const char *loc = NULL;
        if (ci_eq(nm, "TeleportToLocation") || ci_eq(nm, "SetLocation")) {
            if (act->arg0[0] && act->arg1[0] && is_player_actor(act->arg0)) loc = act->arg1;
        } else if (act->arg1[0]) {
            if (is_player_actor(act->arg0)) loc = act->arg1;
        } else if (act->arg0[0] && !is_actor_identifier(act->arg0)) loc = act->arg0;
        if (loc && cbs && cbs->on_teleport) cbs->on_teleport(user, loc);
    } else if (ci_eq(nm, "SetQuestStatus") || ci_eq(nm, "SetQuestAccepted") || ci_eq(nm, "SetQuestCompleted")) {
        if (act->arg0[0] && cbs && cbs->on_quest_update) {
            int32_t st = ci_eq(nm, "SetQuestCompleted") ? 2 :
                         (ci_eq(nm, "SetQuestAccepted") ? 1 : (act->has_iarg ? act->iarg : 1));
            cbs->on_quest_update(user, act->arg0, st);
        }
    } else if (ci_eq(nm, "StartDialog") || ci_eq(nm, "SetAndStartDialog") || ci_eq(nm, "StartDialogForNpc") ||
               ci_eq(nm, "DefaultDialog") || ci_eq(nm, "DefaultNpcDialog")) {
        if (act->arg0[0] && act->arg1[0] && story_loaded_dialog_exists(rt, act->arg1)) {
            bool is_default = ci_eq(nm, "DefaultDialog") || ci_eq(nm, "DefaultNpcDialog");
            bool set_default = is_default || ci_eq(nm, "SetAndStartDialog");
            if (!is_default && rt) {
                if (!apply_resolved_start_dialog(rt, cbs, user, act->arg0, act->arg1, set_default)) return false;
            } else {
                if (rt && set_default && !div_osiris_rt_set_default_dialog(&rt->osiris_rt, act->arg0, act->arg1)) {
                    fprintf(stderr, "osiris rt: failed to set default dialog for %s\n", act->arg0);
                    return false;
                }
                if (is_default) {
                    if (cbs && cbs->on_set_default_dialog) cbs->on_set_default_dialog(user, act->arg0, act->arg1);
                } else if (cbs && cbs->on_start_dialog) cbs->on_start_dialog(user, act->arg0, act->arg1);
            }
        }
    } else if (ci_eq(nm, "Resurrect")) {
        if (act->arg0[0] && cbs) {
            if (plan) {
                apply_planned_effect_step(rt, cbs, user, step_idx, plan);
                if (plan->failed) return false;
            } else if (cbs->on_collect_effect_targets && cbs->on_apply_loaded_effect) {
                if (!story_dispatch_effect(rt, cbs, user, DIV_STORY_EFFECT_RESURRECT, act->arg0, 0)) return false;
            } else if (cbs->on_resurrect) cbs->on_resurrect(user, act->arg0);
        }
    } else if (ci_eq(nm, "StartTimer")) {
        float seconds = act->has_iarg && act->iarg > 0 ? (float)act->iarg * 0.001f : 1.0f;
        (void)div_story_runtime_start_timer(rt, act->arg0, seconds);
    } else if (cbs) {
        int32_t amount = act->has_iarg ? act->iarg : 0;
        if (ci_eq(nm, "GiveItem") || ci_eq(nm, "ItemToInventory") || ci_eq(nm, "CreateItemInInventory")) {
            if (cbs->on_give_item && act->arg0[0] && act->arg1[0])
                cbs->on_give_item(user, act->arg0, act->arg1, act->has_iarg ? amount : 1);
        } else if (ci_eq(nm, "TakeItem") || ci_eq(nm, "RemoveItem")) {
            if (cbs->on_take_item && act->arg0[0] && act->arg1[0])
                cbs->on_take_item(user, act->arg0, act->arg1, act->has_iarg ? amount : 1);
        } else if (ci_eq(nm, "AddExperience") || ci_eq(nm, "GiveExperience")) {
            if (cbs->on_add_xp) cbs->on_add_xp(user, amount);
        } else if (ci_eq(nm, "AddGold") || ci_eq(nm, "RemoveGold")) {
            if (!act->has_iarg) amount = 10;
            if (ci_eq(nm, "RemoveGold") && amount > 0) amount = -amount;
            if (cbs->on_add_gold) cbs->on_add_gold(user, amount);
        } else if (ci_eq(nm, "Lock") || ci_eq(nm, "Unlock")) {
            if (cbs->on_lock_door && act->arg0[0]) cbs->on_lock_door(user, act->arg0, ci_eq(nm, "Lock"));
        } else if (ci_eq(nm, "Close")) {
            if (cbs->on_close_door && act->arg0[0]) cbs->on_close_door(user, act->arg0);
        } else if (ci_eq(nm, "Kill") || ci_eq(nm, "CharacterDie")) {
            if (cbs->on_kill_actor && act->arg0[0]) cbs->on_kill_actor(user, act->arg0);
        } else if (ci_eq(nm, "CharacterMoveTo") || ci_eq(nm, "MoveTo") || ci_eq(nm, "WalkTo")) {
            if (cbs->on_move_actor && act->arg0[0] && act->arg1[0]) cbs->on_move_actor(user, act->arg0, act->arg1);
        } else if (ci_eq(nm, "DestroyObject") || ci_eq(nm, "RemoveObject")) {
            if (cbs->on_destroy_object && act->arg0[0]) cbs->on_destroy_object(user, act->arg0);
        } else if (ci_eq(nm, "PlaySound")) {
            if (cbs->on_play_sound && act->arg0[0]) cbs->on_play_sound(user, act->arg0);
        } else if (ci_eq(nm, "PlayMovie")) {
            if (cbs->on_play_movie && act->arg0[0]) cbs->on_play_movie(user, act->arg0);
        } else if (ci_eq(nm, "AddToParty") || ci_eq(nm, "RemoveFromParty")) {
            if (cbs->on_party_change && act->arg0[0]) cbs->on_party_change(user, act->arg0, ci_eq(nm, "AddToParty"));
        } else if (ci_eq(nm, "SetReputation") || ci_eq(nm, "AddReputation")) {
            if (cbs->on_set_reputation) cbs->on_set_reputation(user, amount, ci_eq(nm, "AddReputation"));
        } else if (ci_eq(nm, "OpenTrade") || ci_eq(nm, "StartTrade")) {
            if (cbs->on_open_trade && act->arg0[0]) cbs->on_open_trade(user, act->arg0);
        } else if (ci_eq(nm, "ChangeMap") || ci_eq(nm, "LoadMap")) {
            if (cbs->on_change_map && act->has_iarg && amount >= 0) cbs->on_change_map(user, (uint32_t)amount);
        } else if (ci_eq(nm, "SetHitpoints")) {
            if (cbs->on_set_hp && act->arg0[0] && act->has_iarg) cbs->on_set_hp(user, act->arg0, amount);
        } else if (ci_eq(nm, "SetAlignmentRelation") || ci_eq(nm, "SetEnemy")) {
            if (cbs->on_set_enemy && act->arg0[0]) cbs->on_set_enemy(user, act->arg0, act->arg1);
        }
    }
    if (cbs && cbs->on_rete_action) cbs->on_rete_action(user, nm);
    return true;
}

void div_story_runtime_dispatch_rete_action(div_story_runtime_t *rt, const div_osi_rt_action_t *act,
                                            const div_story_callbacks_t *cbs, void *user)
{
    (void)dispatch_rete_action_impl(rt, act, cbs, user, 0u, NULL);
}

typedef struct {
    div_osi_rt_action_t *items;
    uint32_t count;
    uint32_t cap;
    bool oom;
} rete_action_vec_t;

static void collect_rete_action_cb(void *user, const div_osi_rt_action_t *act)
{
    rete_action_vec_t *v = user;
    if (!v || v->oom || !act) return;
    if (v->count == v->cap) {
        uint32_t ncap = v->cap ? (v->cap <= UINT32_MAX / 2u ? v->cap * 2u : 0u) : 16u;
        div_osi_rt_action_t *grown = NULL;
        if (ncap && (uint64_t)ncap * sizeof(*grown) <= SIZE_MAX)
            grown = realloc(v->items, (size_t)ncap * sizeof(*grown));
        if (!grown) { v->oom = true; return; }
        v->items = grown;
        v->cap = ncap;
    }
    v->items[v->count++] = *act;
}

uint32_t div_story_runtime_fire_event(div_story_runtime_t *rt, div_osiris_engine_event_t ev,
                                      const char *subject, int32_t arg0, int32_t arg1,
                                      const div_story_callbacks_t *cbs, void *user)
{
    if (!rt || ev == DIV_OSI_EV_NONE) return 0u;
    if (ev == DIV_OSI_EV_NEW_HOUR && (!subject || !subject[0])) subject = "ENGINE_GAME";
    static const char *const k_ev_names[] = {
        "", "NpcKilled", "DialogStarted", "DialogEnded", "ItemAdded",
        "RegionEntered", "GlobalFlagSet", "ObjectUsed", "Teleport", "NewHour", "StoryStarts",
        "RegionLeft", "TimerFinished"
    };
    const char *ev_name = ((uint32_t)ev < sizeof(k_ev_names) / sizeof(k_ev_names[0])) ? k_ev_names[(uint32_t)ev] : "";
    bool run_rete = (rt->has_story_db && ev_name[0] != '\0');
    uint8_t *ada_snap = NULL;
    div_osiris_runtime_t *prev_osiris = NULL;
    size_t ada_snap_len = 0u;
    if (run_rete) {
        ada_snap = malloc(1024u * 1024u);
        prev_osiris = malloc(sizeof(*prev_osiris));
        if (!ada_snap || !prev_osiris || div_ada_serialize_snapshot(ada_snap, 1024u * 1024u, &ada_snap_len) != DIV_OK) {
            free(prev_osiris);
            free(ada_snap);
            return DIV_OSI_RT_FIRE_OOM;
        }
        *prev_osiris = rt->osiris_rt;
    }
    if (rt->has_story_db && ev == DIV_OSI_EV_GLOBAL_FLAG_SET && subject && subject[0]) {
        if (!div_osiris_rt_set_flag(&rt->osiris_rt, subject, arg0)) {
            free(prev_osiris);
            free(ada_snap);
            fprintf(stderr, "osiris rete: failed to store flag %s\n", subject);
            return DIV_OSI_RT_FIRE_OOM;
        }
    }
    uint32_t fired = 0u;
    (void)div_ada_osiris_assert_fact(2000u + (uint32_t)ev, (uint32_t)arg0, (uint32_t)arg1);
    bool paired_effects = (cbs && cbs->on_collect_effect_targets && cbs->on_apply_loaded_effect);
    if (run_rete) {
        rete_action_vec_t vec = {0};
        uint32_t rete_fired = div_osiris_rt_fire_event_with_arity_cb_q(
            &rt->osiris_rt, &rt->story_db, ev_name, 0u, subject, arg0,
            collect_rete_action_cb, &vec, cbs ? cbs->on_builtin_query : NULL, user);
        bool ok = (rete_fired != DIV_OSI_RT_FIRE_OOM && !vec.oom);
        planned_effect_step_t *planned_steps = NULL;
        uint32_t planned_step_count = 0u, planned_step_cap = 0u;
        uint32_t *planned_loaded = NULL;
        uint32_t planned_loaded_count = 0u, planned_loaded_cap = 0u;
        planned_unloaded_t *planned_unloaded = NULL;
        uint32_t planned_unloaded_count = 0u, planned_unloaded_cap = 0u;
        div_story_effect_target_t *tmp_unloaded = NULL;
        uint32_t unique_need = 0u, start_action_count = 0u;
        active_effect_key_t *plan_keys = NULL;
        uint32_t plan_key_count = 0u, plan_key_cap = 0u;
        if (ok) {
            for (uint32_t i = 0u; i < vec.count; ++i) {
                const div_osi_rt_action_t *act = &vec.items[i];
                const char *nm = act->action_name;
                bool dialog_event = ci_eq(nm, "SetDialogEvent") || ci_eq(nm, "SetAndRememberDialogEvent");
                if (act->arg0[0] && (ci_eq(nm, "GlobalFlagSet") || ci_eq(nm, "SetFlag") || dialog_event)) {
                    const char *flag = dialog_event && act->arg1[0] ? act->arg1 : act->arg0;
                    if (!div_osiris_rt_reserve_flag(&rt->osiris_rt, flag)) { ok = false; break; }
                } else if (act->arg0[0] && act->arg1[0] && story_loaded_dialog_exists(rt, act->arg1) &&
                           (ci_eq(nm, "DefaultDialog") || ci_eq(nm, "DefaultNpcDialog") ||
                            ci_eq(nm, "SetAndStartDialog"))) {
                    if (!div_osiris_rt_reserve_default_dialog(&rt->osiris_rt, act->arg0)) { ok = false; break; }
                }
                if (cbs && cbs->on_start_dialog && cbs->on_resolve_dialog_target &&
                    action_is_start_dialog(rt, act)) {
                    ++start_action_count;
                }
            }
        }
        if (ok && paired_effects) {
            uint32_t unbacked = active_plans_unbacked_count(rt);
            if (rt->pending_effect_count > DIV_STORY_MAX_PENDING_EFFECTS ||
                unbacked > DIV_STORY_MAX_PENDING_EFFECTS - rt->pending_effect_count) ok = false;
            uint32_t used_base = ok ? rt->pending_effect_count + unbacked : 0u;
            for (uint32_t i = 0u; i <= vec.count && ok; ++i) {
                const char *target = NULL;
                uint8_t kind = 0u;
                if (i < vec.count) {
                    const div_osi_rt_action_t *act = &vec.items[i];
                    if (act->arg0[0] && ci_eq(act->action_name, "Open")) {
                        kind = DIV_STORY_EFFECT_OPEN_DOOR; target = act->arg0;
                    } else if (act->arg0[0] && ci_eq(act->action_name, "Resurrect")) {
                        kind = DIV_STORY_EFFECT_RESURRECT; target = act->arg0;
                    }
                } else if (ev == DIV_OSI_EV_OBJECT_USED && subject && subject[0] && !cbs->on_open_loaded_door) {
                    kind = DIV_STORY_EFFECT_OPEN_DOOR; target = subject;
                }
                if (!target) continue;
                if (!tmp_unloaded) tmp_unloaded = malloc((size_t)DIV_STORY_MAX_PENDING_EFFECTS * sizeof *tmp_unloaded);
                if (!tmp_unloaded) { ok = false; break; }
                uint32_t tmp_loaded[DIV_STORY_MAX_LOADED_EFFECT_TARGETS], loaded_n = 0u;
                uint32_t total = cbs->on_collect_effect_targets(user, kind, target, tmp_loaded,
                    DIV_STORY_MAX_LOADED_EFFECT_TARGETS, &loaded_n, tmp_unloaded, DIV_STORY_MAX_PENDING_EFFECTS);
                if (loaded_n > DIV_STORY_MAX_LOADED_EFFECT_TARGETS || total > DIV_STORY_MAX_PENDING_EFFECTS) { ok = false; break; }
                planned_effect_step_t st = {kind, i, planned_loaded_count, loaded_n, planned_unloaded_count, 0u};
                void *storage_planned_loaded = planned_loaded;
                if (loaded_n > UINT32_MAX - planned_loaded_count ||
                    !grow_array(&storage_planned_loaded, &planned_loaded_cap, planned_loaded_count + loaded_n, sizeof *planned_loaded)) { ok = false; break; }
                planned_loaded = storage_planned_loaded;
                if (loaded_n > 0u) memcpy(planned_loaded + st.loaded_off, tmp_loaded, (size_t)loaded_n * sizeof *tmp_loaded);
                planned_loaded_count += loaded_n;
                for (uint32_t k = 0u; k < total; ++k) {
                    div_story_effect_target_t *t = &tmp_unloaded[k];
                    if (!effect_target_valid(rt, t)) continue;
                    bool duplicate = false;
                    for (uint32_t j = st.unloaded_off; j < planned_unloaded_count; ++j) {
                        const active_effect_key_t *pk = &plan_keys[planned_unloaded[j].key_idx];
                        if (pk->map_id == t->map_id && pk->wid == t->world_instance_id) { duplicate = true; break; }
                    }
                    if (duplicate) continue;
                    uint32_t idx = 0u;
                    while (idx < plan_key_count && !(plan_keys[idx].kind == kind &&
                           plan_keys[idx].map_id == t->map_id && plan_keys[idx].wid == t->world_instance_id)) ++idx;
                    if (idx < plan_key_count) {
                        if (plan_keys[idx].pending_uses == UINT32_MAX) { ok = false; break; }
                        ++plan_keys[idx].pending_uses;
                    } else {
                        bool backed = pending_effect_exists(rt, t->map_id, kind, t->world_instance_id) ||
                            active_plans_contain_key(rt, t->map_id, kind, t->world_instance_id);
                        if (!backed) {
                            if (unique_need >= DIV_STORY_MAX_PENDING_EFFECTS - used_base) { ok = false; break; }
                            ++unique_need;
                        }
                        void *storage_plan_keys = plan_keys;
                        if (plan_key_count == UINT32_MAX ||
                            !grow_array(&storage_plan_keys, &plan_key_cap, plan_key_count + 1u, sizeof *plan_keys)) { ok = false; break; }
                        plan_keys = storage_plan_keys;
                        idx = plan_key_count++;
                        plan_keys[idx] = (active_effect_key_t){kind, t->map_id, t->world_instance_id, 1u};
                    }
                    void *storage_planned_unloaded = planned_unloaded;
                    if (planned_unloaded_count == UINT32_MAX ||
                        !grow_array(&storage_planned_unloaded, &planned_unloaded_cap, planned_unloaded_count + 1u, sizeof *planned_unloaded)) { ok = false; break; }
                    planned_unloaded = storage_planned_unloaded;
                    planned_unloaded[planned_unloaded_count++] = (planned_unloaded_t){idx};
                    ++st.unloaded_count;

                }
                if (!ok) break;
                void *storage_planned_steps = planned_steps;
                if (planned_step_count == UINT32_MAX ||
                    !grow_array(&storage_planned_steps, &planned_step_cap, planned_step_count + 1u, sizeof *planned_steps)) { ok = false; break; }
                planned_steps = storage_planned_steps;
                planned_steps[planned_step_count++] = st;
            }
        }
        free(tmp_unloaded);
        if (ok && start_action_count > 0u) {
            uint32_t room = rt->pending_dialog_count < DIV_STORY_MAX_PENDING_DIALOGS
                ? DIV_STORY_MAX_PENDING_DIALOGS - rt->pending_dialog_count : 0u;
            uint32_t grow = start_action_count < room ? start_action_count : room;
            if (grow > 0u && !div_story_runtime_reserve_pending_dialogs(rt, grow))
                ok = false;
        }
        if (ok && plan_key_count > 0u && !div_story_runtime_reserve_pending_effects(rt, unique_need)) ok = false;
        if (!ok) {
            free(plan_keys); free(planned_steps); free(planned_loaded); free(planned_unloaded);
            rt->osiris_rt = *prev_osiris;
            (void)div_ada_restore_snapshot(ada_snap, ada_snap_len);
            free(vec.items);
            free(prev_osiris);
            free(ada_snap);
            fprintf(stderr, "osiris rete: out of memory firing event %s\n", ev_name);
            return DIV_OSI_RT_FIRE_OOM;
        }
        free(prev_osiris); prev_osiris = NULL;
        free(ada_snap); ada_snap = NULL;
        active_effect_plan_t active_plan = {plan_keys, plan_key_count, rt->active_effect_plans};
        if (plan_key_count > 0u) rt->active_effect_plans = &active_plan;
        planned_effect_exec_t plan = {planned_steps, planned_step_count, 0u, planned_loaded, planned_unloaded, plan_keys, plan_key_count, false};
        for (uint32_t i = 0u; i < vec.count; ++i)
            (void)dispatch_rete_action_impl(rt, &vec.items[i], cbs, user, i, paired_effects ? &plan : NULL);
        fired += rete_fired;
        if (subject && subject[0]) {
            if (ev == DIV_OSI_EV_DIALOG_STARTED || ev == DIV_OSI_EV_DIALOG_ENDED) {
                for (uint32_t i = 0; i < rt->story_db.quest_event_count; ++i) {
                    const div_osiris_quest_event_bind_t *q = &rt->story_db.quest_events[i];
                    if (ci_eq(q->dialog_name, subject) || ci_eq(q->event_name, subject)) {
                        if (cbs && cbs->on_quest_update) cbs->on_quest_update(user, q->quest_name, q->status);
                        ++fired;
                    }
                }
            } else if (ev == DIV_OSI_EV_GLOBAL_FLAG_SET) {
                if (cbs && cbs->on_set_flag) cbs->on_set_flag(user, subject, arg0);
                ++fired;
            } else if (ev == DIV_OSI_EV_TELEPORT) {
                if (cbs && cbs->on_teleport) cbs->on_teleport(user, subject);
                ++fired;
            } else if (ev == DIV_OSI_EV_OBJECT_USED) {
                if (cbs && cbs->on_open_loaded_door) cbs->on_open_loaded_door(user, subject);
                else if (paired_effects) apply_planned_effect_step(rt, cbs, user, vec.count, &plan);
                else if (cbs && cbs->on_open_door) cbs->on_open_door(user, subject);
                ++fired;
            } else if (ev == DIV_OSI_EV_CHAR_DIED && cbs && (paired_effects || cbs->on_set_enemy)) {
                ++fired;
            }
        }
        if (plan_key_count > 0u) rt->active_effect_plans = active_plan.next;
        free(plan_keys); free(planned_steps); free(planned_loaded); free(planned_unloaded); free(vec.items);
        if (plan.failed) return DIV_OSI_RT_FIRE_OOM;
    }
    free(prev_osiris);
    free(ada_snap);
    step(rt);
    rt->events_dispatched += fired + 1u;
    return fired;
}

bool div_story_runtime_start_timer(div_story_runtime_t *rt, const char *name, float seconds)
{
    if (!rt || !name || !*name || !isfinite(seconds) || seconds <= 0.0f) return false;
    size_t len = strlen(name);
    if (len >= sizeof(rt->timers[0].name)) return false;
    div_story_timer_t *slot = NULL;
    for (uint32_t i = 0; i < DIV_STORY_MAX_TIMERS; ++i) {
        div_story_timer_t *timer = &rt->timers[i];
        if (timer->active && ci_eq(timer->name, name)) {
            slot = timer;
            break;
        }
        if (!timer->active && !slot) slot = timer;
    }
    if (!slot) return false;
    memmove(slot->name, name, len + 1u);
    slot->remaining = seconds;
    slot->active = true;
    return true;
}

uint32_t div_story_runtime_tick_timers(div_story_runtime_t *rt, float dt, const div_story_callbacks_t *cbs, void *user)
{
    if (!rt || !isfinite(dt) || dt <= 0.0f) return 0u;
    char expired[DIV_STORY_MAX_TIMERS][sizeof(rt->timers[0].name)];
    uint32_t count = 0u;
    /* Finish the tick before callbacks can start or restart timers. */
    for (uint32_t i = 0; i < DIV_STORY_MAX_TIMERS; ++i) {
        div_story_timer_t *timer = &rt->timers[i];
        if (!timer->active) continue;
        if (timer->remaining > dt) {
            timer->remaining -= (double)dt;
        } else {
            memcpy(expired[count++], timer->name, sizeof(timer->name));
            timer->remaining = 0.0f;
            timer->active = false;
        }
    }
    for (uint32_t i = 0; i < count; ++i)
        (void)div_story_runtime_fire_event(rt, DIV_OSI_EV_TIMER_FINISHED, expired[i], 0, 0, cbs, user);
    return count;
}

bool div_story_runtime_set_alias(div_story_runtime_t *rt, uint32_t map_id, uint32_t entity_id, uint64_t world_instance_id, uint32_t npc_index, const char *osiris_name)
{
    if (!rt || !osiris_name || !osiris_name[0]) return false;
    uint32_t key_eid = (world_instance_id == 0u) ? entity_id : 0u;
    size_t osiris_len = strlen(osiris_name);
    if (osiris_len >= sizeof rt->aliases[0].osiris_name) return false;
    for (uint32_t i = 0u; i < rt->alias_count; ++i) {
        div_story_alias_t *entry = &rt->aliases[i];
        if (pending_dialog_entity_eq(entry->map_id, entry->entity_id, entry->world_instance_id, entry->npc_index,
                                     map_id, key_eid, world_instance_id, npc_index)) {
            entry->entity_id = key_eid;
            memmove(entry->osiris_name, osiris_name, osiris_len + 1u);
            memset(entry->osiris_name + osiris_len, 0, sizeof(entry->osiris_name) - osiris_len);
            return true;
        }
    }
    if (rt->alias_count >= DIV_STORY_MAX_ALIASES) return false;
    char osiris_copy[sizeof rt->aliases[0].osiris_name];
    memcpy(osiris_copy, osiris_name, osiris_len + 1u);
    if (rt->alias_count >= rt->alias_cap) {
        if (rt->alias_cap > UINT32_MAX / 2u) return false;
        uint32_t next = rt->alias_cap ? rt->alias_cap * 2u : 16u;
        size_t bytes = 0u;
        if (!size_mul_ok((size_t)next, sizeof *rt->aliases, &bytes)) return false;
        div_story_alias_t *p = realloc(rt->aliases, bytes);
        if (!p) return false;
        rt->aliases = p;
        rt->alias_cap = next;
    }
    div_story_alias_t *entry = &rt->aliases[rt->alias_count++];
    entry->map_id = map_id;
    entry->entity_id = key_eid;
    entry->world_instance_id = world_instance_id;
    entry->npc_index = npc_index;
    memcpy(entry->osiris_name, osiris_copy, osiris_len + 1u);
    return true;
}

const char *div_story_runtime_find_alias(const div_story_runtime_t *rt, uint32_t map_id, uint32_t entity_id, uint64_t world_instance_id, uint32_t npc_index)
{
    if (!rt) return NULL;
    for (uint32_t i = 0u; i < rt->alias_count; ++i) {
        const div_story_alias_t *entry = &rt->aliases[i];
        if (pending_dialog_entity_eq(entry->map_id, entry->entity_id, entry->world_instance_id, entry->npc_index,
                                     map_id, entity_id, world_instance_id, npc_index)) return entry->osiris_name;
    }
    return NULL;
}

void div_story_runtime_clear_aliases(div_story_runtime_t *rt)
{
    if (rt) rt->alias_count = 0u;
}

bool div_story_runtime_reserve_pending_dialogs(div_story_runtime_t *rt, uint32_t additional_count)
{
    if (!rt || rt->pending_dialog_count > DIV_STORY_MAX_PENDING_DIALOGS) return false;
    uint32_t room = DIV_STORY_MAX_PENDING_DIALOGS - rt->pending_dialog_count;
    uint32_t add = additional_count < room ? additional_count : room;
    uint32_t needed = rt->pending_dialog_count + add;
    if (needed > rt->pending_dialog_cap) {
        uint32_t next = rt->pending_dialog_cap ? rt->pending_dialog_cap : 8u;
        while (next < needed)
            next = next <= DIV_STORY_MAX_PENDING_DIALOGS / 2u ? next * 2u : DIV_STORY_MAX_PENDING_DIALOGS;
        size_t bytes = 0u;
        if (!size_mul_ok((size_t)next, sizeof *rt->pending_dialogs, &bytes)) return false;
        div_story_pending_dialog_t *p = realloc(rt->pending_dialogs, bytes);
        if (!p) return false;
        rt->pending_dialogs = p;
        rt->pending_dialog_cap = next;
    }
    return true;
}

bool div_story_runtime_push_pending_dialog(div_story_runtime_t *rt, const div_story_pending_dialog_t *req)
{
    if (!rt || !req || !req->npc_name[0] ||
        !memchr(req->npc_name, '\0', sizeof(req->npc_name)) ||
        !memchr(req->dialog_name, '\0', sizeof(req->dialog_name))) return false;
    div_story_pending_dialog_t copy = *req;
    if (pending_is_unresolved(copy.world_instance_id, copy.npc_index)) {
        copy.map_id = 0u;
        copy.entity_id = 0u;
    }
    const char *canon = div_story_runtime_canonical_dialog_name(rt, rt->is_bd, copy.dialog_name);
    if (canon && canon != copy.dialog_name && strlen(canon) < sizeof(copy.dialog_name))
        memcpy(copy.dialog_name, canon, strlen(canon) + 1u);
    for (uint32_t i = 0u; i < rt->pending_dialog_count; ++i) {
        const div_story_pending_dialog_t *entry = &rt->pending_dialogs[i];
        bool copy_unres = pending_is_unresolved(copy.world_instance_id, copy.npc_index);
        bool entry_unres = pending_is_unresolved(entry->world_instance_id, entry->npc_index);
        const char *entry_canon = div_story_runtime_canonical_dialog_name(rt, rt->is_bd, entry->dialog_name);
        if (copy_unres != entry_unres) continue;
        if (copy_unres ? (ci_eq(entry->npc_name, copy.npc_name) && ci_eq(entry_canon, copy.dialog_name))
                       : (pending_dialog_entity_eq(copy.map_id, copy.entity_id, copy.world_instance_id, copy.npc_index,
                                                   entry->map_id, entry->entity_id, entry->world_instance_id, entry->npc_index) &&
                          ci_eq(entry_canon, copy.dialog_name))) return true;
    }
    if (rt->pending_dialog_count < DIV_STORY_MAX_PENDING_DIALOGS) {
        if (!div_story_runtime_reserve_pending_dialogs(rt, 1u)) return false;
    } else if (!rt->pending_dialogs || rt->pending_dialog_cap < DIV_STORY_MAX_PENDING_DIALOGS) return false;
    append_pending_dialog_bounded(rt, &copy);
    return true;
}

bool div_story_runtime_pop_pending_dialog(div_story_runtime_t *rt, div_story_pending_dialog_t *out)
{
    if (!rt || rt->pending_dialog_count == 0u) return false;
    if (out) *out = rt->pending_dialogs[0];
    --rt->pending_dialog_count;
    if (rt->pending_dialog_count > 0u)
        memmove(&rt->pending_dialogs[0], &rt->pending_dialogs[1],
                (size_t)rt->pending_dialog_count * sizeof(rt->pending_dialogs[0]));
    ++rt->pending_dialog_gen;
    return true;
}

void div_story_runtime_clear_pending_dialogs(div_story_runtime_t *rt)
{
    if (rt) { rt->pending_dialog_count = 0u; ++rt->pending_dialog_gen; }
}

void div_story_runtime_free(div_story_runtime_t *rt)
{
    if (rt) {
        if (rt->has_story_db) div_story000_db_free(&rt->story_db);
        div_text_cmp_free(&rt->text_table); div_dd1_dialog_ids_free(&rt->dd1_ids);
        div_dd1_dialog_txt_free(&rt->dd1_txt); div_dd1_dialogs_div_free(&rt->dd1_div);
        for (uint32_t i = 0; i < rt->all_bd_dialog_count; ++i)
            free_bd_dialog(&rt->all_bd_dialogs[i]);
        free(rt->all_quests); free(rt->all_bd_dialogs); free(rt->aliases); free(rt->pending_dialogs); free(rt->pending_effects);
        memset(rt, 0, sizeof(*rt));
    }
}

bool div_story_runtime_reserve_pending_effects(div_story_runtime_t *rt, uint32_t additional_count)
{
    if (!rt || rt->pending_effect_count > DIV_STORY_MAX_PENDING_EFFECTS) return false;
    uint32_t unbacked = active_plans_unbacked_count(rt);
    if (unbacked > DIV_STORY_MAX_PENDING_EFFECTS - rt->pending_effect_count) return false;
    uint32_t used = rt->pending_effect_count + unbacked;
    uint32_t room = DIV_STORY_MAX_PENDING_EFFECTS - used;
    if (additional_count > room) return false;
    uint32_t needed = used + additional_count;
    if (needed > rt->pending_effect_cap) {
        uint32_t next = rt->pending_effect_cap ? rt->pending_effect_cap : 8u;
        while (next < needed) next = next <= DIV_STORY_MAX_PENDING_EFFECTS / 2u ? next * 2u : DIV_STORY_MAX_PENDING_EFFECTS;
        size_t bytes = 0u;
        if (!size_mul_ok(next, sizeof *rt->pending_effects, &bytes)) return false;
        div_story_pending_effect_t *p = realloc(rt->pending_effects, bytes);
        if (!p) return false;
        rt->pending_effects = p; rt->pending_effect_cap = next;
    }
    return true;
}

void div_story_runtime_remove_pending_effect(div_story_runtime_t *rt, uint32_t map_id, uint8_t kind, uint64_t world_instance_id)
{
    if (!rt || !world_instance_id || map_id > DIV_STORY_EFFECT_ANY_MAP ||
        (map_id == DIV_STORY_EFFECT_ANY_MAP && rt->is_bd) ||
        kind < DIV_STORY_EFFECT_SET_HP || kind > DIV_STORY_EFFECT_RESURRECT) return;
    for (uint32_t i = 0u; i < rt->pending_effect_count; ++i) {
        if (rt->pending_effects[i].map_id == map_id && rt->pending_effects[i].kind == kind &&
            rt->pending_effects[i].world_instance_id == world_instance_id) {
            --rt->pending_effect_count;
            memmove(&rt->pending_effects[i], &rt->pending_effects[i + 1u],
                    (size_t)(rt->pending_effect_count - i) * sizeof *rt->pending_effects);
            return;
        }
    }
}

bool div_story_runtime_push_pending_effect(div_story_runtime_t *rt, uint32_t map_id, uint8_t kind, uint64_t world_instance_id, int32_t value)
{
    if (!rt || map_id > DIV_STORY_EFFECT_ANY_MAP ||
        (map_id == DIV_STORY_EFFECT_ANY_MAP && rt->is_bd) || !world_instance_id ||
        kind < DIV_STORY_EFFECT_SET_HP || kind > DIV_STORY_EFFECT_RESURRECT ||
        (kind == DIV_STORY_EFFECT_SET_HP && value <= 0)) return false;
    div_story_pending_effect_t effect = {kind, map_id, world_instance_id, kind == DIV_STORY_EFFECT_SET_HP ? value : 0};
    if (pending_effect_exists(rt, map_id, kind, world_instance_id)) div_story_runtime_remove_pending_effect(rt, map_id, kind, world_instance_id);
    else if (active_plans_contain_key(rt, map_id, kind, world_instance_id)) {
        if (rt->pending_effect_count >= DIV_STORY_MAX_PENDING_EFFECTS) return false;
        if (rt->pending_effect_count >= rt->pending_effect_cap &&
            (!div_story_runtime_reserve_pending_effects(rt, 0u) || rt->pending_effect_count >= rt->pending_effect_cap)) return false;
    } else if (rt->pending_effect_count >= DIV_STORY_MAX_PENDING_EFFECTS ||
               !div_story_runtime_reserve_pending_effects(rt, 1u)) return false;
    rt->pending_effects[rt->pending_effect_count++] = effect;
    return true;
}

void div_story_runtime_clear_pending_effects(div_story_runtime_t *rt)
{
    if (rt) rt->pending_effect_count = 0u;
}
