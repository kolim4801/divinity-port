/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "div_story_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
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
    free(d->hero_choices);
    free(d->hero_reply_stage);
    d->npc_lines = NULL;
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
                cur->kind = kind;
                char *id = line + 4;
                while (isspace((unsigned char)*id)) ++id;
                while (*id && !isspace((unsigned char)*id)) ++id;
                while (isspace((unsigned char)*id) || *id == '<') ++id;
                cur->has_id = sscanf(id, "%d ,%d ,%d ,%d", &cur->id.v[0], &cur->id.v[1], &cur->id.v[2], &cur->id.v[3]) == 4;
            }
        } else if (current_idx >= 0 && strncmp(line, "connected to", 12) == 0) {
            dialog_node_t *cur = &nodes[current_idx];
            char *id = line + 12;
            while (isspace((unsigned char)*id) || *id == '<') ++id;
            if (!cur->has_target) cur->has_target = sscanf(id, "%d ,%d ,%d ,%d", &cur->target.v[0], &cur->target.v[1], &cur->target.v[2], &cur->target.v[3]) == 4;
        } else if (current_idx >= 0 && strncmp(line, "id", 2) == 0 && isspace((unsigned char)line[2])) {
            dialog_node_t *cur = &nodes[current_idx];
            char *id = line + 2;
            while (isspace((unsigned char)*id) || *id == '<') ++id;
            cur->has_id = sscanf(id, "%d ,%d ,%d ,%d", &cur->id.v[0], &cur->id.v[1], &cur->id.v[2], &cur->id.v[3]) == 4;
        } else if (strncmp(line, "text", 4) == 0 && isspace((unsigned char)line[4])) {
            dialog_ref_t ref;
            if (sscanf(line, "text %d ,%d ,%d ,%d", &ref.v[0], &ref.v[1], &ref.v[2], &ref.v[3]) == 4) {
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
        npc_map = malloc(nc);
        if (!dlg.npc_lines || !npc_map) { status = DIV_ERR_INTERNAL; goto cleanup; }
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
                int col, a, b, c, d, offset = 0;
                if (sscanf(line, " %d ,%d ,%d ,%d ,%d , %n", &col, &a, &b, &c, &d, &offset) != 5 || !offset) continue;
                char *text = line + offset;
                if (*text++ != '"') continue;
                char *end = strrchr(text, '"');
                if (!end || end == text) continue;
                *end = '\0';
                for (uint32_t i = 0; i < nc; ++i)
                    if (npc[i].v[0] == a && npc[i].v[1] == b && npc[i].v[2] == c && npc[i].v[3] == d)
                        copy_text(dlg.npc_lines[i], sizeof dlg.npc_lines[i], text);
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
            if (i != dlg.npc_line_count)
                memcpy(dlg.npc_lines[dlg.npc_line_count], dlg.npc_lines[i], sizeof dlg.npc_lines[i]);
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
static void seed_dd1_quests_from_story(div_story_runtime_t *rt);

/* Caller must pass uninitialized/zeroed *rt; call div_story_runtime_free() before reusing. */
div_status_t div_story_runtime_init(div_story_runtime_t *rt, const char *data_dir, bool is_bd)
{
    if (!rt) return DIV_ERR_INVALID;
    memset(rt, 0, sizeof(*rt));
    rt->next_quest_id = 1u;
    div_ada_osiris_reset(); div_ada_quest_reset();
    for (uint32_t i = 1; i <= 4u; ++i) (void)div_ada_osiris_register_goal(i, 0);
    (void)div_ada_osiris_register_rule(1, 10, DIV_OSIRIS_ACT_ASSERT_FACT, 11, 0, 0);
    (void)div_ada_osiris_register_rule(2, 12, DIV_OSIRIS_ACT_COMPLETE_GOAL, 2, 0, 0);
    (void)div_ada_osiris_register_rule(3, 13, DIV_OSIRIS_ACT_COMPLETE_GOAL, 1, 0, 0);
    (void)div_ada_osiris_register_rule(4, 14, DIV_OSIRIS_ACT_COMPLETE_GOAL, 3, 0, 0);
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
                    for (uint32_t i = 0; i < db.func_count && i < 256u; ++i)
                        (void)div_ada_osiris_assert_fact(1000u + i, 0u, 0u);
                    seed_dd1_quests_from_story(rt);
                } else {
                    div_osiris_compiled_story_t cs = {0};
                    if (div_story000_parse_compiled(buf, len, &cs) == DIV_OK) {
                        rt->compiled_func_count = cs.func_count; rt->compiled_rete_count = cs.rete_node_count;
                        rt->osiris_string_count = cs.info.section_word1;
                        for (uint32_t i = 0; i < cs.stored_func_count && i < 256u; ++i)
                            (void)div_ada_osiris_assert_fact(1000u + i, cs.funcs[i].arity, cs.funcs[i].tail_count);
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
            buf = load(data_dir, "savegames/BD_ACT1_START/story.000", &len);
            if (buf) {
                div_osiris_story_db_t db = {0};
                if (div_story000_parse_full(buf, len, &db) == DIV_OK) {
                    rt->story_db = db;
                    rt->has_story_db = true;
                    rt->compiled_func_count = db.func_count;
                    rt->compiled_rete_count = db.rete_node_count;
                    for (uint32_t i = 0; i < db.func_count && i < 256u; ++i)
                        (void)div_ada_osiris_assert_fact(1000u + i, 0u, 0u);
                } else {
                    div_osiris_compiled_story_t cs = {0};
                    if (div_story000_parse_compiled(buf, len, &cs) == DIV_OK) {
                        rt->compiled_func_count = cs.func_count; rt->compiled_rete_count = cs.rete_node_count;
                        for (uint32_t i = 0; i < cs.stored_func_count && i < 256u; ++i)
                            (void)div_ada_osiris_assert_fact(1000u + i, cs.funcs[i].arity, cs.funcs[i].tail_count);
                        div_story000_compiled_free(&cs);
                    }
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
    for (uint32_t i = 0; i < rt->quest_count; ++i)
        if (rt->quests[i].state == DIV_QUEST_ACTIVE) (void)div_ada_quest_open(i + 1u);
    return DIV_OK;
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
void div_story_runtime_build_dialog_for_npc(div_story_runtime_t *rt, bool is_bd, const char *npc_name, uint32_t npc_index, uint32_t stage, div_story_dialog_t *d)
{
    if (!d) return;
    memset(d, 0, sizeof(*d)); d->choice_count = 3;
    if (!is_bd && rt && rt->has_dd1_dialogs && rt->dd1_div.dialog_count > 0) {
        uint32_t dialog_id = rt->dd1_div.dialogs[npc_index % rt->dd1_div.dialog_count].dialog_id;
        if (npc_name && npc_name[0]) {
            const div_osiris_npc_dialog_bind_t *bind = div_story_runtime_find_npc_dialog(rt, npc_name);
            if (bind && bind->dialog_name[0]) {
                for (uint32_t k = 0; k < rt->dd1_ids.dialog_count; ++k) {
                    if (rt->dd1_ids.dialogs[k].name[0] && ci_eq(rt->dd1_ids.dialogs[k].name, bind->dialog_name)) {
                        dialog_id = rt->dd1_ids.dialogs[k].id;
                        break;
                    }
                }
            }
        }
        uint32_t node_gidx = stage == 0u ? UINT32_MAX : stage - 1u;
        if (div_story_runtime_build_dd1_tree(rt, dialog_id, node_gidx, d)) {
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
        copy_text(d->speaker, sizeof(d->speaker), rt && rt->npc_dlg_count ? rt->npc_dlg_names[0] : "Bound Spirit");
        body = stage ? "We must escape this cell and discover the truth of the Soul-Forge." : "You are bound here, as I am. Escape the prison cell, and seek the Soul-Forge beyond.";
        choice(d, 0, "Help me escape this cell", 14, 1, DIV_DLG_EFF_COMPLETE_QUEST);
        choice(d, 1, "Bind the Death Knight ally", 14, 3, DIV_DLG_EFF_UNLOCK_DK);
        choice(d, 2, "Restore my strength", 10, 0, DIV_DLG_EFF_HEAL);
        const div_story_bd_dialog_t *dlg = NULL;
        if (rt && npc_name && npc_name[0] && rt->all_bd_dialog_count > 0u) {
            const div_osiris_npc_dialog_bind_t *bind = div_story_runtime_find_npc_dialog(rt, npc_name);
            const char *target = (bind && bind->dialog_name[0]) ? bind->dialog_name : npc_name;
            for (uint32_t i = 0; i < rt->all_bd_dialog_count; ++i) {
                if (ci_eq(rt->all_bd_dialogs[i].filename, target) || ci_eq(rt->all_bd_dialogs[i].speaker, target)) {
                    dlg = &rt->all_bd_dialogs[i];
                    break;
                }
            }
        }
        if (!dlg && rt && rt->bd_dialog_count) {
            uint32_t selected = npc_index % rt->bd_dialog_count;
            if (npc_index == 0u)
                for (uint32_t i = 0; i < rt->bd_dialog_count; ++i)
                    if (rt->bd_dialogs[i].hero_choice_count) { selected = i; break; }
            dlg = &rt->bd_dialogs[selected];
        }
        if (dlg && (dlg->npc_line_count || dlg->hero_choice_count)) {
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
            choice(d, d->choice_count++, "Bind the Death Knight ally", 14, 0, DIV_DLG_EFF_UNLOCK_DK);
            choice(d, d->choice_count++, "Farewell", 0, 0, DIV_DLG_EFF_CLOSE);
            copy_text(d->body, sizeof d->body, dlg->npc_line_count ? dlg->npc_lines[stage % dlg->npc_line_count] : body);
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
    return NULL;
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

uint32_t div_story_runtime_execute_init_goals(div_story_runtime_t *rt, const div_story_callbacks_t *cbs, void *user)
{
    if (!rt || !rt->has_story_db) return 0u;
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
            if (cbs && cbs->on_set_hp) cbs->on_set_hp(user, c->args[0].str_val, c->args[1].int_val);
            ++dispatched;
        } else if (strcmp(c->name, "Resurrect") == 0 && c->argc >= 1u && c->args[0].str_val[0]) {
            if (cbs && cbs->on_resurrect) cbs->on_resurrect(user, c->args[0].str_val);
            ++dispatched;
        } else if (strcmp(c->name, "SetQuestStatus") == 0 && c->argc >= 2u && c->args[0].str_val[0]) {
            if (cbs && cbs->on_quest_update) cbs->on_quest_update(user, c->args[0].str_val, c->args[1].int_val);
            ++dispatched;
        } else if ((strcmp(c->name, "DefaultDialog") == 0 || strcmp(c->name, "DefaultNpcDialog") == 0) &&
                   c->argc >= 2u && c->args[0].str_val[0]) {
            if (cbs && cbs->on_start_dialog) cbs->on_start_dialog(user, c->args[0].str_val, c->args[1].str_val);
            ++dispatched;
        } else if (strcmp(c->name, "StartDialog") == 0 && c->argc >= 2u && c->args[0].str_val[0]) {
            if (cbs && cbs->on_start_dialog) cbs->on_start_dialog(user, c->args[0].str_val, c->args[1].str_val);
            ++dispatched;
        } else if (strcmp(c->name, "SetAlignmentRelation") == 0 && c->argc >= 3u && c->args[2].int_val < 0) {
            if (cbs && cbs->on_set_enemy) cbs->on_set_enemy(user, c->args[0].str_val, c->args[1].str_val);
            ++dispatched;
        } else if (strcmp(c->name, "Trader") == 0 || strcmp(c->name, "IsTrader") == 0) {
            const div_osiris_trade_bind_t *tr = div_story_runtime_find_trader(rt, c->args[0].str_val);
            if (tr && cbs && cbs->on_set_trader)
                cbs->on_set_trader(user, tr->npc_name, tr->table_name, tr->buy_pct, tr->sell_pct, tr->gold);
            ++dispatched;
        }
    }
    step(rt);
    rt->init_calls_dispatched += dispatched;
    return dispatched;
}

static void dispatch_rete_action(const div_osi_rt_action_t *act,
                                 const div_story_callbacks_t *cbs, void *user)
{
    if (cbs && cbs->on_rete_action && act && act->action_name[0])
        cbs->on_rete_action(user, act->action_name);
}

typedef struct {
    const div_story_callbacks_t *cbs;
    void *user;
} rete_dispatch_t;

static void dispatch_rete_action_cb(void *user, const div_osi_rt_action_t *act)
{
    rete_dispatch_t *dispatch = user;
    dispatch_rete_action(act, dispatch->cbs, dispatch->user);
}

uint32_t div_story_runtime_fire_event(div_story_runtime_t *rt, div_osiris_engine_event_t ev,
                                      const char *subject, int32_t arg0, int32_t arg1,
                                      const div_story_callbacks_t *cbs, void *user)
{
    if (!rt || ev == DIV_OSI_EV_NONE) return 0u;
    uint32_t fired = 0u;
    (void)div_ada_osiris_assert_fact(2000u + (uint32_t)ev, (uint32_t)arg0, (uint32_t)arg1);
    static const char *const k_ev_names[] = {
        "", "NpcKilled", "DialogStarted", "DialogEnded", "ItemAdded",
        "RegionEntered", "GlobalFlagSet", "ObjectUsed", "Teleport", "NewHour"
    };
    const char *ev_name = ((uint32_t)ev < sizeof(k_ev_names) / sizeof(k_ev_names[0])) ? k_ev_names[(uint32_t)ev] : "";
    if (rt->has_story_db && ev_name[0]) {
        if (ev == DIV_OSI_EV_GLOBAL_FLAG_SET && subject && subject[0])
            div_osiris_rt_set_flag(&rt->osiris_rt, subject, arg0);
        rete_dispatch_t dispatch = { cbs, user };
        uint32_t rete_fired = div_osiris_rt_fire_event_cb(&rt->osiris_rt, &rt->story_db, ev_name, subject, arg0,
                                                         dispatch_rete_action_cb, &dispatch);
        if (rete_fired == DIV_OSI_RT_FIRE_OOM)
            fprintf(stderr, "osiris rete: out of memory firing event %s\n", ev_name);
        else
            fired += rete_fired;
    }
    if (rt->has_story_db && subject && subject[0]) {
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
            if (cbs && cbs->on_open_door) cbs->on_open_door(user, subject);
            ++fired;
        } else if (ev == DIV_OSI_EV_CHAR_DIED && cbs && cbs->on_set_enemy) {
            ++fired;
        }
    }
    step(rt);
    rt->events_dispatched += fired + 1u;
    return fired;
}

void div_story_runtime_free(div_story_runtime_t *rt)
{
    if (rt) {
        if (rt->has_story_db) div_story000_db_free(&rt->story_db);
        div_text_cmp_free(&rt->text_table); div_dd1_dialog_ids_free(&rt->dd1_ids);
        div_dd1_dialog_txt_free(&rt->dd1_txt); div_dd1_dialogs_div_free(&rt->dd1_div);
        for (uint32_t i = 0; i < rt->all_bd_dialog_count; ++i)
            free_bd_dialog(&rt->all_bd_dialogs[i]);
        free(rt->all_quests); free(rt->all_bd_dialogs); memset(rt, 0, sizeof(*rt));
    }
}
