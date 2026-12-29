/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "div_osiris_runtime.h"
#include "../setup/div_sha256.h"

#include <stddef.h>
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
    dst[i] = '\0';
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
    size_t total = 24u + (size_t)rt->fact_count * 85u + (size_t)rt->flag_count * 45u +
                   (size_t)rt->defdlg_count * 105u + 2048u;
    if (total > DIV_OSI_RT_MAX_SERIAL_BYTES) return DIV_ERR_INVALID;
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
        memcpy(p, d->dialog_name, 64u); p += 64u;
    }
    for (size_t i = 0u; i < 512u; ++i) put_le32(&p, rt->active_node_marks[i]);
    *out_len = total; return DIV_OK;
}

static div_status_t deserialize_impl(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len, bool allow_arity_tags)
{
    if (!buf || len < 24u + 2048u || len > DIV_OSI_RT_MAX_SERIAL_BYTES) return DIV_ERR_INVALID;
    const uint8_t *p = buf;
    uint32_t facts = get_le32(&p), cursor = get_le32(&p), flags = get_le32(&p), dialogs = get_le32(&p);
    uint32_t steps = get_le32(&p), fired = get_le32(&p);
    if (facts > DIV_OSI_RT_MAX_FACTS || flags > DIV_OSI_RT_MAX_FLAGS || dialogs > DIV_OSI_RT_MAX_DEF_DLGS ||
        len != 24u + (size_t)facts * 85u + (size_t)flags * 45u + (size_t)dialogs * 105u + 2048u) return DIV_ERR_INVALID;
    div_osiris_runtime_t *tmp = calloc(1u, sizeof(*tmp));
    if (!tmp) return DIV_ERR_INTERNAL;
    tmp->fact_count = facts; tmp->fact_cursor = cursor; tmp->flag_count = flags;
    tmp->defdlg_count = dialogs; tmp->total_steps = steps; tmp->total_rules_fired = fired;
    for (uint32_t i = 0u; i < facts; ++i) {
        div_osi_rt_fact_t *f = &tmp->facts[i];
        f->active = *p++; memcpy(f->pred_sha256, p, 32u); p += 32u; f->pred_len = get_le64(&p);
        memcpy(f->sarg0_sha256, p, 32u); p += 32u; f->sarg0_len = get_le64(&p); f->iarg0 = wire_i32(get_le32(&p));
    }
    div_status_t st = validate_facts(tmp, allow_arity_tags);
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
    if (out_rt) *out_rt = *tmp;
    free(tmp); return DIV_OK;
}

div_status_t div_osiris_rt_deserialize(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len)
{
    return deserialize_impl(out_rt, buf, len, true);
}

div_status_t div_osiris_rt_deserialize_v1(div_osiris_runtime_t *out_rt, const uint8_t *buf, size_t len)
{
    return deserialize_impl(out_rt, buf, len, false);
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
        if (f->key_len == (uint64_t)klen && !memcmp(f->key_sha256, digest, 32u)) { f->value = value; f->active = 1u; return true; }
    }
    uint32_t slot;
    if (free_slot != UINT32_MAX) slot = free_slot;
    else if (rt->flag_count < DIV_OSI_RT_MAX_FLAGS) slot = rt->flag_count++;
    else return false;
    div_osi_rt_flag_t *f = &rt->flags[slot];
    memcpy(f->key_sha256, digest, 32u); f->key_len = (uint64_t)klen; f->value = value; f->active = 1u;
    return true;
}

bool div_osiris_rt_get_flag(const div_osiris_runtime_t *rt, const char *key, int32_t *out_val)
{
    if (!rt || !key || !key[0] || rt->flag_count > DIV_OSI_RT_MAX_FLAGS) return false;
    size_t klen = strlen(key); uint8_t digest[32]; osi_ci_sha256(key, klen, digest);
    for (uint32_t i = 0u; i < rt->flag_count; ++i) {
        const div_osi_rt_flag_t *f = &rt->flags[i];
        if (f->active == 1u && f->key_len == (uint64_t)klen && !memcmp(f->key_sha256, digest, 32u)) { if (out_val) *out_val = f->value; return true; }
    }
    return false;
}

bool div_osiris_rt_set_default_dialog(div_osiris_runtime_t *rt, const char *npc, const char *dlg)
{
    if (!rt || !npc || !npc[0] || !dlg || !dlg[0] || rt->defdlg_count > DIV_OSI_RT_MAX_DEF_DLGS) return false;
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
                                 uint64_t slen, const uint8_t sdigest[32], int32_t arg)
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
        if (f->iarg0 == arg && f->sarg0_len == slen && !memcmp(f->sarg0_sha256, sdigest, 32u))
            return true;
    }
    return false;
}

static int assert_fact_slot(div_osiris_runtime_t *rt, const char *pred, const char *sarg0, int32_t iarg0,
                            uint8_t active_kind, bool nullary_only, uint32_t *out_slot, div_osi_rt_fact_t *out_saved)
{
    if (!rt || !pred || !pred[0] || rt->fact_count > DIV_OSI_RT_MAX_FACTS) return -1;
    if (active_kind == FACT_NULLARY) { sarg0 = NULL; iarg0 = 0; }
    size_t plen = strlen(pred), slen = sarg0 ? strlen(sarg0) : 0u;
    uint8_t pdigest[32], sdigest[32];
    osi_ci_sha256(pred, plen, pdigest); osi_ci_sha256(sarg0, slen, sdigest);
    uint32_t free_slot = UINT32_MAX, nullary_idx = UINT32_MAX, param_idx = UINT32_MAX;
    bool has_legacy = false;
    for (uint32_t i = 0u; i < rt->fact_count; ++i) {
        const div_osi_rt_fact_t *f = &rt->facts[i];
        if (!f->active) {
            if (free_slot == UINT32_MAX) free_slot = i;
            continue;
        }
        if (f->pred_len != (uint64_t)plen || memcmp(f->pred_sha256, pdigest, 32u)) continue;
        bool tuple_match = f->sarg0_len == (uint64_t)slen && f->iarg0 == iarg0 &&
                           !memcmp(f->sarg0_sha256, sdigest, 32u);
        if (active_kind == FACT_LEGACY) {
            if (!tuple_match) continue;
            if (f->active == FACT_LEGACY) has_legacy = true;
            else if (f->active == FACT_NULLARY) nullary_idx = i;
            else if (f->active == FACT_PARAM) param_idx = i;
        } else if ((active_kind == FACT_NULLARY &&
                    (f->active == FACT_NULLARY || (f->active == FACT_LEGACY &&
                     ((f->sarg0_len == 0u && f->iarg0 == 0) || nullary_only)))) ||
                   (active_kind == FACT_PARAM && (f->active == FACT_PARAM || f->active == FACT_LEGACY) && tuple_match)) {
            if (out_slot) *out_slot = UINT32_MAX;
            return 0;
        }
    }
    if (active_kind == FACT_LEGACY) {
        if (has_legacy || (nullary_idx != UINT32_MAX && param_idx != UINT32_MAX)) {
            if (out_slot) *out_slot = UINT32_MAX;
            return 0;
        }
        uint32_t idx = nullary_idx != UINT32_MAX ? nullary_idx : param_idx;
        if (idx != UINT32_MAX) {
            if (out_saved) *out_saved = rt->facts[idx];
            if (out_slot) *out_slot = idx;
            rt->facts[idx].active = FACT_LEGACY;
            return 1;
        }
    }
    uint32_t slot = free_slot != UINT32_MAX ? free_slot :
                    (rt->fact_count < DIV_OSI_RT_MAX_FACTS ? rt->fact_count++ : UINT32_MAX);
    if (slot == UINT32_MAX) return -1;
    div_osi_rt_fact_t *f = &rt->facts[slot];
    if (out_saved) *out_saved = *f;
    if (out_slot) *out_slot = slot;
    memcpy(f->pred_sha256, pdigest, 32u); f->pred_len = (uint64_t)plen;
    memcpy(f->sarg0_sha256, sdigest, 32u); f->sarg0_len = (uint64_t)slen;
    f->iarg0 = iarg0; f->active = active_kind; return 1;
}

bool div_osiris_rt_assert_fact(div_osiris_runtime_t *rt, const char *pred, const char *sarg0, int32_t iarg0)
{
    uint8_t kind = ((!sarg0 || !sarg0[0]) && iarg0 == 0) ? FACT_LEGACY : FACT_PARAM;
    return assert_fact_slot(rt, pred, sarg0, iarg0, kind, false, NULL, NULL) == 1;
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
    uint8_t stage, in_neg, has_in, via_target, lval;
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
    uint32_t prev_marks[512];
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
    free(sc->memo_tag); free(sc->memo_val); free(sc->prov); free(sc->pending); free(sc);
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
    sc->memo_tag = calloc((size_t)n * 2u, sizeof(uint32_t));
    sc->memo_val = calloc((size_t)n * 2u, sizeof(uint8_t));
    sc->prov = calloc((size_t)n * 4u, sizeof(eval_prov_t));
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
        memset(sc->memo_tag, 0, (size_t)sc->node_count * 2u * sizeof(uint32_t));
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
        memset(sc->prov, 0, (size_t)sc->node_count * 4u * sizeof(eval_prov_t));
        sc->eval_call_id = 1u;
    }
    uint32_t call_id = sc->eval_call_id, frame_seq = 1u;
    stack[0] = (eval_frame_t){ .idx = root, .min_cycle = UINT16_MAX, .max_cycle = 0u, .neg_count = 0u, .frame_id = 1u };
    uint32_t root_key = root << 1u;
    uint8_t root_state = sc->memo_tag[root_key] == sc->memo_epoch ? sc->memo_val[root_key] : 0u;
    if (root_state >= 1u && root_state <= 3u) return (tri_t)(root_state - 1u);
    uint32_t eval_ops = 1u, sp = 1u;
    tri_t result = TRI_FALSE;
    sc->memo_tag[root_key] = sc->memo_epoch; sc->memo_val[root_key] = 4u;
    while (sp) {
        eval_frame_t *f = &stack[sp - 1u];
        const div_osiris_rete_node_t *n = &db->rete_graph[f->idx];
        uint32_t child = 0u;
        uint8_t child_neg = 0u, child_via = 0u;
        uint32_t idx = UINT32_MAX;
        if (f->stage == 0u) {
            if (n->node_type == 1u || n->node_type == 2u) {
                bool ev_match = node_is_event_src(n, event_name, sc->ev_fk_mask, sc->ev_empty_args, sc->ev_node_arity_mask);
                size_t plen = strlen(n->name);
                uint8_t pdigest[32];
                osi_ci_sha256(n->name, plen, pdigest);
                bool active = ev_match ||
                              (sc->flags[f->idx] & F_MARK) != 0u ||
                              (n->node_type == 1u && n->name[0] && fact_active_for_node(rt, db, n, (uint64_t)plen, pdigest, (uint64_t)slen, sdigest, arg));
                if (active) { result = TRI_TRUE; goto pop_frame; }
                if (n->node_type == 2u && (f->via_target || n->is_proc != 0u)) {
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
                } else if (n->node_type == 3u || n->node_type == 6u) {
                    child = n->left_id ? n->left_id : n->right_id;
                    f->stage = 3u;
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
                    child_via = 1u;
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
        bool is_source = db->rete_graph[idx].node_type == 1u || db->rete_graph[idx].node_type == 2u;
        uint32_t mkey = (idx << 1u) | (uint32_t)(child_via && is_source);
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
            for (uint32_t j = 0u; j < sp; ++j) if (stack[j].idx == idx && (!is_source || stack[j].via_target == child_via)) {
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
        stack[sp++] = (eval_frame_t){ .idx = idx, .in_neg = child_neg, .via_target = child_via, .min_cycle = UINT16_MAX, .max_cycle = 0u, .neg_count = (uint16_t)(f->neg_count + child_neg), .frame_id = ++frame_seq };
        sc->memo_tag[mkey] = sc->memo_epoch; sc->memo_val[mkey] = 4u;
        continue;
pop_frame:;
        uint16_t depth = (uint16_t)(sp - 1u), mc = f->min_cycle, xc = f->max_cycle;
        const div_osiris_rete_node_t *fn = &db->rete_graph[f->idx];
        if (is_opaque_predicate(fn) && result != TRI_FALSE) result = TRI_UNKNOWN;
        bool is_source_frame = fn->node_type == 1u || fn->node_type == 2u;
        uint32_t frame_key = (f->idx << 1u) | (uint32_t)(f->via_target && is_source_frame);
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
        (c->node_type == 4u || c->node_type == 7u ||
         ((c->node_type == 3u || c->node_type == 6u) && !c->left_id))));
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
                    bind_active = fact_active_for_node(rt, db, n, (uint64_t)plen, pdigest, (uint64_t)slen, sdigest, iarg0);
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

static uint32_t order_pending_actions(const div_osiris_story_db_t *db,
                                      const uint32_t *active_list, uint32_t active_count,
                                      rete_scratch_t *sc)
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
    uint32_t fired = 0u;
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
            const div_osiris_rete_node_t *nu = &db->rete_graph[active_list[p]];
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
                    if (!append_pending_action(sc, &fired, &act)) return DIV_OSI_RT_FIRE_OOM;
                }
            } else if (nu->node_type == 7u && nu->action_name[0]) {
                div_osi_rt_action_t act = {0};
                osi_copy(act.action_name, sizeof(act.action_name), nu->action_name);
                osi_copy(act.arg0, sizeof(act.arg0), nu->action_arg0);
                osi_copy(act.arg1, sizeof(act.arg1), nu->action_arg1);
                act.iarg = nu->action_iarg;
                act.has_iarg = nu->action_has_iarg;
                act.rule_node_id = nu->id;
                if (!append_pending_action(sc, &fired, &act)) return DIV_OSI_RT_FIRE_OOM;
            }
        }
        for (uint32_t p = scc_head[c]; p != UINT32_MAX; p = scc_next[p]) {
            for (uint32_t e = head[p]; e != UINT32_MAX; e = next[e]) {
                uint32_t v = dst[e];
                if (comp[v] != c && --scc_indeg[comp[v]] == 0u)
                    heap_push_pos(heap, &qlen, comp[v], scc_head);
            }
        }
    }
    return fired;
}

uint32_t div_osiris_rt_fire_event_with_arity_cb(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                                const char *event_name, uint8_t arity_kind,
                                                const char *sarg0, int32_t iarg0,
                                                void (*on_action)(void *user, const div_osi_rt_action_t *act), void *user)
{
    if (!rt || !event_name || !event_name[0] || arity_kind > 2u) return 0u;
    if (!db || !db->rete_graph || !db->parsed_rete_count) return 0u;
    rete_scratch_t *sc = alloc_scratch(db);
    if (!sc) return DIV_OSI_RT_FIRE_OOM;
    sc->ev_node_arity_mask = event_node_arity_mask(db, event_name, arity_kind, sarg0, iarg0);
    uint8_t fk = db_pred_fact_kind(db, event_name, arity_kind, sarg0, iarg0);
    sc->ev_empty_args = (!sarg0 || !sarg0[0]) && iarg0 == 0;
    sc->ev_fk_mask = fk ? (uint8_t)(1u << fk) : 0u;
    uint32_t inserted_slot = UINT32_MAX;
    div_osi_rt_fact_t saved_fact = {0};
    uint32_t prev_fact_count = rt->fact_count;
    memcpy(sc->prev_marks, rt->active_node_marks, sizeof(sc->prev_marks));
    if (fk != FACT_INACTIVE) {
        int af = assert_fact_slot(rt, event_name, sarg0, iarg0, fk,
                                  fk == FACT_NULLARY && !db_has_non_nullary_node(db, event_name),
                                  &inserted_slot, &saved_fact);
        if (af < 0) {
            if (inserted_slot != UINT32_MAX) rt->facts[inserted_slot] = saved_fact;
            rt->fact_count = prev_fact_count;
            free_scratch(sc);
            return DIV_OSI_RT_FIRE_OOM;
        }
        if (af == 0 || (inserted_slot != UINT32_MAX && saved_fact.active != FACT_INACTIVE))
            sc->ev_fk_mask = 0u;
    }
    uint32_t steps = 0u;
    size_t slen = sarg0 ? strlen(sarg0) : 0u;
    uint8_t sdigest[32];
    osi_ci_sha256(sarg0, slen, sdigest);
    uint32_t active_count = run_rete_bfs(rt, db, event_name, slen, sdigest, iarg0, sc->active_list, &steps, sc);
    uint32_t fired = (active_count == DIV_OSI_RT_FIRE_OOM)
        ? DIV_OSI_RT_FIRE_OOM
        : order_pending_actions(db, sc->active_list, active_count, sc);
    if (fired == DIV_OSI_RT_FIRE_OOM) {
        if (inserted_slot != UINT32_MAX) rt->facts[inserted_slot] = saved_fact;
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
