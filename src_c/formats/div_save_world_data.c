/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Clean-room retail save/world population parser (DD1 data.000 V0.935 & BD data.000 V1.0). */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#endif
#include "divinity/formats.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SW_PATH_CAP 4096u
#define SW_FILE_CAP (64u * 1024u * 1024u)
#define SW_MAX_AGENTS 4096u
#define SW_MAX_OSI_NAMES 16384u
#define SW_MAX_OSI_OBJS 16384u
#define SW_MAX_ITEMS 512u

static uint32_t sw_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float sw_lef32(const uint8_t *p)
{
    float v = 0.0f;
    memcpy(&v, p, 4u);
    return v;
}

static size_t sw_find_bytes(const uint8_t *buf, size_t start, size_t end, const char *needle)
{
    size_t nlen = strlen(needle);
    if (nlen == 0u || start >= end || nlen > end - start) return SIZE_MAX;
    size_t limit = end - nlen;
    for (size_t i = start; i <= limit; ++i) {
        if (buf[i] == (uint8_t)needle[0] && memcmp(buf + i, needle, nlen) == 0)
            return i;
    }
    return SIZE_MAX;
}

static void sw_copy_clean(char *dst, size_t cap, const char *src, size_t max_len)
{
    if (!cap) return;
    size_t o = 0u;
    if (src) {
        for (size_t i = 0u; i < max_len && o + 1u < cap && src[i] != '\0'; ++i) {
            unsigned char c = (unsigned char)src[i];
            dst[o++] = (c >= 32u && c <= 126u) ? (char)c : ' ';
        }
    }
    dst[o] = '\0';
}

static bool sw_ci_contains(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return false;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0u;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
            ++i;
        if (i == nl) return true;
    }
    return false;
}

uint32_t div_dd1_sprite_for_agent(const char *name, bool is_hostile, bool is_merchant)
{
    if (is_merchant) return 21500u;
    if (sw_ci_contains(name, "merchant") ||
        sw_ci_contains(name, "trader") ||
        sw_ci_contains(name, "healer") ||
        sw_ci_contains(name, "cook") ||
        sw_ci_contains(name, "vendor") ||
        sw_ci_contains(name, "lanilor") ||
        sw_ci_contains(name, "joram") ||
        sw_ci_contains(name, "elora")) return 21500u;
    if (sw_ci_contains(name, "wizard") ||
        sw_ci_contains(name, "mage") ||
        sw_ci_contains(name, "mardaneus") ||
        sw_ci_contains(name, "shaman") ||
        sw_ci_contains(name, "necromancer") ||
        sw_ci_contains(name, "sorcerer")) return 16000u;
    if (sw_ci_contains(name, "guard") ||
        sw_ci_contains(name, "soldier") ||
        sw_ci_contains(name, "knight") ||
        sw_ci_contains(name, "captain") ||
        sw_ci_contains(name, "paladin") ||
        sw_ci_contains(name, "watcher")) return 12000u;
    if (sw_ci_contains(name, "skeleton") ||
        sw_ci_contains(name, "skelet") ||
        sw_ci_contains(name, "lich") ||
        sw_ci_contains(name, "bone") ||
        sw_ci_contains(name, "revenant") ||
        sw_ci_contains(name, "wraith")) return 4019u;
    if (sw_ci_contains(name, "zombie") ||
        sw_ci_contains(name, "undead") ||
        sw_ci_contains(name, "ghoul") ||
        sw_ci_contains(name, "mummy")) return 6000u;
    if (sw_ci_contains(name, "orc") ||
        sw_ci_contains(name, "troll") ||
        sw_ci_contains(name, "ogre") ||
        sw_ci_contains(name, "goblin") ||
        sw_ci_contains(name, "imp")) return 10000u;
    if (sw_ci_contains(name, "spider") ||
        sw_ci_contains(name, "beetle") ||
        sw_ci_contains(name, "scorpion") ||
        sw_ci_contains(name, "crab") ||
        sw_ci_contains(name, "insect")) return 8000u;
    if (sw_ci_contains(name, "boar") ||
        sw_ci_contains(name, "wolf") ||
        sw_ci_contains(name, "bear") ||
        sw_ci_contains(name, "rat") ||
        sw_ci_contains(name, "beast") ||
        sw_ci_contains(name, "dog") ||
        sw_ci_contains(name, "animal")) return 60000u;
    if (sw_ci_contains(name, "demon") ||
        sw_ci_contains(name, "dragon") ||
        sw_ci_contains(name, "elemental") ||
        sw_ci_contains(name, "gargoyle") ||
        sw_ci_contains(name, "mutant") ||
        sw_ci_contains(name, "demonarch")) return 50000u;
    return is_hostile ? 4019u : 24000u;
}

static bool sw_is_valid_ascii_str(const uint8_t *s, size_t slen)
{
    if (slen < 2u || slen > 64u || s[slen - 1u] != 0u) return false;
    if (!isalpha((unsigned char)s[0])) return false;
    for (size_t i = 0u; i + 1u < slen; ++i) {
        unsigned char c = s[i];
        if (!(isalnum(c) || c == ' ' || c == '_' || c == '-' || c == '\'')) return false;
    }
    return true;
}

static bool sw_resolve_ci(char out[SW_PATH_CAP], const char *root, const char *rel)
{
    if (!root || !*root || !rel) return false;
    size_t n = strlen(root);
    if (n == 0u || n >= SW_PATH_CAP) return false;
    memcpy(out, root, n + 1u);
    while (*rel) {
        while (*rel == '/' || *rel == '\\') ++rel;
        if (!*rel) break;
        const char *end = rel;
        while (*end && *end != '/' && *end != '\\') ++end;
        size_t len = (size_t)(end - rel);
        if (!len || len >= SW_PATH_CAP || (len == 1u && rel[0] == '.') ||
            (len == 2u && rel[0] == '.' && rel[1] == '.')) return false;
        const char *name = rel;
#ifndef _WIN32
        char found[SW_PATH_CAP];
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
        if (n + len + 2u > SW_PATH_CAP) return false;
        if (out[n - 1u] != '/' && out[n - 1u] != '\\') out[n++] = '/';
        memcpy(out + n, name, len);
        n += len;
        out[n] = '\0';
        rel = end;
    }
    return true;
}

static uint8_t *sw_load_file(const char *root, const char *rel, size_t *out_len)
{
    char path[SW_PATH_CAP];
    if (!sw_resolve_ci(path, root, rel)) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || (unsigned long)sz > SW_FILE_CAP || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    uint8_t *buf = malloc((size_t)sz + 1u);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    buf[sz] = 0u;
    if (out_len) *out_len = (size_t)sz;
    return buf;
}

const char *div_bd_creature_dir_for_name(const char *name)
{
    if (!name || !name[0]) return "Imp";
    if (sw_ci_contains(name, "boar")) return "boar";
    if (sw_ci_contains(name, "guinea")) return "Guineapig";
    if (sw_ci_contains(name, "cat") || sw_ci_contains(name, "kitten")) return "cat";
    if (sw_ci_contains(name, "chaos")) return "Chaos";
    if (sw_ci_contains(name, "critter")) return "Critter";
    if (sw_ci_contains(name, "demonarch") || sw_ci_contains(name, "archdemon")) return "DemonArch";
    if (sw_ci_contains(name, "sanddemon") || sw_ci_contains(name, "sand demon")) return "Sanddemon";
    if (sw_ci_contains(name, "elementalair") || sw_ci_contains(name, "air elemental")) return "ElementalAir";
    if (sw_ci_contains(name, "elementalearth") || sw_ci_contains(name, "earth elemental")) return "ElementalEarth";
    if (sw_ci_contains(name, "elementalfire") || sw_ci_contains(name, "fire elemental")) return "ElementalFire";
    if (sw_ci_contains(name, "elementalwater") || sw_ci_contains(name, "water elemental")) return "ElementalWater";
    if (sw_ci_contains(name, "elemental")) return "ElementalEarth";
    if (sw_ci_contains(name, "eye")) return "eye";
    if (sw_ci_contains(name, "frog")) return "Frog";
    if (sw_ci_contains(name, "gargoyle") || sw_ci_contains(name, "guardian")) return "Gargoyle";
    if (sw_ci_contains(name, "gnorf")) return "Gnorf";
    if (sw_ci_contains(name, "raanskeleton") || (sw_ci_contains(name, "raan") && sw_ci_contains(name, "skel"))) return "RaanSkeleton";
    if (sw_ci_contains(name, "raan") || sw_ci_contains(name, "shaman")) return "Raan";
    if (sw_ci_contains(name, "skeleton") || sw_ci_contains(name, "lich") ||
        sw_ci_contains(name, "revenant") || sw_ci_contains(name, "sentinel") ||
        sw_ci_contains(name, "skull") || sw_ci_contains(name, "warden")) return "HumanSkeleton";
    if (sw_ci_contains(name, "lavacrawler") || sw_ci_contains(name, "crawler")) return "LavaCrawler";
    if (sw_ci_contains(name, "lizard")) return "Lizard";
    if (sw_ci_contains(name, "mutant")) return "Mutant";
    if (sw_ci_contains(name, "rat")) return "Rat";
    if (sw_ci_contains(name, "samuel") || sw_ci_contains(name, "ghost") ||
        sw_ci_contains(name, "spirit") || sw_ci_contains(name, "watcher")) return "Samuel";
    if (sw_ci_contains(name, "scorpion")) return "Scorpion";
    if (sw_ci_contains(name, "shadow")) return "Shadow";
    if (sw_ci_contains(name, "snail")) return "snail";
    if (sw_ci_contains(name, "spiderenh")) return "SpiderEnh";
    if (sw_ci_contains(name, "spider")) return "Spider";
    if (sw_ci_contains(name, "stonebiter") || sw_ci_contains(name, "stone biter")) return "StoneBiter";
    if (sw_ci_contains(name, "tibar")) return "Tibar";
    return "Imp";
}

static void sw_classify_agent(div_retail_agent_t *a, bool is_bd)
{
    const char *n = a->display_name[0] ? a->display_name : a->unique_name;
    a->is_dk = sw_ci_contains(a->unique_name, "Death_Knight") || sw_ci_contains(a->display_name, "Death_Knight");
    if (!a->is_dk) {
        if (!is_bd && a->kind == 3u) a->is_hero = true;
        else if (strcmp(a->unique_name, "Hero0") == 0 || strcmp(a->display_name, "Hero") == 0) a->is_hero = true;
    }
    a->is_merchant = sw_ci_contains(n, "trader") || sw_ci_contains(n, "merchant") ||
                     sw_ci_contains(n, "cook") || sw_ci_contains(n, "vendor") ||
                     sw_ci_contains(n, "healer") || sw_ci_contains(n, "elora") ||
                     sw_ci_contains(n, "lanilor") || sw_ci_contains(n, "joram");
    a->is_hostile = sw_ci_contains(n, "guard") || sw_ci_contains(n, "imp") ||
                    sw_ci_contains(n, "skeleton") || sw_ci_contains(n, "raider") ||
                    sw_ci_contains(n, "zombie") || sw_ci_contains(n, "killer") ||
                    sw_ci_contains(n, "lich") || sw_ci_contains(n, "demon") ||
                    sw_ci_contains(n, "spider") || sw_ci_contains(n, "mutant") ||
                    sw_ci_contains(n, "scorpion") || sw_ci_contains(n, "elemental") ||
                    sw_ci_contains(n, "gargoyle") || sw_ci_contains(n, "shadow") ||
                    sw_ci_contains(n, "crawler") || sw_ci_contains(n, "tibar");
    if (a->is_hero || a->is_dk || a->is_merchant) a->is_hostile = false;
    sw_copy_clean(a->creature_hint, sizeof a->creature_hint,
                  div_bd_creature_dir_for_name(n), sizeof a->creature_hint - 1u);
}

static size_t sw_find_section(const uint8_t *buf, size_t len, const char *name, const char *ver)
{
    char hdr[64];
    int n = snprintf(hdr, sizeof hdr, "%s%s", name, ver);
    if (n <= 0 || (size_t)n >= sizeof hdr) return SIZE_MAX;
    size_t pos = sw_find_bytes(buf, 0u, len, hdr);
    if (pos == SIZE_MAX) return SIZE_MAX;
    size_t after = pos + (size_t)n;
    if (after >= len || buf[after] != 0u) return SIZE_MAX;
    return pos;
}

div_status_t div_retail_world_pop_parse_data000(const uint8_t *buf, size_t len,
                                                bool is_bd, div_retail_world_pop_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    if (!buf || len < 32u) return DIV_ERR_BOUNDS;
    out->is_bd = is_bd;
    const char *ver = is_bd ? "V1.0 16-03-2004" : "V0.935 25-02-2002";
    size_t ver_len = strlen(ver);

    /* Osirisobjects */
    size_t oo_off = sw_find_section(buf, len, "Osirisobjects", ver);
    size_t on_off = sw_find_section(buf, len, "Osirisnames", ver);
    if (oo_off != SIZE_MAX) {
        size_t p = oo_off + strlen("Osirisobjects") + ver_len + 1u;
        size_t end = (on_off != SIZE_MAX && on_off > p) ? on_off : len;
        if (p + 4u <= end) {
            uint32_t cnt = sw_le32(buf + p);
            p += 4u;
            if (cnt > SW_MAX_OSI_OBJS) cnt = SW_MAX_OSI_OBJS;
            size_t avail = (end - p) / 8u;
            if (cnt > avail) cnt = (uint32_t)avail;
            if (cnt > 0u) {
                out->osiris_objs = calloc(cnt, sizeof *out->osiris_objs);
                if (out->osiris_objs) {
                    for (uint32_t i = 0; i < cnt; ++i) {
                        out->osiris_objs[i].index = sw_le32(buf + p + (size_t)i * 8u);
                        out->osiris_objs[i].object_id = sw_le32(buf + p + (size_t)i * 8u + 4u);
                    }
                    out->osiris_obj_count = cnt;
                }
            }
        }
    }

    /* Osirisnames */
    size_t pi_off = sw_find_section(buf, len, "PlayerInfo", ver);
    if (on_off != SIZE_MAX) {
        size_t p = on_off + strlen("Osirisnames") + ver_len + 1u;
        size_t end = (pi_off != SIZE_MAX && pi_off > p) ? pi_off : len;
        if (p + 4u <= end) {
            uint32_t cnt = sw_le32(buf + p);
            p += 4u;
            if (cnt > SW_MAX_OSI_NAMES) cnt = SW_MAX_OSI_NAMES;
            size_t avail = (end - p) / 36u;
            if (cnt > avail) cnt = (uint32_t)avail;
            if (cnt > 0u) {
                out->osiris_names = calloc(cnt, sizeof *out->osiris_names);
                if (out->osiris_names) {
                    for (uint32_t i = 0; i < cnt; ++i) {
                        const uint8_t *r = buf + p + (size_t)i * 36u;
                        out->osiris_names[i].id = sw_le32(r);
                        sw_copy_clean(out->osiris_names[i].name, sizeof out->osiris_names[i].name,
                                      (const char *)(r + 4u), 31u);
                    }
                    out->osiris_name_count = cnt;
                }
            }
        }
    }

    /* Agents */
    size_t ag_off = sw_find_section(buf, len, "Agents", ver);
    size_t eg_off = (ag_off != SIZE_MAX) ? sw_find_bytes(buf, ag_off + 1u, len, is_bd ? "EggsV1.0" : "EggsV0.935") : SIZE_MAX;
    if (ag_off != SIZE_MAX) {
        size_t start = ag_off + strlen("Agents") + ver_len + 1u;
        size_t end = (eg_off != SIZE_MAX && eg_off > start) ? eg_off : len;
        uint32_t cap = 256u;
        out->agents = calloc(cap, sizeof *out->agents);
        if (!out->agents) {
            div_retail_world_pop_free(out);
            return DIV_ERR_INTERNAL;
        }
        size_t p = start;
        while (out->agent_count < SW_MAX_AGENTS) {
            size_t m = sw_find_bytes(buf, p, end, "new npc");
            if (m == SIZE_MAX) break;
            p = m + 7u;
            if (m < 4u || m + 8u > end || sw_le32(buf + m - 4u) != 8u || buf[m + 7u] != 0u)
                continue;
            size_t rec = m + 8u;
            div_retail_agent_t ag = {0};
            if (!is_bd) {
                if (rec + 0x20u > end) continue;
                ag.kind = sw_le32(buf + rec);
                ag.world_x = sw_le32(buf + rec + 4u);
                ag.world_y = sw_le32(buf + rec + 8u);
                if (ag.world_x > 65536u || ag.world_y > 65536u) {
                    float fx = sw_lef32(buf + rec + 12u), fy = sw_lef32(buf + rec + 16u);
                    if (isfinite(fx) && isfinite(fy) && fx >= 0.0f && fx <= 65536.0f && fy >= 0.0f && fy <= 65536.0f) {
                        ag.world_x = (uint32_t)fx;
                        ag.world_y = (uint32_t)fy;
                    } else continue;
                }
                if (rec + 0x368u <= end) {
                    uint32_t mhp = sw_le32(buf + rec + 0x35cu);
                    uint32_t lvl = sw_le32(buf + rec + 0x360u);
                    ag.max_hp = (mhp > 0u && mhp <= 100000u) ? mhp : 50u;
                    ag.level = (lvl > 0u && lvl <= 200u) ? lvl : 1u;
                } else {
                    ag.max_hp = 50u;
                    ag.level = 1u;
                }
                if (rec + 0x36cu <= end) {
                    uint32_t sl = sw_le32(buf + rec + 0x368u);
                    if (sl >= 2u && sl <= 48u && rec + 0x36cu + sl <= end &&
                        sw_is_valid_ascii_str(buf + rec + 0x36cu, sl)) {
                        sw_copy_clean(ag.unique_name, sizeof ag.unique_name,
                                      (const char *)(buf + rec + 0x36cu), sl - 1u);
                        size_t dpos = rec + 0x36cu + sl;
                        if (dpos + 4u <= end) {
                            uint32_t dl = sw_le32(buf + dpos);
                            if (dl >= 2u && dl <= 48u && dpos + 4u + dl <= end &&
                                sw_is_valid_ascii_str(buf + dpos + 4u, dl)) {
                                sw_copy_clean(ag.display_name, sizeof ag.display_name,
                                              (const char *)(buf + dpos + 4u), dl - 1u);
                            }
                        }
                    }
                }
            } else {
                size_t scan_lim = rec + 80u < end ? rec + 80u : end;
                size_t sa = sw_find_bytes(buf, rec, scan_lim, "Start Agent Save");
                if (sa != SIZE_MAX && sa + 17u <= end) rec = sa + 17u;
                if (rec + 28u > end) continue;
                ag.kind = sw_le32(buf + rec + 4u);
                ag.world_x = sw_le32(buf + rec + 12u);
                ag.world_y = sw_le32(buf + rec + 16u);
                if (ag.world_x > 65536u || ag.world_y > 65536u) {
                    float fx = sw_lef32(buf + rec + 20u), fy = sw_lef32(buf + rec + 24u);
                    if (isfinite(fx) && isfinite(fy) && fx >= 0.0f && fx <= 65536.0f && fy >= 0.0f && fy <= 65536.0f) {
                        ag.world_x = (uint32_t)fx;
                        ag.world_y = (uint32_t)fy;
                    } else continue;
                }
                ag.max_hp = 60u;
                ag.level = 1u;
                size_t k_start = 0x540u, k_end = 0x6c0u;
                for (size_t k = k_start; k < k_end && rec + k + 6u <= end; ++k) {
                    uint32_t sl = sw_le32(buf + rec + k);
                    if (sl < 3u || sl > 48u || rec + k + 4u + sl > end) continue;
                    const uint8_t *s = buf + rec + k + 4u;
                    if (!sw_is_valid_ascii_str(s, sl)) continue;
                    if (strncmp((const char *)s, "Start ", 6u) == 0) continue;
                    sw_copy_clean(ag.unique_name, sizeof ag.unique_name, (const char *)s, sl - 1u);
                    size_t dpos = rec + k + 4u + sl;
                    if (dpos + 4u <= end) {
                        uint32_t dl = sw_le32(buf + dpos);
                        if (dl >= 2u && dl <= 48u && dpos + 4u + dl <= end &&
                            sw_is_valid_ascii_str(buf + dpos + 4u, dl)) {
                            sw_copy_clean(ag.display_name, sizeof ag.display_name,
                                          (const char *)(buf + dpos + 4u), dl - 1u);
                        }
                    }
                    break;
                }
            }
            if (!ag.display_name[0] && ag.unique_name[0])
                sw_copy_clean(ag.display_name, sizeof ag.display_name, ag.unique_name, sizeof ag.unique_name - 1u);
            sw_classify_agent(&ag, is_bd);
            if (ag.is_hero && !out->has_hero) {
                out->has_hero = true;
                out->hero_x = ag.world_x;
                out->hero_y = ag.world_y;
                out->hero_level = ag.level ? ag.level : 1u;
                out->hero_max_hp = ag.max_hp ? ag.max_hp : 100u;
                out->hero_hp = out->hero_max_hp;
            }
            if (out->agent_count == cap) {
                uint32_t ncap = cap * 2u;
                if (ncap > SW_MAX_AGENTS) ncap = SW_MAX_AGENTS;
                div_retail_agent_t *np = realloc(out->agents, (size_t)ncap * sizeof *np);
                if (!np) break;
                out->agents = np;
                cap = ncap;
            }
            out->agents[out->agent_count++] = ag;
        }
    }

    return DIV_OK;
}

div_status_t div_retail_world_pop_parse_items000(const uint8_t *buf, size_t len,
                                                 div_retail_world_pop_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    if (!buf || len < 8u) return DIV_ERR_BOUNDS;
    free(out->items);
    out->items = NULL;
    out->item_count = 0u;
    div_retail_item_rec_t *items = calloc(SW_MAX_ITEMS, sizeof *items);
    if (!items) return DIV_ERR_INTERNAL;
    uint32_t count = 0u;
    for (size_t i = 0u; i + 8u <= len && count < SW_MAX_ITEMS; ++i) {
        uint32_t sl = sw_le32(buf + i);
        if (sl < 4u || sl > 40u || i + 4u + sl > len) continue;
        const uint8_t *s = buf + i + 4u;
        bool ok = isalpha((unsigned char)s[0]) != 0;
        if (!ok) continue;
        for (uint32_t j = 0u; j < sl; ++j) {
            unsigned char c = s[j];
            if (!(isalnum(c) || c == ' ' || c == '\'' || c == '-')) { ok = false; break; }
        }
        if (!ok) continue;
        if (i + 4u + sl + 4u > len) continue;
        /* Retail item names in items.000 are followed by 0xFFFFFFFF marker or NUL. */
        uint32_t trail = sw_le32(buf + i + 4u + sl);
        if (trail != 0xFFFFFFFFu && trail != 0u) continue;
        char name[48];
        sw_copy_clean(name, sizeof name, (const char *)s, sl);
        if (strncmp(name, "__", 2u) == 0) continue;
        bool dup = false;
        for (uint32_t k = 0u; k < count; ++k) {
            if (strcmp(items[k].name, name) == 0) { dup = true; break; }
        }
        if (dup) { i += 3u + sl; continue; }
        div_retail_item_rec_t *dst = &items[count++];
        sw_copy_clean(dst->name, sizeof dst->name, name, sizeof name - 1u);
        dst->qty = 1;
        dst->value = 25;
        if (sw_ci_contains(name, "sword") || sw_ci_contains(name, "dagger") ||
            sw_ci_contains(name, "axe") || sw_ci_contains(name, "hammer") ||
            sw_ci_contains(name, "knife") || sw_ci_contains(name, "scythe") ||
            sw_ci_contains(name, "cutlass") || sw_ci_contains(name, "spear")) dst->kind = 3u;
        else if (sw_ci_contains(name, "helmet") || sw_ci_contains(name, "armor") ||
                 sw_ci_contains(name, "tunic") || sw_ci_contains(name, "chain") ||
                 sw_ci_contains(name, "boots") || sw_ci_contains(name, "shield")) dst->kind = 4u;
        else if (sw_ci_contains(name, "health")) dst->kind = 1u;
        else if (sw_ci_contains(name, "mana")) dst->kind = 2u;
        else if (sw_ci_contains(name, "key")) dst->kind = 6u;
        else dst->kind = 8u;
        i += 3u + sl;
    }
    if (count == 0u) {
        free(items);
        return DIV_OK;
    }
    out->items = items;
    out->item_count = count;
    return DIV_OK;
}

div_status_t div_retail_world_pop_load(div_retail_world_pop_t *out, const char *data_dir,
                                       bool is_bd, uint32_t act_or_map, const char *save_dir)
{
    if (!out) return DIV_ERR_INVALID;
    memset(out, 0, sizeof *out);
    out->is_bd = is_bd;
    size_t len = 0u;
    uint8_t *buf = NULL;
    if (save_dir && save_dir[0]) {
        buf = sw_load_file(save_dir, "data.000", &len);
    }
    if (!buf && data_dir && data_dir[0]) {
        if (is_bd) {
            uint32_t act = (act_or_map >= 1u && act_or_map <= 5u) ? act_or_map : 1u;
            char rel[128];
            snprintf(rel, sizeof rel, "savegames/BD_ACT%u_START/data.000", act);
            buf = sw_load_file(data_dir, rel, &len);
        } else {
            buf = sw_load_file(data_dir, "main/startup/data.000", &len);
        }
    }
    if (buf) {
        (void)div_retail_world_pop_parse_data000(buf, len, is_bd, out);
        free(buf);
        buf = NULL;
    }
    if (save_dir && save_dir[0]) {
        buf = sw_load_file(save_dir, "items.000", &len);
    }
    if (!buf && !is_bd && data_dir && data_dir[0]) {
        buf = sw_load_file(data_dir, "main/startup/items.000", &len);
    }
    if (buf) {
        (void)div_retail_world_pop_parse_items000(buf, len, out);
        free(buf);
    }
    return DIV_OK;
}

const char *div_retail_world_pop_find_osiris_name(const div_retail_world_pop_t *pop, uint32_t obj_id)
{
    if (!pop || !pop->osiris_objs || !pop->osiris_names) return NULL;
    for (uint32_t i = 0u; i < pop->osiris_obj_count; ++i) {
        if (pop->osiris_objs[i].object_id == obj_id) {
            uint32_t idx = pop->osiris_objs[i].index;
            for (uint32_t k = 0u; k < pop->osiris_name_count; ++k) {
                if (pop->osiris_names[k].id == idx)
                    return pop->osiris_names[k].name;
            }
        }
    }
    return NULL;
}

void div_retail_world_pop_free(div_retail_world_pop_t *pop)
{
    if (!pop) return;
    free(pop->agents);
    free(pop->osiris_names);
    free(pop->osiris_objs);
    free(pop->items);
    memset(pop, 0, sizeof *pop);
}
