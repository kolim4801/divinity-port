/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "div_osiris_runtime.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static bool osi_ci_eq(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        ++a; ++b;
    }
    return *a == '\0' && *b == '\0';
}

static void osi_copy(char *dst, size_t cap, const char *src)
{
    size_t i = 0u;
    if (!cap) return;
    if (src) {
        while (src[i] && i + 1u < cap) {
            unsigned char c = (unsigned char)src[i];
            dst[i++] = (c >= 32u && c <= 126u) ? (char)c : ' ';
        }
    }
    dst[i] = '\0';
}

void div_osiris_rt_init(div_osiris_runtime_t *rt)
{
    if (!rt) return;
    memset(rt, 0, sizeof(*rt));
}

void div_osiris_rt_set_flag(div_osiris_runtime_t *rt, const char *key, int32_t value)
{
    if (!rt || !key || !key[0]) return;
    for (uint32_t i = 0u; i < rt->flag_count; ++i) {
        if (rt->flags[i].active && osi_ci_eq(rt->flags[i].key, key)) {
            rt->flags[i].value = value;
            return;
        }
    }
    if (rt->flag_count < DIV_OSI_RT_MAX_FLAGS) {
        div_osi_rt_flag_t *f = &rt->flags[rt->flag_count++];
        osi_copy(f->key, sizeof(f->key), key);
        f->value = value;
        f->active = 1u;
    }
}

bool div_osiris_rt_get_flag(const div_osiris_runtime_t *rt, const char *key, int32_t *out_val)
{
    if (!rt || !key || !key[0]) return false;
    for (uint32_t i = 0u; i < rt->flag_count; ++i) {
        if (rt->flags[i].active && osi_ci_eq(rt->flags[i].key, key)) {
            if (out_val) *out_val = rt->flags[i].value;
            return true;
        }
    }
    return false;
}

void div_osiris_rt_set_default_dialog(div_osiris_runtime_t *rt, const char *npc, const char *dlg)
{
    if (!rt || !npc || !npc[0] || !dlg || !dlg[0]) return;
    for (uint32_t i = 0u; i < rt->defdlg_count; ++i) {
        if (rt->defdlgs[i].active && osi_ci_eq(rt->defdlgs[i].npc_name, npc)) {
            osi_copy(rt->defdlgs[i].dialog_name, sizeof(rt->defdlgs[i].dialog_name), dlg);
            return;
        }
    }
    if (rt->defdlg_count < DIV_OSI_RT_MAX_DEF_DLGS) {
        div_osi_rt_defdlg_t *d = &rt->defdlgs[rt->defdlg_count++];
        osi_copy(d->npc_name, sizeof(d->npc_name), npc);
        osi_copy(d->dialog_name, sizeof(d->dialog_name), dlg);
        d->active = 1u;
    }
}

const char *div_osiris_rt_get_default_dialog(const div_osiris_runtime_t *rt, const char *npc)
{
    if (!rt || !npc || !npc[0]) return NULL;
    for (uint32_t i = 0u; i < rt->defdlg_count; ++i) {
        if (rt->defdlgs[i].active && osi_ci_eq(rt->defdlgs[i].npc_name, npc))
            return rt->defdlgs[i].dialog_name;
    }
    return NULL;
}

bool div_osiris_rt_assert_fact(div_osiris_runtime_t *rt, const char *pred, const char *sarg0, int32_t iarg0)
{
    if (!rt || !pred || !pred[0]) return false;
    for (uint32_t i = 0u; i < rt->fact_count; ++i) {
        if (rt->facts[i].active && osi_ci_eq(rt->facts[i].pred, pred) &&
            osi_ci_eq(rt->facts[i].sarg0, sarg0 ? sarg0 : "") && rt->facts[i].iarg0 == iarg0)
            return false;
    }
    uint32_t slot = rt->fact_count < DIV_OSI_RT_MAX_FACTS ? rt->fact_count++ : (rt->total_steps % DIV_OSI_RT_MAX_FACTS);
    div_osi_rt_fact_t *f = &rt->facts[slot];
    osi_copy(f->pred, sizeof(f->pred), pred);
    osi_copy(f->sarg0, sizeof(f->sarg0), sarg0 ? sarg0 : "");
    f->iarg0 = iarg0;
    f->active = 1u;
    return true;
}

bool div_osiris_rt_has_fact(const div_osiris_runtime_t *rt, const char *pred)
{
    if (!rt || !pred || !pred[0]) return false;
    for (uint32_t i = 0u; i < rt->fact_count; ++i) {
        if (rt->facts[i].active && osi_ci_eq(rt->facts[i].pred, pred))
            return true;
    }
    return false;
}

static inline void mark_node_active(div_osiris_runtime_t *rt, uint32_t id)
{
    uint32_t w = id >> 5;
    if (w < 512u) rt->active_node_marks[w] |= (1u << (id & 31u));
}

static inline bool is_node_active(const div_osiris_runtime_t *rt, uint32_t id)
{
    uint32_t w = id >> 5;
    return w < 512u && ((rt->active_node_marks[w] & (1u << (id & 31u))) != 0u);
}

static const div_osiris_rete_node_t *find_rete_node(const div_osiris_story_db_t *db, uint32_t id)
{
    if (!db || !db->rete_graph || id == 0u) return NULL;
    if (id <= db->parsed_rete_count && db->rete_graph[id - 1u].id == id)
        return &db->rete_graph[id - 1u];
    for (uint32_t i = 0u; i < db->parsed_rete_count; ++i) {
        if (db->rete_graph[i].id == id) return &db->rete_graph[i];
    }
    return NULL;
}

uint32_t div_osiris_rt_fire_event(div_osiris_runtime_t *rt, const div_osiris_story_db_t *db,
                                  const char *event_name, const char *sarg0, int32_t iarg0,
                                  div_osi_rt_action_t *out_actions, uint32_t max_actions)
{
    if (!rt || !event_name || !event_name[0]) return 0u;
    (void)div_osiris_rt_assert_fact(rt, event_name, sarg0, iarg0);
    if (!db || !db->rete_graph || db->parsed_rete_count == 0u) return 0u;

    /* Fixed stack worklist — zero heap allocations, strictly bounded by DIV_OSI_RT_MAX_STEPS. */
    uint32_t queue[256];
    uint32_t qhead = 0u, qtail = 0u;
    uint32_t fired = 0u, steps = 0u;

    for (uint32_t i = 0u; i < db->parsed_rete_count && qtail < 256u; ++i) {
        const div_osiris_rete_node_t *n = &db->rete_graph[i];
        if ((n->node_type == 1u || n->node_type == 2u) && n->name[0] && osi_ci_eq(n->name, event_name)) {
            mark_node_active(rt, n->id);
            if (n->target_id != 0u) queue[qtail++] = n->target_id;
        }
    }

    while (qhead < qtail && steps < DIV_OSI_RT_MAX_STEPS) {
        uint32_t nid = queue[qhead++];
        ++steps;
        const div_osiris_rete_node_t *n = find_rete_node(db, nid);
        if (!n) continue;

        bool pass = false;
        switch (n->node_type) {
        case 1u:
        case 2u:
        case 3u:
            pass = true;
            break;
        case 4u: /* AND join: fire when both parents (when present) are active */
            pass = (n->left_id == 0u || is_node_active(rt, n->left_id)) &&
                   (n->right_id == 0u || is_node_active(rt, n->right_id));
            break;
        case 5u: /* NOT-AND join: fire when left active and right NOT active */
            pass = (n->left_id == 0u || is_node_active(rt, n->left_id)) &&
                   (n->right_id == 0u || !is_node_active(rt, n->right_id));
            break;
        case 6u: /* RelOp filter */
            pass = (n->left_id == 0u || is_node_active(rt, n->left_id));
            break;
        case 7u: /* RULE action */
            mark_node_active(rt, n->id);
            if (n->action_name[0]) {
                if (out_actions && fired < max_actions) {
                    osi_copy(out_actions[fired].action_name, sizeof(out_actions[fired].action_name), n->action_name);
                    out_actions[fired].rule_node_id = n->id;
                }
                ++fired;
                ++rt->total_rules_fired;
            }
            break;
        default:
            break;
        }

        if (pass) {
            mark_node_active(rt, n->id);
            if (n->target_id != 0u && qtail < 256u) {
                queue[qtail++] = n->target_id;
            }
        }
    }

    rt->total_steps += steps;
    return fired;
}
