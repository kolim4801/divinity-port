/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "div_osiris_runtime.h"
#include "../setup/div_sha256.h"

#include <stddef.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char fold(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + ('a' - 'A')) : c;
}

static bool osi_ci_eq(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (fold((unsigned char)*a++) != fold((unsigned char)*b++)) return false;
    }
    return *a == *b;
}

enum {
    FACT_INACTIVE = 0u,
    FACT_LEGACY   = 1u, /* Direct zero-arg assertion or legacy DVOS1 save entry */
    FACT_NULLARY  = 2u, /* Explicit arity-0 DB fact (always sarg0_len == 0 && iarg0 == 0) */
    FACT_PARAM    = 3u  /* Explicit parameterized (arity > 0) DB fact */
};

#define FACT_SARG0_INLINE 1u
#define FACT_SARG0_LONG_BASE 16u
#define FACT_SARG0_EMPTY_AND_ZERO (UINT32_MAX - 1u)
#define FACT_SARG0_EMPTY_STR UINT32_MAX

static const char *fact_stored_str(const div_osiris_runtime_t *rt, uint32_t slot)
{
    const div_osi_rt_fact_t *f = &rt->facts[slot];
    if (f->sarg0_off == 0u || f->sarg0_len == 0u) return NULL;
    if (f->sarg0_off == FACT_SARG0_INLINE && f->sarg0_len < DIV_OSI_RT_FACT_STR_CAP &&
        rt->fact_sarg0[slot][f->sarg0_len] == '\0') return rt->fact_sarg0[slot];
    if (f->sarg0_off >= FACT_SARG0_LONG_BASE && f->sarg0_off < FACT_SARG0_EMPTY_AND_ZERO &&
        f->sarg0_len >= DIV_OSI_RT_FACT_STR_CAP &&
        rt->fact_sarg0_long_used <= DIV_OSI_RT_FACT_LONG_POOL_BYTES) {
        uint32_t start = f->sarg0_off - FACT_SARG0_LONG_BASE;
        if (start < rt->fact_sarg0_long_used &&
            f->sarg0_len < (uint64_t)(rt->fact_sarg0_long_used - start) &&
            rt->fact_sarg0_long[start + f->sarg0_len] == '\0') return rt->fact_sarg0_long + start;
    }
    return NULL;
}

static bool fact_is_empty_marker(const div_osi_rt_fact_t *f)
{
    return f->active != FACT_NULLARY && f->sarg0_len == 0u &&
           (f->sarg0_off == FACT_SARG0_EMPTY_STR ||
            (f->sarg0_off == FACT_SARG0_EMPTY_AND_ZERO && f->iarg0 == 0));
}

static bool fact_has_dvfs_entry(const div_osiris_runtime_t *rt, uint32_t slot)
{
    const div_osi_rt_fact_t *f = &rt->facts[slot];
    return f->active && (fact_stored_str(rt, slot) != NULL || fact_is_empty_marker(f));
}

bool div_osiris_rt_has_stored_strings(const div_osiris_runtime_t *rt)
{
    if (!rt || rt->fact_count > DIV_OSI_RT_MAX_FACTS ||
        rt->fact_sarg0_long_used > DIV_OSI_RT_FACT_LONG_POOL_BYTES) return false;
    for (uint32_t slot = 0u; slot < rt->fact_count; ++slot) {
        if (fact_has_dvfs_entry(rt, slot)) return true;
    }
    return false;
}

static void fact_write_sarg0(div_osiris_runtime_t *rt, uint32_t slot, const char *sarg0, size_t slen)
{
    div_osi_rt_fact_t *f = &rt->facts[slot];
    if (slen == 0u) {
        f->sarg0_off = FACT_SARG0_EMPTY_STR;
    } else if (slen < DIV_OSI_RT_FACT_STR_CAP) {
        memmove(rt->fact_sarg0[slot], sarg0, slen);
        rt->fact_sarg0[slot][slen] = '\0';
        f->sarg0_off = FACT_SARG0_INLINE;
    } else {
        uint32_t start = rt->fact_sarg0_long_used;
        memmove(rt->fact_sarg0_long + start, sarg0, slen);
        rt->fact_sarg0_long[start + slen] = '\0';
        rt->fact_sarg0_long_used = start + (uint32_t)slen + 1u;
        f->sarg0_off = FACT_SARG0_LONG_BASE + start;
    }
}

static uint8_t db_pred_fact_kind(const div_osiris_story_db_t *db, const char *name,
                                 uint8_t arity_kind, const char *sarg0, int32_t iarg0)
{
    if (!db || !db->rete_graph || !name || !name[0]) return FACT_INACTIVE;
    bool has_nullary = false, has_param = false, has_unspec = false;
    for (uint32_t i = 0u; i < db->parsed_rete_count; ++i) {
        const div_osiris_rete_node_t *n = &db->rete_graph[i];
        if (n->node_type != 1u || !n->name[0] || !osi_ci_eq(n->name, name)) continue;
        if (n->arity_kind == 1u) has_nullary = true;
        else if (n->arity_kind == 2u) has_param = true;
        else has_unspec = true;
    }
    if (!has_nullary && !has_param && !has_unspec) return FACT_INACTIVE;
    bool empty_args = (!sarg0 || !sarg0[0]) && iarg0 == 0;
    if (arity_kind == 1u) {
        return (empty_args && (has_nullary || has_unspec)) ? FACT_NULLARY : FACT_INACTIVE;
    }
    if (arity_kind == 2u) return (has_param || has_unspec) ? FACT_PARAM : FACT_INACTIVE;
    if (has_nullary && !has_param && !has_unspec)
        return empty_args ? FACT_NULLARY : FACT_INACTIVE;
    if (!has_nullary && has_param) return FACT_PARAM;
    if (!has_nullary && !has_param && has_unspec)
        return empty_args ? FACT_LEGACY : FACT_PARAM;
    /* Shared-name overload: NULL string + 0 int selects nullary; non-NULL string
     * (including "") or nonzero int selects parameterized. Never asserts both. */
    if (has_nullary && !has_param && has_unspec)
        return empty_args ? FACT_NULLARY : FACT_PARAM;
    return (!sarg0 && iarg0 == 0) ? FACT_NULLARY : FACT_PARAM;
}

static uint8_t event_node_arity_mask(const div_osiris_story_db_t *db, const char *name,
                                     uint8_t arity_kind, const char *sarg0, int32_t iarg0)
{
    if (!db || !db->rete_graph || !name || !name[0]) return 0u;
    bool has_nullary = false, has_param = false, has_unspec = false;
    for (uint32_t i = 0u; i < db->parsed_rete_count; ++i) {
        const div_osiris_rete_node_t *n = &db->rete_graph[i];
        if (n->node_type != 2u || n->is_proc != 0u || !n->name[0] || !osi_ci_eq(n->name, name)) continue;
        if (n->arity_kind == 1u) has_nullary = true;
        else if (n->arity_kind == 2u) has_param = true;
        else has_unspec = true;
    }
    bool empty_args = (!sarg0 || !sarg0[0]) && iarg0 == 0;
    if (arity_kind == 1u)
        return empty_args ? (uint8_t)((1u << 1u) | (1u << 0u)) : 0u;
    if (arity_kind == 2u)
        return (uint8_t)((1u << 2u) | (1u << 0u));
    if (has_nullary && !has_param)
        return empty_args ? (uint8_t)((1u << 1u) | (1u << 0u)) : (has_unspec ? (uint8_t)(1u << 0u) : 0u);
    if (!has_nullary)
        return (uint8_t)((1u << 2u) | (1u << 0u));
    return (!sarg0 && iarg0 == 0) ? (uint8_t)((1u << 1u) | (1u << 0u)) : (uint8_t)((1u << 2u) | (1u << 0u));
}

static bool db_has_non_nullary_node(const div_osiris_story_db_t *db, const char *name)
{
    if (!db || !db->rete_graph || !name || !name[0]) return false;
    for (uint32_t i = 0u; i < db->parsed_rete_count; ++i) {
        const div_osiris_rete_node_t *m = &db->rete_graph[i];
        if (m->node_type == 1u && m->arity_kind != 1u && m->name[0] && osi_ci_eq(m->name, name))
            return true;
    }
    return false;
}

static bool node_is_event_src(const div_osiris_rete_node_t *n, const char *event_name,
                              uint8_t fk_mask, bool empty_args, uint8_t ev_node_arity_mask)
{
    if (!n->name[0] || !osi_ci_eq(n->name, event_name)) return false;
    if (n->node_type == 2u) {
        if (n->is_proc != 0u) return false;
        return n->arity_kind <= 2u && (ev_node_arity_mask & (1u << n->arity_kind)) != 0u;
    }
    if (n->node_type != 1u) return false;
    bool has_nullary = (fk_mask & (1u << FACT_NULLARY)) != 0u;
    bool has_param = (fk_mask & ((1u << FACT_PARAM) | (1u << FACT_LEGACY))) != 0u;
    if (n->arity_kind == 1u) return has_nullary;
    if (n->arity_kind == 2u) return has_param;
    return has_param || (has_nullary && empty_args);
}

static size_t osi_utf8_valid_seq(const unsigned char *s, size_t rem)
{
    if (rem == 0u) return 0u;
    unsigned char c0 = s[0];
    if (c0 < 0x80u) return 1u;
    if (c0 >= 0xC2u && c0 <= 0xDFu)
        return (rem >= 2u && (s[1] & 0xC0u) == 0x80u) ? 2u : 0u;
    if (c0 >= 0xE0u && c0 <= 0xEFu) {
        if (rem < 3u || (s[1] & 0xC0u) != 0x80u || (s[2] & 0xC0u) != 0x80u) return 0u;
        if ((c0 == 0xE0u && s[1] < 0xA0u) || (c0 == 0xEDu && s[1] >= 0xA0u)) return 0u;
        return 3u;
    }
    if (c0 >= 0xF0u && c0 <= 0xF4u) {
        if (rem < 4u || (s[1] & 0xC0u) != 0x80u || (s[2] & 0xC0u) != 0x80u || (s[3] & 0xC0u) != 0x80u) return 0u;
        if ((c0 == 0xF0u && s[1] < 0x90u) || (c0 == 0xF4u && s[1] >= 0x90u)) return 0u;
        return 4u;
    }
    return 0u;
}

static void osi_copy(char *dst, size_t cap, const char *src)
{
    size_t i = 0u;
    if (!cap) return;
    if (src) {
        size_t len = strlen(src);
        while (i < len && i + 1u < cap) {
            unsigned char c = (unsigned char)src[i];
            if (c < 0x80u) {
                dst[i++] = (c >= 32u && c != 127u) ? (char)c : ' ';
                continue;
            }
            size_t seq = osi_utf8_valid_seq((const unsigned char *)(src + i), len - i);
            if (seq > 1u) {
                if (i + seq >= cap) break;
                memcpy(dst + i, src + i, seq);
                i += seq;
            } else {
                dst[i++] = ' ';
            }
        }
    }
    memset(dst + i, 0, cap - i);
}

static void osi_ci_sha256(const char *s, size_t len, uint8_t out[32])
{
    div_sha256_ctx_t ctx;
    uint8_t chunk[64];
    div_sha256_init(&ctx);
    for (size_t pos = 0u; pos < len; ) {
        size_t n = len - pos < sizeof(chunk) ? len - pos : sizeof(chunk);
        for (size_t i = 0u; i < n; ++i) chunk[i] = fold((unsigned char)s[pos + i]);
        div_sha256_update(&ctx, chunk, n);
        pos += n;
    }
    div_sha256_t d;
    div_sha256_final(&ctx, &d);
    memcpy(out, d.bytes, 32u);
}

void div_osiris_rt_init(div_osiris_runtime_t *rt)
{
    if (!rt) return;
    memset(rt, 0, sizeof(*rt));
}

static void put_le32(uint8_t **p, uint32_t v)
{
    for (unsigned i = 0u; i < 4u; ++i) *(*p)++ = (uint8_t)(v >> (8u * i));
}
static void put_le64(uint8_t **p, uint64_t v)
{
    for (unsigned i = 0u; i < 8u; ++i) *(*p)++ = (uint8_t)(v >> (8u * i));
}
static uint32_t get_le32(const uint8_t **p)
{
    uint32_t v = 0u;
    for (unsigned i = 0u; i < 4u; ++i) v |= (uint32_t)*(*p)++ << (8u * i);
    return v;
}
static uint64_t get_le64(const uint8_t **p)
{
    uint64_t v = 0u;
    for (unsigned i = 0u; i < 8u; ++i) v |= (uint64_t)*(*p)++ << (8u * i);
    return v;
}
static int32_t wire_i32(uint32_t v)
{
    return v <= INT32_MAX ? (int32_t)v : (int32_t)((int64_t)v - INT64_C(4294967296));
}

static uint32_t digest_hash32(const uint8_t d[32])
{
    return (uint32_t)d[0] | (uint32_t)d[1] << 8u | (uint32_t)d[2] << 16u | (uint32_t)d[3] << 24u;
}

#define OSI_SERIAL_FIXED_BYTES (24u + 2048u)
#define OSI_SERIAL_FACT_BYTES 85u
#define OSI_SERIAL_FLAG_BYTES 45u
#define OSI_SERIAL_DEFDLG_BYTES 105u
#define OSI_SERIAL_STR_HEADER_BYTES 12u
#define OSI_SERIAL_STR_ENTRY_BYTES 8u

static const char osi_serial_str_magic[8] = "DVFS1\0\0";

/* Callers bound each count by its corresponding runtime array capacity. */
static size_t rt_serial_base_size(size_t facts, size_t flags, size_t defdlgs)
{
    return OSI_SERIAL_FIXED_BYTES + facts * OSI_SERIAL_FACT_BYTES +
           flags * OSI_SERIAL_FLAG_BYTES + defdlgs * OSI_SERIAL_DEFDLG_BYTES;
}

static bool rt_serial_add_string(size_t *total, uint32_t count, size_t slen)
{
    size_t overhead = OSI_SERIAL_STR_ENTRY_BYTES + (count == 0u ? OSI_SERIAL_STR_HEADER_BYTES : 0u);
    size_t available = DIV_OSI_RT_MAX_SERIAL_BYTES - *total;
    if (overhead > available || slen > available - overhead) return false;
    *total += overhead + slen;
    return true;
}

static bool rt_serial_budget_fits(const div_osiris_runtime_t *rt, uint32_t add_facts,
                                  uint32_t add_flags, uint32_t add_defdlgs, size_t add_slen,
                                  size_t *out_total, uint32_t *out_str_count)
{
    if (rt->fact_sarg0_long_used > DIV_OSI_RT_FACT_LONG_POOL_BYTES ||
        rt->fact_count > DIV_OSI_RT_MAX_FACTS || add_facts > DIV_OSI_RT_MAX_FACTS - rt->fact_count ||
        rt->flag_count > DIV_OSI_RT_MAX_FLAGS || add_flags > DIV_OSI_RT_MAX_FLAGS - rt->flag_count ||
        rt->defdlg_count > DIV_OSI_RT_MAX_DEF_DLGS || add_defdlgs > DIV_OSI_RT_MAX_DEF_DLGS - rt->defdlg_count)
        return false;
    size_t total = rt_serial_base_size(rt->fact_count + add_facts, rt->flag_count + add_flags,
                                      rt->defdlg_count + add_defdlgs);
    if (total > DIV_OSI_RT_MAX_SERIAL_BYTES) return false;
    uint32_t count = 0u;
    for (uint32_t slot = 0u; slot < rt->fact_count; ++slot) {
        const div_osi_rt_fact_t *f = &rt->facts[slot];
        if (!fact_has_dvfs_entry(rt, slot)) continue;
        if (!rt_serial_add_string(&total, count, (size_t)f->sarg0_len)) return false;
        ++count;
    }
    if (add_slen != 0u) {
        if (!rt_serial_add_string(&total, count, add_slen)) return false;
        ++count;
    }
    if (out_total) *out_total = total;
    if (out_str_count) *out_str_count = count;
    return true;
}

static div_status_t validate_facts(const div_osiris_runtime_t *rt, bool allow_arity_tags)
{
    uint32_t cap = 0u;
    uint32_t *slots = NULL;
    uint8_t empty_digest[32];
    osi_ci_sha256("", 0u, empty_digest);
    if (rt->fact_count > 1u) {
        cap = 4u;
        while (cap < rt->fact_count * 2u) cap <<= 1u;
        slots = malloc((size_t)cap * sizeof(*slots));
        if (!slots) return DIV_ERR_INTERNAL;
        memset(slots, 0xFF, (size_t)cap * sizeof(*slots));
    }
    for (uint32_t i = 0u; i < rt->fact_count; ++i) {
        const div_osi_rt_fact_t *f = &rt->facts[i];
        if ((!allow_arity_tags && f->active > FACT_LEGACY) || f->active > FACT_PARAM || (f->active == FACT_NULLARY && (!f->pred_len || f->sarg0_len ||
            f->iarg0 != 0 || memcmp(f->sarg0_sha256, empty_digest, 32u))) ||
            ((f->active == FACT_LEGACY || f->active == FACT_PARAM) && (!f->pred_len ||
            (!f->sarg0_len && memcmp(f->sarg0_sha256, empty_digest, 32u))))) {
            free(slots); return DIV_ERR_INVALID;
        }
        if (f->active && slots) {
            bool is_nullary = f->active == FACT_NULLARY;
            uint32_t hash = digest_hash32(f->pred_sha256) ^ digest_hash32(f->sarg0_sha256) ^ (uint32_t)f->iarg0 ^ (uint32_t)is_nullary;
            if (is_nullary || (f->active == FACT_LEGACY && f->sarg0_len == 0u && f->iarg0 == 0)) {
                uint32_t s2 = (hash ^ 1u) & (cap - 1u);
                while (slots[s2] != UINT32_MAX) {
                    const div_osi_rt_fact_t *q = &rt->facts[slots[s2]];
                    if (((is_nullary && q->active == FACT_LEGACY && q->sarg0_len == 0u && q->iarg0 == 0) ||
                         (!is_nullary && q->active == FACT_NULLARY)) && q->pred_len == f->pred_len &&
                        !memcmp(q->pred_sha256, f->pred_sha256, 32u)) {
                        free(slots); return DIV_ERR_INVALID;
                    }
                    s2 = (s2 + 1u) & (cap - 1u);
                }
            }
            uint32_t s = hash & (cap - 1u);
            while (slots[s] != UINT32_MAX) {
                const div_osi_rt_fact_t *q = &rt->facts[slots[s]];
                if ((q->active == FACT_NULLARY) == is_nullary && q->pred_len == f->pred_len && q->sarg0_len == f->sarg0_len && q->iarg0 == f->iarg0 &&
                    !memcmp(q->pred_sha256, f->pred_sha256, 32u) && !memcmp(q->sarg0_sha256, f->sarg0_sha256, 32u)) {
                    free(slots); return DIV_ERR_INVALID;
                }
                s = (s + 1u) & (cap - 1u);
            }
            slots[s] = i;
        }
    }
    free(slots); return DIV_OK;
}

static div_status_t validate_flags(const div_osiris_runtime_t *rt, bool allow_reserved)
{
    uint32_t cap = 0u;
    uint32_t *slots = NULL;
    if (rt->flag_count > 1u) {
        cap = 4u;
        while (cap < rt->flag_count * 2u) cap <<= 1u;
        slots = malloc((size_t)cap * sizeof(*slots));
        if (!slots) return DIV_ERR_INTERNAL;
        memset(slots, 0xFF, (size_t)cap * sizeof(*slots));
    }
    for (uint32_t i = 0u; i < rt->flag_count; ++i) {
        const div_osi_rt_flag_t *f = &rt->flags[i];
        if (f->active > (allow_reserved ? 2u : 1u) || (f->active == 1u && !f->key_len)) { free(slots); return DIV_ERR_INVALID; }
        if (f->active == 1u && slots) {
            uint32_t s = digest_hash32(f->key_sha256) & (cap - 1u);
            while (slots[s] != UINT32_MAX) {
                const div_osi_rt_flag_t *q = &rt->flags[slots[s]];
                if (q->key_len == f->key_len && !memcmp(q->key_sha256, f->key_sha256, 32u)) {
                    free(slots); return DIV_ERR_INVALID;
                }
                s = (s + 1u) & (cap - 1u);
            }
            slots[s] = i;
        }
    }
    free(slots); return DIV_OK;
}

static div_status_t validate_defdlgs(const div_osiris_runtime_t *rt, bool allow_reserved)
{
    uint32_t cap = 0u;
    uint32_t *slots = NULL;
    if (rt->defdlg_count > 1u) {
        cap = 4u;
        while (cap < rt->defdlg_count * 2u) cap <<= 1u;
        slots = malloc((size_t)cap * sizeof(*slots));
        if (!slots) return DIV_ERR_INTERNAL;
        memset(slots, 0xFF, (size_t)cap * sizeof(*slots));
    }
    for (uint32_t i = 0u; i < rt->defdlg_count; ++i) {
        const div_osi_rt_defdlg_t *d = &rt->defdlgs[i];
        if (d->active > (allow_reserved ? 2u : 1u) ||
            (d->active != 2u && !memchr(d->dialog_name, '\0', 64u)) ||
            (d->active == 1u && (!d->npc_len || !d->dialog_name[0]))) { free(slots); return DIV_ERR_INVALID; }
        if (d->active == 1u && slots) {
            uint32_t s = digest_hash32(d->npc_sha256) & (cap - 1u);
            while (slots[s] != UINT32_MAX) {
                const div_osi_rt_defdlg_t *q = &rt->defdlgs[slots[s]];
                if (q->npc_len == d->npc_len && !memcmp(q->npc_sha256, d->npc_sha256, 32u)) {
                    free(slots); return DIV_ERR_INVALID;
                }
                s = (s + 1u) & (cap - 1u);
            }
            slots[s] = i;
        }
    }
    free(slots); return DIV_OK;
}

div_status_t div_osiris_rt_serialize(const div_osiris_runtime_t *rt, uint8_t *out, size_t cap, size_t *out_len)
{
    if (!rt || !out_len || rt->fact_count > DIV_OSI_RT_MAX_FACTS ||
        rt->flag_count > DIV_OSI_RT_MAX_FLAGS || rt->defdlg_count > DIV_OSI_RT_MAX_DEF_DLGS) return DIV_ERR_INVALID;
    div_status_t st = validate_facts(rt, true);
    if (st != DIV_OK) return st;
    st = validate_flags(rt, true);
    if (st != DIV_OK) return st;
    st = validate_defdlgs(rt, true);
    if (st != DIV_OK) return st;
    size_t total;
    uint32_t str_count;
    if (!rt_serial_budget_fits(rt, 0u, 0u, 0u, 0u, &total, &str_count)) return DIV_ERR_INVALID;
    if (!out && cap == 0u) { *out_len = total; return DIV_OK; }
    if (!out || cap < total) return DIV_ERR_BOUNDS;
    uint8_t *p = out;
    put_le32(&p, rt->fact_count); put_le32(&p, rt->fact_cursor);
    put_le32(&p, rt->flag_count); put_le32(&p, rt->defdlg_count);
    put_le32(&p, rt->total_steps); put_le32(&p, rt->total_rules_fired);
    for (uint32_t i = 0u; i < rt->fact_count; ++i) {
        const div_osi_rt_fact_t *f = &rt->facts[i];
        *p++ = f->active; memcpy(p, f->pred_sha256, 32u); p += 32u; put_le64(&p, f->pred_len);
        memcpy(p, f->sarg0_sha256, 32u); p += 32u; put_le64(&p, f->sarg0_len); put_le32(&p, (uint32_t)f->iarg0);
    }
    for (uint32_t i = 0u; i < rt->flag_count; ++i) {
        const div_osi_rt_flag_t *f = &rt->flags[i];
        if (f->active == 2u) { memset(p, 0, 45u); p += 45u; continue; }
        *p++ = f->active; memcpy(p, f->key_sha256, 32u); p += 32u; put_le64(&p, f->key_len); put_le32(&p, (uint32_t)f->value);
    }
    for (uint32_t i = 0u; i < rt->defdlg_count; ++i) {
        const div_osi_rt_defdlg_t *d = &rt->defdlgs[i];
        if (d->active == 2u) { memset(p, 0, 105u); p += 105u; continue; }
        *p++ = d->active; memcpy(p, d->npc_sha256, 32u); p += 32u; put_le64(&p, d->npc_len);
        const char *nul = memchr(d->dialog_name, '\0', 64u);
        size_t dlen = nul ? (size_t)(nul - d->dialog_name) : 64u;
        memcpy(p, d->dialog_name, dlen);
        memset(p + dlen, 0, 64u - dlen);
        p += 64u;
    }
    for (size_t i = 0u; i < 512u; ++i) put_le32(&p, rt->active_node_marks[i]);
    if (str_count != 0u) {
        memcpy(p, osi_serial_str_magic, sizeof(osi_serial_str_magic));
        p += sizeof(osi_serial_str_magic);
        put_le32(&p, str_count);
        for (uint32_t slot = 0u; slot < rt->fact_count; ++slot) {
            const div_osi_rt_fact_t *f = &rt->facts[slot];
            if (!fact_has_dvfs_entry(rt, slot)) continue;
            put_le32(&p, slot);
            if (fact_is_empty_marker(f)) {
                /* Reserved lengths encode empty tuples without payload bytes. */
                put_le32(&p, f->sarg0_off);
                continue;
            }
            uint32_t slen = (uint32_t)f->sarg0_len;
            put_le32(&p, slen);
            memcpy(p, fact_stored_str(rt, slot), slen);
            p += slen;
        }
    }
    if ((size_t)(p - out) != total) return DIV_ERR_INTERNAL;
    *out_len = total; return DIV_OK;
}

static div_status_t deserialize_strings(div_osiris_runtime_t *tmp, const uint8_t *p, size_t rem,
                                        bool restore)
{
    if (rem < OSI_SERIAL_STR_HEADER_BYTES || memcmp(p, osi_serial_str_magic, sizeof(osi_serial_str_magic)))
        return DIV_ERR_INVALID;
    p += sizeof(osi_serial_str_magic);
    uint32_t count = get_le32(&p);
    rem -= OSI_SERIAL_STR_HEADER_BYTES;
    if (count == 0u || count > tmp->fact_count) return DIV_ERR_INVALID;
    const uint8_t *entries = p;
    uint32_t previous = 0u;
    size_t long_pool_need = 0u;
    for (uint32_t i = 0u; i < count; ++i) {
        if (rem < OSI_SERIAL_STR_ENTRY_BYTES) return DIV_ERR_INVALID;
        uint32_t slot = get_le32(&p), slen = get_le32(&p);
        rem -= OSI_SERIAL_STR_ENTRY_BYTES;
        if (slot >= tmp->fact_count || (i != 0u && slot <= previous)) return DIV_ERR_INVALID;
        previous = slot;
        const div_osi_rt_fact_t *f = &tmp->facts[slot];
        if (!f->active || f->active == FACT_NULLARY) return DIV_ERR_INVALID;
        if (slen == FACT_SARG0_EMPTY_STR || slen == FACT_SARG0_EMPTY_AND_ZERO) {
            if (f->sarg0_len != 0u || (slen == FACT_SARG0_EMPTY_AND_ZERO && f->iarg0 != 0))
                return DIV_ERR_INVALID;
            continue;
        }
        if (slen == 0u || slen > rem || slen != f->sarg0_len) return DIV_ERR_INVALID;
        if (slen >= DIV_OSI_RT_FACT_STR_CAP) {
            if (slen >= DIV_OSI_RT_FACT_LONG_POOL_BYTES ||
                slen + 1u > DIV_OSI_RT_FACT_LONG_POOL_BYTES - long_pool_need) return DIV_ERR_INVALID;
            long_pool_need += slen + 1u;
        }
        if (memchr(p, '\0', slen)) return DIV_ERR_INVALID;
        uint8_t digest[32];
        osi_ci_sha256((const char *)p, slen, digest);
        if (memcmp(digest, f->sarg0_sha256, sizeof(digest))) return DIV_ERR_INVALID;
        p += slen;
        rem -= slen;
    }
    if (rem != 0u) return DIV_ERR_INVALID;
    if (!restore) return DIV_OK;

    p = entries;
    for (uint32_t i = 0u; i < count; ++i) {
        uint32_t slot = get_le32(&p), slen = get_le32(&p);
        if (slen == FACT_SARG0_EMPTY_STR || slen == FACT_SARG0_EMPTY_AND_ZERO) {
            tmp->facts[slot].sarg0_off = slen;
            continue;
        }
        fact_write_sarg0(tmp, slot, (const char *)p, slen);
        p += slen;
    }
    return DIV_OK;
}

enum deserialize_mode { DESER_ANY = 0, DESER_V1 = 1, DESER_V2 = 2, DESER_V3 = 3 };

static div_status_t deserialize_impl(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len,
                                     enum deserialize_mode mode)
{
    if (!buf || len < OSI_SERIAL_FIXED_BYTES || len > DIV_OSI_RT_MAX_SERIAL_BYTES) return DIV_ERR_INVALID;
    const uint8_t *p = buf;
    uint32_t facts = get_le32(&p), cursor = get_le32(&p), flags = get_le32(&p), dialogs = get_le32(&p);
    uint32_t steps = get_le32(&p), fired = get_le32(&p);
    if (facts > DIV_OSI_RT_MAX_FACTS || flags > DIV_OSI_RT_MAX_FLAGS || dialogs > DIV_OSI_RT_MAX_DEF_DLGS)
        return DIV_ERR_INVALID;
    size_t base_size = rt_serial_base_size(facts, flags, dialogs);
    if (len < base_size ||
        ((mode == DESER_V1 || mode == DESER_V2) && len != base_size) ||
        (mode == DESER_V3 && len == base_size)) return DIV_ERR_INVALID;
    div_osiris_runtime_t *tmp = calloc(1u, sizeof(*tmp));
    if (!tmp) return DIV_ERR_INTERNAL;
    tmp->fact_count = facts; tmp->fact_cursor = cursor; tmp->flag_count = flags;
    tmp->defdlg_count = dialogs; tmp->total_steps = steps; tmp->total_rules_fired = fired;
    for (uint32_t i = 0u; i < facts; ++i) {
        div_osi_rt_fact_t *f = &tmp->facts[i];
        f->active = *p++; memcpy(f->pred_sha256, p, 32u); p += 32u; f->pred_len = get_le64(&p);
        memcpy(f->sarg0_sha256, p, 32u); p += 32u; f->sarg0_len = get_le64(&p); f->iarg0 = wire_i32(get_le32(&p));
    }
    div_status_t st = validate_facts(tmp, mode != DESER_V1);
    if (st != DIV_OK) { free(tmp); return st; }
    for (uint32_t i = 0u; i < flags; ++i) {
        div_osi_rt_flag_t *f = &tmp->flags[i];
        f->active = *p++; memcpy(f->key_sha256, p, 32u); p += 32u; f->key_len = get_le64(&p); f->value = wire_i32(get_le32(&p));
    }
    st = validate_flags(tmp, false);
    if (st != DIV_OK) { free(tmp); return st; }
    for (uint32_t i = 0u; i < dialogs; ++i) {
        div_osi_rt_defdlg_t *d = &tmp->defdlgs[i];
        d->active = *p++; memcpy(d->npc_sha256, p, 32u); p += 32u; d->npc_len = get_le64(&p);
        memcpy(d->dialog_name, p, 64u); p += 64u;
    }
    st = validate_defdlgs(tmp, false);
    if (st != DIV_OK) { free(tmp); return st; }
    for (size_t i = 0u; i < 512u; ++i) tmp->active_node_marks[i] = get_le32(&p);
    if (len > base_size) {
        st = deserialize_strings(tmp, p, len - base_size, out_rt != NULL);
        if (st != DIV_OK) { free(tmp); return st; }
    }
    if (out_rt) *out_rt = *tmp;
    free(tmp); return DIV_OK;
}

div_status_t div_osiris_rt_deserialize(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len)
{
    return deserialize_impl(out_rt, buf, len, DESER_ANY);
}

div_status_t div_osiris_rt_deserialize_v1(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len)
{
    return deserialize_impl(out_rt, buf, len, DESER_V1);
}

div_status_t div_osiris_rt_deserialize_v2(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len)
{
    return deserialize_impl(out_rt, buf, len, DESER_V2);
}

div_status_t div_osiris_rt_deserialize_v3(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len)
{
    return deserialize_impl(out_rt, buf, len, DESER_V3);
}

bool div_osiris_rt_reserve_flag(div_osiris_runtime_t *rt, const char *key)
{
    if (!rt || !key || !key[0] || rt->flag_count > DIV_OSI_RT_MAX_FLAGS) return false;
    size_t klen = strlen(key); uint8_t digest[32]; osi_ci_sha256(key, klen, digest);
    uint32_t free_slot = UINT32_MAX;
    for (uint32_t i = 0u; i < rt->flag_count; ++i) {
        div_osi_rt_flag_t *f = &rt->flags[i];
        if (f->active == 0u) { if (free_slot == UINT32_MAX) free_slot = i; }
        else if (f->key_len == (uint64_t)klen && !memcmp(f->key_sha256, digest, 32u)) return true;
    }
    if (!rt_serial_budget_fits(rt, 0u, free_slot == UINT32_MAX, 0u, 0u, NULL, NULL)) return false;
    uint32_t slot;
    if (free_slot != UINT32_MAX) slot = free_slot;
    else if (rt->flag_count < DIV_OSI_RT_MAX_FLAGS) slot = rt->flag_count++;
    else return false;
    div_osi_rt_flag_t *f = &rt->flags[slot];
    memcpy(f->key_sha256, digest, 32u); f->key_len = (uint64_t)klen; f->value = 0; f->active = 2u;
    return true;
}

bool div_osiris_rt_reserve_default_dialog(div_osiris_runtime_t *rt, const char *npc)
{
    if (!rt || !npc || !npc[0] || rt->defdlg_count > DIV_OSI_RT_MAX_DEF_DLGS) return false;
    size_t nlen = strlen(npc); uint8_t digest[32]; osi_ci_sha256(npc, nlen, digest);
    uint32_t free_slot = UINT32_MAX;
    for (uint32_t i = 0u; i < rt->defdlg_count; ++i) {
        div_osi_rt_defdlg_t *d = &rt->defdlgs[i];
        if (d->active == 0u) { if (free_slot == UINT32_MAX) free_slot = i; }
        else if (d->npc_len == (uint64_t)nlen && !memcmp(d->npc_sha256, digest, 32u)) return true;
    }
    if (!rt_serial_budget_fits(rt, 0u, 0u, free_slot == UINT32_MAX, 0u, NULL, NULL)) return false;
    uint32_t slot;
    if (free_slot != UINT32_MAX) slot = free_slot;
    else if (rt->defdlg_count < DIV_OSI_RT_MAX_DEF_DLGS) slot = rt->defdlg_count++;
    else return false;
    div_osi_rt_defdlg_t *d = &rt->defdlgs[slot];
    memcpy(d->npc_sha256, digest, 32u); d->npc_len = (uint64_t)nlen;
    memset(d->dialog_name, 0, sizeof(d->dialog_name)); d->active = 2u;
    return true;
}

bool div_osiris_rt_set_flag(div_osiris_runtime_t *rt, const char *key, int32_t value)
{
    if (!rt || !key || !key[0] || rt->flag_count > DIV_OSI_RT_MAX_FLAGS) return false;
    size_t klen = strlen(key); uint8_t digest[32]; osi_ci_sha256(key, klen, digest);
    uint32_t free_slot = UINT32_MAX;
    for (uint32_t i = 0u; i < rt->flag_count; ++i) {
        div_osi_rt_flag_t *f = &rt->flags[i];
        if (!f->active) {
            if (free_slot == UINT32_MAX) free_slot = i;
            continue;
        }
        if (f->key_len == (uint64_t)klen && !memcmp(f->key_sha256, digest, 32u)) {
            f->value = value; f->active = 1u; return true;
        }
    }
    if (!rt_serial_budget_fits(rt, 0u, free_slot == UINT32_MAX, 0u, 0u, NULL, NULL)) return false;
    uint32_t slot;
    if (free_slot != UINT32_MAX) slot = free_slot;
    else if (rt->flag_count < DIV_OSI_RT_MAX_FLAGS) slot = rt->flag_count++;
    else return false;
    div_osi_rt_flag_t *f = &rt->flags[slot];
    memcpy(f->key_sha256, digest, 32u); f->key_len = (uint64_t)klen; f->value = value; f->active = 1u;
    return true;
}

bool div_osiris_rt_get_flag_digest(const div_osiris_runtime_t *rt, const uint8_t digest[32],
                                   uint64_t key_len, int32_t *out_val)
{
    if (!rt || !digest || key_len == 0u || rt->flag_count > DIV_OSI_RT_MAX_FLAGS) return false;
    for (uint32_t i = 0u; i < rt->flag_count; ++i) {
        const div_osi_rt_flag_t *f = &rt->flags[i];
        if (f->active == 1u && f->key_len == key_len && !memcmp(f->key_sha256, digest, 32u)) {
            if (out_val) *out_val = f->value;
            return true;
        }
    }
    return false;
}

bool div_osiris_rt_get_flag(const div_osiris_runtime_t *rt, const char *key, int32_t *out_val)
{
    if (!rt || !key || !key[0]) return false;
    size_t klen = strlen(key); uint8_t digest[32]; osi_ci_sha256(key, klen, digest);
    return div_osiris_rt_get_flag_digest(rt, digest, (uint64_t)klen, out_val);
}

bool div_osiris_rt_set_default_dialog(div_osiris_runtime_t *rt, const char *npc, const char *dlg)
{
    if (!rt || !npc || !npc[0] || !dlg || !dlg[0] ||
        strlen(dlg) >= sizeof(((div_osi_rt_defdlg_t *)0)->dialog_name) ||
        rt->defdlg_count > DIV_OSI_RT_MAX_DEF_DLGS) return false;
    char dlg_copy[64]; osi_copy(dlg_copy, sizeof(dlg_copy), dlg);
    size_t nlen = strlen(npc); uint8_t digest[32]; osi_ci_sha256(npc, nlen, digest);
    uint32_t free_slot = UINT32_MAX;
    for (uint32_t i = 0u; i < rt->defdlg_count; ++i) {
        div_osi_rt_defdlg_t *d = &rt->defdlgs[i];
        if (!d->active) {
            if (free_slot == UINT32_MAX) free_slot = i;
            continue;
        }
        if (d->npc_len == (uint64_t)nlen && !memcmp(d->npc_sha256, digest, 32u)) {
            osi_copy(d->dialog_name, sizeof(d->dialog_name), dlg_copy); d->active = 1u; return true;
        }
    }
    if (!rt_serial_budget_fits(rt, 0u, 0u, free_slot == UINT32_MAX, 0u, NULL, NULL)) return false;
    uint32_t slot;
    if (free_slot != UINT32_MAX) slot = free_slot;
    else if (rt->defdlg_count < DIV_OSI_RT_MAX_DEF_DLGS) slot = rt->defdlg_count++;
    else return false;
    div_osi_rt_defdlg_t *d = &rt->defdlgs[slot];
    memcpy(d->npc_sha256, digest, 32u); d->npc_len = (uint64_t)nlen;
    osi_copy(d->dialog_name, sizeof(d->dialog_name), dlg_copy); d->active = 1u;
    return true;
}

const char *div_osiris_rt_get_default_dialog(const div_osiris_runtime_t *rt, const char *npc)
{
    if (!rt || !npc || !npc[0] || rt->defdlg_count > DIV_OSI_RT_MAX_DEF_DLGS) return NULL;
    size_t nlen = strlen(npc); uint8_t digest[32]; osi_ci_sha256(npc, nlen, digest);
    for (uint32_t i = 0u; i < rt->defdlg_count; ++i) {
        const div_osi_rt_defdlg_t *d = &rt->defdlgs[i];
        if (d->active == 1u && d->npc_len == (uint64_t)nlen && !memcmp(d->npc_sha256, digest, 32u)) return d->dialog_name;
    }
    return NULL;
}

static bool fact_active_for_node(const div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                 const div_osiris_rete_node_t *n,
                                 uint64_t plen, const uint8_t pdigest[32],
                                 uint64_t slen, const uint8_t sdigest[32], int32_t arg, bool ev_is_nullary)
{
    bool checked_shared = false, has_non_nullary = false;
    for (uint32_t i = 0u; i < rt->fact_count; ++i) {
        const div_osi_rt_fact_t *f = &rt->facts[i];
        if (!f->active || f->pred_len != plen || memcmp(f->pred_sha256, pdigest, 32u) != 0)
            continue;
        if (n->arity_kind == 1u) {
            if (f->active == FACT_NULLARY)
                return true;
            if (f->active == FACT_LEGACY) {
                if (f->sarg0_len == 0u && f->iarg0 == 0) return true;
                if (!checked_shared) {
                    has_non_nullary = db_has_non_nullary_node(db, n->name);
                    checked_shared = true;
                }
                if (!has_non_nullary) return true;
            }
            continue;
        }
        if (n->arity_kind == 2u && f->active == FACT_NULLARY)
            continue;
        if (ev_is_nullary)
            return true;
        if (f->iarg0 == arg && f->sarg0_len == slen && !memcmp(f->sarg0_sha256, sdigest, 32u))
            return true;
    }
    return false;
}

static bool fact_prepare_sarg0(const div_osiris_runtime_t *rt, uint32_t add_facts,
                               const char *sarg0, size_t slen)
{
    if (!rt_serial_budget_fits(rt, add_facts, 0u, 0u, sarg0 ? slen : 0u, NULL, NULL)) return false;
    if (!sarg0 || slen < DIV_OSI_RT_FACT_STR_CAP) return true;
    return slen < DIV_OSI_RT_FACT_LONG_POOL_BYTES &&
           slen + 1u <= DIV_OSI_RT_FACT_LONG_POOL_BYTES - rt->fact_sarg0_long_used;
}

static bool fact_save_slot(const div_osiris_runtime_t *rt, uint32_t slot, const char *sarg0, size_t slen,
                           uint32_t *out_rollback_slot, div_osi_rt_fact_t *out_saved,
                           char *out_saved_sarg0,
                           char **out_saved_pool_bytes, uint32_t *out_saved_pool_off,
                           uint32_t *out_saved_pool_len)
{
    if (sarg0 && slen >= DIV_OSI_RT_FACT_STR_CAP && out_saved_pool_bytes) {
        if (*out_saved_pool_bytes) return false;
        char *bytes = malloc(slen + 1u);
        if (!bytes) return false;
        memcpy(bytes, rt->fact_sarg0_long + rt->fact_sarg0_long_used, slen + 1u);
        *out_saved_pool_bytes = bytes;
        *out_saved_pool_off = rt->fact_sarg0_long_used;
        *out_saved_pool_len = (uint32_t)(slen + 1u);
    }
    if (out_rollback_slot) *out_rollback_slot = slot;
    if (out_saved) memcpy(out_saved, &rt->facts[slot], sizeof(*out_saved));
    if (out_saved_sarg0) memcpy(out_saved_sarg0, rt->fact_sarg0[slot], DIV_OSI_RT_FACT_STR_CAP);
    return true;
}

static int fact_enrich_duplicate(div_osiris_runtime_t *rt, uint32_t slot, const char *sarg0, size_t slen,
                                 uint32_t *out_rollback_slot, div_osi_rt_fact_t *out_saved,
                                 char *out_saved_sarg0,
                                 char **out_saved_pool_bytes, uint32_t *out_saved_pool_off,
                                 uint32_t *out_saved_pool_len)
{
    const div_osi_rt_fact_t *f = &rt->facts[slot];
    if (!sarg0 || slen == 0u || f->sarg0_off != 0u || !out_rollback_slot) return 0;
    /* Reasserting an already-present digest-only fact (e.g. from DVOS2) needs no
     * new slot; skip optional plaintext enrichment if pool/serial budget is full
     * rather than aborting relational event dispatch. */
    if (!fact_prepare_sarg0(rt, 0u, sarg0, slen)) return 0;
    if (!fact_save_slot(rt, slot, sarg0, slen, out_rollback_slot, out_saved, out_saved_sarg0,
                        out_saved_pool_bytes, out_saved_pool_off, out_saved_pool_len)) return -1;
    fact_write_sarg0(rt, slot, sarg0, slen);
    return 0;
}

static bool has_other_empty_variant(const div_osiris_runtime_t *rt, uint32_t idx,
                                    size_t plen, const uint8_t pdigest[32], bool want_empty_str)
{
    for (uint32_t i = 0u; i < rt->fact_count; ++i) {
        const div_osi_rt_fact_t *f = &rt->facts[i];
        if (i == idx || f->active == FACT_INACTIVE || f->active == FACT_NULLARY ||
            f->pred_len != (uint64_t)plen || memcmp(f->pred_sha256, pdigest, 32u)) continue;
        if (f->sarg0_len == 0u && f->iarg0 == 0) {
            bool is_empty = (f->sarg0_off == FACT_SARG0_EMPTY_STR ||
                             f->sarg0_off == FACT_SARG0_EMPTY_AND_ZERO);
            if (want_empty_str ? is_empty : (f->sarg0_off != FACT_SARG0_EMPTY_STR))
                return true;
        }
    }
    return false;
}

static int assert_fact_slot(div_osiris_runtime_t *rt, const char *pred, const char *sarg0, int32_t iarg0,
                            uint8_t active_kind, bool nullary_only, bool store_str,
                            bool allow_long_digest_fallback,
                            uint32_t *out_rollback_slot, div_osi_rt_fact_t *out_saved,
                            char *out_saved_sarg0,
                            char **out_saved_pool_bytes, uint32_t *out_saved_pool_off,
                            uint32_t *out_saved_pool_len, bool *out_inserted)
{
    if (out_inserted) *out_inserted = false;
    if (out_rollback_slot) *out_rollback_slot = UINT32_MAX;
    if (!rt || !pred || !pred[0] || rt->fact_count > DIV_OSI_RT_MAX_FACTS ||
        rt->fact_sarg0_long_used > DIV_OSI_RT_FACT_LONG_POOL_BYTES) return -1;
    if (active_kind == FACT_NULLARY) { sarg0 = NULL; iarg0 = 0; }
    size_t plen = strlen(pred), slen = sarg0 ? strlen(sarg0) : 0u;
    bool is_empty_str = (sarg0 != NULL && slen == 0u);
    uint8_t pdigest[32], sdigest[32];
    osi_ci_sha256(pred, plen, pdigest); osi_ci_sha256(sarg0, slen, sdigest);
    uint32_t free_slot = UINT32_MAX, nullary_idx = UINT32_MAX, param_idx = UINT32_MAX;
    uint32_t legacy_idx = UINT32_MAX;
    for (uint32_t i = 0u; i < rt->fact_count; ++i) {
        const div_osi_rt_fact_t *f = &rt->facts[i];
        if (!f->active) {
            if (free_slot == UINT32_MAX) free_slot = i;
            continue;
        }
        if (f->pred_len != (uint64_t)plen || memcmp(f->pred_sha256, pdigest, 32u)) continue;
        bool f_has_empty_str = (f->sarg0_len == 0u &&
            (f->sarg0_off == FACT_SARG0_EMPTY_STR || f->sarg0_off == FACT_SARG0_EMPTY_AND_ZERO));
        bool f_has_zero = (f->sarg0_len == 0u &&
            (f->sarg0_off == 0u || f->sarg0_off == FACT_SARG0_EMPTY_AND_ZERO));
        bool empty_kind_match = (slen != 0u) || (is_empty_str ? f_has_empty_str : f_has_zero) ||
            (iarg0 == 0 && (active_kind == FACT_LEGACY || active_kind == FACT_PARAM) &&
             (f->active == FACT_LEGACY || f->active == FACT_PARAM));
        bool tuple_match = f->sarg0_len == (uint64_t)slen && f->iarg0 == iarg0 &&
                           !memcmp(f->sarg0_sha256, sdigest, 32u) && empty_kind_match;
        if (active_kind == FACT_LEGACY) {
            if (!tuple_match) continue;
            if (f->active == FACT_LEGACY) legacy_idx = i;
            else if (f->active == FACT_NULLARY) nullary_idx = i;
            else if (f->active == FACT_PARAM &&
                     (param_idx == UINT32_MAX || (is_empty_str ? f_has_empty_str : f_has_zero)))
                param_idx = i;
        } else if ((active_kind == FACT_NULLARY &&
                    (f->active == FACT_NULLARY || (f->active == FACT_LEGACY &&
                     ((f->sarg0_len == 0u && f->iarg0 == 0) || nullary_only)))) ||
                   (active_kind == FACT_PARAM && (f->active == FACT_PARAM || f->active == FACT_LEGACY) && tuple_match)) {
            if (active_kind == FACT_PARAM && slen == 0u && iarg0 == 0 &&
                ((!is_empty_str && f->sarg0_off == FACT_SARG0_EMPTY_STR) ||
                 (is_empty_str && f->sarg0_off == 0u))) {
                if (has_other_empty_variant(rt, i, plen, pdigest, is_empty_str)) continue;
                if (!rt_serial_budget_fits(rt, 0u, 0u, 0u, 0u, NULL, NULL)) return -1;
                if (!fact_save_slot(rt, i, NULL, 0u, out_rollback_slot, out_saved, out_saved_sarg0,
                                    out_saved_pool_bytes, out_saved_pool_off, out_saved_pool_len)) return -1;
                rt->facts[i].sarg0_off = FACT_SARG0_EMPTY_AND_ZERO;
                if (out_inserted) *out_inserted = true;
                return 1;
            }
            return fact_enrich_duplicate(rt, i, store_str ? sarg0 : NULL, slen,
                                         out_rollback_slot, out_saved, out_saved_sarg0,
                                         out_saved_pool_bytes, out_saved_pool_off, out_saved_pool_len);
        }
    }
    if (active_kind == FACT_LEGACY) {
        if (legacy_idx != UINT32_MAX || (nullary_idx != UINT32_MAX && param_idx != UINT32_MAX)) {
            uint32_t idx = legacy_idx != UINT32_MAX ? legacy_idx : param_idx;
            /* Both variants share the same digest and integer in the base record. */
            uint32_t off = rt->facts[idx].sarg0_off;
            if (slen == 0u && iarg0 == 0 &&
                ((!is_empty_str && off == FACT_SARG0_EMPTY_STR &&
                  !has_other_empty_variant(rt, idx, plen, pdigest, false)) ||
                 (is_empty_str && off == 0u &&
                  !has_other_empty_variant(rt, idx, plen, pdigest, true)))) {
                if (!rt_serial_budget_fits(rt, 0u, 0u, 0u, 0u, NULL, NULL)) return -1;
                if (!fact_save_slot(rt, idx, NULL, 0u, out_rollback_slot, out_saved, out_saved_sarg0,
                                    out_saved_pool_bytes, out_saved_pool_off, out_saved_pool_len)) return -1;
                rt->facts[idx].sarg0_off = FACT_SARG0_EMPTY_AND_ZERO;
                if (out_inserted) *out_inserted = true;
                return 1;
            }
            return fact_enrich_duplicate(rt, idx, store_str ? sarg0 : NULL, slen,
                                         out_rollback_slot, out_saved, out_saved_sarg0,
                                         out_saved_pool_bytes, out_saved_pool_off, out_saved_pool_len);
        }
        uint32_t idx = nullary_idx != UINT32_MAX ? nullary_idx : param_idx;
        if (idx != UINT32_MAX) {
            div_osi_rt_fact_t *changed = &rt->facts[idx];
            bool upgraded_nullary = (changed->active == FACT_NULLARY);
            bool upgrade_to_both = (slen == 0u && iarg0 == 0 && !upgraded_nullary &&
                ((!is_empty_str && changed->sarg0_off == FACT_SARG0_EMPTY_STR &&
                  !has_other_empty_variant(rt, idx, plen, pdigest, false)) ||
                 (is_empty_str && changed->sarg0_off == 0u &&
                  !has_other_empty_variant(rt, idx, plen, pdigest, true))));
            const char *str = (!upgrade_to_both && !changed->sarg0_off && (store_str || is_empty_str)) ? sarg0 : NULL;
            if (str && slen > 0u && !fact_prepare_sarg0(rt, 0u, str, slen)) {
                if (!allow_long_digest_fallback || slen < DIV_OSI_RT_FACT_STR_CAP) return -1;
                str = NULL;
            }
            if (!fact_save_slot(rt, idx, str, str ? slen : 0u, out_rollback_slot, out_saved, out_saved_sarg0,
                                out_saved_pool_bytes, out_saved_pool_off, out_saved_pool_len)) return -1;
            changed->active = FACT_LEGACY;
            if (upgrade_to_both) changed->sarg0_off = FACT_SARG0_EMPTY_AND_ZERO;
            if (str) fact_write_sarg0(rt, idx, str, slen);
            if (out_inserted && (upgraded_nullary || upgrade_to_both)) *out_inserted = true;
            return 1;
        }
    }
    const char *str = (store_str || is_empty_str) ? sarg0 : NULL;
    if (allow_long_digest_fallback && str && slen >= DIV_OSI_RT_FACT_STR_CAP &&
        !fact_prepare_sarg0(rt, free_slot == UINT32_MAX, str, slen)) {
        str = NULL;
    }
    if (!fact_prepare_sarg0(rt, free_slot == UINT32_MAX, str, str ? slen : 0u)) return -1;
    uint32_t slot = free_slot != UINT32_MAX ? free_slot : rt->fact_count;
    if (!fact_save_slot(rt, slot, str, str ? slen : 0u, out_rollback_slot, out_saved, out_saved_sarg0,
                        out_saved_pool_bytes, out_saved_pool_off, out_saved_pool_len)) return -1;
    if (free_slot == UINT32_MAX) ++rt->fact_count;
    div_osi_rt_fact_t *f = &rt->facts[slot];
    memcpy(f->pred_sha256, pdigest, 32u); f->pred_len = (uint64_t)plen;
    memcpy(f->sarg0_sha256, sdigest, 32u); f->sarg0_len = (uint64_t)slen;
    f->iarg0 = iarg0; f->active = active_kind;
    if (str) fact_write_sarg0(rt, slot, str, slen);
    else f->sarg0_off = 0u;
    if (out_inserted) *out_inserted = true;
    return 1;
}

bool div_osiris_rt_assert_fact(div_osiris_runtime_t *rt, const char *pred, const char *sarg0, int32_t iarg0)
{
    uint8_t kind = ((!sarg0 || !sarg0[0]) && iarg0 == 0) ? FACT_LEGACY : FACT_PARAM;
    return assert_fact_slot(rt, pred, sarg0, iarg0, kind, false, true, true,
                            NULL, NULL, NULL, NULL, NULL, NULL, NULL) == 1;
}

bool div_osiris_rt_has_fact(const div_osiris_runtime_t *rt, const char *pred)
{
    if (!rt || !pred || !pred[0]) return false;
    size_t plen = strlen(pred); uint8_t digest[32]; osi_ci_sha256(pred, plen, digest);
    for (uint32_t i = 0u; i < rt->fact_count; ++i)
        if (rt->facts[i].active && rt->facts[i].pred_len == (uint64_t)plen &&
            !memcmp(rt->facts[i].pred_sha256, digest, 32u)) return true;
    return false;
}

static void bit_set(uint32_t marks[512], size_t bit)
{
    if (bit < 16384u) marks[bit >> 5] |= UINT32_C(1) << (bit & 31u);
}
#define DIV_OSI_ORD_CAP 8192u
#define DIV_OSI_ORD_MASK (DIV_OSI_ORD_CAP - 1u)
static uint32_t idx_hash(uint32_t idx) { return (idx * UINT32_C(2654435761)) & DIV_OSI_ORD_MASK; }
enum {
    F_DONE = 1u << 0, F_MARK = 1u << 1, F_POS_SENT = 1u << 2,
    F_HAS_CONSUMER = 1u << 3, F_Q_TARGET = 1u << 4, F_Q_JOIN = 1u << 5,
    F_SKIP_JOIN = 1u << 6
};

typedef enum { TRI_FALSE = 0, TRI_TRUE = 1, TRI_UNKNOWN = 2 } tri_t;
typedef struct {
    uint32_t idx, scan_i, frame_id;
    uint8_t stage, in_neg, has_in, lval;
    uint16_t min_cycle, max_cycle, neg_count;
} eval_frame_t;
typedef struct { uint32_t call_id, xc_id; uint16_t mc, xc; uint8_t val, pad[3]; } eval_prov_t;
typedef struct {
    uint32_t node_count, id_mask, memo_epoch, eval_call_id;
    bool eval_overflow;
    eval_prov_t *prov;
    uint32_t *id_keys, *id_vals, *in_head, *in_next;
    uint32_t *pos_head, *pos_dst, *pos_next;
    uint8_t *flags;
    uint32_t *target_q, *join_q;
    uint32_t *memo_tag;
    uint8_t *memo_val;
    uint32_t active_list[DIV_OSI_RT_MAX_STEPS];
    div_osi_rt_action_t *pending;
    uint32_t pending_cap;
    uint8_t ev_fk_mask;
    uint8_t ev_node_arity_mask;
    bool ev_empty_args;
    bool ev_is_nullary;
    uint32_t prev_marks[512];
    char saved_sarg0[DIV_OSI_RT_FACT_STR_CAP];
    char *saved_pool_bytes;
    uint32_t saved_pool_off;
    uint32_t saved_pool_len;
    union {
        struct {
            eval_frame_t stack[DIV_OSI_RT_MAX_STEPS];
        } eval;
        struct {
            uint32_t id_keys[DIV_OSI_ORD_CAP];
            uint16_t id_pos[DIV_OSI_ORD_CAP];
            uint8_t id_used[DIV_OSI_ORD_CAP];
            uint32_t head[DIV_OSI_RT_MAX_STEPS];
            uint32_t next[DIV_OSI_RT_MAX_STEPS * 3u], dst[DIV_OSI_RT_MAX_STEPS * 3u];
            uint32_t indeg[DIV_OSI_RT_MAX_STEPS], q[DIV_OSI_RT_MAX_STEPS];
            uint32_t disc[DIV_OSI_RT_MAX_STEPS], low[DIV_OSI_RT_MAX_STEPS], comp[DIV_OSI_RT_MAX_STEPS];
            uint8_t on_st[DIV_OSI_RT_MAX_STEPS];
            uint32_t tstack[DIV_OSI_RT_MAX_STEPS], dfs_u[DIV_OSI_RT_MAX_STEPS], dfs_e[DIV_OSI_RT_MAX_STEPS];
            uint32_t scc_head[DIV_OSI_RT_MAX_STEPS], scc_next[DIV_OSI_RT_MAX_STEPS];
        } ord;
    } phase;
} rete_scratch_t;
static uint32_t find_rete_index_fast(const rete_scratch_t *sc, uint32_t id)
{
    if (!id) return UINT32_MAX;
    uint32_t slot = (id * UINT32_C(2654435761)) & sc->id_mask;
    while (sc->id_vals[slot] != UINT32_MAX) {
        if (sc->id_keys[slot] == id) return sc->id_vals[slot];
        slot = (slot + 1u) & sc->id_mask;
    }
    return UINT32_MAX;
}
static bool positive_parent(const div_osiris_rete_node_t *c, uint32_t id);
static void free_scratch(rete_scratch_t *sc)
{
    if (!sc) return;
    free(sc->id_keys); free(sc->id_vals); free(sc->in_head); free(sc->in_next);
    free(sc->pos_head); free(sc->pos_dst); free(sc->pos_next); free(sc->flags);
    free(sc->target_q); free(sc->join_q);
    free(sc->memo_tag); free(sc->memo_val); free(sc->prov); free(sc->pending);
    free(sc->saved_pool_bytes); free(sc);
}
static bool append_pending_action(rete_scratch_t *sc, uint32_t *fired, const div_osi_rt_action_t *act)
{
    if (*fired >= DIV_OSI_RT_FIRE_OOM - 1u) return false;
    if (*fired == sc->pending_cap) {
        if (sc->pending_cap > UINT32_MAX / 2u) return false;
        uint32_t next_cap = sc->pending_cap ? sc->pending_cap * 2u : 64u;
        if (sizeof(size_t) < sizeof(uint64_t) && (uint64_t)next_cap * sizeof(*sc->pending) > SIZE_MAX) return false;
        div_osi_rt_action_t *grown = realloc(sc->pending, (size_t)next_cap * sizeof(*sc->pending));
        if (!grown) return false;
        sc->pending = grown;
        sc->pending_cap = next_cap;
    }
    sc->pending[(*fired)++] = *act;
    return true;
}
static void index_id(rete_scratch_t *sc, uint32_t id, uint32_t i)
{
    if (!id) return;
    uint32_t slot = (id * UINT32_C(2654435761)) & sc->id_mask;
    while (sc->id_vals[slot] != UINT32_MAX && sc->id_keys[slot] != id)
        slot = (slot + 1u) & sc->id_mask;
    if (sc->id_vals[slot] == UINT32_MAX) { sc->id_keys[slot] = id; sc->id_vals[slot] = i; }
}
static rete_scratch_t *alloc_scratch(const div_osiris_story_db_t *db)
{
    uint32_t n = db->parsed_rete_count;
    if (n == 0u || n > (UINT32_C(1) << 25)) return NULL;
    rete_scratch_t *sc = calloc(1u, sizeof(*sc));
    if (!sc) return NULL;
    uint32_t cap = 16u;
    while (cap < 2u * n) cap <<= 1u;
    sc->node_count = n; sc->id_mask = cap - 1u; sc->memo_epoch = 1u;
    sc->id_keys = malloc((size_t)cap * sizeof(uint32_t));
    sc->id_vals = malloc((size_t)cap * sizeof(uint32_t));
    sc->in_head = malloc((size_t)n * sizeof(uint32_t));
    sc->in_next = malloc((size_t)n * sizeof(uint32_t));
    sc->pos_head = malloc((size_t)n * sizeof(uint32_t));
    sc->pos_dst = malloc((size_t)n * 2u * sizeof(uint32_t));
    sc->pos_next = malloc((size_t)n * 2u * sizeof(uint32_t));
    sc->flags = calloc(n, sizeof(uint8_t));
    sc->target_q = malloc((size_t)n * sizeof(uint32_t));
    sc->join_q = malloc((size_t)n * sizeof(uint32_t));
    sc->memo_tag = calloc((size_t)n, sizeof(uint32_t));
    sc->memo_val = calloc((size_t)n, sizeof(uint8_t));
    sc->prov = calloc((size_t)n * 2u, sizeof(eval_prov_t));
    if (!sc->id_keys || !sc->id_vals || !sc->in_head || !sc->in_next ||
        !sc->pos_head || !sc->pos_dst || !sc->pos_next || !sc->flags ||
        !sc->target_q || !sc->join_q ||
        !sc->memo_tag || !sc->memo_val || !sc->prov) { free_scratch(sc); return NULL; }
    memset(sc->id_vals, 0xFF, (size_t)cap * sizeof(uint32_t));
    memset(sc->in_head, 0xFF, (size_t)n * sizeof(uint32_t));
    memset(sc->in_next, 0xFF, (size_t)n * sizeof(uint32_t));
    memset(sc->pos_head, 0xFF, (size_t)n * sizeof(uint32_t));
    for (uint32_t i = 0u; i < n; ++i)
        if (db->rete_graph[i].id == i + 1u) index_id(sc, i + 1u, i);
    for (uint32_t i = 0u; i < n; ++i) index_id(sc, db->rete_graph[i].id, i);
    uint32_t pe = 0u;
    for (uint32_t i = n; i > 0u; --i) {
        uint32_t u = i - 1u, t = find_rete_index_fast(sc, db->rete_graph[u].target_id);
        if (t != UINT32_MAX) { sc->in_next[u] = sc->in_head[t]; sc->in_head[t] = u; }
        const div_osiris_rete_node_t *c = &db->rete_graph[u];
        if (c->node_type >= 3u && c->node_type <= 7u) {
            if (c->right_id && c->right_id != c->left_id && positive_parent(c, c->right_id)) {
                uint32_t r = find_rete_index_fast(sc, c->right_id);
                if (r != UINT32_MAX) { sc->pos_dst[pe] = u; sc->pos_next[pe] = sc->pos_head[r]; sc->pos_head[r] = pe++; }
            }
            if (c->left_id) {
                uint32_t l = find_rete_index_fast(sc, c->left_id);
                if (l != UINT32_MAX) { sc->pos_dst[pe] = u; sc->pos_next[pe] = sc->pos_head[l]; sc->pos_head[l] = pe++; }
            }
        }
    }
    for (uint32_t i = 0u; i < n; ++i) {
        const div_osiris_rete_node_t *node = &db->rete_graph[i];
        if (node->target_id) sc->flags[i] |= F_HAS_CONSUMER;
        uint32_t l = find_rete_index_fast(sc, node->left_id), r = find_rete_index_fast(sc, node->right_id);
        if (l != UINT32_MAX) sc->flags[l] |= F_HAS_CONSUMER;
        if (r != UINT32_MAX) sc->flags[r] |= F_HAS_CONSUMER;
    }
    return sc;
}
static void invalidate_memo(rete_scratch_t *sc)
{
    if (++sc->memo_epoch == 0u) {
        memset(sc->memo_tag, 0, (size_t)sc->node_count * sizeof(uint32_t));
        sc->memo_epoch = 1u;
    }
}
static tri_t rete_and(tri_t a, tri_t b)
{
    if (a == TRI_FALSE || b == TRI_FALSE) return TRI_FALSE;
    return a == TRI_TRUE && b == TRI_TRUE ? TRI_TRUE : TRI_UNKNOWN;
}
static tri_t negate(tri_t v)
{
    return v == TRI_UNKNOWN ? TRI_UNKNOWN : v == TRI_TRUE ? TRI_FALSE : TRI_TRUE;
}

/* Kleene three-valued logic treats RelOp and named external Builtin nodes as opaque predicates. */
static bool is_opaque_predicate(const div_osiris_rete_node_t *n)
{
    return n->node_type == 6u || (n->node_type == 3u && n->name[0] != '\0');
}

static tri_t eval_node_tri(const div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                           uint32_t root, const char *event_name,
                           size_t slen, const uint8_t sdigest[32], int32_t arg, rete_scratch_t *sc)
{
    eval_frame_t *stack = sc->phase.eval.stack;
    if (++sc->eval_call_id == 0u) {
        memset(sc->prov, 0, (size_t)sc->node_count * 2u * sizeof(eval_prov_t));
        sc->eval_call_id = 1u;
    }
    uint32_t call_id = sc->eval_call_id, frame_seq = 1u;
    stack[0] = (eval_frame_t){ .idx = root, .min_cycle = UINT16_MAX, .max_cycle = 0u, .neg_count = 0u, .frame_id = 1u };
    uint32_t root_key = root;
    uint8_t root_state = sc->memo_tag[root_key] == sc->memo_epoch ? sc->memo_val[root_key] : 0u;
    if (root_state >= 1u && root_state <= 3u) return (tri_t)(root_state - 1u);
    uint32_t eval_ops = 1u, sp = 1u;
    tri_t result = TRI_FALSE;
    sc->memo_tag[root_key] = sc->memo_epoch; sc->memo_val[root_key] = 4u;
    while (sp) {
        eval_frame_t *f = &stack[sp - 1u];
        const div_osiris_rete_node_t *n = &db->rete_graph[f->idx];
        uint32_t child = 0u;
        uint8_t child_neg = 0u;
        uint32_t idx = UINT32_MAX;
        if (f->stage == 0u) {
            if (n->node_type == 1u || n->node_type == 2u) {
                bool ev_match = node_is_event_src(n, event_name, sc->ev_fk_mask, sc->ev_empty_args, sc->ev_node_arity_mask);
                size_t plen = strlen(n->name);
                uint8_t pdigest[32];
                osi_ci_sha256(n->name, plen, pdigest);
                bool active = ev_match ||
                              (sc->flags[f->idx] & F_MARK) != 0u ||
                              (n->node_type == 1u && n->name[0] && fact_active_for_node(rt, db, n, (uint64_t)plen, pdigest, (uint64_t)slen, sdigest, arg, sc->ev_is_nullary));
                if (active) { result = TRI_TRUE; goto pop_frame; }
                if (n->node_type == 2u && n->is_proc != 0u) {
                    f->stage = 4u;
                    uint32_t canon_idx = find_rete_index_fast(sc, n->id);
                    f->scan_i = canon_idx != UINT32_MAX ? sc->in_head[canon_idx] : UINT32_MAX;
                    goto scan_incoming;
                }
                result = TRI_FALSE;
                goto pop_frame;
            } else if (n->node_type >= 3u && n->node_type <= 7u) {
                if ((sc->flags[f->idx] & F_MARK) != 0u) { result = TRI_TRUE; goto pop_frame; }
                if (is_opaque_predicate(n) && !n->left_id && !n->right_id) {
                    uint32_t canon_idx = find_rete_index_fast(sc, n->id);
                    if (canon_idx == UINT32_MAX || sc->in_head[canon_idx] == UINT32_MAX) {
                        result = TRI_UNKNOWN;
                        goto pop_frame;
                    }
                    f->stage = 4u;
                    f->scan_i = sc->in_head[canon_idx];
                    goto scan_incoming;
                }
                if ((n->node_type != 5u) && !n->left_id && !n->right_id) {
                    f->stage = 4u; uint32_t canon_idx = find_rete_index_fast(sc, n->id); f->scan_i = canon_idx != UINT32_MAX ? sc->in_head[canon_idx] : UINT32_MAX; goto scan_incoming;
                } else if (n->node_type == 5u && !n->left_id) {
                    f->stage = 4u;
                    uint32_t canon_idx = find_rete_index_fast(sc, n->id);
                    f->scan_i = canon_idx != UINT32_MAX ? sc->in_head[canon_idx] : UINT32_MAX;
                    goto scan_incoming;
                } else if (n->left_id) {
                    child = n->left_id;
                    f->stage = 1u;
                } else {
                    f->lval = TRI_TRUE;
                    if (n->right_id) {
                        child = n->right_id;
                        child_neg = n->node_type == 5u;
                        f->stage = 2u;
                    } else {
                        result = TRI_TRUE;
                    }
                }
            } else result = TRI_FALSE;
            if (!child) goto pop_frame;
        } else if (f->stage == 1u) {
            if (result == TRI_FALSE) goto pop_frame;
            f->lval = result;
            if (n->right_id) {
                child = n->right_id;
                child_neg = n->node_type == 5u;
                f->stage = 2u;
            } else {
                result = rete_and(f->lval, TRI_TRUE);
                goto pop_frame;
            }
        } else if (f->stage == 2u) {
            result = rete_and(f->lval, n->node_type == 5u ? negate(result) : result);
            goto pop_frame;
        } else if (f->stage == 4u) {
            if (result == TRI_TRUE) {
                f->min_cycle = UINT16_MAX; f->max_cycle = 0u;
                f->lval = TRI_TRUE;
                if (n->node_type != 5u) goto pop_frame;
                goto eval_right;
            }
            if (result == TRI_UNKNOWN && f->lval == TRI_FALSE) f->lval = TRI_UNKNOWN;
scan_incoming:
            while (f->scan_i != UINT32_MAX) {
                uint32_t candidate = f->scan_i;
                f->scan_i = sc->in_next[candidate];
                const div_osiris_rete_node_t *in = &db->rete_graph[candidate];
                if (
                    !(n->node_type == 5u && in->id == n->right_id)) {
                    f->has_in = 1u;
                    idx = candidate;
                    child_neg = 0u;
                    goto push_child;
                }
            }
            if (n->node_type != 5u) { result = f->lval; goto pop_frame; }
            if (!f->has_in) f->lval = TRI_TRUE;
            if (f->lval == TRI_FALSE) { result = TRI_FALSE; goto pop_frame; }
eval_right:
            child = n->right_id;
            child_neg = 1u;
            f->stage = 2u;
            if (!child) { result = rete_and(f->lval, TRI_TRUE); goto pop_frame; }
        } else {
            goto pop_frame;
        }
        idx = find_rete_index_fast(sc, child);
push_child:
        if (idx == UINT32_MAX) { result = TRI_UNKNOWN; continue; }
        uint32_t mkey = idx;
        uint8_t state = sc->memo_tag[mkey] == sc->memo_epoch ? sc->memo_val[mkey] : 0u;
        if (state >= 1u && state <= 3u) { result = (tri_t)(state - 1u); continue; }
        if (state != 4u) {
            const eval_prov_t *p0 = &sc->prov[(mkey << 1u) | 0u];
            const eval_prov_t *p1 = &sc->prov[(mkey << 1u) | 1u];
            uint16_t child_neg_cnt = (uint16_t)(f->neg_count + child_neg);
            const eval_prov_t *hit = NULL;
            if (p0->call_id == call_id && p0->xc < sp && stack[p0->xc].frame_id == p0->xc_id && child_neg_cnt == stack[p0->xc].neg_count) hit = p0;
            else if (p1->call_id == call_id && p1->xc < sp && stack[p1->xc].frame_id == p1->xc_id && child_neg_cnt > stack[p1->xc].neg_count) hit = p1;
            if (hit) {
                if (hit->mc < f->min_cycle) f->min_cycle = hit->mc;
                if (hit->xc > f->max_cycle) f->max_cycle = hit->xc;
                result = (tri_t)(hit->val - 1u);
                continue;
            }
        }
        if (state == 4u) {
            bool cycle = false;
            for (uint32_t j = 0u; j < sp; ++j) if (stack[j].idx == idx) {
                if ((uint16_t)j < f->min_cycle) f->min_cycle = (uint16_t)j;
                if ((uint16_t)j > f->max_cycle) f->max_cycle = (uint16_t)j;
                bool negative = child_neg != 0u || (f->neg_count > stack[j].neg_count);
                result = negative ? TRI_UNKNOWN : TRI_FALSE;
                cycle = true; break;
            }
            if (cycle) continue;
        }
        if (sp == DIV_OSI_RT_MAX_STEPS || ++eval_ops > DIV_OSI_RT_MAX_STEPS) {
            sc->eval_overflow = true;
            invalidate_memo(sc); return TRI_UNKNOWN;
        }
        stack[sp++] = (eval_frame_t){ .idx = idx, .in_neg = child_neg, .min_cycle = UINT16_MAX, .max_cycle = 0u, .neg_count = (uint16_t)(f->neg_count + child_neg), .frame_id = ++frame_seq };
        sc->memo_tag[mkey] = sc->memo_epoch; sc->memo_val[mkey] = 4u;
        continue;
pop_frame:;
        uint16_t depth = (uint16_t)(sp - 1u), mc = f->min_cycle, xc = f->max_cycle;
        const div_osiris_rete_node_t *fn = &db->rete_graph[f->idx];
        if (is_opaque_predicate(fn) && result != TRI_FALSE) result = TRI_UNKNOWN;
        uint32_t frame_key = f->idx;
        if (mc < depth) {
            sc->memo_tag[frame_key] = 0u;
            uint16_t c = (xc < depth) ? xc : (uint16_t)(depth - 1u);
            uint32_t pslot = (frame_key << 1u) | (uint32_t)(f->neg_count > stack[c].neg_count);
            sc->prov[pslot] = (eval_prov_t){ .call_id = call_id, .xc_id = stack[c].frame_id, .mc = mc, .xc = c, .val = (uint8_t)result + 1u };
        } else { sc->memo_tag[frame_key] = sc->memo_epoch; sc->memo_val[frame_key] = (uint8_t)result + 1u; }
        --sp;
        if (sp && mc < depth) {
            uint16_t pdepth = (uint16_t)(sp - 1u);
            if (mc < stack[pdepth].min_cycle) stack[pdepth].min_cycle = mc;
            if (mc < pdepth) {
                uint16_t pc = (xc < pdepth) ? xc : (uint16_t)(pdepth - 1u);
                if (pc > stack[pdepth].max_cycle) stack[pdepth].max_cycle = pc;
            }
        }
    }
    return result;
}

typedef struct { uint32_t *buf, cap, head, tail, used; } ring_q_t;
typedef struct {
    const div_osiris_story_db_t *db;
    rete_scratch_t *sc;
    const char *event_name;
    ring_q_t target_q, join_q;
} work_queue_t;
static bool positive_parent(const div_osiris_rete_node_t *c, uint32_t id)
{
    return id && (c->left_id == id || (c->right_id == id &&
        (c->node_type == 3u || c->node_type == 4u ||
         c->node_type == 6u || c->node_type == 7u)));
}
static void ring_push(ring_q_t *q, uint32_t idx)
{
    q->buf[q->tail] = idx;
    if (++q->tail == q->cap) q->tail = 0u;
    ++q->used;
}
static uint32_t ring_pop(ring_q_t *q)
{
    uint32_t idx = q->buf[q->head];
    if (++q->head == q->cap) q->head = 0u;
    --q->used;
    return idx;
}
static void enqueue_idx(work_queue_t *w, uint32_t idx, bool from_target)
{
    rete_scratch_t *sc = w->sc;
    if (idx == UINT32_MAX || (sc->flags[idx] & F_DONE) || node_is_event_src(&w->db->rete_graph[idx], w->event_name, sc->ev_fk_mask, sc->ev_empty_args, sc->ev_node_arity_mask)) return;
    if (from_target) {
        if (sc->flags[idx] & F_Q_TARGET) return;
        sc->flags[idx] |= F_Q_TARGET; ring_push(&w->target_q, idx);
    } else {
        if (sc->flags[idx] & F_Q_TARGET) return;
        if (sc->flags[idx] & F_Q_JOIN) {
            sc->flags[idx] &= (uint8_t)~F_SKIP_JOIN; return;
        }
        sc->flags[idx] |= F_Q_JOIN; ring_push(&w->join_q, idx);
    }
}
static void enqueue_target(work_queue_t *w, uint32_t src_idx)
{
    const div_osiris_rete_node_t *src = &w->db->rete_graph[src_idx];
    uint32_t t = find_rete_index_fast(w->sc, src->target_id);
    if (t != UINT32_MAX && !(w->db->rete_graph[t].node_type == 5u && w->db->rete_graph[t].right_id == src->id))
        enqueue_idx(w, t, true);
}
static void enqueue_pos_children(work_queue_t *w, uint32_t src_idx)
{
    rete_scratch_t *sc = w->sc;
    uint32_t canon = find_rete_index_fast(sc, w->db->rete_graph[src_idx].id);
    if (canon == UINT32_MAX || (sc->flags[canon] & F_POS_SENT)) return;
    sc->flags[canon] |= F_POS_SENT;
    for (uint32_t e = sc->pos_head[canon]; e != UINT32_MAX; e = sc->pos_next[e])
        enqueue_idx(w, sc->pos_dst[e], false);
}
typedef struct {
    div_osi_rt_action_t *actions;
    uint32_t capacity;
    uint32_t count;
} action_sink_t;

static void store_action(void *user, const div_osi_rt_action_t *act)
{
    action_sink_t *sink = user;
    if (sink->actions && sink->count < sink->capacity) sink->actions[sink->count] = *act;
    ++sink->count;
}

static uint32_t run_rete_bfs(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                             const char *event_name, size_t slen, const uint8_t sdigest[32], int32_t iarg0,
                             uint32_t *active_list, uint32_t *out_steps, rete_scratch_t *sc)
{
    work_queue_t w = { .db = db, .sc = sc, .event_name = event_name,
        .target_q = { .buf = sc->target_q, .cap = sc->node_count },
        .join_q = { .buf = sc->join_q, .cap = sc->node_count } };
    uint32_t active_count = 0u, steps = 0u;
    bool matched = false;
    memset(rt->active_node_marks, 0, sizeof(rt->active_node_marks));
    for (uint32_t i = 0u; i < db->parsed_rete_count; ++i) {
        const div_osiris_rete_node_t *n = &db->rete_graph[i];
        if (node_is_event_src(n, event_name, sc->ev_fk_mask, sc->ev_empty_args, sc->ev_node_arity_mask)) {
            matched = true; bit_set(rt->active_node_marks, n->id); enqueue_target(&w, i);
        }
    }
    if (!matched) { *out_steps = 0u; return 0u; }
    for (uint32_t i = 0u; i < db->parsed_rete_count; ++i)
        if (node_is_event_src(&db->rete_graph[i], event_name, sc->ev_fk_mask, sc->ev_empty_args, sc->ev_node_arity_mask)) enqueue_pos_children(&w, i);
    while (steps < DIV_OSI_RT_MAX_STEPS) {
        uint32_t idx;
        if (w.target_q.used) {
            idx = ring_pop(&w.target_q);
            sc->flags[idx] &= (uint8_t)~F_Q_TARGET;
            if (sc->flags[idx] & F_Q_JOIN) sc->flags[idx] |= F_SKIP_JOIN;
        } else if (w.join_q.used) {
            idx = ring_pop(&w.join_q);
            sc->flags[idx] &= (uint8_t)~F_Q_JOIN;
            if (sc->flags[idx] & F_SKIP_JOIN) { sc->flags[idx] &= (uint8_t)~F_SKIP_JOIN; continue; }
        } else break;
        const div_osiris_rete_node_t *n = &db->rete_graph[idx];
        if ((sc->flags[idx] & F_DONE) || node_is_event_src(n, event_name, sc->ev_fk_mask, sc->ev_empty_args, sc->ev_node_arity_mask)) continue;
        ++steps;
        if (n->node_type == 1u || n->node_type == 2u) {
            bool bind_active = false;
            if (n->node_type == 1u) {
                if (n->name[0]) {
                    size_t plen = strlen(n->name);
                    uint8_t pdigest[32];
                    osi_ci_sha256(n->name, plen, pdigest);
                    bind_active = fact_active_for_node(rt, db, n, (uint64_t)plen, pdigest, (uint64_t)slen, sdigest, iarg0, sc->ev_is_nullary);
                }
            } else if (n->is_proc != 0u) {
                bind_active = true;
            }
            if (bind_active) {
                if (sc->flags[idx] & F_HAS_CONSUMER) invalidate_memo(sc);
                sc->flags[idx] |= (F_DONE | F_MARK);
                if (active_count < DIV_OSI_RT_MAX_STEPS) active_list[active_count++] = idx;
                bit_set(rt->active_node_marks, n->id);
                enqueue_target(&w, idx);
                enqueue_pos_children(&w, idx);
            }
            continue;
        }
        bool pass = false;
        if (n->node_type >= 3u && n->node_type <= 7u)
            pass = (!is_opaque_predicate(n) && n->node_type != 5u && !n->left_id && !n->right_id) ||
                   eval_node_tri(rt, db, idx, event_name, slen, sdigest, iarg0, sc) == TRI_TRUE;
        if (sc->eval_overflow) { *out_steps = steps; return DIV_OSI_RT_FIRE_OOM; }
        if (pass) {
            if (sc->flags[idx] & F_HAS_CONSUMER) invalidate_memo(sc);
            sc->flags[idx] |= (F_DONE | F_MARK);
            if (active_count < DIV_OSI_RT_MAX_STEPS) active_list[active_count++] = idx;
            bit_set(rt->active_node_marks, n->id);
            enqueue_target(&w, idx);
            enqueue_pos_children(&w, idx);
        }
    }
    bool truncated = false;
    while (w.target_q.used || w.join_q.used) {
        uint32_t idx;
        if (w.target_q.used) {
            idx = ring_pop(&w.target_q);
            sc->flags[idx] &= (uint8_t)~F_Q_TARGET;
            if (sc->flags[idx] & F_Q_JOIN) sc->flags[idx] |= F_SKIP_JOIN;
        } else {
            idx = ring_pop(&w.join_q);
            sc->flags[idx] &= (uint8_t)~F_Q_JOIN;
            if (sc->flags[idx] & F_SKIP_JOIN) { sc->flags[idx] &= (uint8_t)~F_SKIP_JOIN; continue; }
        }
        const div_osiris_rete_node_t *n = &db->rete_graph[idx];
        if ((sc->flags[idx] & F_DONE) || node_is_event_src(n, event_name, sc->ev_fk_mask, sc->ev_empty_args, sc->ev_node_arity_mask)) continue;
        truncated = true;
        break;
    }
    if (truncated) { *out_steps = steps; return DIV_OSI_RT_FIRE_OOM; }
    *out_steps = steps;
    return active_count;
}

static bool heap_less(uint32_t a, uint32_t b, const uint32_t *key)
{
    return key ? (key[a] < key[b] || (key[a] == key[b] && a < b)) : a < b;
}
static void heap_push_pos(uint32_t *heap, uint32_t *len, uint32_t val, const uint32_t *key)
{
    uint32_t i = (*len)++;
    while (i) {
        uint32_t parent = (i - 1u) / 2u;
        if (!heap_less(val, heap[parent], key)) break;
        heap[i] = heap[parent]; i = parent;
    }
    heap[i] = val;
}
static uint32_t heap_pop_pos(uint32_t *heap, uint32_t *len, const uint32_t *key)
{
    uint32_t result = heap[0], val = heap[--*len], i = 0u;
    while (i * 2u + 1u < *len) {
        uint32_t child = i * 2u + 1u;
        if (child + 1u < *len && heap_less(heap[child + 1u], heap[child], key)) ++child;
        if (!heap_less(heap[child], val, key)) break;
        heap[i] = heap[child]; i = child;
    }
    if (*len) heap[i] = val;
    return result;
}

static const char *story_action_str(const div_osiris_story_db_t *db, uint32_t off)
{
    if (!db || !db->rete_action_strings || (size_t)off >= db->rete_action_strings_len) return "";
    const char *s = db->rete_action_strings + off;
    if (!memchr(s, '\0', db->rete_action_strings_len - (size_t)off)) return "";
    return s;
}

#define DIV_OSI_BAG_MAX_UNK_ROWS 256u
#define DIV_OSI_BAG_MAX_COLS 32u
#define DIV_OSI_REL_MAX_DEPTH 32u
#define DIV_OSI_REL_MAX_OPS 262144u
#define DIV_OSI_VAL_DIGEST DIV_OSI_RT_VAL_DIGEST
typedef struct { uint8_t kind; int32_t i32; float f32; const char *str; const uint8_t *digest; uint64_t digest_len; } osi_val_t;
typedef struct { char **items; uint32_t count, cap; } osi_str_arena_t;
typedef struct { uint32_t present_mask; osi_val_t cols[DIV_OSI_BAG_MAX_COLS]; } osi_row_t;
typedef struct { osi_row_t *rows; uint32_t count, cap; osi_row_t *unk_rows; uint32_t unk_count, unk_cap; uint32_t schema_mask; bool has_schema; bool partial; uint32_t row_cap; } osi_bag_t;
typedef struct { uint8_t state; uint8_t status; uint32_t max_sub_depth; osi_bag_t bag; } rel_memo_t;
typedef struct {
    uint32_t mask;
    uint8_t state;         /* 0=empty, 1=visiting, 2=known, 3=unknown, 4=depth-limited unknown */
    uint8_t fail_depth;    /* for state==4: failed due to depth at >= fail_depth */
    uint8_t max_sub_depth; /* for state==2: max unadapted descent depth below this node */
    uint8_t pad;
} rel_mask_memo_t;
static void osi_bag_free(osi_bag_t *b) { free(b->rows); free(b->unk_rows); *b = (osi_bag_t){0}; }
static void osi_bag_clear(osi_bag_t *b) { b->count = 0u; b->unk_count = 0u; b->schema_mask = 0u; b->has_schema = false; b->partial = false; }
static bool bag_has_unk(const osi_bag_t *b) { return b->partial || b->unk_count > 0u; }
static div_osi_query_res_t bag_status(const osi_bag_t *b)
{ return b->count ? DIV_OSI_Q_TRUE : (bag_has_unk(b) ? DIV_OSI_Q_UNKNOWN : DIV_OSI_Q_FALSE); }
static void rel_bag_push_unk(osi_bag_t *b, const osi_row_t *r)
{
    if (b->partial || r->present_mask == 0u || b->unk_count >= DIV_OSI_BAG_MAX_UNK_ROWS) { b->partial = true; return; }
    if (b->unk_count == b->unk_cap) {
        uint32_t cap = b->unk_cap ? b->unk_cap * 2u : 8u;
        osi_row_t *rows = realloc(b->unk_rows, (size_t)cap * sizeof(*rows));
        if (!rows) { b->partial = true; return; }
        b->unk_rows = rows; b->unk_cap = cap;
    }
    b->unk_rows[b->unk_count++] = *r;
}
static void rel_row_bind_col(osi_row_t *r, uint32_t col, osi_val_t v)
{
    if (!(r->present_mask & (UINT32_C(1) << col)) ||
        (r->cols[col].kind == DIV_OSI_VAL_FLOAT && v.kind == DIV_OSI_VAL_INT) ||
        (r->cols[col].kind == DIV_OSI_VAL_FLOAT && !isfinite(r->cols[col].f32) &&
         v.kind == DIV_OSI_VAL_FLOAT && isfinite(v.f32)) ||
        (r->cols[col].kind == DIV_OSI_VAL_DIGEST && v.kind == DIV_OSI_VAL_STR)) {
        r->cols[col] = v; r->present_mask |= UINT32_C(1) << col;
    }
}
static bool osi_bag_push(osi_bag_t *b, const osi_row_t *r)
{
    if (b->row_cap && b->count >= b->row_cap) return false;
    if (b->count == b->cap) {
        uint32_t cap = b->cap ? (b->cap <= UINT32_MAX / 2u ? b->cap * 2u : b->count + 1u) : 8u;
        size_t bytes = (size_t)cap * sizeof(*b->rows);
        if (cap <= b->count || bytes / sizeof(*b->rows) != (size_t)cap) return false;
        osi_row_t *rows = realloc(b->rows, bytes);
        if (!rows) return false;
        b->rows = rows; b->cap = cap;
    }
    b->rows[b->count++] = *r; return true;
}
enum { REL_MODE_NEW = 0u, REL_MODE_OLD = 1u, REL_MODE_DELTA = 2u };
typedef struct {
    div_osiris_runtime_t *rt;
    const rete_scratch_t *sc;
    const div_osiris_story_db_t *db;
    const char *event_name, *sarg0;
    int32_t iarg0;
    uint64_t *rng_seed;
    osi_str_arena_t *arena;
    div_osi_rt_builtin_query_fn query_cb;
    void *query_user;
    bool *overflow;
    const uint8_t *seen;
    uint32_t inserted_slot;
    div_osi_rt_fact_t inserted_prev_fact;
    rel_memo_t *memo;
    rel_mask_memo_t *mask_memo;
    uint32_t memo_stride;
    uint32_t *eval_ops;
    uint32_t *max_depth_seen;
    uint32_t *hint_stack;
    uint32_t *hint_depth;
} osi_rel_ctx_t;

static bool rel_charge_ops(const osi_rel_ctx_t *ctx, uint32_t cost)
{
    if (ctx->eval_ops) {
        if (*ctx->eval_ops > DIV_OSI_REL_MAX_OPS || cost > DIV_OSI_REL_MAX_OPS - *ctx->eval_ops) {
            *ctx->eval_ops = DIV_OSI_REL_MAX_OPS + 1u;
            if (ctx->overflow) *ctx->overflow = true;
            return false;
        }
        *ctx->eval_ops += cost;
    }
    return true;
}
static bool rel_charge_op(const osi_rel_ctx_t *ctx) { return rel_charge_ops(ctx, 1u); }

static void osi_arena_free(osi_str_arena_t *a)
{
    for (uint32_t i = 0u; i < a->count; ++i) free(a->items[i]);
    free(a->items); *a = (osi_str_arena_t){0};
}

static void *osi_arena_dup_bytes(const osi_rel_ctx_t *ctx, const void *src, size_t len)
{
    if (!ctx->arena || (!src && len != 0u)) goto fail;
    char *copy = malloc(len ? len : 1u);
    if (!copy) goto fail;
    if (ctx->arena->count == ctx->arena->cap) {
        uint32_t cap = ctx->arena->cap ? ctx->arena->cap * 2u : 8u;
        if (cap < ctx->arena->cap || cap > UINT32_MAX / sizeof(*ctx->arena->items)) { free(copy); goto fail; }
        char **items = realloc(ctx->arena->items, (size_t)cap * sizeof(*items));
        if (!items) { free(copy); goto fail; }
        ctx->arena->items = items; ctx->arena->cap = cap;
    }
    if (len) memcpy(copy, src, len);
    ctx->arena->items[ctx->arena->count++] = copy;
    return copy;
fail:
    if (ctx->overflow) *ctx->overflow = true;
    return NULL;
}

static const char *osi_arena_dup(const osi_rel_ctx_t *ctx, const char *s)
{
    size_t len = strlen(s);
    if (len == SIZE_MAX) { if (ctx->overflow) *ctx->overflow = true; return NULL; }
    return (const char *)osi_arena_dup_bytes(ctx, s, len + 1u);
}

static bool rel_bag_push(const osi_rel_ctx_t *ctx, osi_bag_t *b, const osi_row_t *r)
{
    if (b->row_cap && b->count >= b->row_cap) {
        if (ctx->overflow) *ctx->overflow = true;
        return false;
    }
    if (!rel_charge_ops(ctx, 4u)) return false;
    if (osi_bag_push(b, r)) return true;
    if (ctx->overflow) *ctx->overflow = true;
    return false;
}

static bool builtin_is_supported(const char *name)
{
    return osi_ci_eq(name, "Time") || osi_ci_eq(name, "GlobalGetFlag") ||
        osi_ci_eq(name, "CharacterGetLevel") || osi_ci_eq(name, "CharacterLevel") ||
        osi_ci_eq(name, "CharacterGetHitpointsPercentage") ||
        osi_ci_eq(name, "IsPlayer") || osi_ci_eq(name, "IsPartyMember") ||
        osi_ci_eq(name, "IntegerSum") || osi_ci_eq(name, "IntegerSubtract") ||
        osi_ci_eq(name, "IntegerProduct") || osi_ci_eq(name, "IntegerDivide") ||
        osi_ci_eq(name, "IntegerModulo") || osi_ci_eq(name, "IntegerMin") ||
        osi_ci_eq(name, "IntegerMax") || osi_ci_eq(name, "RealSum") ||
        osi_ci_eq(name, "RealSubtract") || osi_ci_eq(name, "RealProduct") ||
        osi_ci_eq(name, "RealDivide") || osi_ci_eq(name, "RealMin") ||
        osi_ci_eq(name, "RealMax") || osi_ci_eq(name, "IntegerToReal") ||
        osi_ci_eq(name, "Real") || osi_ci_eq(name, "RealToInteger") ||
        osi_ci_eq(name, "Integer") || osi_ci_eq(name, "Random");
}

static bool db_uses_relational(const div_osiris_story_db_t *db)
{
    if (!db || !db->rete_graph || !db->parsed_rete_count) return false;
    if (db->adapter_count > 0u || db->init_db_count > 0u || db->init_fact_count > 0u || db->rete_action_arg_count > 0u) return true;
    for (uint32_t i = 0u; i < db->parsed_rete_count; ++i)
        if (db->rete_graph[i].has_relop != 0u || (db->rete_graph[i].node_type == 3u && db->rete_graph[i].name[0] && builtin_is_supported(db->rete_graph[i].name))) return true;
    return false;
}

static osi_val_t val_from_story(const div_osiris_story_db_t *db, div_osiris_val_t v)
{
    osi_val_t out = {0};
    out.kind = v.kind; out.i32 = v.i32; out.f32 = v.f32;
    out.str = v.kind == DIV_OSI_VAL_STR ? story_action_str(db, v.str_off) : NULL;
    return out;
}

static div_osi_query_res_t val_cmp(const osi_val_t *a, const osi_val_t *b, uint8_t op)
{
    int cmp;
    if ((a->kind == DIV_OSI_VAL_INT || a->kind == DIV_OSI_VAL_FLOAT) &&
        (b->kind == DIV_OSI_VAL_INT || b->kind == DIV_OSI_VAL_FLOAT)) {
        double x = a->kind == DIV_OSI_VAL_INT ? (double)a->i32 : (double)a->f32;
        double y = b->kind == DIV_OSI_VAL_INT ? (double)b->i32 : (double)b->f32;
        if (!isfinite(x) || !isfinite(y)) return DIV_OSI_Q_UNKNOWN;
        cmp = (x > y) - (x < y);
    } else if (a->kind == DIV_OSI_VAL_STR && b->kind == DIV_OSI_VAL_STR) {
        const unsigned char *x = (const unsigned char *)(a->str ? a->str : ""), *y = (const unsigned char *)(b->str ? b->str : "");
        while (*x && *y && fold(*x) == fold(*y)) { ++x; ++y; }
        cmp = (int)fold(*x) - (int)fold(*y);
    } else if ((op == 4u || op == 5u) &&
               (((a->kind == DIV_OSI_VAL_STR || a->kind == DIV_OSI_VAL_DIGEST) && (b->kind == DIV_OSI_VAL_INT || b->kind == DIV_OSI_VAL_FLOAT)) ||
                ((b->kind == DIV_OSI_VAL_STR || b->kind == DIV_OSI_VAL_DIGEST) && (a->kind == DIV_OSI_VAL_INT || a->kind == DIV_OSI_VAL_FLOAT)))) {
        return op == 4u ? DIV_OSI_Q_FALSE : DIV_OSI_Q_TRUE;
    } else if (a->kind == DIV_OSI_VAL_DIGEST && b->kind == DIV_OSI_VAL_DIGEST) {
        bool eq = a->digest_len == b->digest_len && a->digest && b->digest && memcmp(a->digest, b->digest, 32u) == 0;
        if (!eq) {
            if (op == 4u) return DIV_OSI_Q_FALSE;
            if (op == 5u) return DIV_OSI_Q_TRUE;
            return DIV_OSI_Q_UNKNOWN;
        }
        cmp = 0;
    } else if ((a->kind == DIV_OSI_VAL_DIGEST && b->kind == DIV_OSI_VAL_STR) || (b->kind == DIV_OSI_VAL_DIGEST && a->kind == DIV_OSI_VAL_STR)) {
        const osi_val_t *dv = a->kind == DIV_OSI_VAL_DIGEST ? a : b;
        const osi_val_t *sv = a->kind == DIV_OSI_VAL_STR ? a : b;
        const char *s = sv->str ? sv->str : "";
        size_t sl = strlen(s); uint8_t d[32]; osi_ci_sha256(s, sl, d);
        bool eq = (dv->digest_len == (uint64_t)sl && dv->digest && memcmp(dv->digest, d, 32u) == 0);
        if (!eq) {
            if (op == 4u) return DIV_OSI_Q_FALSE;
            if (op == 5u) return DIV_OSI_Q_TRUE;
            return DIV_OSI_Q_UNKNOWN;
        }
        cmp = 0;
    } else return DIV_OSI_Q_UNKNOWN;
    bool result;
    switch (op) {
    case 0: result = cmp < 0; break; case 1: result = cmp <= 0; break;
    case 2: result = cmp > 0; break; case 3: result = cmp >= 0; break;
    case 4: result = cmp == 0; break; case 5: result = cmp != 0; break;
    default: return DIV_OSI_Q_UNKNOWN;
    }
    return result ? DIV_OSI_Q_TRUE : DIV_OSI_Q_FALSE;
}
static bool rel_adapter_valid(const div_osiris_story_db_t *db, uint32_t id)
{
    if (!id || id > db->adapter_count || !db->adapters) return false;
    const div_osiris_adapter_t *a = &db->adapters[id - 1u];
    return a->const_offset <= db->adapter_const_count && a->const_count <= db->adapter_const_count - a->const_offset &&
           a->o2i_offset <= db->adapter_o2i_count && a->o2i_len <= db->adapter_o2i_count - a->o2i_offset &&
           (!a->const_count || db->adapter_consts) && (!a->o2i_len || db->adapter_o2i);
}

static uint32_t rel_adapter_out_mask(const div_osiris_story_db_t *db, uint32_t id)
{
    if (!rel_adapter_valid(db, id)) return 0u;
    const div_osiris_adapter_t *a = &db->adapters[id - 1u];
    uint32_t mask = 0u;
    for (uint32_t j = 0u; j < a->o2i_len; ++j) {
        uint32_t k = db->adapter_o2i[a->o2i_offset + j];
        if (k != 255u && k < DIV_OSI_BAG_MAX_COLS) mask |= UINT32_C(1) << k;
    }
    return mask;
}
static int rel_apply_adapter_row_unk(const osi_rel_ctx_t *ctx, const div_osiris_adapter_t *a,
                                     const osi_row_t *src, osi_row_t *dst)
{
    if (!a) { *dst = *src; return 1; }
    osi_row_t eff = *src;
    for (uint32_t j = 0u; j < a->const_count; ++j) {
        const div_osiris_adapter_const_t *c = &ctx->db->adapter_consts[a->const_offset + j];
        osi_val_t v = val_from_story(ctx->db, c->val);
        if (c->col >= DIV_OSI_BAG_MAX_COLS) return 0;
        if ((eff.present_mask & (UINT32_C(1) << c->col)) && val_cmp(&eff.cols[c->col], &v, 4u) == DIV_OSI_Q_FALSE) return 0;
        rel_row_bind_col(&eff, c->col, v);
    }
    *dst = (osi_row_t){0};
    for (uint32_t j = 0u; j < a->o2i_len; ++j) {
        uint32_t k = ctx->db->adapter_o2i[a->o2i_offset + j];
        if (k == 255u) continue;
        if (k >= DIV_OSI_BAG_MAX_COLS || j >= DIV_OSI_BAG_MAX_COLS) return -1;
        if (!(eff.present_mask & (UINT32_C(1) << j))) continue;
        if ((dst->present_mask & (UINT32_C(1) << k)) && val_cmp(&dst->cols[k], &eff.cols[j], 4u) == DIV_OSI_Q_FALSE) return 0;
        rel_row_bind_col(dst, k, eff.cols[j]);
    }
    return 1;
}
static int rel_apply_adapter_row(const osi_rel_ctx_t *ctx, const div_osiris_adapter_t *a,
                                 const osi_row_t *src, osi_row_t *dst)
{
    if (!a) { *dst = *src; return 1; }
    osi_row_t eff = *src;
    bool saw_unk = false;
    for (uint32_t j = 0u; j < a->const_count; ++j) {
        const div_osiris_adapter_const_t *c = &ctx->db->adapter_consts[a->const_offset + j];
        osi_val_t v = val_from_story(ctx->db, c->val);
        if (c->col >= DIV_OSI_BAG_MAX_COLS || !(src->present_mask & (UINT32_C(1) << c->col))) return 0;
        div_osi_query_res_t eq = val_cmp(&eff.cols[c->col], &v, 4u);
        if (eq == DIV_OSI_Q_FALSE) return 0;
        if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
        rel_row_bind_col(&eff, c->col, v);
    }
    *dst = (osi_row_t){0};
    for (uint32_t j = 0u; j < a->o2i_len; ++j) {
        uint32_t k = ctx->db->adapter_o2i[a->o2i_offset + j];
        if (k == 255u) continue;
        if (k >= DIV_OSI_BAG_MAX_COLS || j >= DIV_OSI_BAG_MAX_COLS) return -1;
        if (!(eff.present_mask & (UINT32_C(1) << j))) continue;
        if (dst->present_mask & (UINT32_C(1) << k)) {
            div_osi_query_res_t eq = val_cmp(&dst->cols[k], &eff.cols[j], 4u);
            if (eq == DIV_OSI_Q_FALSE) return 0;
            if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
        }
        rel_row_bind_col(dst, k, eff.cols[j]);
    }
    return saw_unk ? 2 : 1;
}
static div_osi_query_res_t rel_apply_adapter(const osi_rel_ctx_t *ctx, uint32_t id,
                                              const osi_bag_t *in, osi_bag_t *out)
{
    osi_bag_clear(out);

    if (id && !rel_adapter_valid(ctx->db, id)) return DIV_OSI_Q_UNKNOWN;
    const div_osiris_adapter_t *a = id ? &ctx->db->adapters[id - 1u] : NULL;
    if (a) { out->has_schema = true; out->schema_mask = rel_adapter_out_mask(ctx->db, id); }
    else { out->has_schema = in->has_schema; out->schema_mask = in->schema_mask; }
    for (uint32_t i = 0u; i < in->count; ++i) {
        if (!rel_charge_op(ctx)) return DIV_OSI_Q_UNKNOWN;
        osi_row_t dst;
        int result = rel_apply_adapter_row(ctx, a, &in->rows[i], &dst);
        if (result < 0 || (result == 1 && !rel_bag_push(ctx, out, &dst))) return DIV_OSI_Q_UNKNOWN;
        if (result == 2) rel_bag_push_unk(out, &dst);
    }
    if (in->partial) {
        osi_row_t any = {0}, dst;
        int result = rel_apply_adapter_row_unk(ctx, a, &any, &dst);
        if (result < 0) return DIV_OSI_Q_UNKNOWN;
        if (result > 0) rel_bag_push_unk(out, &dst);
    }
    for (uint32_t i = 0u; i < in->unk_count; ++i) {
        osi_row_t dst;
        int result = rel_apply_adapter_row_unk(ctx, a, &in->unk_rows[i], &dst);
        if (result < 0) return DIV_OSI_Q_UNKNOWN;
        if (result > 0) rel_bag_push_unk(out, &dst);
    }
    return bag_status(out);
}

static bool builtin_known_in_argc(const char *name, uint32_t *out_in_argc)
{
    if (osi_ci_eq(name, "Time")) { *out_in_argc = 0u; return true; }
    if (osi_ci_eq(name, "GetGold") || osi_ci_eq(name, "CharacterGetGold")) {
        *out_in_argc = 0u; return true;
    }
    if (osi_ci_eq(name, "CharacterHasItem") || osi_ci_eq(name, "CharacterInRegion")) {
        *out_in_argc = 2u; return true;
    }
    if (osi_ci_eq(name, "ItemInInventory") || osi_ci_eq(name, "HasItem") ||
        osi_ci_eq(name, "GetRegion") || osi_ci_eq(name, "CharacterIsDead") ||
        osi_ci_eq(name, "IsDead") || osi_ci_eq(name, "CharacterIsEnemy") ||
        osi_ci_eq(name, "ObjectIsOpen") || osi_ci_eq(name, "IsOpen") ||
        osi_ci_eq(name, "GetQuestStatus") || osi_ci_eq(name, "GetDistance") ||
        osi_ci_eq(name, "CharacterDistance")) {
        *out_in_argc = 1u; return true;
    }
    if (osi_ci_eq(name, "GlobalGetFlag") || osi_ci_eq(name, "CharacterGetLevel") ||
        osi_ci_eq(name, "CharacterLevel") || osi_ci_eq(name, "CharacterGetHitpointsPercentage") ||
        osi_ci_eq(name, "IsPlayer") || osi_ci_eq(name, "IsPartyMember")) {
        *out_in_argc = 1u; return true;
    }
    return false;
}

static bool rel_builtin_has_upstream(const div_osiris_rete_node_t *n)
{
    return n->node_type == 3u && (n->left_id != 0u || n->right_id != 0u);
}

static div_osi_query_res_t rel_pull_hint_through_adapter(const osi_rel_ctx_t *, uint32_t, const osi_row_t *, osi_row_t *);
static div_osi_query_res_t rel_eval_db_filtered(const osi_rel_ctx_t *, const div_osiris_rete_node_t *, uint32_t, const osi_row_t *, uint8_t, uint32_t, uint8_t, osi_bag_t *);
static div_osi_query_res_t rel_eval_event_filtered(const osi_rel_ctx_t *, const div_osiris_rete_node_t *, uint32_t, osi_bag_t *);
static div_osi_query_res_t rel_eval_and_node(const osi_rel_ctx_t *, const div_osiris_rete_node_t *, uint32_t, uint8_t, const osi_row_t *, bool, osi_bag_t *);
static div_osi_query_res_t rel_eval_adapted_node(const osi_rel_ctx_t *, uint32_t, uint32_t, uint8_t, uint32_t, const osi_row_t *, osi_bag_t *, osi_bag_t *);
static div_osi_query_res_t rel_eval_builtin(const osi_rel_ctx_t *, const div_osiris_rete_node_t *, uint32_t, uint8_t, const osi_row_t *, uint32_t, osi_bag_t *);

static div_osi_query_res_t rel_eval_builtin_leaf(const osi_rel_ctx_t *ctx, const div_osiris_rete_node_t *n,
                                                 const osi_row_t *pre_args, const osi_row_t *hint,
                                                 uint32_t id, osi_bag_t *out)
{
    osi_bag_clear(out);
    osi_row_t *args = calloc(1u, sizeof(*args));
    osi_row_t *result = calloc(1u, sizeof(*result));
    osi_row_t *out_args = calloc(1u, sizeof(*out_args));
    div_osi_rt_val_t *cb_in = NULL, *cb_out = NULL;
    if (!args || !result || !out_args) { if (ctx->overflow) *ctx->overflow = true; free(args); free(result); free(out_args); return DIV_OSI_Q_UNKNOWN; }
    if (pre_args) *args = *pre_args;
    div_osi_query_res_t status = DIV_OSI_Q_UNKNOWN;
    const div_osiris_adapter_t *a = NULL;
    bool adapter_applied = false;
    bool saw_unk = false;
    if (id) {
        if (!rel_adapter_valid(ctx->db, id)) goto done;
        a = &ctx->db->adapters[id - 1u];
        for (uint32_t j = 0u; j < a->const_count; ++j) {
            const div_osiris_adapter_const_t *c = &ctx->db->adapter_consts[a->const_offset + j];
            if (c->col >= DIV_OSI_BAG_MAX_COLS) goto done;
            osi_val_t cv = val_from_story(ctx->db, c->val);
            if (args->present_mask & (UINT32_C(1) << c->col)) {
                div_osi_query_res_t eq = val_cmp(&args->cols[c->col], &cv, 4u);
                if (eq == DIV_OSI_Q_FALSE) { status = eq; goto done; }
                if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
            }
            rel_row_bind_col(args, c->col, cv);
        }
        for (uint32_t j = 0u; j < a->o2i_len; ++j) {
            uint32_t k = ctx->db->adapter_o2i[a->o2i_offset + j];
            if (k == 255u) continue;
            if (j >= DIV_OSI_BAG_MAX_COLS || k >= DIV_OSI_BAG_MAX_COLS) goto done;
            if (hint && (hint->present_mask & (UINT32_C(1) << k))) {
                if (args->present_mask & (UINT32_C(1) << j)) {
                    div_osi_query_res_t eq = val_cmp(&args->cols[j], &hint->cols[k], 4u);
                    if (eq == DIV_OSI_Q_FALSE) { status = eq; goto done; }
                    if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
                }
                rel_row_bind_col(args, j, hint->cols[k]);
            }
        }
        osi_row_t vars = {0};
        for (uint32_t j = 0u; j < a->o2i_len; ++j) {
            uint32_t k = ctx->db->adapter_o2i[a->o2i_offset + j];
            if (k == 255u || !(args->present_mask & (UINT32_C(1) << j))) continue;
            if (vars.present_mask & (UINT32_C(1) << k)) {
                div_osi_query_res_t eq = val_cmp(&vars.cols[k], &args->cols[j], 4u);
                if (eq == DIV_OSI_Q_FALSE) { status = eq; goto done; }
                if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
            }
            rel_row_bind_col(&vars, k, args->cols[j]);
        }
        for (uint32_t j = 0u; j < a->o2i_len; ++j) {
            uint32_t k = ctx->db->adapter_o2i[a->o2i_offset + j];
            if (k != 255u && (vars.present_mask & (UINT32_C(1) << k))) {
                rel_row_bind_col(args, j, vars.cols[k]);
            }
        }
        adapter_applied = true;
    } else if (hint) {
        for (uint32_t j = 0u; j < DIV_OSI_BAG_MAX_COLS; ++j) {
            if (!(hint->present_mask & (UINT32_C(1) << j))) continue;
            if (args->present_mask & (UINT32_C(1) << j)) {
                div_osi_query_res_t eq = val_cmp(&args->cols[j], &hint->cols[j], 4u);
                if (eq == DIV_OSI_Q_FALSE) { status = eq; goto done; }
                if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
            }
            rel_row_bind_col(args, j, hint->cols[j]);
        }
    }
    *out_args = *args;
    const char *name = n->name;
    bool integer = osi_ci_eq(name, "IntegerSum") || osi_ci_eq(name, "IntegerSubtract") ||
        osi_ci_eq(name, "IntegerProduct") || osi_ci_eq(name, "IntegerDivide") ||
        osi_ci_eq(name, "IntegerModulo") || osi_ci_eq(name, "IntegerMin") || osi_ci_eq(name, "IntegerMax");
    bool real = osi_ci_eq(name, "RealSum") || osi_ci_eq(name, "RealSubtract") ||
        osi_ci_eq(name, "RealProduct") || osi_ci_eq(name, "RealDivide") ||
        osi_ci_eq(name, "RealMin") || osi_ci_eq(name, "RealMax");
    bool i2r = osi_ci_eq(name, "IntegerToReal") || osi_ci_eq(name, "Real"),
         r2i = osi_ci_eq(name, "RealToInteger") || osi_ci_eq(name, "Integer");
    bool random = osi_ci_eq(name, "Random");
    bool is_math = integer || real || i2r || r2i || random;
    uint32_t start = (is_math && (args->present_mask & 1u) && args->cols[0].kind == DIV_OSI_VAL_STR &&
                      osi_ci_eq(args->cols[0].str, "FUNCTION_Math")) ? 1u : 0u;
    osi_val_t *v = &args->cols[start];
    if (is_math) {
        uint32_t need = (integer || real) ? 2u : 1u;
        if (start + need > DIV_OSI_BAG_MAX_COLS) goto done;
        for (uint32_t i = 0u; i < need; ++i)
            if (!(args->present_mask & (UINT32_C(1) << (start + i)))) goto done;
        if (integer || i2r || random) {
            for (uint32_t i = 0u; i < need; ++i) if (v[i].kind != DIV_OSI_VAL_INT) goto done;
        } else {
            for (uint32_t i = 0u; i < need; ++i)
                if ((v[i].kind != DIV_OSI_VAL_INT && v[i].kind != DIV_OSI_VAL_FLOAT) ||
                    (v[i].kind == DIV_OSI_VAL_FLOAT && !isfinite(v[i].f32))) goto done;
        }
        osi_val_t value = {0};
        if (integer || random) {
            int64_t x = v[0].i32, y = need == 2u ? v[1].i32 : 0, z;
            if (osi_ci_eq(name, "IntegerSum")) z = x + y;
            else if (osi_ci_eq(name, "IntegerSubtract")) z = x - y;
            else if (osi_ci_eq(name, "IntegerProduct")) z = x * y;
            else if (osi_ci_eq(name, "IntegerDivide")) { if (!y) goto done; z = x / y; }
            else if (osi_ci_eq(name, "IntegerModulo")) { if (!y) goto done; z = x % y; }
            else if (osi_ci_eq(name, "IntegerMin")) z = x < y ? x : y;
            else if (osi_ci_eq(name, "IntegerMax")) z = x > y ? x : y;
            else {
                if (x <= 0) goto done;
                uint64_t s = (*ctx->rng_seed += UINT64_C(0x9e3779b97f4a7c15));
                uint64_t r = s ^ (uint64_t)(uint32_t)x;
                r = (r ^ (r >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
                r = (r ^ (r >> 27)) * UINT64_C(0x94d049bb133111eb);
                z = (int64_t)((r ^ (r >> 31)) % (uint32_t)x);
            }
            if (z < INT32_MIN || z > INT32_MAX) goto done;
            value.kind = DIV_OSI_VAL_INT; value.i32 = (int32_t)z;
        } else {
            double x = v[0].kind == DIV_OSI_VAL_INT ? (double)v[0].i32 : (double)v[0].f32;
            double y = need == 2u ? (v[1].kind == DIV_OSI_VAL_INT ? (double)v[1].i32 : (double)v[1].f32) : 0.0;
            double z = x;
            if (osi_ci_eq(name, "RealSum")) z = x + y;
            else if (osi_ci_eq(name, "RealSubtract")) z = x - y;
            else if (osi_ci_eq(name, "RealProduct")) z = x * y;
            else if (osi_ci_eq(name, "RealDivide")) { if (y == 0.0) goto done; z = x / y; }
            else if (osi_ci_eq(name, "RealMin")) z = x < y ? x : y;
            else if (osi_ci_eq(name, "RealMax")) z = x > y ? x : y;
            if (!isfinite(z)) goto done;
            if (r2i) {
                if (z < INT32_MIN || z > INT32_MAX) goto done;
                value.kind = DIV_OSI_VAL_INT; value.i32 = (int32_t)z;
            } else {
                if (!isfinite(z) || fabs(z) > (double)FLT_MAX) goto done;
                value.kind = DIV_OSI_VAL_FLOAT; value.f32 = (float)z;
                if (!isfinite(value.f32)) goto done;
            }
        }
        uint32_t out_col = start + need;
        if (out_col < DIV_OSI_BAG_MAX_COLS && (args->present_mask & (UINT32_C(1) << out_col))) {
            div_osi_query_res_t eq = val_cmp(&args->cols[out_col], &value, 4u);
            if (eq == DIV_OSI_Q_FALSE) { status = eq; goto done; }
            if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
        }
        if (out_col < DIV_OSI_BAG_MAX_COLS && a && out_col < a->o2i_len) {
            uint32_t k = ctx->db->adapter_o2i[a->o2i_offset + out_col];
            if (k < DIV_OSI_BAG_MAX_COLS && hint && (hint->present_mask & (UINT32_C(1) << k))) {
                div_osi_query_res_t eq = val_cmp(&hint->cols[k], &value, 4u);
                if (eq == DIV_OSI_Q_FALSE) { status = eq; goto done; }
                if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
            }
        }
        if (out_col < DIV_OSI_BAG_MAX_COLS) { rel_row_bind_col(out_args, out_col, value); }
        if (a) {
            for (uint32_t j = out_col + 1u; j < DIV_OSI_BAG_MAX_COLS; ++j) {
                bool mapped = (a && j < a->o2i_len && ctx->db->adapter_o2i[a->o2i_offset + j] != 255u);
                if (!(pre_args && (pre_args->present_mask & (UINT32_C(1) << j))) &&
                    (mapped || (args->present_mask & (UINT32_C(1) << j)))) saw_unk = true;
            }
        }
        result->cols[0] = value; result->present_mask = 1u; status = DIV_OSI_Q_TRUE;
    } else if (ctx->query_cb) {
        uint32_t in_argc = 0u;
        if (!builtin_known_in_argc(name, &in_argc)) goto done;
        if (start + in_argc > DIV_OSI_BAG_MAX_COLS) goto done;
        for (uint32_t i = 0u; i < in_argc; ++i)
            if (!(args->present_mask & (UINT32_C(1) << (start + i)))) goto done;
        uint8_t out_argc = DIV_OSI_BAG_MAX_COLS;
        cb_in = calloc(DIV_OSI_BAG_MAX_COLS, sizeof(*cb_in));
        cb_out = calloc(DIV_OSI_BAG_MAX_COLS, sizeof(*cb_out));
        if (!cb_in || !cb_out) { if (ctx->overflow) *ctx->overflow = true; goto done; }
        for (uint32_t i = 0u; i < in_argc; ++i) {
            cb_in[i].kind = v[i].kind; cb_in[i].i32 = v[i].i32; cb_in[i].f32 = v[i].f32;
            if (v[i].kind == DIV_OSI_VAL_DIGEST) {
                if (!v[i].digest) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                memcpy(cb_in[i].digest, v[i].digest, sizeof(cb_in[i].digest));
                cb_in[i].digest_len = v[i].digest_len;
            } else if (v[i].kind == DIV_OSI_VAL_STR) {
                const char *s = v[i].str ? v[i].str : "";
                size_t sl = strlen(s);
                if (sl >= sizeof(cb_in[i].str)) {
                    cb_in[i].kind = DIV_OSI_RT_VAL_DIGEST;
                    osi_ci_sha256(s, sl, cb_in[i].digest);
                    cb_in[i].digest_len = (uint64_t)sl;
                } else {
                    memcpy(cb_in[i].str, s, sl + 1u);
                }
            }
        }
        status = ctx->query_cb(ctx->query_user, name, cb_in, (uint8_t)in_argc, cb_out, &out_argc);
        if (out_argc > DIV_OSI_BAG_MAX_COLS) { status = DIV_OSI_Q_UNKNOWN; goto done; }
        if (status == DIV_OSI_Q_TRUE) {
            for (uint32_t oi = 0u; oi < out_argc; ++oi) {
                result->cols[oi] = (osi_val_t){0};
                result->cols[oi].kind = cb_out[oi].kind;
                result->cols[oi].i32 = cb_out[oi].i32;
                result->cols[oi].f32 = cb_out[oi].f32;
                if (cb_out[oi].kind == DIV_OSI_VAL_STR) {
                    if (!memchr(cb_out[oi].str, '\0', sizeof(cb_out[oi].str))) { saw_unk = true; continue; }
                    result->cols[oi].str = osi_arena_dup(ctx, cb_out[oi].str);
                    if (!result->cols[oi].str) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                } else if (cb_out[oi].kind == DIV_OSI_VAL_DIGEST) {
                    result->cols[oi].digest = (const uint8_t *)osi_arena_dup_bytes(
                        ctx, cb_out[oi].digest, sizeof(cb_out[oi].digest));
                    if (!result->cols[oi].digest) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                    result->cols[oi].digest_len = cb_out[oi].digest_len;
                } else if (cb_out[oi].kind != DIV_OSI_VAL_INT && cb_out[oi].kind != DIV_OSI_VAL_FLOAT) {
                    saw_unk = true; continue;
                }
                result->present_mask |= UINT32_C(1) << oi;
                if (a || hint || pre_args) {
                    uint32_t j = start + in_argc + oi;
                    if (j >= DIV_OSI_BAG_MAX_COLS) { saw_unk = true; continue; }
                    if (args->present_mask & (UINT32_C(1) << j)) {
                        div_osi_query_res_t eq = val_cmp(&args->cols[j], &result->cols[oi], 4u);
                        if (eq == DIV_OSI_Q_FALSE) { status = eq; goto done; }
                        if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
                    }
                    if (a && j < a->o2i_len) {
                        uint32_t k = ctx->db->adapter_o2i[a->o2i_offset + j];
                        if (k < DIV_OSI_BAG_MAX_COLS && hint && (hint->present_mask & (UINT32_C(1) << k))) {
                            div_osi_query_res_t eq = val_cmp(&hint->cols[k], &result->cols[oi], 4u);
                            if (eq == DIV_OSI_Q_FALSE) { status = eq; goto done; }
                            if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
                        }
                    }
                    rel_row_bind_col(out_args, j, result->cols[oi]);
                }
            }
            if (a) {
                uint32_t out_end = start + in_argc + out_argc;
                for (uint32_t j = start + in_argc; j < DIV_OSI_BAG_MAX_COLS; ++j) {
                    bool mapped = (a && j < a->o2i_len && ctx->db->adapter_o2i[a->o2i_offset + j] != 255u);
                    if (j >= out_end && !(pre_args && (pre_args->present_mask & (UINT32_C(1) << j))) && (mapped || (args->present_mask & (UINT32_C(1) << j)))) {
                        saw_unk = true;
                    }
                }
            }
        }
    }
    if (status == DIV_OSI_Q_TRUE) {
        osi_row_t dst = {0};
        if (a) {
            for (uint32_t j = 0u; j < a->o2i_len; ++j) {
                uint32_t k = ctx->db->adapter_o2i[a->o2i_offset + j];
                if (k == 255u) continue;
                if (k >= DIV_OSI_BAG_MAX_COLS || j >= DIV_OSI_BAG_MAX_COLS) { saw_unk = true; continue; }
                if (!(out_args->present_mask & (UINT32_C(1) << j))) continue;
                if (dst.present_mask & (UINT32_C(1) << k)) {
                    div_osi_query_res_t eq = val_cmp(&dst.cols[k], &out_args->cols[j], 4u);
                    if (eq == DIV_OSI_Q_FALSE) { status = eq; goto done; }
                    if (eq == DIV_OSI_Q_UNKNOWN) saw_unk = true;
                }
                rel_row_bind_col(&dst, k, out_args->cols[j]);
            }
        } else dst = (hint || pre_args) ? *out_args : *result;
        status = saw_unk ? DIV_OSI_Q_UNKNOWN : (rel_bag_push(ctx, out, &dst) ? DIV_OSI_Q_TRUE : DIV_OSI_Q_UNKNOWN);
    }
    if (a) { out->has_schema = true; out->schema_mask = rel_adapter_out_mask(ctx->db, id); }
    else if (out->count > 0u) { out->has_schema = true; out->schema_mask = out->rows[0].present_mask; }
    else if (is_math) { out->has_schema = true; out->schema_mask = 1u; }
done:
    if (adapter_applied && a) { out->has_schema = true; out->schema_mask = rel_adapter_out_mask(ctx->db, id); }
    if (status == DIV_OSI_Q_UNKNOWN && adapter_applied && a && !(ctx->overflow && *ctx->overflow)) {
        osi_row_t unk_dst;
        int um = rel_apply_adapter_row_unk(ctx, a, out_args, &unk_dst);
        if (um == 0) status = DIV_OSI_Q_FALSE;
        else if (um > 0) rel_bag_push_unk(out, &unk_dst);
    }
    free(cb_in); free(cb_out); free(args); free(result); free(out_args); return status;
}

static div_osi_query_res_t rel_eval_builtin_up_child(const osi_rel_ctx_t *ctx, uint32_t up_id,
                                                     uint32_t adapter_id, uint32_t depth, uint8_t mode,
                                                     const osi_row_t *uh, osi_bag_t *raw, osi_bag_t *out)
{
    const div_osiris_story_db_t *db = ctx->db;
    if (!up_id || up_id > db->parsed_rete_count || db->rete_graph[up_id - 1u].id != up_id)
        return DIV_OSI_Q_UNKNOWN;
    const div_osiris_rete_node_t *un = &db->rete_graph[up_id - 1u];
    if (un->node_type == 1u)
        return rel_eval_db_filtered(ctx, un, adapter_id, uh, 0u, 0u, mode, out);
    if (un->node_type == 2u)
        return mode == REL_MODE_OLD ? DIV_OSI_Q_FALSE : rel_eval_event_filtered(ctx, un, adapter_id, out);
    if (un->node_type == 3u)
        return rel_eval_builtin(ctx, un, depth + 1u, mode, uh, adapter_id, out);
    return rel_eval_adapted_node(ctx, up_id, depth + 1u, mode, adapter_id, uh, raw, out);
}

static div_osi_query_res_t rel_eval_builtin(const osi_rel_ctx_t *ctx, const div_osiris_rete_node_t *n,
                                            uint32_t depth, uint8_t mode,
                                            const osi_row_t *hint, uint32_t id, osi_bag_t *out)
{
    osi_bag_clear(out);
    if (!rel_builtin_has_upstream(n)) {
        if (mode == REL_MODE_DELTA) return DIV_OSI_Q_FALSE;
        return rel_eval_builtin_leaf(ctx, n, NULL, hint, id, out);
    }
    if (ctx->eval_ops && ++(*ctx->eval_ops) > DIV_OSI_REL_MAX_OPS) {
        if (ctx->overflow) *ctx->overflow = true;
        return DIV_OSI_Q_UNKNOWN;
    }
    if (depth > DIV_OSI_REL_MAX_DEPTH) {
        if (ctx->overflow) *ctx->overflow = true;
        return DIV_OSI_Q_UNKNOWN;
    }
    if (ctx->max_depth_seen && depth > *ctx->max_depth_seen) *ctx->max_depth_seen = depth;
    bool pushed = false;
    if (ctx->hint_stack && ctx->hint_depth) {
        if (*ctx->hint_depth >= DIV_OSI_REL_MAX_DEPTH + 2u) return DIV_OSI_Q_UNKNOWN;
        for (uint32_t i = 0u; i < *ctx->hint_depth; ++i)
            if (ctx->hint_stack[i] == n->id) return DIV_OSI_Q_UNKNOWN;
        ctx->hint_stack[(*ctx->hint_depth)++] = n->id;
        pushed = true;
    }
    osi_row_t up_hint = {0};
    osi_bag_t raw = {0}, up = {0}, b_out = {0};
    div_osi_query_res_t status = DIV_OSI_Q_UNKNOWN;
    if (hint || id) {
        div_osi_query_res_t pull = rel_pull_hint_through_adapter(ctx, id, hint, &up_hint);
        if (pull != DIV_OSI_Q_TRUE) {
            if (pull == DIV_OSI_Q_UNKNOWN) {
                if (pushed) --(*ctx->hint_depth);
                return pull;
            }
            status = pull; goto b_done;
        }
    }
    const osi_row_t *uh = up_hint.present_mask ? &up_hint : NULL;
    div_osi_query_res_t up_st;
    if (!n->right_id)
        up_st = rel_eval_builtin_up_child(ctx, n->left_id, n->left_adapter_id, depth, mode, uh, &raw, &up);
    else if (!n->left_id)
        up_st = rel_eval_builtin_up_child(ctx, n->right_id, n->right_adapter_id, depth, mode, uh, &raw, &up);
    else {
        div_osiris_rete_node_t gate = *n; gate.node_type = 4u;
        up_st = rel_eval_and_node(ctx, &gate, depth, mode, uh, false, &up);
    }
    if ((ctx->overflow && *ctx->overflow) || up_st == DIV_OSI_Q_FALSE) { status = up_st; goto b_done; }
    if (up_st == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&up)) up.partial = true;
    for (uint32_t i = 0u; i < up.count; ++i) {
        if (!rel_charge_op(ctx)) goto b_done;
        osi_bag_clear(&b_out);
        div_osi_query_res_t bst = rel_eval_builtin_leaf(ctx, n, &up.rows[i], hint, id, &b_out);
        if (ctx->overflow && *ctx->overflow) goto b_done;
        for (uint32_t j = 0u; j < b_out.count; ++j)
            if (!rel_bag_push(ctx, out, &b_out.rows[j])) goto b_done;
        for (uint32_t j = 0u; j < b_out.unk_count; ++j) rel_bag_push_unk(out, &b_out.unk_rows[j]);
        if (b_out.partial || (bst == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&b_out))) out->partial = true;
    }
    for (uint32_t i = 0u; i < up.unk_count; ++i) {
        if (!rel_charge_op(ctx)) goto b_done;
        osi_bag_clear(&b_out);
        div_osi_query_res_t bst = rel_eval_builtin_leaf(ctx, n, &up.unk_rows[i], hint, id, &b_out);
        if (ctx->overflow && *ctx->overflow) goto b_done;
        if (bst != DIV_OSI_Q_FALSE) {
            for (uint32_t j = 0u; j < b_out.count; ++j) rel_bag_push_unk(out, &b_out.rows[j]);
            for (uint32_t j = 0u; j < b_out.unk_count; ++j) rel_bag_push_unk(out, &b_out.unk_rows[j]);
            if (b_out.partial || (b_out.count == 0u && b_out.unk_count == 0u)) out->partial = true;
        }
    }
    if (up.partial) {
        osi_bag_clear(&b_out);
        div_osi_query_res_t bst = rel_eval_builtin_leaf(ctx, n, NULL, hint, id, &b_out);
        if (ctx->overflow && *ctx->overflow) goto b_done;
        if (bst != DIV_OSI_Q_FALSE) out->partial = true;
    }
    status = bag_status(out);
b_done:
    if (id && rel_adapter_valid(ctx->db, id)) {
        out->has_schema = true; out->schema_mask = rel_adapter_out_mask(ctx->db, id);
    } else if (out->count > 0u) {
        out->has_schema = true; out->schema_mask = out->rows[0].present_mask;
    }
    osi_bag_free(&b_out); osi_bag_free(&raw); osi_bag_free(&up);
    if (pushed) --(*ctx->hint_depth);
    return status;
}

static div_osi_query_res_t rel_rows_match_q(const osi_row_t *a, const osi_row_t *b)
{
    uint32_t shared = a->present_mask & b->present_mask;
    bool saw_unk = false;
    for (uint32_t i = 0u; i < DIV_OSI_BAG_MAX_COLS; ++i) {
        if (!(shared & (UINT32_C(1) << i))) continue;
        div_osi_query_res_t c = val_cmp(&a->cols[i], &b->cols[i], 4u);
        if (c == DIV_OSI_Q_FALSE) return DIV_OSI_Q_FALSE;
        if (c == DIV_OSI_Q_UNKNOWN) saw_unk = true;
    }
    return saw_unk ? DIV_OSI_Q_UNKNOWN : DIV_OSI_Q_TRUE;
}

static uint32_t rel_key_hash_word(uint32_t h, uint32_t word)
{
    /* Feed each byte so upper bits also affect the bucket's low bits. */
    for (uint32_t shift = 0u; shift < 32u; shift += 8u)
        h = (h ^ ((word >> shift) & 0xFFu)) * 16777619u;
    return h;
}

static bool rel_row_key_hash(const osi_row_t *row, uint32_t key_mask, uint32_t *out_hash)
{
    uint32_t h = 2166136261u;
    for (uint32_t c = 0u; c < DIV_OSI_BAG_MAX_COLS; ++c) {
        if (!(key_mask & (UINT32_C(1) << c))) continue;
        const osi_val_t *v = &row->cols[c];
        h = rel_key_hash_word(h, c);
        if (v->kind == DIV_OSI_VAL_INT || v->kind == DIV_OSI_VAL_FLOAT) {
            double d = v->kind == DIV_OSI_VAL_INT ? (double)v->i32 : (double)v->f32;
            if (!isfinite(d)) return false;
            if (d == 0.0) d = 0.0;
            uint64_t bits;
            memcpy(&bits, &d, sizeof(bits));
            h = rel_key_hash_word(h, 1u);
            h = rel_key_hash_word(h, (uint32_t)bits);
            h = rel_key_hash_word(h, (uint32_t)(bits >> 32u));
        } else if (v->kind == DIV_OSI_VAL_STR || v->kind == DIV_OSI_VAL_DIGEST) {
            uint32_t dh;
            uint64_t len;
            if (v->kind == DIV_OSI_VAL_STR) {
                const char *s = v->str ? v->str : "";
                size_t slen = strlen(s);
                uint8_t dg[32];
                osi_ci_sha256(s, slen, dg);
                dh = digest_hash32(dg);
                len = (uint64_t)slen;
            } else {
                if (!v->digest) return false;
                dh = digest_hash32(v->digest);
                len = v->digest_len;
            }
            h = rel_key_hash_word(h, 2u);
            h = rel_key_hash_word(h, dh);
            h = rel_key_hash_word(h, (uint32_t)len);
            h = rel_key_hash_word(h, (uint32_t)(len >> 32u));
        } else {
            return false;
        }
    }
    *out_hash = h;
    return true;
}

static void rel_compact_row_by_mask(osi_row_t *r, uint32_t schema_mask)
{
    osi_row_t tmp = {0}; uint32_t k = 0u;
    for (uint32_t i = 0u; i < DIV_OSI_BAG_MAX_COLS; ++i) {
        if (!(schema_mask & (UINT32_C(1) << i))) continue;
        if (r->present_mask & (UINT32_C(1) << i)) {
            tmp.cols[k] = r->cols[i]; tmp.present_mask |= UINT32_C(1) << k;
        }
        ++k;
    }
    *r = tmp;
}
static uint32_t rel_dense_mask(uint32_t count)
{
    if (count >= 32u) return UINT32_MAX;
    return count ? (UINT32_C(1) << count) - 1u : 0u;
}
static uint32_t rel_compact_mask(uint32_t mask)
{
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < DIV_OSI_BAG_MAX_COLS; ++i)
        if (mask & (UINT32_C(1) << i)) ++count;
    return rel_dense_mask(count);
}
static uint32_t rel_bag_schema_mask(const div_osiris_story_db_t *db, uint32_t adapter_id,
                                    const osi_bag_t *b, bool *out_has)
{
    bool has = false;
    uint32_t mask = 0u;
    if (adapter_id && rel_adapter_valid(db, adapter_id)) {
        has = true; mask |= rel_adapter_out_mask(db, adapter_id);
    }
    if (b->has_schema) { has = true; mask |= b->schema_mask; }
    for (uint32_t k = 0u; k < b->count; ++k) { has = true; mask |= b->rows[k].present_mask; }
    for (uint32_t k = 0u; k < b->unk_count; ++k) { has = true; mask |= b->unk_rows[k].present_mask; }
    *out_has = has;
    return mask;
}
static void rel_join_row_raw(osi_row_t *dst, const osi_row_t *a, const osi_row_t *b)
{
    *dst = *a;
    for (uint32_t i = 0u; i < DIV_OSI_BAG_MAX_COLS; ++i)
        if (b->present_mask & (UINT32_C(1) << i)) rel_row_bind_col(dst, i, b->cols[i]);
}
static bool rel_join_row(const osi_rel_ctx_t *ctx, osi_bag_t *out,
                         const osi_row_t *a, const osi_row_t *b)
{
    osi_row_t dst; rel_join_row_raw(&dst, a, b);
    return rel_bag_push(ctx, out, &dst);
}
static void rel_emit_and_unk(osi_bag_t *out, const osi_row_t *a, const osi_row_t *b,
                             bool a_has_mask, uint32_t a_mask, bool r_has_mask, uint32_t r_mask)
{
    if (a_has_mask && r_has_mask) {
        osi_row_t u; rel_join_row_raw(&u, a, b);
        rel_bag_push_unk(out, &u);
    } else if (r_has_mask && r_mask == 0u && a->present_mask != 0u) {
        rel_bag_push_unk(out, a);
    } else if (a_has_mask && a_mask == 0u && b->present_mask != 0u) {
        rel_bag_push_unk(out, b);
    } else out->partial = true;
}
typedef struct { int32_t iarg0; uint8_t used; } osi_iarg_seen_t;
typedef struct { const uint8_t *sha; uint64_t len; uint32_t bag_idx; uint8_t used; uint8_t has_str; } osi_str_seen_t;
static osi_str_seen_t *osi_str_seen_find(osi_str_seen_t *tbl, const uint8_t sha[32], uint64_t len)
{
    uint32_t h = ((uint32_t)len ^ ((uint32_t)sha[0] | ((uint32_t)sha[1] << 8u) |
                  ((uint32_t)sha[2] << 16u) | ((uint32_t)sha[3] << 24u))) * UINT32_C(2654435761);
    h &= 2047u;
    while (tbl[h].used) {
        if (tbl[h].len == len && memcmp(tbl[h].sha, sha, 32u) == 0) return &tbl[h];
        h = (h + 1u) & 2047u;
    }
    return &tbl[h];
}
static bool osi_iarg_seen_add(osi_iarg_seen_t *tbl, int32_t v)
{
    uint32_t h = ((uint32_t)v * UINT32_C(2654435761)) & 2047u;
    while (tbl[h].used) {
        if (tbl[h].iarg0 == v) return false;
        h = (h + 1u) & 2047u;
    }
    tbl[h].used = 1u; tbl[h].iarg0 = v;
    return true;
}
static bool rel_rows_equal_exact(const osi_row_t *a, const osi_row_t *b)
{
    if (a->present_mask != b->present_mask) return false;
    for (uint32_t c = 0u; c < DIV_OSI_BAG_MAX_COLS; ++c) {
        if (!(a->present_mask & (UINT32_C(1) << c))) continue;
        uint8_t ak = a->cols[c].kind, bk = b->cols[c].kind;
        bool str_dig = (ak == DIV_OSI_VAL_STR && bk == DIV_OSI_VAL_DIGEST) ||
                       (ak == DIV_OSI_VAL_DIGEST && bk == DIV_OSI_VAL_STR);
        if (ak != bk && !str_dig) return false;
        if (val_cmp(&a->cols[c], &b->cols[c], 4u) != DIV_OSI_Q_TRUE) return false;
    }
    return true;
}
static bool rel_fact_matches_node(const div_osiris_story_db_t *db, const div_osiris_rete_node_t *n,
                                  const div_osi_rt_fact_t *f, size_t plen, const uint8_t pdigest[32])
{
    return !(f->active == FACT_INACTIVE || f->pred_len != plen || memcmp(f->pred_sha256, pdigest, 32u) ||
             (n->arity_kind == 1u && !(f->active == FACT_NULLARY ||
               (f->active == FACT_LEGACY && ((f->sarg0_len == 0u && f->iarg0 == 0) ||
                !db_has_non_nullary_node(db, n->name))))) ||
             ((n->arity_kind == 2u || (n->arity_kind == 0u && n->node_arity > 0u)) && f->active == FACT_NULLARY));
}
static int rel_tuple_in_init_db(const osi_rel_ctx_t *ctx, const div_osiris_rete_node_t *n,
                                const osi_row_t *target)
{
    const div_osiris_story_db_t *db = ctx->db;
    if (n->ref >= 1u) {
        if (n->ref > db->init_db_count || !db->init_dbs || db->init_dbs[n->ref - 1u].id != n->ref) return -1;
        const div_osiris_init_db_t *d = &db->init_dbs[n->ref - 1u];
        if (d->fact_offset > db->init_fact_count || d->fact_count > db->init_fact_count - d->fact_offset ||
            (d->fact_count && !db->init_facts)) return -1;
        for (uint32_t i = 0u; i < d->fact_count; ++i) {
            if (!rel_charge_op(ctx)) return -1;
            const div_osiris_init_fact_t *f = &db->init_facts[d->fact_offset + i];
            if (f->col_count > DIV_OSI_BAG_MAX_COLS || f->val_offset > db->init_fact_val_count ||
                f->col_count > db->init_fact_val_count - f->val_offset || (f->col_count && !db->init_fact_vals)) return -1;
            osi_row_t prev = {0};
            for (uint32_t c = 0u; c < f->col_count; ++c) {
                prev.cols[c] = val_from_story(db, db->init_fact_vals[f->val_offset + c]);
                prev.present_mask |= UINT32_C(1) << c;
            }
            if (rel_rows_equal_exact(&prev, target)) return 1;
        }
    }
    return 0;
}
typedef struct {
    uint32_t *buckets, *next;
    uint32_t nbuckets, nonfinite_head;
    bool built;
} osi_init_index_t;

static int rel_init_index_contains(const osi_rel_ctx_t *ctx, const div_osiris_rete_node_t *n,
                                   osi_init_index_t *idx, const osi_row_t *target)
{
    const div_osiris_story_db_t *db = ctx->db;
    if (n->ref < 1u) return 0;
    if (n->ref > db->init_db_count || !db->init_dbs || db->init_dbs[n->ref - 1u].id != n->ref) return -1;
    const div_osiris_init_db_t *d = &db->init_dbs[n->ref - 1u];
    if (d->fact_offset > db->init_fact_count || d->fact_count > db->init_fact_count - d->fact_offset ||
        (d->fact_count && !db->init_facts)) return -1;
    if (!idx->built) {
        if (d->fact_count == 0u) { idx->built = true; return 0; }
        uint32_t nbuckets = 2u;
        while (nbuckets < (1u << 20u) && nbuckets / 2u < d->fact_count) nbuckets *= 2u;
        idx->buckets = malloc((size_t)nbuckets * sizeof(*idx->buckets));
        idx->next = malloc((size_t)d->fact_count * sizeof(*idx->next));
        if (!idx->buckets || !idx->next) {
            free(idx->buckets); free(idx->next);
            idx->buckets = NULL; idx->next = NULL;
            if (ctx->overflow) *ctx->overflow = true;
            return -1;
        }
        memset(idx->buckets, 0xFF, (size_t)nbuckets * sizeof(*idx->buckets));
        idx->nbuckets = nbuckets;
        idx->nonfinite_head = UINT32_MAX;
        for (uint32_t fi = 0u; fi < d->fact_count; ++fi) {
            if (!rel_charge_op(ctx)) return -1;
            const div_osiris_init_fact_t *f = &db->init_facts[d->fact_offset + fi];
            if (f->col_count > DIV_OSI_BAG_MAX_COLS || f->val_offset > db->init_fact_val_count ||
                f->col_count > db->init_fact_val_count - f->val_offset || (f->col_count && !db->init_fact_vals)) return -1;
            osi_row_t prev = {0};
            for (uint32_t c = 0u; c < f->col_count; ++c) {
                prev.cols[c] = val_from_story(db, db->init_fact_vals[f->val_offset + c]);
                prev.present_mask |= UINT32_C(1) << c;
            }
            uint32_t h;
            uint32_t *head = &idx->nonfinite_head;
            if (rel_row_key_hash(&prev, prev.present_mask, &h)) {
                h = rel_key_hash_word(h, prev.present_mask);
                head = &idx->buckets[h & (nbuckets - 1u)];
            }
            idx->next[fi] = *head;
            *head = fi;
        }
        idx->built = true;
    }
    if (!idx->buckets) return 0;
    uint32_t h;
    uint32_t cur = rel_row_key_hash(target, target->present_mask, &h)
        ? idx->buckets[rel_key_hash_word(h, target->present_mask) & (idx->nbuckets - 1u)]
        : idx->nonfinite_head;
    while (cur != UINT32_MAX) {
        if (!rel_charge_op(ctx)) return -1;
        const div_osiris_init_fact_t *f = &db->init_facts[d->fact_offset + cur];
        osi_row_t prev = {0};
        for (uint32_t c = 0u; c < f->col_count; ++c) {
            prev.cols[c] = val_from_story(db, db->init_fact_vals[f->val_offset + c]);
            prev.present_mask |= UINT32_C(1) << c;
        }
        if (rel_rows_equal_exact(&prev, target)) return 1;
        cur = idx->next[cur];
    }
    return 0;
}
static int rel_delta_tuple_exists_in_old(const osi_rel_ctx_t *ctx, const div_osiris_rete_node_t *n,
                                         size_t plen, const uint8_t pdigest[32], uint32_t skip_slot,
                                         const osi_row_t *target)
{
    const div_osiris_story_db_t *db = ctx->db;
    int in_init = rel_tuple_in_init_db(ctx, n, target);
    if (in_init != 0) return in_init;
    for (uint32_t j = 0u; j < ctx->rt->fact_count; ++j) {
        const div_osi_rt_fact_t *f = &ctx->rt->facts[j];
        if (j == skip_slot) {
            if (ctx->inserted_prev_fact.active == FACT_INACTIVE) continue;
            f = &ctx->inserted_prev_fact;
        }
        if (!rel_charge_op(ctx)) return -1;
        if (!rel_fact_matches_node(db, n, f, plen, pdigest)) continue;
        osi_row_t prev = {0};
        bool empty_str_pooled = (f->sarg0_len == 0u && (f->sarg0_off == FACT_SARG0_EMPTY_STR || f->sarg0_off == FACT_SARG0_EMPTY_AND_ZERO));
        bool dual_zero = (f->sarg0_len == 0u && f->sarg0_off == FACT_SARG0_EMPTY_AND_ZERO &&
                          f->iarg0 == 0 && f->active != FACT_NULLARY &&
                          n->node_arity <= 1u && n->arity_kind != 1u);
        if (f->active == FACT_NULLARY || n->arity_kind == 1u || (f->sarg0_len == 0u && !empty_str_pooled && f->iarg0 == 0 && n->node_arity == 0u)) {
            /* Empty tuple. */
        } else if (f->sarg0_len == 0u && n->node_arity >= 2u) {
            prev.cols[0] = (osi_val_t){ .kind = DIV_OSI_VAL_STR, .str = "" };
            prev.cols[1] = (osi_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = f->iarg0 };
            prev.present_mask = 3u;
        } else if (empty_str_pooled && (f->iarg0 == 0 || n->node_arity == 0u)) {
            prev.cols[0] = (osi_val_t){ .kind = DIV_OSI_VAL_STR, .str = "" };
            prev.present_mask = 1u;
            if (n->node_arity == 0u && f->iarg0 != 0) {
                prev.cols[1] = (osi_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = f->iarg0 }; prev.present_mask |= 2u;
            }
        } else if (f->sarg0_len == 0u && (n->node_arity == 1u || (n->node_arity == 0u && f->iarg0 != 0))) {
            prev.cols[0] = (osi_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = f->iarg0 }; prev.present_mask = 1u;
        } else {
            const char *prev_str = (f == &ctx->rt->facts[j]) ? fact_stored_str(ctx->rt, j) : NULL;
            if (prev_str) {
                prev.cols[0] = (osi_val_t){ .kind = DIV_OSI_VAL_STR, .str = prev_str };
            } else {
                prev.cols[0] = (osi_val_t){ .kind = DIV_OSI_VAL_DIGEST, .digest = f->sarg0_sha256, .digest_len = f->sarg0_len };
            }
            prev.present_mask = 1u;
            if (n->node_arity >= 2u || (n->node_arity == 0u && f->iarg0 != 0)) {
                prev.cols[1] = (osi_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = f->iarg0 }; prev.present_mask |= 2u;
            }
        }
        if (rel_rows_equal_exact(&prev, target)) return 1;
        if (dual_zero) {
            prev = (osi_row_t){0};
            if (n->node_arity == 1u) {
                prev.cols[0] = (osi_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 0 };
                prev.present_mask = 1u;
            }
            if (rel_rows_equal_exact(&prev, target)) return 1;
        }
    }
    return 0;
}
static div_osi_query_res_t rel_eval_db_filtered(const osi_rel_ctx_t *ctx, const div_osiris_rete_node_t *n,
                                                 uint32_t adapter_id, const osi_row_t *hint,
                                                 uint8_t scan_mode, uint32_t cover_schema_mask, uint8_t mode, osi_bag_t *out)
{
    const div_osiris_story_db_t *db = ctx->db;
    const div_osiris_adapter_t *a = NULL;
    osi_bag_clear(out);
    if (adapter_id) {
        if (!rel_adapter_valid(db, adapter_id)) return DIV_OSI_Q_UNKNOWN;
        a = &db->adapters[adapter_id - 1u];
    }
    bool high_col_used = false;
    if (n->node_arity >= 3u && n->arity_kind != 1u) {
        if (!a) high_col_used = true;
        else {
            for (uint32_t i = 0u; i < a->const_count; ++i)
                if (db->adapter_consts[a->const_offset + i].col >= 2u) { high_col_used = true; break; }
            for (uint32_t j = 2u; !high_col_used && j < a->o2i_len; ++j)
                if (db->adapter_o2i[a->o2i_offset + j] != 255u) high_col_used = true;
        }
    }
    osi_row_t *tmp = calloc(1u, sizeof(*tmp)), *mapped = calloc(1u, sizeof(*mapped));
    osi_iarg_seen_t *seen_iarg = NULL;
    osi_str_seen_t *seen_str = NULL;
    osi_init_index_t init_idx = {0};
    div_osi_query_res_t status = DIV_OSI_Q_UNKNOWN;
    if (!tmp || !mapped) { if (ctx->overflow) *ctx->overflow = true; goto done; }
    if (mode != REL_MODE_DELTA && n->ref >= 1u) {
        if (n->ref > db->init_db_count || !db->init_dbs || db->init_dbs[n->ref - 1u].id != n->ref) goto done;
        const div_osiris_init_db_t *d = &db->init_dbs[n->ref - 1u];
        if (d->fact_offset > db->init_fact_count || d->fact_count > db->init_fact_count - d->fact_offset ||
            (d->fact_count && !db->init_facts)) goto done;
        for (uint32_t i = 0u; i < d->fact_count; ++i) {
            if (ctx->eval_ops && ++(*ctx->eval_ops) > DIV_OSI_REL_MAX_OPS) { if (ctx->overflow) *ctx->overflow = true; status = DIV_OSI_Q_UNKNOWN; goto done; }
            const div_osiris_init_fact_t *f = &db->init_facts[d->fact_offset + i];
            if (f->col_count > DIV_OSI_BAG_MAX_COLS || f->val_offset > db->init_fact_val_count ||
                f->col_count > db->init_fact_val_count - f->val_offset || (f->col_count && !db->init_fact_vals)) goto done;
            *tmp = (osi_row_t){0};
            for (uint32_t j = 0u; j < f->col_count; ++j) {
                tmp->cols[j] = val_from_story(db, db->init_fact_vals[f->val_offset + j]);
                tmp->present_mask |= UINT32_C(1) << j;
            }
            int m = rel_apply_adapter_row(ctx, a, tmp, mapped);
            if (m < 0) goto done;
            if (m == 2) {
                if (scan_mode != 2u && (!hint || rel_rows_match_q(hint, mapped) != DIV_OSI_Q_FALSE)) rel_bag_push_unk(out, mapped);
                continue;
            }
            div_osi_query_res_t hm = hint ? rel_rows_match_q(hint, mapped) : DIV_OSI_Q_TRUE;
            if (m == 1 && hm == DIV_OSI_Q_TRUE) {
                if (scan_mode == 2u) {
                    uint32_t unk_left_cols = cover_schema_mask & ~(hint ? hint->present_mask : 0u);
                    if ((mapped->present_mask & unk_left_cols) == 0u) {
                        if (!rel_bag_push(ctx, out, mapped)) goto done;
                        status = DIV_OSI_Q_TRUE; goto set_schema;
                    }
                    continue;
                }
                if (!rel_bag_push(ctx, out, mapped)) goto done;
                if (scan_mode == 1u || (n->arity_kind == 1u && f->col_count == 0u)) { status = DIV_OSI_Q_TRUE; goto set_schema; }
            } else if (m == 1 && hm == DIV_OSI_Q_UNKNOWN && scan_mode != 2u) rel_bag_push_unk(out, mapped);
        }
    }
    if (div_osiris_rt_has_fact(ctx->rt, n->name)) {
        size_t plen = strlen(n->name), cand_len = 0u;
        uint8_t pdigest[32], cand_digest[32];
        const char *cand = NULL;
        bool col0_non_str = false;
        osi_ci_sha256(n->name, plen, pdigest);
        if (a) {
            for (uint32_t i = 0u; i < a->const_count; ++i) {
                const div_osiris_adapter_const_t *c = &db->adapter_consts[a->const_offset + i];
                if (c->col == 0u) {
                    osi_val_t v = val_from_story(db, c->val);
                    if (v.kind == DIV_OSI_VAL_STR) cand = v.str;
                    else if (v.kind == DIV_OSI_VAL_INT || v.kind == DIV_OSI_VAL_FLOAT) col0_non_str = true;
                }
            }
            if (!cand && !col0_non_str && a->o2i_len > 0u) {
                uint32_t k = db->adapter_o2i[a->o2i_offset];
                if (k < DIV_OSI_BAG_MAX_COLS && hint && (hint->present_mask & (UINT32_C(1) << k))) {
                    if (hint->cols[k].kind == DIV_OSI_VAL_STR) cand = hint->cols[k].str;
                    else if (hint->cols[k].kind == DIV_OSI_VAL_INT || hint->cols[k].kind == DIV_OSI_VAL_FLOAT) col0_non_str = true;
                }
            }
        } else if (hint && (hint->present_mask & 1u)) {
            if (hint->cols[0].kind == DIV_OSI_VAL_STR) cand = hint->cols[0].str;
            else if (hint->cols[0].kind == DIV_OSI_VAL_INT || hint->cols[0].kind == DIV_OSI_VAL_FLOAT) col0_non_str = true;
        }
        if (cand) {
            cand_len = strlen(cand); osi_ci_sha256(cand, cand_len, cand_digest);
        }
        size_t delta_len = 0u;
        uint8_t delta_digest[32];
        uint32_t start_i = 0u, end_i = ctx->rt->fact_count;
        if (mode == REL_MODE_DELTA) {
            if (!ctx->sc || !node_is_event_src(n, ctx->event_name, ctx->sc->ev_fk_mask, ctx->sc->ev_empty_args, ctx->sc->ev_node_arity_mask) ||
                ctx->inserted_slot >= ctx->rt->fact_count) {
                start_i = end_i = 0u;
            } else {
                start_i = ctx->inserted_slot;
                end_i = ctx->inserted_slot + 1u;
                const div_osi_rt_fact_t *f = &ctx->rt->facts[start_i];
                if (f->sarg0_off == 0u && f->sarg0_len > 0u && ctx->sarg0 && ctx->sarg0[0]) {
                    delta_len = strlen(ctx->sarg0);
                    osi_ci_sha256(ctx->sarg0, delta_len, delta_digest);
                }
            }
        }
        for (uint32_t i = start_i; i < end_i; ++i) {
            const div_osi_rt_fact_t *f = &ctx->rt->facts[i];
            if (mode == REL_MODE_OLD && i == ctx->inserted_slot) {
                if (ctx->inserted_prev_fact.active == FACT_INACTIVE) continue;
                f = &ctx->inserted_prev_fact;
            }
            if (ctx->eval_ops && ++(*ctx->eval_ops) > DIV_OSI_REL_MAX_OPS) { if (ctx->overflow) *ctx->overflow = true; status = DIV_OSI_Q_UNKNOWN; goto done; }
            if (!rel_fact_matches_node(db, n, f, plen, pdigest)) continue;
            const char *stored_str = (f == &ctx->rt->facts[i]) ? fact_stored_str(ctx->rt, i) : NULL;
            const char *digest_str = NULL;
            if (f->sarg0_off == 0u && f->sarg0_len > 0u) {
                if (delta_len && f->sarg0_len == delta_len &&
                    !memcmp(f->sarg0_sha256, delta_digest, 32u)) digest_str = ctx->sarg0;
                else if (cand && !col0_non_str && f->sarg0_len == cand_len &&
                         !memcmp(f->sarg0_sha256, cand_digest, 32u)) digest_str = cand;
            }
            *tmp = (osi_row_t){0};
            bool empty_str_pooled = (f->sarg0_len == 0u && (f->sarg0_off == FACT_SARG0_EMPTY_STR || f->sarg0_off == FACT_SARG0_EMPTY_AND_ZERO));
            bool dual_empty_zero = (f->sarg0_len == 0u && f->sarg0_off == FACT_SARG0_EMPTY_AND_ZERO &&
                                    f->iarg0 == 0 && f->active != FACT_NULLARY &&
                                    n->node_arity <= 1u && n->arity_kind != 1u);
            if (f->active == FACT_NULLARY || n->arity_kind == 1u || (f->sarg0_len == 0u && !empty_str_pooled && f->iarg0 == 0 && n->node_arity == 0u)) {
                /* Empty tuple. */
            } else if (f->sarg0_len == 0u && n->node_arity >= 2u) {
                if (!seen_iarg) { seen_iarg = calloc(2048u, sizeof(*seen_iarg)); if (!seen_iarg) { if (ctx->overflow) *ctx->overflow = true; status = DIV_OSI_Q_UNKNOWN; goto done; } }
                if (!osi_iarg_seen_add(seen_iarg, f->iarg0)) continue;
                tmp->cols[0].kind = DIV_OSI_VAL_STR; tmp->cols[0].str = "";
                tmp->cols[1].kind = DIV_OSI_VAL_INT; tmp->cols[1].i32 = f->iarg0;
                tmp->present_mask = 3u;
            } else if (empty_str_pooled && (f->iarg0 == 0 || n->node_arity == 0u)) {
                tmp->cols[0].kind = DIV_OSI_VAL_STR; tmp->cols[0].str = "";
                tmp->present_mask = 1u;
                if (n->node_arity == 0u && f->iarg0 != 0) {
                    tmp->cols[1].kind = DIV_OSI_VAL_INT; tmp->cols[1].i32 = f->iarg0; tmp->present_mask |= 2u;
                }
            } else if (f->sarg0_len == 0u && (n->node_arity == 1u || (n->node_arity == 0u && f->iarg0 != 0))) {
                if (!seen_iarg) { seen_iarg = calloc(2048u, sizeof(*seen_iarg)); if (!seen_iarg) { if (ctx->overflow) *ctx->overflow = true; status = DIV_OSI_Q_UNKNOWN; goto done; } }
                if (!osi_iarg_seen_add(seen_iarg, f->iarg0)) continue;
                tmp->cols[0].kind = DIV_OSI_VAL_INT; tmp->cols[0].i32 = f->iarg0; tmp->present_mask = 1u;
            } else if (stored_str || digest_str) {
                tmp->cols[0].kind = DIV_OSI_VAL_STR;
                tmp->cols[0].str = stored_str ? stored_str : digest_str;
                tmp->present_mask = 1u;
                if (n->node_arity >= 2u || (n->node_arity == 0u && f->iarg0 != 0)) {
                    tmp->cols[1].kind = DIV_OSI_VAL_INT; tmp->cols[1].i32 = f->iarg0; tmp->present_mask |= 2u;
                }
            } else if (f->sarg0_off == 0u && f->sarg0_len > 0u && (cand || col0_non_str)) { continue; }
            else {
                tmp->cols[0].kind = DIV_OSI_VAL_DIGEST;
                tmp->cols[0].digest = f->sarg0_sha256;
                tmp->cols[0].digest_len = f->sarg0_len;
                tmp->present_mask = 1u;
                if (n->node_arity >= 2u || (n->node_arity == 0u && f->iarg0 != 0)) {
                    tmp->cols[1].kind = DIV_OSI_VAL_INT; tmp->cols[1].i32 = f->iarg0; tmp->present_mask |= 2u;
                }
            }
            for (int pass = 0; pass < (dual_empty_zero ? 2 : 1); ++pass) {
            osi_str_seen_t *str_entry = NULL;
            if (pass == 0 && n->node_arity == 1u && n->arity_kind != 1u && f->active != FACT_NULLARY &&
                (tmp->cols[0].kind == DIV_OSI_VAL_STR || tmp->cols[0].kind == DIV_OSI_VAL_DIGEST)) {
                if (!seen_str) { seen_str = calloc(2048u, sizeof(*seen_str)); if (!seen_str) { if (ctx->overflow) *ctx->overflow = true; status = DIV_OSI_Q_UNKNOWN; goto done; } }
                osi_str_seen_t *se = osi_str_seen_find(seen_str, f->sarg0_sha256, f->sarg0_len);
                if (se->used) {
                    if (!se->has_str && tmp->cols[0].kind == DIV_OSI_VAL_STR && se->bag_idx < out->count) {
                        int um = rel_apply_adapter_row(ctx, a, tmp, mapped);
                        if (um < 0) goto done;
                        if (um == 1 && (!hint || rel_rows_match_q(hint, mapped) == DIV_OSI_Q_TRUE)) {
                            out->rows[se->bag_idx] = *mapped; se->has_str = 1u;
                        }
                    }
                    continue;
                }
                se->used = 1u; se->sha = f->sarg0_sha256; se->len = f->sarg0_len;
                se->has_str = (tmp->cols[0].kind == DIV_OSI_VAL_STR) ? 1u : 0u;
                se->bag_idx = UINT32_MAX; str_entry = se;
            }
            if (pass == 1) {
                *tmp = (osi_row_t){0};
                if (n->node_arity == 1u) {
                    if (!seen_iarg) { seen_iarg = calloc(2048u, sizeof(*seen_iarg)); if (!seen_iarg) { if (ctx->overflow) *ctx->overflow = true; status = DIV_OSI_Q_UNKNOWN; goto done; } }
                    if (!osi_iarg_seen_add(seen_iarg, 0)) continue;
                    tmp->cols[0].kind = DIV_OSI_VAL_INT; tmp->cols[0].i32 = 0;
                    tmp->present_mask = 1u;
                }
            }
            if (high_col_used && f->active != FACT_NULLARY && n->arity_kind != 1u) {
                int m = rel_apply_adapter_row_unk(ctx, a, tmp, mapped);
                if (m < 0) goto done;
                if (m > 0 && scan_mode != 2u && (!hint || rel_rows_match_q(hint, mapped) != DIV_OSI_Q_FALSE)) {
                    if (mode == REL_MODE_DELTA) {
                        int dup_old = rel_delta_tuple_exists_in_old(ctx, n, plen, pdigest, i, tmp);
                        if (dup_old < 0) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                        if (dup_old > 0) continue;
                    } else if (n->ref >= 1u && scan_mode == 0u) {
                        int in_init = rel_init_index_contains(ctx, n, &init_idx, tmp);
                        if (in_init < 0) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                        if (in_init > 0) continue;
                    }
                    rel_bag_push_unk(out, mapped);
                }
                continue;
            }
            int m = rel_apply_adapter_row(ctx, a, tmp, mapped);
            if (m < 0) goto done;
            if (m == 0) continue;
            div_osi_query_res_t hm = hint ? rel_rows_match_q(hint, mapped) : DIV_OSI_Q_TRUE;
            if (hm == DIV_OSI_Q_FALSE) continue;
            if (m == 1 && hm == DIV_OSI_Q_TRUE && scan_mode == 2u) {
                uint32_t unk_left_cols = cover_schema_mask & ~(hint ? hint->present_mask : 0u);
                if ((mapped->present_mask & unk_left_cols) != 0u) continue;
            }
            if (mode == REL_MODE_DELTA) {
                int dup_old = rel_delta_tuple_exists_in_old(ctx, n, plen, pdigest, i, tmp);
                if (dup_old < 0) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                if (dup_old > 0) continue;
            } else if (n->ref >= 1u && scan_mode == 0u) {
                int in_init = rel_init_index_contains(ctx, n, &init_idx, tmp);
                if (in_init < 0) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                if (in_init > 0) continue;
            }
            if (m == 2) {
                if (scan_mode != 2u) rel_bag_push_unk(out, mapped);
                continue;
            }
            if (hm == DIV_OSI_Q_TRUE) {
                if (scan_mode == 2u) {
                    if (!rel_bag_push(ctx, out, mapped)) goto done;
                    status = DIV_OSI_Q_TRUE; goto set_schema;
                }
                if (!rel_bag_push(ctx, out, mapped)) goto done;
                if (str_entry && out->count > 0u) str_entry->bag_idx = out->count - 1u;
                if (scan_mode == 1u || n->arity_kind == 1u) { status = DIV_OSI_Q_TRUE; goto set_schema; }
            } else if (hm == DIV_OSI_Q_UNKNOWN && scan_mode != 2u) rel_bag_push_unk(out, mapped);
            }
        }
    }
    status = bag_status(out);
set_schema:
    if (!(ctx->overflow && *ctx->overflow)) {
        if (a) { out->has_schema = true; out->schema_mask = rel_adapter_out_mask(db, adapter_id); }
        else {
            bool hm = false; uint32_t sm = 0u;
            if (n->arity_kind == 1u) { hm = true; sm = 0u; }
            else if (n->node_arity > 0u && n->node_arity <= DIV_OSI_BAG_MAX_COLS) { hm = true; sm = rel_dense_mask(n->node_arity); }
            else if (n->ref >= 1u && n->ref <= db->init_db_count && db->init_dbs && db->init_dbs[n->ref - 1u].id == n->ref && db->init_dbs[n->ref - 1u].arity <= DIV_OSI_BAG_MAX_COLS) {
                hm = true; sm = rel_dense_mask(db->init_dbs[n->ref - 1u].arity);
            }
            for (uint32_t k = 0u; k < out->count; ++k) { hm = true; sm |= out->rows[k].present_mask; }
            for (uint32_t k = 0u; k < out->unk_count; ++k) { hm = true; sm |= out->unk_rows[k].present_mask; }
            out->has_schema = hm; out->schema_mask = sm;
        }
    }
done:
    free(init_idx.buckets); free(init_idx.next);
    free(seen_str); free(seen_iarg); free(tmp); free(mapped); return status;
}
static div_osi_query_res_t rel_eval_event_filtered(const osi_rel_ctx_t *ctx,
                                                   const div_osiris_rete_node_t *n,
                                                   uint32_t adapter_id, osi_bag_t *out)
{
    const div_osiris_story_db_t *db = ctx->db;
    osi_bag_clear(out);
    if (n->is_proc || !osi_ci_eq(n->name, ctx->event_name)) return DIV_OSI_Q_FALSE;
    if (ctx->sc && !node_is_event_src(n, ctx->event_name, ctx->sc->ev_fk_mask, ctx->sc->ev_empty_args, ctx->sc->ev_node_arity_mask)) return DIV_OSI_Q_FALSE;
    if (adapter_id && !rel_adapter_valid(db, adapter_id)) return DIV_OSI_Q_UNKNOWN;
    const div_osiris_adapter_t *a = adapter_id ? &db->adapters[adapter_id - 1u] : NULL;
    osi_row_t r = {0};
    if (n->arity_kind != 1u) {
        if (n->node_arity >= 2u) {
            r.cols[0].kind = DIV_OSI_VAL_STR; r.cols[0].str = ctx->sarg0 ? ctx->sarg0 : "";
            r.cols[1].kind = DIV_OSI_VAL_INT; r.cols[1].i32 = ctx->iarg0;
            r.present_mask = 3u;
        } else if (ctx->sarg0 && (ctx->sarg0[0] || (n->node_arity == 0u && ctx->iarg0 != 0) || ((n->node_arity == 1u || n->arity_kind == 2u) && ctx->iarg0 == 0))) {
            r.cols[0].kind = DIV_OSI_VAL_STR; r.cols[0].str = ctx->sarg0;
            r.present_mask = 1u;
            if (n->node_arity == 0u && ctx->iarg0 != 0) {
                r.cols[1].kind = DIV_OSI_VAL_INT; r.cols[1].i32 = ctx->iarg0;
                r.present_mask |= 2u;
            }
        } else if (n->node_arity == 1u || (n->node_arity == 0u && ctx->iarg0 != 0)) {
            r.cols[0].kind = DIV_OSI_VAL_INT; r.cols[0].i32 = ctx->iarg0;
            r.present_mask = 1u;
        }
    }
    bool high_col_used = false;
    if (n->arity_kind != 1u && n->node_arity >= 3u) {
        if (!a) high_col_used = true;
        else {
            for (uint32_t j = 0u; j < a->const_count; ++j)
                if (db->adapter_consts[a->const_offset + j].col >= 2u) { high_col_used = true; break; }
            for (uint32_t j = 2u; !high_col_used && j < a->o2i_len; ++j)
                if (db->adapter_o2i[a->o2i_offset + j] != 255u) high_col_used = true;
        }
    }
    if (high_col_used) {
        if (!a) {
            if (n->node_arity <= DIV_OSI_BAG_MAX_COLS) {
                out->has_schema = true;
                out->schema_mask = rel_dense_mask(n->node_arity);
                rel_bag_push_unk(out, &r);
            } else {
                out->partial = true;
            }
            return DIV_OSI_Q_UNKNOWN;
        }
        osi_row_t dst;
        int m = rel_apply_adapter_row_unk(ctx, a, &r, &dst);
        if (m < 0) return DIV_OSI_Q_UNKNOWN;
        if (m == 0) return DIV_OSI_Q_FALSE;
        out->has_schema = true; out->schema_mask = rel_adapter_out_mask(db, adapter_id);
        rel_bag_push_unk(out, &dst);
        return DIV_OSI_Q_UNKNOWN;
    }
    osi_row_t dst;
    int m = rel_apply_adapter_row(ctx, a, &r, &dst);
    if (m < 0) return DIV_OSI_Q_UNKNOWN;
    if (m == 0) return DIV_OSI_Q_FALSE;
    out->has_schema = true; out->schema_mask = a ? rel_adapter_out_mask(db, adapter_id) : dst.present_mask;
    if (m == 2) rel_bag_push_unk(out, &dst);
    else if (!rel_bag_push(ctx, out, &dst)) return DIV_OSI_Q_UNKNOWN;
    return bag_status(out);
}
typedef struct { bool left_has, right_has; uint32_t left_mask, right_mask; } osi_join_meta_t;
static div_osi_query_res_t rel_eval_node(const osi_rel_ctx_t *ctx, uint32_t id,
                                         uint32_t depth, uint8_t mode, const osi_row_t *hint, osi_bag_t *out);

static void rel_merge_missing_hint(osi_row_t *dst, const osi_row_t *primary, const osi_row_t *fallback)
{
    *dst = *primary;
    if (!fallback) return;
    for (uint32_t c = 0u; c < DIV_OSI_BAG_MAX_COLS; ++c) {
        uint32_t bit = UINT32_C(1) << c;
        if ((primary->present_mask & bit) || !(fallback->present_mask & bit)) continue;
        const osi_val_t *v = &fallback->cols[c];
        if (v->kind != DIV_OSI_VAL_FLOAT || isfinite(v->f32)) rel_row_bind_col(dst, c, *v);
    }
}

static void rel_uncompact_hint_by_mask(osi_row_t *dst, const osi_row_t *src, uint32_t schema_mask)
{
    *dst = (osi_row_t){0};
    uint32_t k = 0u;
    for (uint32_t i = 0u; i < DIV_OSI_BAG_MAX_COLS; ++i) {
        if (!(schema_mask & (UINT32_C(1) << i))) continue;
        if (src->present_mask & (UINT32_C(1) << k)) {
            const osi_val_t *v = &src->cols[k];
            if (v->kind != DIV_OSI_VAL_FLOAT || isfinite(v->f32)) rel_row_bind_col(dst, i, *v);
        }
        ++k;
    }
}

static div_osi_query_res_t rel_pull_hint_through_adapter(const osi_rel_ctx_t *ctx, uint32_t adapter_id,
                                                        const osi_row_t *parent_hint, osi_row_t *child_hint)
{
    *child_hint = (osi_row_t){0};
    if (!adapter_id) {
        rel_merge_missing_hint(child_hint, child_hint, parent_hint);
        return DIV_OSI_Q_TRUE;
    }
    const div_osiris_story_db_t *db = ctx->db;
    if (!rel_adapter_valid(db, adapter_id)) return DIV_OSI_Q_UNKNOWN;
    const div_osiris_adapter_t *a = &db->adapters[adapter_id - 1u];
    for (uint32_t i = 0u; i < a->const_count; ++i) {
        const div_osiris_adapter_const_t *c = &db->adapter_consts[a->const_offset + i];
        if (c->col >= DIV_OSI_BAG_MAX_COLS) return DIV_OSI_Q_UNKNOWN;
        osi_val_t v = val_from_story(db, c->val);
        if ((child_hint->present_mask & (UINT32_C(1) << c->col)) &&
            val_cmp(&child_hint->cols[c->col], &v, 4u) == DIV_OSI_Q_FALSE) return DIV_OSI_Q_FALSE;
        if (v.kind != DIV_OSI_VAL_FLOAT || isfinite(v.f32)) rel_row_bind_col(child_hint, c->col, v);
    }
    uint32_t len = a->o2i_len < DIV_OSI_BAG_MAX_COLS ? a->o2i_len : DIV_OSI_BAG_MAX_COLS;
    osi_row_t vars = {0};
    for (uint32_t j = 0u; j < len; ++j) {
        uint32_t k = db->adapter_o2i[a->o2i_offset + j];
        if (k == 255u || k >= DIV_OSI_BAG_MAX_COLS) continue;
        uint32_t bit = UINT32_C(1) << k;
        if (parent_hint && (parent_hint->present_mask & bit)) {
            const osi_val_t *v = &parent_hint->cols[k];
            if ((child_hint->present_mask & (UINT32_C(1) << j)) &&
                val_cmp(&child_hint->cols[j], v, 4u) == DIV_OSI_Q_FALSE) return DIV_OSI_Q_FALSE;
            if (v->kind != DIV_OSI_VAL_FLOAT || isfinite(v->f32)) rel_row_bind_col(child_hint, j, *v);
        }
        if (!(child_hint->present_mask & (UINT32_C(1) << j))) continue;
        const osi_val_t *v = &child_hint->cols[j];
        if ((vars.present_mask & bit) && val_cmp(&vars.cols[k], v, 4u) == DIV_OSI_Q_FALSE)
            return DIV_OSI_Q_FALSE;
        rel_row_bind_col(&vars, k, *v);
    }
    for (uint32_t j = 0u; j < len; ++j) {
        uint32_t k = db->adapter_o2i[a->o2i_offset + j];
        if (k < DIV_OSI_BAG_MAX_COLS && (vars.present_mask & (UINT32_C(1) << k)))
            rel_row_bind_col(child_hint, j, vars.cols[k]);
    }
    return DIV_OSI_Q_TRUE;
}

static int rel_adapter_col0_math_state(const div_osiris_story_db_t *db, uint32_t adapter_id)
{
    if (!rel_adapter_valid(db, adapter_id)) return -1;
    const div_osiris_adapter_t *a = &db->adapters[adapter_id - 1u];
    for (uint32_t i = 0u; i < a->const_count; ++i) {
        const div_osiris_adapter_const_t *c = &db->adapter_consts[a->const_offset + i];
        if (c->col == 0u) {
            return (c->val.kind == DIV_OSI_VAL_STR &&
                    osi_ci_eq(story_action_str(db, c->val.str_off), "FUNCTION_Math")) ? 1 : 0;
        }
    }
    return -1;
}

static uint32_t rel_math_builtin_cols(const char *name)
{
    if (osi_ci_eq(name, "IntegerSum") || osi_ci_eq(name, "IntegerSubtract") ||
        osi_ci_eq(name, "IntegerProduct") || osi_ci_eq(name, "IntegerDivide") ||
        osi_ci_eq(name, "IntegerModulo") || osi_ci_eq(name, "IntegerMin") ||
        osi_ci_eq(name, "IntegerMax") || osi_ci_eq(name, "RealSum") ||
        osi_ci_eq(name, "RealSubtract") || osi_ci_eq(name, "RealProduct") ||
        osi_ci_eq(name, "RealDivide") || osi_ci_eq(name, "RealMin") ||
        osi_ci_eq(name, "RealMax")) return 3u;
    if (osi_ci_eq(name, "IntegerToReal") || osi_ci_eq(name, "Real") ||
        osi_ci_eq(name, "RealToInteger") || osi_ci_eq(name, "Integer") ||
        osi_ci_eq(name, "Random")) return 2u;
    return 0u;
}

static uint32_t rel_node_static_mask(const osi_rel_ctx_t *ctx, const div_osiris_story_db_t *db,
                                     uint32_t node_id, uint32_t adapter_id, uint32_t peer_adapter_id,
                                     const osi_row_t *hint, uint32_t depth,
                                     bool *out_ok, bool *out_hit_depth, uint32_t *out_sub_depth)
{
    if (adapter_id) {
        *out_ok = rel_adapter_valid(db, adapter_id);
        return *out_ok ? rel_adapter_out_mask(db, adapter_id) : 0u;
    }
    if (depth > DIV_OSI_REL_MAX_DEPTH) {
        if (out_hit_depth) *out_hit_depth = true;
        *out_ok = false;
        return 0u;
    }
    const div_osiris_rete_node_t *n = (node_id >= 1u && node_id <= db->parsed_rete_count &&
                                       db->rete_graph[node_id - 1u].id == node_id)
        ? &db->rete_graph[node_id - 1u] : NULL;
    if (!n) { *out_ok = false; return 0u; }
    if (n->node_type == 1u || n->node_type == 2u) {
        if (n->arity_kind == 1u) { *out_ok = true; return 0u; }
        if (n->node_arity > 0u && n->node_arity <= DIV_OSI_BAG_MAX_COLS) {
            *out_ok = true; return rel_dense_mask(n->node_arity);
        }
        if (n->node_type == 1u && n->ref >= 1u && n->ref <= db->init_db_count && db->init_dbs &&
            db->init_dbs[n->ref - 1u].id == n->ref &&
            db->init_dbs[n->ref - 1u].arity <= DIV_OSI_BAG_MAX_COLS) {
            *out_ok = true; return rel_dense_mask(db->init_dbs[n->ref - 1u].arity);
        }
        *out_ok = false; return 0u;
    }
    if (n->node_type == 3u) {
        uint32_t cols = rel_math_builtin_cols(n->name);
        if (cols > 0u) {
            int state = rel_adapter_col0_math_state(db, peer_adapter_id);
            if (state >= 0) { *out_ok = true; return rel_dense_mask(cols + (uint32_t)state); }
            if (hint && (hint->present_mask & 1u)) {
                bool math_tag = (hint->cols[0].kind == DIV_OSI_VAL_STR &&
                                 osi_ci_eq(hint->cols[0].str, "FUNCTION_Math"));
                *out_ok = true; return rel_dense_mask(cols + (math_tag ? 1u : 0u));
            }
        }
        *out_ok = false; return 0u;
    }
    if (n->node_type != 4u && n->node_type != 5u && n->node_type != 6u) {
        *out_ok = false; return 0u;
    }
    rel_mask_memo_t *entry = (ctx && ctx->mask_memo) ? &ctx->mask_memo[node_id - 1u] : NULL;
    if (entry) {
        if (entry->state == 1u) { *out_ok = false; return 0u; }
        if (entry->state == 2u) {
            if (entry->max_sub_depth > DIV_OSI_REL_MAX_DEPTH - depth) {
                if (out_hit_depth) *out_hit_depth = true;
                *out_ok = false;
                return 0u;
            }
            if (out_sub_depth) *out_sub_depth = entry->max_sub_depth;
            *out_ok = true;
            return entry->mask;
        }
        if (entry->state == 3u) { *out_ok = false; return 0u; }
        if (entry->state == 4u && depth >= entry->fail_depth) {
            if (out_hit_depth) *out_hit_depth = true;
            *out_ok = false;
            return 0u;
        }
    }
    if (ctx && !rel_charge_op(ctx)) { *out_ok = false; return 0u; }
    uint8_t prev_state = entry ? entry->state : 0u;
    uint8_t prev_fail_depth = entry ? entry->fail_depth : 0u;
    if (entry) entry->state = 1u;
    bool ok = false, hit_depth = false;
    uint32_t mask = 0u, sub_depth = 0u;
    if (n->node_type == 5u || n->node_type == 6u) {
        bool l_ok = false, l_hit = false;
        uint32_t l_sub = 0u;
        uint32_t lm = rel_node_static_mask(ctx, db, n->left_id, n->left_adapter_id, 0u,
                                           NULL, depth + 1u, &l_ok, &l_hit, &l_sub);
        if (l_ok) {
            ok = true; mask = rel_compact_mask(lm);
            sub_depth = n->left_adapter_id ? 0u : (l_sub + 1u);
        } else if (l_hit) {
            hit_depth = true;
        }
    } else {
        bool l_ok = false, l_hit = false, r_ok = false, r_hit = false;
        uint32_t l_sub = 0u, r_sub = 0u;
        uint32_t lm = rel_node_static_mask(ctx, db, n->left_id, n->left_adapter_id,
                                           n->right_adapter_id, NULL, depth + 1u, &l_ok, &l_hit, &l_sub);
        if (l_ok || l_hit) {
            uint32_t rm = rel_node_static_mask(ctx, db, n->right_id, n->right_adapter_id,
                                               n->left_adapter_id, NULL, depth + 1u, &r_ok, &r_hit, &r_sub);
            if (l_ok && r_ok) {
                ok = true; mask = rel_compact_mask(lm | rm);
                uint32_t ld = n->left_adapter_id ? 0u : (l_sub + 1u);
                uint32_t rd = n->right_adapter_id ? 0u : (r_sub + 1u);
                sub_depth = ld > rd ? ld : rd;
            } else if (r_ok || r_hit) {
                hit_depth = true;
            }
        }
    }
    if (entry) {
        if (ok) {
            entry->state = 2u; entry->mask = mask;
            entry->max_sub_depth = (uint8_t)sub_depth; entry->fail_depth = 0u;
        } else if (ctx && ctx->overflow && *ctx->overflow) {
            entry->state = prev_state; entry->fail_depth = prev_fail_depth;
        } else if (hit_depth) {
            entry->state = 4u; entry->mask = 0u;
            entry->max_sub_depth = 0u; entry->fail_depth = (uint8_t)depth;
        } else {
            entry->state = 3u; entry->mask = 0u;
            entry->max_sub_depth = 0u; entry->fail_depth = 0u;
        }
    }
    if (hit_depth && out_hit_depth) *out_hit_depth = true;
    if (ok && out_sub_depth) *out_sub_depth = sub_depth;
    *out_ok = ok;
    return mask;
}

static div_osi_query_res_t rel_eval_adapted_node(const osi_rel_ctx_t *ctx, uint32_t id, uint32_t depth,
                                                uint8_t mode, uint32_t adapter_id, const osi_row_t *hint,
                                                osi_bag_t *raw, osi_bag_t *out)
{
    osi_row_t child_hint = {0};
    if (hint) {
        div_osi_query_res_t pull = rel_pull_hint_through_adapter(ctx, adapter_id, hint, &child_hint);
        if (pull != DIV_OSI_Q_TRUE) return pull;
    }
    div_osi_query_res_t status = rel_eval_node(ctx, id, depth, mode,
                                             child_hint.present_mask ? &child_hint : NULL, raw);
    if ((ctx->overflow && *ctx->overflow) || status == DIV_OSI_Q_FALSE) return status;
    if (status == DIV_OSI_Q_UNKNOWN && !bag_has_unk(raw)) raw->partial = true;
    return rel_apply_adapter(ctx, adapter_id, raw, out);
}

static div_osi_query_res_t rel_eval_join_pair(const osi_rel_ctx_t *ctx,
                                               const div_osiris_rete_node_t *n,
                                               uint32_t depth,
                                               uint8_t left_mode, uint8_t right_mode,
                                               const osi_row_t *hint,
                                               bool uncompact_hint, bool compact_output, osi_bag_t *out,
                                               osi_join_meta_t *out_meta)
{
    const div_osiris_story_db_t *db = ctx->db;
    osi_bag_t raw = {0}, left = {0}, right = {0}, right_base = {0};
    uint32_t *buckets = NULL, *next = NULL;
    div_osi_query_res_t status = DIV_OSI_Q_UNKNOWN;
    osi_row_t uncomp_hint = {0};
    bool left_valid = n->left_id >= 1u && n->left_id <= db->parsed_rete_count &&
        db->rete_graph[n->left_id - 1u].id == n->left_id;
    bool left_is_db = left_valid && db->rete_graph[n->left_id - 1u].node_type == 1u;
    bool left_is_ev = left_valid && db->rete_graph[n->left_id - 1u].node_type == 2u;
    bool left_is_builtin = left_valid && db->rete_graph[n->left_id - 1u].node_type == 3u;
    bool right_valid = (n->node_type == 4u || n->node_type == 5u) && n->right_id && n->right_id <= db->parsed_rete_count && db->rete_graph[n->right_id - 1u].id == n->right_id;
    bool builtin = right_valid && db->rete_graph[n->right_id - 1u].node_type == 3u;
    bool left_is_random = left_is_builtin && osi_ci_eq(db->rete_graph[n->left_id - 1u].name, "Random");
    bool right_is_random = builtin && osi_ci_eq(db->rete_graph[n->right_id - 1u].name, "Random");
    bool right_is_db = right_valid && db->rete_graph[n->right_id - 1u].node_type == 1u;
    bool right_is_ev = right_valid && db->rete_graph[n->right_id - 1u].node_type == 2u;
    if (!uncompact_hint && hint && hint->present_mask) uncomp_hint = *hint;
    else if (hint && hint->present_mask) {
        if (!n->left_adapter_id && (n->node_type == 5u || !n->right_adapter_id)) uncomp_hint = *hint;
        else if (n->node_type == 5u) {
            if (rel_adapter_valid(db, n->left_adapter_id))
                rel_uncompact_hint_by_mask(&uncomp_hint, hint, rel_adapter_out_mask(db, n->left_adapter_id));
        } else {
            bool l_ok = false, r_ok = false;
            uint32_t lm = rel_node_static_mask(ctx, db, n->left_id, n->left_adapter_id,
                                               n->right_adapter_id, hint, 0u, &l_ok, NULL, NULL);
            uint32_t rm = rel_node_static_mask(ctx, db, n->right_id, n->right_adapter_id,
                                               n->left_adapter_id, hint, 0u, &r_ok, NULL, NULL);
            if (ctx->overflow && *ctx->overflow) goto done;
            if (l_ok && r_ok) {
                uint32_t mask = lm | rm;
                if ((mask & (mask + 1u)) == 0u &&
                    ((!n->left_adapter_id && left_is_builtin) || (!n->right_adapter_id && builtin))) {
                    uncomp_hint = *hint;
                } else {
                    rel_uncompact_hint_by_mask(&uncomp_hint, hint, mask);
                }
            } else if (!(n->left_adapter_id && !l_ok) && !(n->right_adapter_id && !r_ok)) {
                uint32_t known = (l_ok ? lm : 0u) | (r_ok ? rm : 0u);
                if ((known & (known + 1u)) == 0u) uncomp_hint = *hint;
            }
        }
    }
    const osi_row_t *join_hint = uncomp_hint.present_mask ? &uncomp_hint : NULL;
    const osi_row_t *rhs_join_hint = (n->node_type == 4u) ? join_hint : NULL;
    bool deferred_left_random = false;
    if (left_is_db) {
        status = rel_eval_db_filtered(ctx, &db->rete_graph[n->left_id - 1u], n->left_adapter_id, join_hint, 0u, 0u, left_mode, &left);
    } else if (left_is_ev) {
        if (left_mode == REL_MODE_OLD) { status = DIV_OSI_Q_FALSE; goto done; }
        status = rel_eval_event_filtered(ctx, &db->rete_graph[n->left_id - 1u], n->left_adapter_id, &left);
    } else if (n->node_type == 4u && left_is_random && !right_is_random) {
        if (left_mode == REL_MODE_DELTA && !rel_builtin_has_upstream(&db->rete_graph[n->left_id - 1u])) { status = DIV_OSI_Q_FALSE; goto done; }
        deferred_left_random = true; left.partial = true; status = DIV_OSI_Q_UNKNOWN;
    } else if (left_is_builtin) {
        status = rel_eval_builtin(ctx, &db->rete_graph[n->left_id - 1u], depth + 1u, left_mode, join_hint, n->left_adapter_id, &left);
    } else {
        status = rel_eval_adapted_node(ctx, n->left_id, depth + 1u, left_mode, n->left_adapter_id, join_hint, &raw, &left);
    }
    if ((ctx->overflow && *ctx->overflow) || status == DIV_OSI_Q_FALSE) goto done;
    if (status == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&left)) {
        left.partial = true;
    }
    bool left_has_mask = false;
    uint32_t left_mask = rel_bag_schema_mask(db, n->left_adapter_id, &left, &left_has_mask);
    if (right_is_ev) {
        if (right_mode == REL_MODE_OLD) {
            status = DIV_OSI_Q_FALSE;
            if (n->node_type == 4u) goto done;
        } else {
            status = rel_eval_event_filtered(ctx, &db->rete_graph[n->right_id - 1u], n->right_adapter_id, &right);
            if ((ctx->overflow && *ctx->overflow) || (status == DIV_OSI_Q_FALSE && n->node_type == 4u)) goto done;
            if (status == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&right)) right.partial = true;
        }
    } else if (!builtin && !right_is_db) {
        status = rel_eval_adapted_node(ctx, n->right_id, depth + 1u, right_mode, n->right_adapter_id, rhs_join_hint, &raw, &right);
        if ((ctx->overflow && *ctx->overflow) || (status == DIV_OSI_Q_FALSE && n->node_type == 4u)) goto done;
        if (status == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&right)) right.partial = true;
    }
    bool right_has_mask = false;
    uint32_t right_mask = rel_bag_schema_mask(db, n->right_adapter_id, &right, &right_has_mask);
    const osi_row_t empty_row = {0};
    uint32_t r_id = n->right_id;
    uint32_t r_ad = n->right_adapter_id;
    uint8_t r_mode = right_mode;
    bool r_is_db = right_is_db;
    bool r_is_builtin = builtin;
    bool r_is_ev = right_is_ev;
    bool swapped = false;
    bool r_db_materialized = false;
    bool left_can_hint = left_is_builtin || (!left_is_db && !left_is_ev);
    if (n->node_type == 4u && !left_is_ev && bag_has_unk(&left)) {
        if (right_is_db) {
            osi_bag_clear(&right);
            div_osi_query_res_t rstat = rel_eval_db_filtered(ctx, &db->rete_graph[n->right_id - 1u], n->right_adapter_id, join_hint, 0u, 0u, right_mode, &right);
            if ((ctx->overflow && *ctx->overflow) || rstat == DIV_OSI_Q_FALSE) { status = rstat; goto done; }
            if (rstat == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&right)) right.partial = true;
            right_mask = rel_bag_schema_mask(db, n->right_adapter_id, &right, &right_has_mask);
            if ((!right.partial || left_can_hint) && right.count > 0u && (left_can_hint || !bag_has_unk(&right) || left.count == 0u)) {
                deferred_left_random = false;
                osi_bag_t bag = left; left = right; right = bag;
                bool has_mask = left_has_mask; left_has_mask = right_has_mask; right_has_mask = has_mask;
                uint32_t mask = left_mask; left_mask = right_mask; right_mask = mask;
                r_is_db = left_is_db; r_is_builtin = left_is_builtin; r_id = n->left_id; r_ad = n->left_adapter_id;
                r_mode = left_mode;
                r_is_ev = left_is_ev; swapped = true;
            } else if (left.count > 1u) {
                r_db_materialized = true;
                status = rstat;
            } else {
                osi_bag_clear(&right);
                right_mask = rel_bag_schema_mask(db, r_ad, &right, &right_has_mask);
            }
        } else if (builtin && (!right_is_random || (left_can_hint && left.count == 0u))) {
            osi_bag_clear(&right);
            div_osi_query_res_t rstat = rel_eval_builtin(ctx, &db->rete_graph[n->right_id - 1u], depth + 1u, right_mode, join_hint, n->right_adapter_id, &right);
            if ((ctx->overflow && *ctx->overflow) || rstat == DIV_OSI_Q_FALSE) { status = rstat; goto done; }
            if (rstat == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&right)) right.partial = true;
            right_mask = rel_bag_schema_mask(db, n->right_adapter_id, &right, &right_has_mask);
            if ((!right.partial || left_can_hint) && right.count > 0u && (left_can_hint || !bag_has_unk(&right))) {
                deferred_left_random = false;
                osi_bag_t bag = left; left = right; right = bag;
                bool has_mask = left_has_mask; left_has_mask = right_has_mask; right_has_mask = has_mask;
                uint32_t mask = left_mask; left_mask = right_mask; right_mask = mask;
                r_is_db = left_is_db; r_is_builtin = left_is_builtin; r_id = n->left_id; r_ad = n->left_adapter_id;
                r_mode = left_mode;
                r_is_ev = left_is_ev; swapped = true;
            } else {
                osi_bag_clear(&right);
                right_mask = rel_bag_schema_mask(db, r_ad, &right, &right_has_mask);
            }
        } else if (!builtin && (left_can_hint ? (right.count > 0u || !right.partial) : (!right.partial && (right.count > 0u || left.count == 0u)))) {
            deferred_left_random = false;
            osi_bag_t bag = left; left = right; right = bag;
            bool has_mask = left_has_mask; left_has_mask = right_has_mask; right_has_mask = has_mask;
            uint32_t mask = left_mask; left_mask = right_mask; right_mask = mask;
            r_is_db = left_is_db; r_is_builtin = left_is_builtin; r_id = n->left_id; r_ad = n->left_adapter_id;
            r_mode = left_mode;
            r_is_ev = left_is_ev; swapped = true;
        }
    }

    bool right_needs_hint = !r_is_db && !r_is_builtin && !r_is_ev && bag_has_unk(&right);
    if (right_needs_hint) {
        right_base = right;
        right = (osi_bag_t){0};
    }

    if (deferred_left_random) {
        osi_bag_clear(&left);
        status = rel_eval_builtin(ctx, &db->rete_graph[n->left_id - 1u], depth + 1u, left_mode, join_hint, n->left_adapter_id, &left);
        if ((ctx->overflow && *ctx->overflow) || status == DIV_OSI_Q_FALSE) goto done;
        if (status == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&left)) left.partial = true;
        left_mask = rel_bag_schema_mask(db, n->left_adapter_id, &left, &left_has_mask);
    }

    uint32_t r_math_cols = (n->node_type == 4u && !rhs_join_hint && hint && hint->present_mask &&
                           r_is_builtin && !r_ad && left_has_mask)
        ? rel_math_builtin_cols(db->rete_graph[r_id - 1u].name) : 0u;
    if (r_math_cols > 0u) {
        uint32_t math_mask = 0u;
        for (uint32_t k = 0u; k < left.count; ++k) {
            const osi_val_t *c0 = (left.rows[k].present_mask & 1u) ? &left.rows[k].cols[0]
                : ((hint->present_mask & 1u) ? &hint->cols[0] : NULL);
            bool tagged = c0 && c0->kind == DIV_OSI_VAL_STR && osi_ci_eq(c0->str, "FUNCTION_Math");
            math_mask |= rel_dense_mask(r_math_cols + (tagged ? 1u : 0u));
        }
        if (!math_mask && (hint->present_mask & 1u)) {
            bool tagged = hint->cols[0].kind == DIV_OSI_VAL_STR &&
                          osi_ci_eq(hint->cols[0].str, "FUNCTION_Math");
            math_mask = rel_dense_mask(r_math_cols + (tagged ? 1u : 0u));
        }
        if (math_mask) {
            rel_uncompact_hint_by_mask(&uncomp_hint, hint, left_mask | math_mask);
            rhs_join_hint = uncomp_hint.present_mask ? &uncomp_hint : NULL;
        }
    }

    if (r_is_db && left.count > 1u && !r_db_materialized) {
        status = rel_eval_db_filtered(ctx, &db->rete_graph[r_id - 1u], r_ad, rhs_join_hint,
                                      0u, 0u, r_mode, &right);
        if ((ctx->overflow && *ctx->overflow) || (status == DIV_OSI_Q_FALSE && n->node_type == 4u)) goto done;
        if (status == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&right)) right.partial = true;
        right_mask = rel_bag_schema_mask(db, r_ad, &right, &right_has_mask);
        r_db_materialized = true;
    }

    uint32_t key_mask = 0u, nbuckets = 0u, nonfinite_head = UINT32_MAX;
    if (!r_is_builtin && (!r_is_db || r_db_materialized) && !right_needs_hint &&
        left.count > 1u && right.count > 1u) {
        uint32_t left_all = UINT32_MAX, right_all = UINT32_MAX;
        for (uint32_t i = 0u; i < left.count; ++i) left_all &= left.rows[i].present_mask;
        for (uint32_t j = 0u; j < right.count; ++j) right_all &= right.rows[j].present_mask;
        key_mask = left_all & right_all;
    }
    if (key_mask) {
        nbuckets = 2u;
        while (nbuckets < (1u << 20u) && nbuckets / 2u < right.count) nbuckets *= 2u;
        buckets = malloc((size_t)nbuckets * sizeof(*buckets));
        next = malloc((size_t)right.count * sizeof(*next));
        if (!buckets || !next) {
            free(buckets); free(next);
            buckets = NULL; next = NULL; key_mask = 0u;
        } else {
            memset(buckets, 0xFF, (size_t)nbuckets * sizeof(*buckets));
            /* Prepending in reverse keeps each chain in right-row order. */
            for (uint32_t j = right.count; j > 0u; --j) {
                uint32_t idx = j - 1u, hash;
                uint32_t *head = &nonfinite_head;
                if (rel_row_key_hash(&right.rows[idx], key_mask, &hash))
                    head = &buckets[hash & (nbuckets - 1u)];
                next[idx] = *head;
                *head = idx;
            }
        }
    }

    for (uint32_t i = 0u; i < left.count; ++i) {
        if (ctx->eval_ops && ++(*ctx->eval_ops) > DIV_OSI_REL_MAX_OPS) { if (ctx->overflow) *ctx->overflow = true; status = DIV_OSI_Q_UNKNOWN; goto done; }
        if (r_is_builtin || (r_is_db && !r_db_materialized) || right_needs_hint) {
            osi_row_t row_hint;
            rel_merge_missing_hint(&row_hint, &left.rows[i], rhs_join_hint);
            osi_bag_clear(&right);
            if (right_needs_hint) {
                status = rel_eval_adapted_node(ctx, r_id, depth + 1u, r_mode, r_ad, &row_hint, &raw, &right);
            } else {
                status = r_is_builtin
                    ? rel_eval_builtin(ctx, &db->rete_graph[r_id - 1u], depth + 1u, r_mode, &row_hint, r_ad, &right)
                    : rel_eval_db_filtered(ctx, &db->rete_graph[r_id - 1u], r_ad, &row_hint, n->node_type == 5u ? 1u : 0u, 0u, r_mode, &right);
            }
            bool r_hm = false; uint32_t r_sm = rel_bag_schema_mask(db, r_ad, &right, &r_hm);
            if (r_hm) { right_has_mask = true; right_mask |= r_sm; }
            if (ctx->overflow && *ctx->overflow) goto done;
            if (status == DIV_OSI_Q_UNKNOWN) {
                if (!bag_has_unk(&right)) {
                    if (n->node_type == 4u) rel_emit_and_unk(out, &left.rows[i], &empty_row, true, (left_has_mask ? left_mask : 0u) | left.rows[i].present_mask, right_has_mask, right_mask);
                    else { osi_row_t u = left.rows[i]; rel_compact_row_by_mask(&u, (left_has_mask ? left_mask : 0u) | u.present_mask); rel_bag_push_unk(out, &u); }
                    continue;
                }
            }
        }
        bool matched = false;
        bool unk_match = (n->node_type == 5u && right.partial);
        uint32_t lh = 0u;
        bool hashed = buckets && rel_row_key_hash(&left.rows[i], key_mask, &lh);
        uint32_t p = hashed ? buckets[lh & (nbuckets - 1u)] : UINT32_MAX;
        uint32_t q = nonfinite_head;
        for (uint32_t scan = 0u; ; ) {
            uint32_t j;
            if (hashed) {
                j = p <= q ? p : q;
                if (j == UINT32_MAX) break;
                if (j == p) p = next[p];
                else q = next[q];
            } else {
                if (scan == right.count) break;
                j = scan++;
            }
            if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
            div_osi_query_res_t mr = rel_rows_match_q(&left.rows[i], &right.rows[j]);
            if (mr == DIV_OSI_Q_FALSE) continue;
            if (mr == DIV_OSI_Q_UNKNOWN) {
                if (n->node_type == 4u) rel_emit_and_unk(out, &left.rows[i], &right.rows[j], true, (left_has_mask ? left_mask : 0u) | left.rows[i].present_mask, right_has_mask, right_mask);
                else unk_match = true;
                continue;
            }
            matched = true;
            if (n->node_type == 5u) break;
            if (!rel_join_row(ctx, out, &left.rows[i], &right.rows[j])) { status = DIV_OSI_Q_UNKNOWN; goto done; }
        }
        if (n->node_type == 4u) {
            for (uint32_t j = 0u; j < right.unk_count; ++j) {
                if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                if (rel_rows_match_q(&left.rows[i], &right.unk_rows[j]) != DIV_OSI_Q_FALSE)
                    rel_emit_and_unk(out, &left.rows[i], &right.unk_rows[j], true, (left_has_mask ? left_mask : 0u) | left.rows[i].present_mask, right_has_mask, right_mask);
            }
            if (right.partial) rel_emit_and_unk(out, &left.rows[i], &empty_row, true, (left_has_mask ? left_mask : 0u) | left.rows[i].present_mask, right_has_mask, right_mask);
        } else if (!matched) {
            for (uint32_t j = 0u; !unk_match && j < right.unk_count; ++j) {
                if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                if (rel_rows_match_q(&left.rows[i], &right.unk_rows[j]) != DIV_OSI_Q_FALSE) unk_match = true;
            }
            osi_row_t dst = left.rows[i]; rel_compact_row_by_mask(&dst, (left_has_mask ? left_mask : 0u) | dst.present_mask);
            if (unk_match) rel_bag_push_unk(out, &dst);
            else if (!rel_bag_push(ctx, out, &dst)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
        }
    }
    if (left.partial) {
        const osi_bag_t *rp = right_needs_hint ? &right_base : &right;
        if (n->node_type == 5u) {
            bool nullary_match = false;
            if (r_is_builtin || r_is_db) {
                osi_bag_clear(&right);
                status = r_is_builtin
                    ? rel_eval_builtin(ctx, &db->rete_graph[r_id - 1u], depth + 1u, r_mode, NULL, r_ad, &right)
                    : rel_eval_db_filtered(ctx, &db->rete_graph[r_id - 1u], r_ad, NULL, 2u, left_has_mask ? left_mask : UINT32_MAX, r_mode, &right);
                if (ctx->overflow && *ctx->overflow) goto done;
            }
            uint32_t unk_left_cols = left_has_mask ? left_mask : UINT32_MAX;
            for (uint32_t j = 0u; j < rp->count; ++j) {
                if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                if ((rp->rows[j].present_mask & unk_left_cols) == 0u) { nullary_match = true; break; }
            }
            if (!nullary_match) out->partial = true;
        } else {
            if (r_is_builtin || r_is_db) {
                osi_bag_clear(&right);
                right.row_cap = DIV_OSI_BAG_MAX_UNK_ROWS;
                uint8_t mode = left_has_mask ? 0u : 1u;
                bool uov = false; osi_rel_ctx_t uctx = *ctx; uctx.overflow = &uov;
                status = r_is_builtin
                    ? rel_eval_builtin(&uctx, &db->rete_graph[r_id - 1u], depth + 1u, r_mode, join_hint, r_ad, &right)
                    : rel_eval_db_filtered(&uctx, &db->rete_graph[r_id - 1u], r_ad, join_hint, mode, 0u, r_mode, &right);
                right.row_cap = 0u;
                if (ctx->overflow && *ctx->overflow) goto done;
                if (uov && (right.count < DIV_OSI_BAG_MAX_UNK_ROWS || (ctx->eval_ops && *ctx->eval_ops > DIV_OSI_REL_MAX_OPS))) {
                    if (ctx->overflow) *ctx->overflow = true;
                    status = DIV_OSI_Q_UNKNOWN; goto done;
                }
                if (uov) out->partial = true;
                else if (status != DIV_OSI_Q_FALSE) {
                    bool r_hm = false; uint32_t r_sm = rel_bag_schema_mask(db, r_ad, &right, &r_hm);
                    if (r_hm) { right_has_mask = true; right_mask |= r_sm; }
                    if (!left_has_mask || (status == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&right))) out->partial = true;
                    else {
                        for (uint32_t j = 0u; j < right.count; ++j) {
                            if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                            rel_emit_and_unk(out, &empty_row, &right.rows[j], left_has_mask, left_mask, right_has_mask, right_mask);
                        }
                        for (uint32_t j = 0u; j < right.unk_count; ++j) {
                            if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                            rel_emit_and_unk(out, &empty_row, &right.unk_rows[j], left_has_mask, left_mask, right_has_mask, right_mask);
                        }
                        if (right.partial) out->partial = true;
                    }
                }
            } else {
                if (rp->partial) out->partial = true;
                else {
                    for (uint32_t j = 0u; j < rp->count; ++j) {
                        if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                        rel_emit_and_unk(out, &empty_row, &rp->rows[j], left_has_mask, left_mask, right_has_mask, right_mask);
                    }
                    for (uint32_t j = 0u; j < rp->unk_count; ++j) {
                        if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                        rel_emit_and_unk(out, &empty_row, &rp->unk_rows[j], left_has_mask, left_mask, right_has_mask, right_mask);
                    }
                }
            }
        }
    }
    for (uint32_t i = 0u; i < left.unk_count; ++i) {
        if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
        const osi_row_t *u = &left.unk_rows[i];
        osi_row_t row_hint;
        rel_merge_missing_hint(&row_hint, u, rhs_join_hint);
        if (n->node_type == 5u) {
            if (r_is_builtin || r_is_db || right_needs_hint) {
                osi_bag_clear(&right);
                if (right_needs_hint) {
                    status = rel_eval_adapted_node(ctx, r_id, depth + 1u, r_mode, r_ad, &row_hint, &raw, &right);
                } else {
                    status = r_is_builtin
                        ? rel_eval_builtin(ctx, &db->rete_graph[r_id - 1u], depth + 1u, r_mode, &row_hint, r_ad, &right)
                        : rel_eval_db_filtered(ctx, &db->rete_graph[r_id - 1u], r_ad, &row_hint, 2u, left_has_mask ? left_mask : UINT32_MAX, r_mode, &right);
                }
                bool r_hm = false; uint32_t r_sm = rel_bag_schema_mask(db, r_ad, &right, &r_hm);
                if (r_hm) { right_has_mask = true; right_mask |= r_sm; }
                if (ctx->overflow && *ctx->overflow) goto done;
            }
            bool def_match = false;
            uint32_t unk_left_cols = left_has_mask ? (left_mask & ~u->present_mask) : ~u->present_mask;
            for (uint32_t j = 0u; j < right.count; ++j) {
                if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
                if (rel_rows_match_q(u, &right.rows[j]) == DIV_OSI_Q_TRUE && (right.rows[j].present_mask & unk_left_cols) == 0u) {
                    def_match = true; break;
                }
            }
            if (def_match) continue;
            if (left_has_mask) { osi_row_t row = *u; rel_compact_row_by_mask(&row, left_mask); rel_bag_push_unk(out, &row); }
            else if (n->left_adapter_id == 0u) rel_bag_push_unk(out, u);
            else out->partial = true;
            continue;
        }
        if (r_is_builtin || r_is_db || right_needs_hint) {
            osi_bag_clear(&right);
            right.row_cap = DIV_OSI_BAG_MAX_UNK_ROWS;
            bool uov = false; osi_rel_ctx_t uctx = *ctx; uctx.overflow = &uov;
            if (right_needs_hint) {
                status = rel_eval_adapted_node(&uctx, r_id, depth + 1u, r_mode, r_ad, &row_hint, &raw, &right);
            } else {
                status = r_is_builtin
                    ? rel_eval_builtin(&uctx, &db->rete_graph[r_id - 1u], depth + 1u, r_mode, &row_hint, r_ad, &right)
                    : rel_eval_db_filtered(&uctx, &db->rete_graph[r_id - 1u], r_ad, &row_hint, 0u, 0u, r_mode, &right);
            }
            right.row_cap = 0u;
            bool r_hm = false; uint32_t r_sm = rel_bag_schema_mask(db, r_ad, &right, &r_hm);
            if (r_hm) { right_has_mask = true; right_mask |= r_sm; }
            if (ctx->overflow && *ctx->overflow) goto done;
            if (uov && (right.count < DIV_OSI_BAG_MAX_UNK_ROWS || (ctx->eval_ops && *ctx->eval_ops > DIV_OSI_REL_MAX_OPS))) {
                if (ctx->overflow) *ctx->overflow = true;
                status = DIV_OSI_Q_UNKNOWN; goto done;
            }
            if (uov) {
                rel_emit_and_unk(out, u, &empty_row, left_has_mask, left_mask, right_has_mask, right_mask);
                continue;
            }
            if (status == DIV_OSI_Q_FALSE) continue;
            if (status == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&right)) {
                rel_emit_and_unk(out, u, &empty_row, left_has_mask, left_mask, right_has_mask, right_mask);
                continue;
            }
        }
        for (uint32_t j = 0u; j < right.count; ++j) {
            if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
            if (rel_rows_match_q(u, &right.rows[j]) != DIV_OSI_Q_FALSE) rel_emit_and_unk(out, u, &right.rows[j], left_has_mask, left_mask, right_has_mask, right_mask);
        }
        for (uint32_t j = 0u; j < right.unk_count; ++j) {
            if (!rel_charge_op(ctx)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
            if (rel_rows_match_q(u, &right.unk_rows[j]) != DIV_OSI_Q_FALSE) rel_emit_and_unk(out, u, &right.unk_rows[j], left_has_mask, left_mask, right_has_mask, right_mask);
        }
        if (right.partial) rel_emit_and_unk(out, u, &empty_row, left_has_mask, left_mask, right_has_mask, right_mask);
    }
    if (out_meta) *out_meta = swapped
        ? (osi_join_meta_t){ right_has_mask, left_has_mask, right_mask, left_mask }
        : (osi_join_meta_t){ left_has_mask, right_has_mask, left_mask, right_mask };
    if (n->node_type == 5u && left_has_mask) { out->has_schema = true; out->schema_mask = rel_compact_mask(left_mask); }
    else if (n->node_type == 4u && compact_output) {
        uint32_t final_mask = (left_has_mask ? left_mask : 0u) | (right_has_mask ? right_mask : 0u);
        for (uint32_t k = 0u; k < out->count; ++k) final_mask |= out->rows[k].present_mask;
        for (uint32_t k = 0u; k < out->unk_count; ++k) final_mask |= out->unk_rows[k].present_mask;
        for (uint32_t k = 0u; k < out->count; ++k) rel_compact_row_by_mask(&out->rows[k], final_mask);
        if (left_has_mask && right_has_mask) {
            for (uint32_t k = 0u; k < out->unk_count; ++k) rel_compact_row_by_mask(&out->unk_rows[k], final_mask);
            out->has_schema = true; out->schema_mask = rel_compact_mask(final_mask);
        } else {
            if (out->unk_count > 0u && !((right_has_mask && right_mask == 0u) || (left_has_mask && left_mask == 0u))) {
                out->partial = true; out->unk_count = 0u;
            }
            if (out->count > 0u) { out->has_schema = true; out->schema_mask = rel_compact_mask(final_mask); }
        }
    }
    status = bag_status(out); goto done;
done:
    free(buckets); free(next);
    osi_bag_free(&raw); osi_bag_free(&left); osi_bag_free(&right); osi_bag_free(&right_base);
    return status;
}

static div_osi_query_res_t rel_eval_and_node(const osi_rel_ctx_t *ctx, const div_osiris_rete_node_t *n,
                                             uint32_t depth, uint8_t mode, const osi_row_t *hint,
                                             bool compact_io, osi_bag_t *out)
{
    const div_osiris_story_db_t *db = ctx->db;
    bool left_valid = n->left_id >= 1u && n->left_id <= db->parsed_rete_count &&
        db->rete_graph[n->left_id - 1u].id == n->left_id;
    if (mode != REL_MODE_DELTA) return rel_eval_join_pair(ctx, n, depth, mode, mode, hint, compact_io, compact_io, out, NULL);
    bool right_valid = n->right_id >= 1u && n->right_id <= db->parsed_rete_count &&
        db->rete_graph[n->right_id - 1u].id == n->right_id;
    bool left_trig = left_valid && (!ctx->seen || ctx->seen[n->left_id - 1u] != 0u);
    bool right_trig = right_valid && (!ctx->seen || ctx->seen[n->right_id - 1u] != 0u);
    if (!left_trig && !right_trig) return DIV_OSI_Q_FALSE;
    if (!right_trig) return rel_eval_join_pair(ctx, n, depth, REL_MODE_DELTA, REL_MODE_NEW, hint, compact_io, compact_io, out, NULL);
    if (!left_trig) return rel_eval_join_pair(ctx, n, depth, REL_MODE_NEW, REL_MODE_DELTA, hint, compact_io, compact_io, out, NULL);

    osi_bag_t b1 = {0}, b2 = {0};
    osi_join_meta_t m1 = {0}, m2 = {0};
    div_osi_query_res_t status = DIV_OSI_Q_UNKNOWN;
    div_osi_query_res_t s1 = rel_eval_join_pair(ctx, n, depth, REL_MODE_DELTA, REL_MODE_NEW, hint, compact_io, false, &b1, &m1);
    if (ctx->overflow && *ctx->overflow) goto join_done;
    div_osi_query_res_t s2 = rel_eval_join_pair(ctx, n, depth, REL_MODE_OLD, REL_MODE_DELTA, hint, compact_io, false, &b2, &m2);
    if (ctx->overflow && *ctx->overflow) goto join_done;
    if (s1 == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&b1)) b1.partial = true;
    if (s2 == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&b2)) b2.partial = true;

    for (uint32_t i = 0u; i < b1.count; ++i)
        if (!rel_bag_push(ctx, out, &b1.rows[i])) goto join_done;
    for (uint32_t i = 0u; i < b2.count; ++i)
        if (!rel_bag_push(ctx, out, &b2.rows[i])) goto join_done;
    for (uint32_t i = 0u; i < b1.unk_count; ++i) rel_bag_push_unk(out, &b1.unk_rows[i]);
    for (uint32_t i = 0u; i < b2.unk_count; ++i) rel_bag_push_unk(out, &b2.unk_rows[i]);
    if (b1.partial || b2.partial) out->partial = true;

    bool b1_empty = b1.count == 0u && !bag_has_unk(&b1);
    bool b2_empty = b2.count == 0u && !bag_has_unk(&b2);
    bool l_ok = (m1.left_has || m2.left_has) && (b1_empty || m1.left_has) && (b2_empty || m2.left_has);
    bool r_ok = (m1.right_has || m2.right_has) && (b1_empty || m1.right_has) && (b2_empty || m2.right_has);
    uint32_t lm = (!b1_empty && m1.left_has ? m1.left_mask : 0u) | (!b2_empty && m2.left_has ? m2.left_mask : 0u);
    uint32_t rm = (!b1_empty && m1.right_has ? m1.right_mask : 0u) | (!b2_empty && m2.right_has ? m2.right_mask : 0u);
    uint32_t final_mask = (l_ok ? lm : 0u) | (r_ok ? rm : 0u);
    for (uint32_t k = 0u; k < out->count; ++k) final_mask |= out->rows[k].present_mask;
    for (uint32_t k = 0u; k < out->unk_count; ++k) final_mask |= out->unk_rows[k].present_mask;
    if (!compact_io) {
        out->has_schema = true; out->schema_mask = final_mask;
    } else {
    for (uint32_t k = 0u; k < out->count; ++k) rel_compact_row_by_mask(&out->rows[k], final_mask);
    if (l_ok && r_ok) {
        for (uint32_t k = 0u; k < out->unk_count; ++k) rel_compact_row_by_mask(&out->unk_rows[k], final_mask);
        out->has_schema = true; out->schema_mask = rel_compact_mask(final_mask);
    } else {
        if (out->unk_count > 0u && !((r_ok && rm == 0u) || (l_ok && lm == 0u))) {
            out->partial = true; out->unk_count = 0u;
        }
        if (out->count > 0u) { out->has_schema = true; out->schema_mask = rel_compact_mask(final_mask); }
    }
    }
    status = bag_status(out);
join_done:
    osi_bag_free(&b1); osi_bag_free(&b2); return status;
}

static bool rel_adapter_binds_builtin_input(const div_osiris_story_db_t *db,
                                            const div_osiris_rete_node_t *bn,
                                            uint32_t adapter_id)
{
    if (!adapter_id) return false;
    if (!rel_adapter_valid(db, adapter_id)) return true;
    const div_osiris_adapter_t *a = &db->adapters[adapter_id - 1u];
    if (a->const_count == 0u) return false;
    uint32_t need = 0u;
    uint32_t mcols = rel_math_builtin_cols(bn->name);
    if (mcols > 0u) {
        need = mcols - 1u;
        if (rel_adapter_col0_math_state(db, adapter_id) == 1) ++need;
    } else {
        uint32_t in_argc = 0u;
        if (!builtin_known_in_argc(bn->name, &in_argc)) return true;
        need = in_argc;
    }
    for (uint32_t j = 0u; j < a->const_count; ++j)
        if (db->adapter_consts[a->const_offset + j].col < need) return true;
    return false;
}

static div_osi_query_res_t rel_eval_node_uncached(const osi_rel_ctx_t *ctx, uint32_t id,
                                                   uint32_t depth, uint8_t mode, const osi_row_t *hint, osi_bag_t *out)
{
    const div_osiris_story_db_t *db = ctx->db;
    osi_bag_clear(out);
    if (depth > DIV_OSI_REL_MAX_DEPTH) { if (ctx->overflow) *ctx->overflow = true; return DIV_OSI_Q_UNKNOWN; }
    if (!id || id > db->parsed_rete_count) return DIV_OSI_Q_UNKNOWN;
    const div_osiris_rete_node_t *n = &db->rete_graph[id - 1u];
    if (n->id != id) return DIV_OSI_Q_UNKNOWN;
    if (n->node_type == 2u) return mode == REL_MODE_OLD ? DIV_OSI_Q_FALSE : rel_eval_event_filtered(ctx, n, 0u, out);
    if (n->node_type == 1u) return rel_eval_db_filtered(ctx, n, 0u, hint, 0u, 0u, mode, out);
    if (n->node_type == 3u) return rel_eval_builtin(ctx, n, depth, mode, hint, 0u, out);
    if (n->node_type < 4u || n->node_type > 7u) return DIV_OSI_Q_UNKNOWN;
    if (n->node_type == 5u) return rel_eval_join_pair(ctx, n, depth, mode, REL_MODE_NEW, hint, true, true, out, NULL);
    bool left_valid = n->left_id >= 1u && n->left_id <= db->parsed_rete_count &&
        db->rete_graph[n->left_id - 1u].id == n->left_id;
    if (n->node_type == 4u) return rel_eval_and_node(ctx, n, depth, mode, hint, true, out);

    osi_bag_t raw = {0}, left = {0};
    div_osi_query_res_t status = DIV_OSI_Q_UNKNOWN;
    if (n->node_type == 6u && !n->has_relop) goto done;
    bool left_is_db = left_valid && db->rete_graph[n->left_id - 1u].node_type == 1u;
    bool left_is_ev = left_valid && db->rete_graph[n->left_id - 1u].node_type == 2u;
    bool left_is_builtin = left_valid && db->rete_graph[n->left_id - 1u].node_type == 3u;
    osi_row_t uncomp_hint = {0}; bool has_uncomp = false;
    if (n->node_type == 6u && hint && hint->present_mask) {
        if (n->left_adapter_id == 0u) { uncomp_hint = *hint; has_uncomp = true; }
        else if (rel_adapter_valid(db, n->left_adapter_id)) {
            rel_uncompact_hint_by_mask(&uncomp_hint, hint, rel_adapter_out_mask(db, n->left_adapter_id));
            has_uncomp = uncomp_hint.present_mask != 0u;
        }
    }
    if (left_is_db) {
        status = rel_eval_db_filtered(ctx, &db->rete_graph[n->left_id - 1u], n->left_adapter_id, has_uncomp ? &uncomp_hint : NULL, 0u, 0u, mode, &left);
    } else if (left_is_ev) {
        status = mode == REL_MODE_OLD ? DIV_OSI_Q_FALSE
            : rel_eval_event_filtered(ctx, &db->rete_graph[n->left_id - 1u], n->left_adapter_id, &left);
    } else if (left_is_builtin &&
               (has_uncomp || rel_adapter_binds_builtin_input(db, &db->rete_graph[n->left_id - 1u], n->left_adapter_id))) {
        status = rel_eval_builtin(ctx, &db->rete_graph[n->left_id - 1u], depth + 1u, mode,
                                  has_uncomp ? &uncomp_hint : NULL, n->left_adapter_id, &left);
    } else {
        status = rel_eval_adapted_node(ctx, n->left_id, depth + 1u, mode, n->left_adapter_id,
                                       has_uncomp ? &uncomp_hint : NULL, &raw, &left);
    }
    if ((ctx->overflow && *ctx->overflow) || status == DIV_OSI_Q_FALSE) goto done;
    if (status == DIV_OSI_Q_UNKNOWN && !bag_has_unk(&left)) {
        if (n->node_type == 7u) goto done;
        left.partial = true;
    }
    if (n->node_type == 7u) {
        osi_bag_free(out); *out = left; left = (osi_bag_t){0}; status = bag_status(out); goto done;
    }
    bool left_has_mask = false;
    uint32_t left_mask = rel_bag_schema_mask(db, n->left_adapter_id, &left, &left_has_mask);
    if (n->node_type == 6u) {
        for (uint32_t i = 0u; i < left.count + left.unk_count; ++i) {
            if (ctx->eval_ops && ++(*ctx->eval_ops) > DIV_OSI_REL_MAX_OPS) { if (ctx->overflow) *ctx->overflow = true; status = DIV_OSI_Q_UNKNOWN; goto done; }
            bool unknown_row = i >= left.count;
            const osi_row_t *r = unknown_row ? &left.unk_rows[i - left.count] : &left.rows[i];
            osi_val_t lv = val_from_story(db, n->relop_lval), rv = val_from_story(db, n->relop_rval);
            bool missing = false;
            if (n->relop_lcol != 255u) {
                if (n->relop_lcol >= DIV_OSI_BAG_MAX_COLS || !(r->present_mask & (UINT32_C(1) << n->relop_lcol))) missing = true;
                else lv = r->cols[n->relop_lcol];
            }
            if (n->relop_rcol != 255u) {
                if (n->relop_rcol >= DIV_OSI_BAG_MAX_COLS || !(r->present_mask & (UINT32_C(1) << n->relop_rcol))) missing = true;
                else rv = r->cols[n->relop_rcol];
            }
            div_osi_query_res_t cmp = missing ? DIV_OSI_Q_UNKNOWN : val_cmp(&lv, &rv, n->relop_op);
            if (cmp == DIV_OSI_Q_FALSE) continue;
            osi_row_t row = *r;
            if (unknown_row) {
                if (left_has_mask) { rel_compact_row_by_mask(&row, left_mask); rel_bag_push_unk(out, &row); }
                else if (n->left_adapter_id == 0u) rel_bag_push_unk(out, &row);
                else out->partial = true;
            } else {
                rel_compact_row_by_mask(&row, (left_has_mask ? left_mask : 0u) | row.present_mask);
                if (cmp == DIV_OSI_Q_UNKNOWN) rel_bag_push_unk(out, &row);
                else if (!rel_bag_push(ctx, out, &row)) { status = DIV_OSI_Q_UNKNOWN; goto done; }
            }
        }
        if (left.partial) {
            bool const_false = false;
            if (n->relop_lcol == 255u && n->relop_rcol == 255u) {
                osi_val_t lv = val_from_story(db, n->relop_lval), rv = val_from_story(db, n->relop_rval);
                const_false = (val_cmp(&lv, &rv, n->relop_op) == DIV_OSI_Q_FALSE);
            }
            if (!const_false) out->partial = true;
        }
        if (left_has_mask) { out->has_schema = true; out->schema_mask = rel_compact_mask(left_mask); }
        status = bag_status(out); goto done;
    }
done:
    osi_bag_free(&raw); osi_bag_free(&left); return status;
}

static div_osi_query_res_t rel_eval_node(const osi_rel_ctx_t *ctx, uint32_t id,
                                         uint32_t depth, uint8_t mode, const osi_row_t *hint, osi_bag_t *out)
{
    const div_osiris_story_db_t *db = ctx->db;
    osi_bag_clear(out);
    if (ctx->eval_ops && ++(*ctx->eval_ops) > DIV_OSI_REL_MAX_OPS) {
        if (ctx->overflow) *ctx->overflow = true;
        return DIV_OSI_Q_UNKNOWN;
    }
    if (depth > DIV_OSI_REL_MAX_DEPTH) {
        if (ctx->overflow) *ctx->overflow = true;
        return DIV_OSI_Q_UNKNOWN;
    }
    if (ctx->max_depth_seen && depth > *ctx->max_depth_seen) *ctx->max_depth_seen = depth;
    if (!id || id > db->parsed_rete_count) return DIV_OSI_Q_UNKNOWN;
    const div_osiris_rete_node_t *n = &db->rete_graph[id - 1u];
    if (n->id != id) return DIV_OSI_Q_UNKNOWN;
    if (hint) {
        if (ctx->memo && n->node_type != 7u && mode < ctx->memo_stride &&
            ctx->memo[(id - 1u) * ctx->memo_stride + mode].state == 1u) return DIV_OSI_Q_UNKNOWN;
        if (ctx->hint_stack && ctx->hint_depth) {
            if (*ctx->hint_depth >= DIV_OSI_REL_MAX_DEPTH + 2u) return DIV_OSI_Q_UNKNOWN;
            for (uint32_t i = 0u; i < *ctx->hint_depth; ++i)
                if (ctx->hint_stack[i] == id) return DIV_OSI_Q_UNKNOWN;
            ctx->hint_stack[(*ctx->hint_depth)++] = id;
        }
        osi_rel_ctx_t sub_ctx = *ctx;
        div_osi_query_res_t status = rel_eval_node_uncached(&sub_ctx, id, depth, mode, hint, out);
        if (ctx->hint_stack && ctx->hint_depth) --(*ctx->hint_depth);
        return status;
    }
    bool use_memo = ctx->memo != NULL && n->node_type != 7u && mode < ctx->memo_stride;
    rel_memo_t *m = use_memo ? &ctx->memo[(id - 1u) * ctx->memo_stride + mode] : NULL;
    if (m) {
        if (m->state == 1u) return DIV_OSI_Q_UNKNOWN;
        if (m->state == 2u) {
            if (m->max_sub_depth > DIV_OSI_REL_MAX_DEPTH - depth) {
                if (ctx->overflow) *ctx->overflow = true;
                return DIV_OSI_Q_UNKNOWN;
            }
            if (ctx->max_depth_seen && depth + m->max_sub_depth > *ctx->max_depth_seen)
                *ctx->max_depth_seen = depth + m->max_sub_depth;
            for (uint32_t i = 0u; i < m->bag.count; ++i)
                if (!rel_bag_push(ctx, out, &m->bag.rows[i])) return DIV_OSI_Q_UNKNOWN;
            for (uint32_t i = 0u; i < m->bag.unk_count; ++i) rel_bag_push_unk(out, &m->bag.unk_rows[i]);
            out->has_schema = m->bag.has_schema; out->schema_mask = m->bag.schema_mask;
            if (m->bag.partial) out->partial = true;
            return (div_osi_query_res_t)m->status;
        }
        m->state = 1u;
    }
    uint32_t sub_max = depth;
    osi_rel_ctx_t sub_ctx = *ctx;
    sub_ctx.max_depth_seen = &sub_max;
    div_osi_query_res_t status = rel_eval_node_uncached(&sub_ctx, id, depth, mode, NULL, out);
    if (ctx->max_depth_seen && sub_max > *ctx->max_depth_seen) *ctx->max_depth_seen = sub_max;
    if (m) {
        if (ctx->overflow && *ctx->overflow) {
            m->state = 0u;
            osi_bag_free(&m->bag);
        } else {
            osi_bag_clear(&m->bag);
            m->max_sub_depth = sub_max >= depth ? sub_max - depth : 0u;

            bool copy_ok = true;
            for (uint32_t i = 0u; i < out->count; ++i)
                if (!rel_bag_push(ctx, &m->bag, &out->rows[i])) { copy_ok = false; break; }
            for (uint32_t i = 0u; i < out->unk_count; ++i) rel_bag_push_unk(&m->bag, &out->unk_rows[i]);
            m->bag.has_schema = out->has_schema; m->bag.schema_mask = out->schema_mask;
            if (out->partial) m->bag.partial = true;
            if (!copy_ok) {
                m->state = 0u;
                osi_bag_free(&m->bag);
                return DIV_OSI_Q_UNKNOWN;
            }
            m->status = (uint8_t)status;
            m->state = 2u;
        }
    }
    return status;
}

static uint32_t collect_ordered_rule_indices(const div_osiris_story_db_t *db,
                                             const uint32_t *active_list, uint32_t active_count,
                                             rete_scratch_t *sc, uint32_t *out_rules)
{
    if (!active_count) return 0u;
    uint32_t *id_keys = sc->phase.ord.id_keys;
    uint16_t *id_pos = sc->phase.ord.id_pos;
    uint8_t *id_used = sc->phase.ord.id_used;
    memset(id_used, 0, sizeof(sc->phase.ord.id_used));
    for (uint32_t pos = 0u; pos < active_count; ++pos) {
        uint32_t id = db->rete_graph[active_list[pos]].id;
        uint32_t slot = idx_hash(id);
        while (id_used[slot] && id_keys[slot] != id) slot = (slot + 1u) & DIV_OSI_ORD_MASK;
        if (!id_used[slot]) { id_used[slot] = 1u; id_keys[slot] = id; id_pos[slot] = (uint16_t)pos; }
    }
    uint32_t *head = sc->phase.ord.head, *next = sc->phase.ord.next, *dst = sc->phase.ord.dst;
    uint32_t edges = 0u;
    for (uint32_t pos = 0u; pos < active_count; ++pos) head[pos] = UINT32_MAX;
    for (uint32_t pos = 0u; pos < active_count; ++pos) {
        const div_osiris_rete_node_t *n = &db->rete_graph[active_list[pos]];
        if (n->target_id) {
            uint32_t slot = idx_hash(n->target_id);
            while (id_used[slot] && id_keys[slot] != n->target_id) slot = (slot + 1u) & DIV_OSI_ORD_MASK;
            if (id_used[slot]) {
                uint32_t tpos = id_pos[slot];
                const div_osiris_rete_node_t *tn = &db->rete_graph[active_list[tpos]];
                if (tpos != pos && !(tn->node_type == 5u && tn->right_id == n->id) && edges < DIV_OSI_RT_MAX_STEPS * 3u) {
                    dst[edges] = tpos; next[edges] = head[pos]; head[pos] = edges++;
                }
            }
        }
        if (n->node_type >= 3u && n->node_type <= 7u) {
            if (n->left_id) {
                uint32_t slot = idx_hash(n->left_id);
                while (id_used[slot] && id_keys[slot] != n->left_id) slot = (slot + 1u) & DIV_OSI_ORD_MASK;
                if (id_used[slot]) {
                    uint32_t ppos = id_pos[slot];
                    if (ppos != pos && edges < DIV_OSI_RT_MAX_STEPS * 3u) {
                        dst[edges] = pos; next[edges] = head[ppos]; head[ppos] = edges++;
                    }
                }
            }
            if (n->right_id && positive_parent(n, n->right_id)) {
                uint32_t slot = idx_hash(n->right_id);
                while (id_used[slot] && id_keys[slot] != n->right_id) slot = (slot + 1u) & DIV_OSI_ORD_MASK;
                if (id_used[slot]) {
                    uint32_t ppos = id_pos[slot];
                    if (ppos != pos && edges < DIV_OSI_RT_MAX_STEPS * 3u) {
                        dst[edges] = pos; next[edges] = head[ppos]; head[ppos] = edges++;
                    }
                }
            }
        }
    }
    uint32_t rule_count = 0u;
    uint32_t *disc = sc->phase.ord.disc, *low = sc->phase.ord.low, *comp = sc->phase.ord.comp;
    uint8_t *on_st = sc->phase.ord.on_st;
    uint32_t *tstack = sc->phase.ord.tstack, *dfs_u = sc->phase.ord.dfs_u, *dfs_e = sc->phase.ord.dfs_e;
    uint32_t *scc_head = sc->phase.ord.scc_head, *scc_next = sc->phase.ord.scc_next;
    memset(disc, 0, sizeof(sc->phase.ord.disc));
    memset(low, 0, sizeof(sc->phase.ord.low));
    memset(comp, 0, sizeof(sc->phase.ord.comp));
    memset(on_st, 0, sizeof(sc->phase.ord.on_st));
    uint32_t timer = 0u, scc_count = 0u, tsp = 0u, sp = 0u;
    for (uint32_t root = 0u; root < active_count; ++root) {
        if (disc[root]) continue;
        disc[root] = low[root] = ++timer;
        tstack[tsp++] = root; on_st[root] = 1u;
        dfs_u[sp] = root; dfs_e[sp++] = head[root];
        while (sp) {
            uint32_t u = dfs_u[sp - 1u];
            uint32_t e = dfs_e[sp - 1u];
            if (e != UINT32_MAX) {
                dfs_e[sp - 1u] = next[e];
                uint32_t v = dst[e];
                if (!disc[v]) {
                    disc[v] = low[v] = ++timer;
                    tstack[tsp++] = v; on_st[v] = 1u;
                    dfs_u[sp] = v; dfs_e[sp++] = head[v];
                } else if (on_st[v] && disc[v] < low[u]) {
                    low[u] = disc[v];
                }
            } else {
                --sp;
                if (sp && low[u] < low[dfs_u[sp - 1u]]) low[dfs_u[sp - 1u]] = low[u];
                if (low[u] == disc[u]) {
                    uint32_t w;
                    do {
                        w = tstack[--tsp]; on_st[w] = 0u; comp[w] = scc_count;
                    } while (w != u);
                    ++scc_count;
                }
            }
        }
    }
    for (uint32_t i = 0u; i < scc_count; ++i) scc_head[i] = UINT32_MAX;
    for (uint32_t pos = active_count; pos > 0u; --pos) {
        uint32_t i = pos - 1u;
        scc_next[i] = scc_head[comp[i]]; scc_head[comp[i]] = i;
    }
    uint32_t *scc_indeg = sc->phase.ord.indeg, *heap = sc->phase.ord.q, qlen = 0u;
    memset(scc_indeg, 0, (size_t)scc_count * sizeof(*scc_indeg));
    for (uint32_t u = 0u; u < active_count; ++u) {
        for (uint32_t e = head[u]; e != UINT32_MAX; e = next[e]) {
            uint32_t v = dst[e];
            if (comp[u] != comp[v]) ++scc_indeg[comp[v]];
        }
    }
    for (uint32_t c = 0u; c < scc_count; ++c)
        if (!scc_indeg[c]) heap_push_pos(heap, &qlen, c, scc_head);
    while (qlen) {
        uint32_t c = heap_pop_pos(heap, &qlen, scc_head);
        for (uint32_t p = scc_head[c]; p != UINT32_MAX; p = scc_next[p]) {
            if (db->rete_graph[active_list[p]].node_type == 7u)
                out_rules[rule_count++] = active_list[p];
        }
        for (uint32_t p = scc_head[c]; p != UINT32_MAX; p = scc_next[p]) {
            for (uint32_t e = head[p]; e != UINT32_MAX; e = next[e]) {
                uint32_t v = dst[e];
                if (comp[v] != c && --scc_indeg[comp[v]] == 0u)
                    heap_push_pos(heap, &qlen, comp[v], scc_head);
            }
        }
    }
    return rule_count;
}

static uint32_t rel_dispatch(const osi_rel_ctx_t *ctx, rete_scratch_t *sc, uint32_t *steps)
{
    const div_osiris_story_db_t *db = ctx->db;
    bool use_delta = (ctx->sc->ev_fk_mask != 0u);
    uint32_t memo_stride = use_delta ? 3u : 1u;
    uint8_t *seen = calloc(db->parsed_rete_count, 1u);
    osi_bag_t bag = {0};
    if (!seen) return DIV_OSI_RT_FIRE_OOM;
    rel_memo_t *memo = calloc((size_t)db->parsed_rete_count * memo_stride, sizeof(*memo));
    if (!memo) { free(seen); return DIV_OSI_RT_FIRE_OOM; }
    rel_mask_memo_t *mask_memo = calloc(db->parsed_rete_count, sizeof(*mask_memo));
    if (!mask_memo) { free(memo); free(seen); return DIV_OSI_RT_FIRE_OOM; }
    uint32_t eval_ops = 0u, max_depth = 0u;
    uint32_t hint_stack[DIV_OSI_REL_MAX_DEPTH + 2u]; uint32_t hint_depth = 0u;
    osi_rel_ctx_t rctx = *ctx;
    rctx.seen = seen; rctx.memo = memo; rctx.memo_stride = memo_stride;
    rctx.mask_memo = mask_memo;
    rctx.eval_ops = &eval_ops; rctx.max_depth_seen = &max_depth;
    rctx.hint_stack = hint_stack; rctx.hint_depth = &hint_depth;
    uint32_t head = 0u, tail = 0u, fired = 0u;
    uint32_t *ordered_rules = NULL;
    memset(ctx->rt->active_node_marks, 0, sizeof(ctx->rt->active_node_marks));
    for (uint32_t i = 0u; i < db->parsed_rete_count; ++i) {
        const div_osiris_rete_node_t *n = &db->rete_graph[i];
        if (node_is_event_src(n, ctx->event_name, ctx->sc->ev_fk_mask, ctx->sc->ev_empty_args, ctx->sc->ev_node_arity_mask)) {
            if (tail >= DIV_OSI_RT_MAX_STEPS) { fired = DIV_OSI_RT_FIRE_OOM; goto done; }
            seen[i] = 1u; sc->active_list[tail++] = i;
        }
    }
    while (head < tail) {
        if (*steps >= DIV_OSI_RT_MAX_STEPS) { fired = DIV_OSI_RT_FIRE_OOM; goto done; }
        uint32_t id = db->rete_graph[sc->active_list[head++]].id; ++*steps;
        for (uint32_t i = 0u; i < db->parsed_rete_count; ++i) {
            const div_osiris_rete_node_t *n = &db->rete_graph[i];
            if (seen[i]) continue;
            bool reach = positive_parent(n, id) || (n->node_type != 5u && n->left_id == id);
            if (reach) {
                if (tail >= DIV_OSI_RT_MAX_STEPS) { fired = DIV_OSI_RT_FIRE_OOM; goto done; }
                seen[i] = 1u; sc->active_list[tail++] = i;
            }
        }
    }
    ordered_rules = tail ? malloc((size_t)tail * sizeof(*ordered_rules)) : NULL;
    if (tail && !ordered_rules) { fired = DIV_OSI_RT_FIRE_OOM; goto done; }
    uint32_t rule_count = ordered_rules ? collect_ordered_rule_indices(db, sc->active_list, tail, sc, ordered_rules) : 0u;
    for (uint32_t ri = 0u; ri < rule_count; ++ri) {
        const div_osiris_rete_node_t *n = &db->rete_graph[ordered_rules[ri]];
        if (ctx->overflow) *ctx->overflow = false;
        max_depth = 0u;
        div_osi_query_res_t ev = rel_eval_node(&rctx, n->id, 0u, use_delta ? REL_MODE_DELTA : REL_MODE_NEW, NULL, &bag);
        if (ev == DIV_OSI_Q_UNKNOWN && ctx->overflow && *ctx->overflow) { fired = DIV_OSI_RT_FIRE_OOM; goto done; }
        if (ev != DIV_OSI_Q_TRUE || !bag.count) continue;
        bit_set(ctx->rt->active_node_marks, n->id);
        for (uint32_t r = 0u; r < bag.count; ++r) {
            if (db->rete_actions && n->action_count && n->action_offset <= db->rete_action_count &&
                n->action_count <= db->rete_action_count - n->action_offset) {
                for (uint32_t a = 0u; a < n->action_count; ++a) {
                    const div_osiris_rete_action_t *src = &db->rete_actions[n->action_offset + a];
                    if (src->arg_count > DIV_OSI_RT_MAX_ACTION_ARGS) continue;
                    div_osi_rt_action_t act = {0};
                    osi_copy(act.action_name, sizeof(act.action_name), story_action_str(db, src->name_off));
                    if (!act.action_name[0]) continue;
                    osi_copy(act.arg0, sizeof(act.arg0), story_action_str(db, src->arg0_off));
                    osi_copy(act.arg1, sizeof(act.arg1), story_action_str(db, src->arg1_off));
                    act.iarg = src->iarg; act.has_iarg = src->has_iarg; act.rule_node_id = n->id;
                    if (db->rete_action_args && src->arg_count > 0u && src->arg_offset <= db->rete_action_arg_count &&
                        src->arg_count <= db->rete_action_arg_count - src->arg_offset) {
                        act.arg0[0] = '\0'; act.arg1[0] = '\0'; act.iarg = 0; act.has_iarg = 0u;
                        act.iarg1 = 0; act.has_iarg1 = 0u;
                        act.farg = 0.0f; act.has_farg = 0u;
                        act.arg_count = 0u; act.extra_arg_count = 0u;
                        bool action_ok = true; uint32_t string_slot = 0u;
                        for (uint32_t j = 0u; j < src->arg_count; ++j) {
                            const div_osiris_rete_action_arg_t *arg = &db->rete_action_args[src->arg_offset + j];
                            osi_val_t v = val_from_story(db, arg->val);
                            if (arg->is_var) {
                                if (arg->var_slot >= DIV_OSI_BAG_MAX_COLS || !(bag.rows[r].present_mask & (UINT32_C(1) << arg->var_slot))) { action_ok = false; break; }
                                v = bag.rows[r].cols[arg->var_slot];
                            }
                            div_osi_rt_val_t *dst = &act.args[act.arg_count++];
                            dst->kind = v.kind;
                            if (v.kind == DIV_OSI_VAL_DIGEST) {
                                if (v.digest) memcpy(dst->digest, v.digest, sizeof(dst->digest));
                                dst->digest_len = v.digest_len;
                                ++string_slot;
                                if (string_slot > 2u && act.extra_arg_count < UINT8_MAX)
                                    ++act.extra_arg_count;
                            } else if (v.kind == DIV_OSI_VAL_STR) {
                                const char *sv = v.str ? v.str : "";
                                size_t slen = strlen(sv);
                                if (slen >= sizeof(dst->str)) {
                                    dst->kind = DIV_OSI_RT_VAL_DIGEST;
                                    osi_ci_sha256(sv, slen, dst->digest);
                                    dst->digest_len = (uint64_t)slen;
                                    ++string_slot;
                                    if (string_slot > 2u && act.extra_arg_count < UINT8_MAX)
                                        ++act.extra_arg_count;
                                } else {
                                    osi_copy(dst->str, sizeof(dst->str), sv);
                                    if (j == 0u && osi_ci_eq(act.action_name, "TeleportToLocation") &&
                                        osi_ci_eq(sv, "ENGINE_GAME")) continue;
                                    if (string_slot < 2u) {
                                        if (string_slot == 0u) osi_copy(act.arg0, sizeof(act.arg0), sv);
                                        else osi_copy(act.arg1, sizeof(act.arg1), sv);
                                    } else if (act.extra_arg_count < UINT8_MAX) {
                                        ++act.extra_arg_count;
                                    }
                                    ++string_slot;
                                }
                            } else if (v.kind == DIV_OSI_VAL_INT) {
                                dst->i32 = v.i32;
                                if (!act.has_iarg) { act.iarg = v.i32; act.has_iarg = 1u; }
                                else if (!act.has_iarg1) { act.iarg1 = v.i32; act.has_iarg1 = 1u; }
                                else if (act.extra_arg_count < UINT8_MAX) { ++act.extra_arg_count; }
                            } else if (v.kind == DIV_OSI_VAL_FLOAT) {
                                dst->f32 = v.f32;
                                if (!act.has_farg) { act.farg = v.f32; act.has_farg = 1u; }
                                else if (act.extra_arg_count < UINT8_MAX) { ++act.extra_arg_count; }
                            } else {
                                action_ok = false; break;
                            }
                        }
                        if (!action_ok) continue;
                    }
                    if (!append_pending_action(sc, &fired, &act)) { fired = DIV_OSI_RT_FIRE_OOM; goto done; }
                }
            } else if (n->action_name[0]) {
                div_osi_rt_action_t act = {0};
                osi_copy(act.action_name, sizeof(act.action_name), n->action_name);
                osi_copy(act.arg0, sizeof(act.arg0), n->action_arg0); osi_copy(act.arg1, sizeof(act.arg1), n->action_arg1);
                act.iarg = n->action_iarg; act.has_iarg = n->action_has_iarg; act.rule_node_id = n->id;
                if (!append_pending_action(sc, &fired, &act)) { fired = DIV_OSI_RT_FIRE_OOM; goto done; }
            }
        }
    }
done:
    free(ordered_rules);
    for (size_t i = 0u; i < (size_t)db->parsed_rete_count * memo_stride; ++i) osi_bag_free(&memo[i].bag);
    free(mask_memo);
    free(memo); free(seen); osi_bag_free(&bag); return fired;
}

static uint32_t order_pending_actions(const div_osiris_story_db_t *db,
                                      const uint32_t *active_list, uint32_t active_count,
                                      rete_scratch_t *sc)
{
    if (!active_count) return 0u;
    uint32_t *rules = malloc((size_t)active_count * sizeof(*rules));
    if (!rules) return DIV_OSI_RT_FIRE_OOM;
    uint32_t rule_count = collect_ordered_rule_indices(db, active_list, active_count, sc, rules);
    uint32_t fired = 0u;
    for (uint32_t i = 0u; i < rule_count; ++i) {
        const div_osiris_rete_node_t *nu = &db->rete_graph[rules[i]];
        if (nu->node_type == 7u && db->rete_actions && nu->action_count > 0u &&
            nu->action_offset <= db->rete_action_count &&
            nu->action_count <= db->rete_action_count - nu->action_offset) {
            for (uint32_t a = 0u; a < nu->action_count; ++a) {
                const div_osiris_rete_action_t *src = &db->rete_actions[nu->action_offset + a];
                const char *aname = story_action_str(db, src->name_off);
                if (!aname[0]) continue;
                div_osi_rt_action_t act = {0};
                osi_copy(act.action_name, sizeof(act.action_name), aname);
                osi_copy(act.arg0, sizeof(act.arg0), story_action_str(db, src->arg0_off));
                osi_copy(act.arg1, sizeof(act.arg1), story_action_str(db, src->arg1_off));
                act.iarg = src->iarg;
                act.has_iarg = src->has_iarg;
                act.rule_node_id = nu->id;
                if (!append_pending_action(sc, &fired, &act)) { free(rules); return DIV_OSI_RT_FIRE_OOM; }
            }
        } else if (nu->node_type == 7u && nu->action_name[0]) {
            div_osi_rt_action_t act = {0};
            osi_copy(act.action_name, sizeof(act.action_name), nu->action_name);
            osi_copy(act.arg0, sizeof(act.arg0), nu->action_arg0);
            osi_copy(act.arg1, sizeof(act.arg1), nu->action_arg1);
            act.iarg = nu->action_iarg;
            act.has_iarg = nu->action_has_iarg;
            act.rule_node_id = nu->id;
            if (!append_pending_action(sc, &fired, &act)) { free(rules); return DIV_OSI_RT_FIRE_OOM; }
        }
    }
    free(rules);
    return fired;
}

static void rollback_fact_slot(div_osiris_runtime_t *rt, uint32_t slot, const div_osi_rt_fact_t *saved_fact,
                               const rete_scratch_t *sc)
{
    if (slot != UINT32_MAX) {
        memcpy(&rt->facts[slot], saved_fact, sizeof(*saved_fact));
        memcpy(rt->fact_sarg0[slot], sc->saved_sarg0, DIV_OSI_RT_FACT_STR_CAP);
    }
    if (sc->saved_pool_bytes) {
        memcpy(rt->fact_sarg0_long + sc->saved_pool_off, sc->saved_pool_bytes, sc->saved_pool_len);
        rt->fact_sarg0_long_used = sc->saved_pool_off;
    }
}

uint32_t div_osiris_rt_fire_event_with_arity_cb_q(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                                  const char *event_name, uint8_t arity_kind,
                                                  const char *sarg0, int32_t iarg0,
                                                  void (*on_action)(void *user, const div_osi_rt_action_t *act), void *user,
                                                  div_osi_rt_builtin_query_fn query_cb, void *query_user)
{
    if (!rt || !event_name || !event_name[0] || arity_kind > 2u) return 0u;
    if (!db || !db->rete_graph || !db->parsed_rete_count) return 0u;
    rete_scratch_t *sc = alloc_scratch(db);
    if (!sc) return DIV_OSI_RT_FIRE_OOM;
    sc->ev_node_arity_mask = event_node_arity_mask(db, event_name, arity_kind, sarg0, iarg0);
    uint8_t fk = db_pred_fact_kind(db, event_name, arity_kind, sarg0, iarg0);
    sc->ev_empty_args = (!sarg0 || !sarg0[0]) && iarg0 == 0;
    sc->ev_fk_mask = fk ? (uint8_t)(1u << fk) : 0u;
    uint32_t rollback_slot = UINT32_MAX;
    bool inserted_new = false;
    div_osi_rt_fact_t saved_fact = {0};
    uint32_t prev_fact_count = rt->fact_count;
    bool relational = db_uses_relational(db);
    memcpy(sc->prev_marks, rt->active_node_marks, sizeof(sc->prev_marks));
    if (fk != FACT_INACTIVE) {
        int af = assert_fact_slot(rt, event_name, sarg0, iarg0, fk,
                                  fk == FACT_NULLARY && !db_has_non_nullary_node(db, event_name),
                                  true, !relational,
                                  &rollback_slot, &saved_fact, sc->saved_sarg0,
                                  &sc->saved_pool_bytes, &sc->saved_pool_off, &sc->saved_pool_len,
                                  &inserted_new);
        if (af < 0) {
            rollback_fact_slot(rt, rollback_slot, &saved_fact, sc);
            rt->fact_count = prev_fact_count;
            free_scratch(sc);
            return DIV_OSI_RT_FIRE_OOM;
        }
        if (!inserted_new)
            sc->ev_fk_mask = 0u;
    }
    sc->ev_is_nullary = (((sc->ev_node_arity_mask & (1u << 1u)) != 0u) &&
                         (sc->ev_fk_mask & ((1u << FACT_PARAM) | (1u << FACT_LEGACY))) == 0u) ||
                        (sc->ev_fk_mask == (1u << FACT_NULLARY));
    uint32_t steps = 0u;
    size_t slen = sarg0 ? strlen(sarg0) : 0u;
    uint8_t sdigest[32];
    osi_ci_sha256(sarg0, slen, sdigest);
    uint32_t fired;
    if (relational) {
        bool overflow = false;
        uint64_t seed = 0u;
        for (size_t i = 0u; i < 8u; ++i) seed = (seed << 8u) | sdigest[i];
        seed ^= (uint64_t)rt->total_steps * UINT64_C(0x9e3779b97f4a7c15);
        uint64_t rng_seed = seed ^ (uint64_t)(uint32_t)iarg0;
        osi_str_arena_t arena = {0};
        osi_rel_ctx_t rctx = {
            .rt = rt, .sc = sc, .db = db, .event_name = event_name,
            .sarg0 = sarg0, .iarg0 = iarg0,
            .inserted_slot = (inserted_new && sc->ev_fk_mask != 0u) ? rollback_slot : UINT32_MAX,
            .inserted_prev_fact = (inserted_new && sc->ev_fk_mask != 0u) ? saved_fact : (div_osi_rt_fact_t){ .active = FACT_INACTIVE },
            .rng_seed = &rng_seed, .arena = &arena,
            .query_cb = query_cb, .query_user = query_user, .overflow = &overflow
        };
        fired = rel_dispatch(&rctx, sc, &steps);
        osi_arena_free(&arena);
    } else {
        uint32_t active_count = run_rete_bfs(rt, db, event_name, slen, sdigest, iarg0, sc->active_list, &steps, sc);
        fired = (active_count == DIV_OSI_RT_FIRE_OOM)
            ? DIV_OSI_RT_FIRE_OOM
            : order_pending_actions(db, sc->active_list, active_count, sc);
    }
    if (fired == DIV_OSI_RT_FIRE_OOM) {
        rollback_fact_slot(rt, rollback_slot, &saved_fact, sc);
        rt->fact_count = prev_fact_count;
        memcpy(rt->active_node_marks, sc->prev_marks, sizeof(sc->prev_marks));
        free_scratch(sc);
        return DIV_OSI_RT_FIRE_OOM;
    }
    rt->total_steps += steps;
    for (uint32_t i = 0u; i < fired; ++i) {
        if (i == 0u || sc->pending[i].rule_node_id != sc->pending[i - 1u].rule_node_id)
            ++rt->total_rules_fired;
        if (on_action) on_action(user, &sc->pending[i]);
    }
    free_scratch(sc);
    return fired;
}
uint32_t div_osiris_rt_fire_event_with_arity_cb(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                                const char *event_name, uint8_t arity_kind,
                                                const char *sarg0, int32_t iarg0,
                                                void (*on_action)(void *user, const div_osi_rt_action_t *act), void *user)
{
    return div_osiris_rt_fire_event_with_arity_cb_q(rt, db, event_name, arity_kind, sarg0, iarg0,
                                                   on_action, user, NULL, NULL);
}
uint32_t div_osiris_rt_fire_event_cb(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                     const char *event_name, const char *sarg0, int32_t iarg0,
                                     void (*on_action)(void *user, const div_osi_rt_action_t *act), void *user)
{
    return div_osiris_rt_fire_event_with_arity_cb(rt, db, event_name, 0u, sarg0, iarg0, on_action, user);
}
uint32_t div_osiris_rt_fire_event_with_arity(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                             const char *event_name, uint8_t arity_kind,
                                             const char *sarg0, int32_t iarg0,
                                             div_osi_rt_action_t *out_actions, uint32_t max_actions)
{
    action_sink_t sink = { out_actions, max_actions, 0u };
    return div_osiris_rt_fire_event_with_arity_cb(rt, db, event_name, arity_kind, sarg0, iarg0, store_action, &sink);
}
uint32_t div_osiris_rt_fire_event(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                  const char *event_name, const char *sarg0, int32_t iarg0,
                                  div_osi_rt_action_t *out_actions, uint32_t max_actions)
{
    return div_osiris_rt_fire_event_with_arity(rt, db, event_name, 0u, sarg0, iarg0, out_actions, max_actions);
}
uint32_t div_osiris_rt_fire_event_q(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                    const char *event_name, const char *sarg0, int32_t iarg0,
                                    div_osi_rt_action_t *out_actions, uint32_t max_actions,
                                    div_osi_rt_builtin_query_fn query_cb, void *query_user)
{
    action_sink_t sink = { out_actions, max_actions, 0u };
    return div_osiris_rt_fire_event_with_arity_cb_q(rt, db, event_name, 0u, sarg0, iarg0,
                                                    store_action, &sink, query_cb, query_user);
}
