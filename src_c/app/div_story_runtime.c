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

static void scan_bd_dialog(div_story_runtime_t *rt, const char *path, const char *name)
{
    char file[PATH_CAP];
    int n = snprintf(file, sizeof file, "%s/%s", path, name);
    if (n < 0 || (size_t)n >= sizeof file) return;
    size_t len;
    uint8_t *buf = read_file(file, &len);
    if (!buf) return;
    div_story_bd_dialog_t dlg = {0};
    copy_text(dlg.speaker, sizeof dlg.speaker, name);
    char *dot = strrchr(dlg.speaker, '.');
    if (dot) *dot = '\0';
    dialog_ref_t npc[4], hero[3];
    uint32_t nc = 0, hc = 0;
    dialog_node_t nodes[64] = {0};
    uint32_t node_count = 0;
    dialog_node_t *current = NULL;
    uint8_t npc_map[4] = {UINT8_MAX, UINT8_MAX, UINT8_MAX, UINT8_MAX};
    int kind = 0;
    for (char *line = strtok((char *)buf, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        while (isspace((unsigned char)*line)) ++line;
        if (strncmp(line, "name", 4) == 0 && isspace((unsigned char)line[4])) {
            char *start = strchr(line, '"');
            if (start) { char *end = strchr(++start, '"'); if (end) { *end = '\0'; copy_text(dlg.speaker, sizeof dlg.speaker, start); } }
        } else if (strncmp(line, "node", 4) == 0 && isspace((unsigned char)line[4])) {
    char node[32];
    kind = 0;
    current = node_count < 64u ? &nodes[node_count++] : NULL;
    if (sscanf(line, "node %31s", node) == 1) {
        if (strcmp(node, "TEXT_NPC") == 0) kind = 1;
        else if (strcmp(node, "TEXT_HERO") == 0) kind = 2;
        else if (strncmp(node, "BLOCK_", 6) == 0) kind = 3;
        if (current) {
            current->kind = kind; current->index = -1;
            char *id = line + 4;
            while (isspace((unsigned char)*id)) ++id;
            while (*id && !isspace((unsigned char)*id)) ++id;
            while (isspace((unsigned char)*id) || *id == '<') ++id;
            current->has_id = sscanf(id, "%d ,%d ,%d ,%d", &current->id.v[0], &current->id.v[1], &current->id.v[2], &current->id.v[3]) == 4;
        }
    }
} else if (current && strncmp(line, "connected to", 12) == 0) {
    char *id = line + 12;
    while (isspace((unsigned char)*id) || *id == '<') ++id;
    if (!current->has_target) current->has_target = sscanf(id, "%d ,%d ,%d ,%d", &current->target.v[0], &current->target.v[1], &current->target.v[2], &current->target.v[3]) == 4;
} else if (current && strncmp(line, "id", 2) == 0 && isspace((unsigned char)line[2])) {
    char *id = line + 2;
    while (isspace((unsigned char)*id) || *id == '<') ++id;
    current->has_id = sscanf(id, "%d ,%d ,%d ,%d", &current->id.v[0], &current->id.v[1], &current->id.v[2], &current->id.v[3]) == 4;
} else if (strncmp(line, "text", 4) == 0 && isspace((unsigned char)line[4])) {
    dialog_ref_t ref;
    if (sscanf(line, "text %d ,%d ,%d ,%d", &ref.v[0], &ref.v[1], &ref.v[2], &ref.v[3]) == 4) {
        if (kind == 1 && nc < 4u) { if (current) current->index = (int)nc; npc[nc++] = ref; }
        if (kind == 2 && hc < 3u) { if (current) current->index = (int)hc; hero[hc++] = ref; }
    }
        }
    }
    free(buf);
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
    }
    for (uint32_t i = 0; i < nc; ++i)
        if (dlg.npc_lines[i][0]) { npc_map[i] = (uint8_t)dlg.npc_line_count; if (i != dlg.npc_line_count) memcpy(dlg.npc_lines[dlg.npc_line_count], dlg.npc_lines[i], sizeof dlg.npc_lines[i]); ++dlg.npc_line_count; }
    for (uint32_t i = 0; i < hc; ++i)
if (dlg.hero_choices[i][0]) {
    uint32_t h = dlg.hero_choice_count;
    if (i != h) memcpy(dlg.hero_choices[h], dlg.hero_choices[i], sizeof dlg.hero_choices[i]);
    uint8_t reply = dlg.npc_line_count ? (uint8_t)(h % dlg.npc_line_count) : 0;
    for (uint32_t j = 0; j < node_count; ++j) if (nodes[j].kind == 2 && nodes[j].index == (int)i) {
        dialog_node_t *cur = &nodes[j];
        for (unsigned hop = 0; hop < 5u && cur->has_target; ++hop) {
            dialog_node_t *next = NULL;
            for (uint32_t k = 0; k < node_count; ++k)
                if (nodes[k].has_id && memcmp(nodes[k].id.v, cur->target.v, sizeof cur->target.v) == 0) { next = &nodes[k]; break; }
            if (!next) break;
            if (next->kind == 1) { if (next->index >= 0 && npc_map[next->index] != UINT8_MAX) reply = npc_map[next->index]; break; }
            if (next->kind != 3) break;
            cur = next;
        }
        break;
    }
    dlg.hero_reply_stage[h] = reply; ++dlg.hero_choice_count;
}
    if (rt->bd_dialog_count < 8u) rt->bd_dialogs[rt->bd_dialog_count++] = dlg;
    else if (dlg.npc_line_count && dlg.hero_choice_count)
        for (uint32_t i = 0; i < 8u; ++i) if (!rt->bd_dialogs[i].hero_choice_count) { rt->bd_dialogs[i] = dlg; break; }
}

static uint32_t unique_quest_id(const div_story_runtime_t *rt, uint32_t preferred)
{
    uint32_t id = preferred ? preferred : 1u;
    for (;;) {
        bool used = false;
        for (uint32_t i = 0; i < rt->quest_count; ++i)
            if (rt->quests[i].id == id) { used = true; break; }
        if (!used) return id;
        if (preferred) { preferred = 0; id = 1u; }
        else ++id;
    }
}

static void scan_dir(div_story_runtime_t *rt, const char *root, const char *rel, bool quests)
{
    char path[PATH_CAP];
    if (!resolve(path, root, rel)) return;
    char **names = NULL;
    size_t count = 0, capacity = 0;
    bool collected = true;
#ifdef _WIN32
    char pattern[PATH_CAP];
    int pattern_len = snprintf(pattern, sizeof(pattern), "%s\\*", path);
    if (pattern_len < 0 || (size_t)pattern_len >= sizeof(pattern)) return;
    WIN32_FIND_DATAA entry;
    HANDLE dir = FindFirstFileA(pattern, &entry);
    if (dir == INVALID_HANDLE_VALUE) return;
    do {
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const char *entry_name = entry.cFileName;
#else
    DIR *dir = opendir(path);
    if (!dir) return;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        const char *entry_name = entry->d_name;
#endif
        if (!suffix(entry_name, quests ? ".qst" : ".dlg")) continue;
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
    if (!collected) goto done;
    if (count > 1) qsort(names, count, sizeof *names, compare_entry_names);
    for (size_t i = 0; i < count; ++i) {
        const char *entry_name = names[i];
        if (!quests) {
            scan_bd_dialog(rt, path, entry_name);
            ++rt->dialog_id_count;
            if (rt->npc_dlg_count < 8u) {
                char *name = rt->npc_dlg_names[rt->npc_dlg_count++];
                copy_text(name, 64u, entry_name);
                char *dot = strrchr(name, '.');
                if (dot) *dot = '\0';
            }
        } else if (rt->quest_count < 12u) {
            char file[PATH_CAP];
            int n = snprintf(file, sizeof(file), "%s/%s", path, entry_name);
            if (n < 0 || (size_t)n >= sizeof(file)) continue;
            size_t len; uint8_t *buf = read_file(file, &len);
            if (!buf) continue;
            div_qst_quest_t q;
            if (div_qst_parse((const char *)buf, len, &q) == DIV_OK) {
                uint32_t id = unique_quest_id(rt, q.has_id ? q.quest_id : 0u);
                div_story_quest_t *dst = &rt->quests[rt->quest_count++];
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
            }
            free(buf);
        }
    }
done:
    for (size_t i = 0; i < count; ++i) free(names[i]);
    free(names);
}

div_status_t div_story_runtime_init(div_story_runtime_t *rt, const char *data_dir, bool is_bd)
{
    if (!rt) return DIV_ERR_INVALID;
    memset(rt, 0, sizeof(*rt));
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
            } else if (div_story000_parse(buf, len, &info, NULL, 0) == DIV_OK) rt->osiris_string_count = info.section_word1;
            free(buf);
        }
        if (!is_bd) {
            buf = load(data_dir, "localizations/english/dialogids.dat", &len);
            if (buf) { if (len >= 8u && le32(buf + 4) <= (len - 8u) / 16u) rt->dialog_id_count = le32(buf + 4); free(buf); }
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
            scan_dir(rt, data_dir, "Acts/Act1/Quests", true);
            scan_dir(rt, data_dir, "Acts/Act1/Dialogs/01 Torture Level", false);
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

static void choice(div_story_dialog_t *d, uint32_t i, const char *text, uint32_t fact, uint32_t quest, uint8_t effect)
{
    copy_text(d->choices[i].text, sizeof(d->choices[i].text), text);
    d->choices[i].osiris_fact_id = fact; d->choices[i].quest_id = quest; d->choices[i].effect = effect;
}
void div_story_runtime_build_dialog(const div_story_runtime_t *rt, bool is_bd, uint32_t npc_index, uint32_t stage, div_story_dialog_t *d)
{
    if (!d) return;
    memset(d, 0, sizeof(*d)); d->choice_count = 3;
    const char *body;
    if (is_bd) {
        copy_text(d->speaker, sizeof(d->speaker), rt && rt->npc_dlg_count ? rt->npc_dlg_names[0] : "Bound Spirit");
        body = stage ? "We must escape this cell and discover the truth of the Soul-Forge." : "You are bound here, as I am. Escape the prison cell, and seek the Soul-Forge beyond.";
        choice(d, 0, "Help me escape this cell", 14, 1, DIV_DLG_EFF_COMPLETE_QUEST);
        choice(d, 1, "Bind the Death Knight ally", 14, 3, DIV_DLG_EFF_UNLOCK_DK);
        choice(d, 2, "Restore my strength", 10, 0, DIV_DLG_EFF_HEAL);
        if (rt && rt->bd_dialog_count) {
            uint32_t selected = npc_index % rt->bd_dialog_count;
            if (npc_index == 0u)
                for (uint32_t i = 0; i < rt->bd_dialog_count; ++i)
                    if (rt->bd_dialogs[i].hero_choice_count) { selected = i; break; }
            const div_story_bd_dialog_t *dlg = &rt->bd_dialogs[selected];
            if (dlg->npc_line_count || dlg->hero_choice_count) {
                copy_text(d->speaker, sizeof d->speaker, dlg->speaker);
                d->choice_count = 0;
                for (uint32_t i = 0; i < dlg->hero_choice_count && i < 3u; ++i) {
                    choice(d, d->choice_count, dlg->hero_choices[i], 10, 0, DIV_DLG_EFF_NEXT);
                    d->choices[d->choice_count++].next_stage = dlg->hero_reply_stage[i];
                }
                choice(d, d->choice_count++, "Bind the Death Knight ally", 14, 0, DIV_DLG_EFF_UNLOCK_DK);
                choice(d, d->choice_count++, "Farewell", 0, 0, DIV_DLG_EFF_CLOSE);
                copy_text(d->body, sizeof d->body, dlg->npc_line_count ? dlg->npc_lines[stage % dlg->npc_line_count] : body);
                return;
            }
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
        return true;
    }
    return false;
}
div_status_t div_story_runtime_choose(div_story_runtime_t *rt, const div_story_dialog_choice_t *c, char *out_msg, size_t cap)
{
    if (!rt || !c || (!out_msg && cap)) return DIV_ERR_INVALID;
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
void div_story_runtime_free(div_story_runtime_t *rt)
{
    if (rt) { div_text_cmp_free(&rt->text_table); memset(rt, 0, sizeof(*rt)); }
}
