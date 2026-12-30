/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/osiris.h"
#include "div_story_runtime.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "CHECK failed at line %d: %s\n", __LINE__, #expr); abort(); } } while (0)

typedef struct {
    int open_calls, flag_calls, tp_calls, quest_calls, defdlg_calls, startdlg_calls, res_calls, rete_calls;
    const char *last_open, *last_flag, *last_tp, *last_quest, *last_dlg, *last_start_dlg, *last_res, *last_rete;
    int32_t last_flag_val, last_qstat;
} dispatch_log_t;

static void log_open(void *u, const char *s) { dispatch_log_t *l = u; ++l->open_calls; l->last_open = s; }
typedef struct { bool loaded; int open_calls, loaded_open_calls, hp_calls, rete_calls; } effect_capacity_ctx_t;
static void capacity_rete(void *u, const char *name)
{
    effect_capacity_ctx_t *ctx = u;
    (void)name; ++ctx->rete_calls;
}
static uint32_t capacity_collect_targets(void *u, uint8_t kind, const char *name,
                                         uint32_t *out_loaded_ids, uint32_t max_loaded_ids,
                                         uint32_t *out_loaded_count,
                                         div_story_effect_target_t *out_unloaded, uint32_t max_unloaded)
{
    effect_capacity_ctx_t *ctx = u;
    (void)kind; (void)name;
    if (ctx->loaded) {
        *out_loaded_count = 1u;
        if (max_loaded_ids) out_loaded_ids[0] = 42u;
        return 0u;
    }
    *out_loaded_count = 0u;
    if (max_unloaded) out_unloaded[0] = (div_story_effect_target_t){0u, 123u};
    return 1u;
}
static void capacity_open_loaded(void *u, const char *name)
{
    effect_capacity_ctx_t *ctx = u;
    (void)name; ++ctx->loaded_open_calls;
}
static void capacity_apply_loaded(void *user, uint8_t kind, const uint32_t *loaded_ids, uint32_t loaded_count, int32_t value)
{
    effect_capacity_ctx_t *ctx = user;
    (void)loaded_ids; (void)loaded_count; (void)value;
    if (kind == DIV_STORY_EFFECT_OPEN_DOOR) ++ctx->open_calls;
    if (kind == DIV_STORY_EFFECT_SET_HP) ++ctx->hp_calls;
}
static void capacity_open(void *u, const char *name)
{
    effect_capacity_ctx_t *ctx = u;
    (void)name; ++ctx->open_calls;
}
static void capacity_hp(void *u, const char *name, int32_t hp)
{
    effect_capacity_ctx_t *ctx = u;
    (void)name; (void)hp; ++ctx->hp_calls;
}
typedef struct { div_story_runtime_t *rt; int flag_calls, open_calls, quest_calls; } effect_order_ctx_t;
static uint32_t order_collect(void *u, uint8_t kind, const char *name,
                              uint32_t *ids, uint32_t max_ids, uint32_t *count,
                              div_story_effect_target_t *out, uint32_t max_out)
{
    (void)u;
    CHECK(kind == DIV_STORY_EFFECT_OPEN_DOOR && strcmp(name, "DoorTarget") == 0);
    *count = 1u;
    if (max_ids) ids[0] = 42u;
    if (max_out) out[0] = (div_story_effect_target_t){0u, 555u};
    return 1u;
}
static void order_flag(void *u, const char *name, int32_t value)
{
    effect_order_ctx_t *ctx = u;
    CHECK(strcmp(name, "FLAG_FIRST") == 0 && value == 1);
    CHECK(ctx->open_calls == 0 && ctx->rt->pending_effect_count == 0u);
    ++ctx->flag_calls;
}
static void fill_reserved_flag(void *u, const char *name, int32_t value)
{
    effect_order_ctx_t *ctx = u;
    (void)name; (void)value;
    for (uint32_t i = 0u; i < DIV_STORY_MAX_PENDING_EFFECTS - 1u; ++i)
        CHECK(div_story_runtime_push_pending_effect(ctx->rt, 0u, DIV_STORY_EFFECT_SET_HP, (uint64_t)i + 1u, 1));
    CHECK(!div_story_runtime_push_pending_effect(ctx->rt, 0u, DIV_STORY_EFFECT_SET_HP,
                                                 DIV_STORY_MAX_PENDING_EFFECTS, 1));
    ++ctx->flag_calls;
}
static void remove_planned_flag(void *u, const char *name, int32_t value)
{
    effect_order_ctx_t *ctx = u;
    CHECK(strcmp(name, "FLAG_FIRST") == 0 && value == 1);
    div_story_runtime_remove_pending_effect(ctx->rt, 0u, DIV_STORY_EFFECT_OPEN_DOOR, 555u);
    CHECK(ctx->rt->pending_effect_count == DIV_STORY_MAX_PENDING_EFFECTS - 1u);
    CHECK(!div_story_runtime_push_pending_effect(ctx->rt, 0u, DIV_STORY_EFFECT_OPEN_DOOR, 999999u, 0));
    ++ctx->flag_calls;
}
static void fill_reserved_apply(void *u, uint8_t kind, const uint32_t *ids, uint32_t count, int32_t value)
{
    (void)u; (void)kind; (void)ids; (void)count; (void)value;
}
static void order_apply(void *u, uint8_t kind, const uint32_t *ids, uint32_t count, int32_t value)
{
    effect_order_ctx_t *ctx = u;
    CHECK(kind == DIV_STORY_EFFECT_OPEN_DOOR && count == 1u && ids[0] == 42u && value == 0);
    CHECK(ctx->flag_calls == 1 && ctx->quest_calls == 0);
    ++ctx->open_calls;
}
static void order_quest(void *u, const char *name, int32_t value)
{
    effect_order_ctx_t *ctx = u;
    CHECK(strcmp(name, "Q_AFTER") == 0 && value == 1);
    CHECK(ctx->open_calls == 1 && ctx->rt->pending_effect_count == 1u);
    CHECK(ctx->rt->pending_effects[0].world_instance_id == 555u &&
          ctx->rt->pending_effects[0].kind == DIV_STORY_EFFECT_OPEN_DOOR);
    ++ctx->quest_calls;
}
static void log_flag(void *u, const char *s, int32_t v) { dispatch_log_t *l = u; ++l->flag_calls; l->last_flag = s; l->last_flag_val = v; }
static void log_tp(void *u, const char *s) { dispatch_log_t *l = u; ++l->tp_calls; l->last_tp = s; }
static void log_quest(void *u, const char *s, int32_t v) { dispatch_log_t *l = u; ++l->quest_calls; l->last_quest = s; l->last_qstat = v; }
static void log_default_dialog(void *u, const char *npc, const char *s) { dispatch_log_t *l = u; (void)npc; ++l->defdlg_calls; l->last_dlg = s; }
static void log_start_dialog(void *u, const char *npc, const char *s) { dispatch_log_t *l = u; (void)npc; ++l->startdlg_calls; l->last_start_dlg = s; }
static void noop_start_dialog(void *u, const char *n, const char *d) { (void)u; (void)n; (void)d; }
static void log_resurrect(void *u, const char *s) { dispatch_log_t *l = u; ++l->res_calls; l->last_res = s; }
static void log_rete(void *u, const char *s) { dispatch_log_t *l = u; ++l->rete_calls; l->last_rete = s; }
static bool resolve_dup_dialog(void *u, const char *npc, const char *dialog,
                               uint32_t *out_map_id, uint32_t *entity, uint64_t *world, uint32_t *index, bool *active, bool *out_needs_alias)
{
    (void)u;
    if (out_needs_alias) *out_needs_alias = false;
    if (out_map_id) *out_map_id = 0u;
    if (strcmp(npc, "Dup Display Name") != 0 || strcmp(dialog, "dlg_dup") != 0) return false;
    *entity = 0u; *world = 100u; *index = 1u; *active = false;
    return true;
}

typedef struct { div_story_runtime_t *rt; uint32_t calls; } pop_dialog_ctx_t;

static bool resolve_pop_dialog(void *u, const char *npc, const char *dialog,
                               uint32_t *map, uint32_t *entity, uint64_t *world,
                               uint32_t *index, bool *active, bool *needs_alias)
{
    (void)u;
    if (strcmp(npc, "Dup_2") == 0 && strcmp(dialog, "dlg_dup") == 0) {
        *entity = 0u; *world = 102u; *index = 1u;
    } else if (strcmp(npc, "NPC_Up") == 0 && strcmp(dialog, "dlg_up") == 0) {
        *entity = 5u; *world = 500u; *index = 9u;
    } else return false;
    *map = 0u; *active = false; *needs_alias = false;
    return true;
}

static void pop_start_dialog(void *u, const char *npc, const char *dialog)
{
    pop_dialog_ctx_t *ctx = u;
    (void)npc; (void)dialog;
    if (++ctx->calls == 1u) (void)div_story_runtime_pop_pending_dialog(ctx->rt, NULL);
}

static bool resolve_same_dialog(void *u, const char *npc, const char *dialog,
                                uint32_t *out_map_id, uint32_t *entity, uint64_t *world, uint32_t *index, bool *active, bool *out_needs_alias)
{
    (void)u;
    if (out_needs_alias) *out_needs_alias = false;
    if (strcmp(npc, "NPC_Same") != 0 || strcmp(dialog, "dlg_same") != 0) return false;
    *out_map_id = 0u; *entity = 0u; *world = 999999u; *index = 7u; *active = false;
    return true;
}

static bool resolve_distinct_dialog(void *u, const char *npc, const char *dialog,
                                    uint32_t *map, uint32_t *entity, uint64_t *world,
                                    uint32_t *index, bool *active, bool *out_needs_alias)
{
    (void)u;
    if (out_needs_alias) *out_needs_alias = false;
    if (strcmp(npc, "NPC_Dup_A") == 0 && strcmp(dialog, "dlg_dup") == 0) {
        *world = 100u; *index = 1u;
    } else if (strcmp(npc, "NPC_Dup_B") == 0 && strcmp(dialog, "dlg_dup") == 0) {
        *world = 101u; *index = 1u;
    } else if (strcmp(npc, "NPC_New_A") == 0 && strcmp(dialog, "dlg_new_a") == 0) {
        *world = 900001u; *index = 2u;
    } else if (strcmp(npc, "NPC_New_B") == 0 && strcmp(dialog, "dlg_new_b") == 0) {
        *world = 900002u; *index = 3u;
    } else {
        return false;
    }
    *map = 0u; *entity = 0u; *active = false;
    return true;
}

typedef struct {
    dispatch_log_t log;
    div_story_runtime_t *rt;
} alias_dialog_ctx_t;

static void alias_default_dialog(void *u, const char *npc, const char *dialog)
{
    alias_dialog_ctx_t *ctx = u;
    log_default_dialog(&ctx->log, npc, dialog);
    CHECK(div_story_runtime_set_alias(ctx->rt, 0u, 0u, 200u, 1u, "NPC_East_Guard"));
}

static bool resolve_alias_dialog(void *u, const char *npc, const char *dialog,
                                 uint32_t *out_map_id, uint32_t *entity, uint64_t *world, uint32_t *index, bool *active, bool *out_needs_alias)
{
    alias_dialog_ctx_t *ctx = u;
    if (out_needs_alias) *out_needs_alias = false;
    if (out_map_id) *out_map_id = 0u;
    if (strcmp(npc, "NPC_East_Guard") == 0 && strcmp(dialog, "dlg1") == 0) {
        *world = 200u; *index = 1u;
    } else if (strcmp(npc, "NPC_Guard") == 0 && strcmp(dialog, "dlg2") == 0 &&
               div_story_runtime_find_alias(ctx->rt, 0u, 0u, 200u, 1u) != NULL) {
        *world = 201u; *index = 2u;
    } else {
        return false;
    }
    *entity = 0u; *active = false;
    return true;
}

typedef struct {
    dispatch_log_t log;
    div_story_runtime_t *rt;
    bool new_target;
} sync_alias_ctx_t;

static bool resolve_sync_alias_dialog(void *u, const char *npc, const char *dialog,
                                      uint32_t *map, uint32_t *entity, uint64_t *world,
                                      uint32_t *index, bool *active, bool *out_needs_alias)
{
    sync_alias_ctx_t *ctx = u;
    if (out_needs_alias) *out_needs_alias = false;
    if (strcmp(dialog, "dlg_dup") != 0) return false;
    if (strcmp(npc, "NPC_Alias_A") == 0) {
        if (out_needs_alias) *out_needs_alias = true;
        *world = 100u; *index = 1u;
    } else if (strcmp(npc, "NPC_Alias_B") == 0 &&
               div_story_runtime_find_alias(ctx->rt, 0u, 0u, 100u, 1u) != NULL) {
        *world = ctx->new_target ? 999999u : 101u;
        *index = ctx->new_target ? 5u : 1u;
    } else {
        return false;
    }
    *map = 0u; *entity = 0u; *active = false;
    return true;
}

typedef struct { uint32_t map_id, nidx; uint64_t wid; } live_target_ctx_t;

static void mutate_target(void *u, const char *npc)
{
    live_target_ctx_t *ctx = u;
    CHECK(strcmp(npc, "NPC_Target") == 0);
    ctx->map_id = 3u; ctx->wid = 777u; ctx->nidx = 9u;
}

static bool resolve_live_target(void *u, const char *npc, const char *dialog,
                                uint32_t *map, uint32_t *entity, uint64_t *world,
                                uint32_t *index, bool *active, bool *out_needs_alias)
{
    live_target_ctx_t *ctx = u;
    if (out_needs_alias) *out_needs_alias = false;
    CHECK(strcmp(npc, "NPC_Target") == 0 && strcmp(dialog, "dlg_live") == 0);
    *map = ctx->map_id; *entity = 1u; *world = ctx->wid; *index = ctx->nidx; *active = false;
    return true;
}

typedef struct {
    div_story_runtime_t *rt;
    int start_calls, rete_calls, flag_on_first, flag_on_second;
} ordered_dialog_ctx_t;

static void ordered_start_dialog(void *u, const char *npc, const char *dialog)
{
    ordered_dialog_ctx_t *ctx = u;
    int32_t val = 0;
    (void)npc; (void)dialog;
    int flag_set = div_osiris_rt_get_flag(&ctx->rt->osiris_rt, "FLAG_LATER", &val) && val == 1;
    ++ctx->start_calls;
    if (ctx->start_calls == 1) ctx->flag_on_first = flag_set;
    if (ctx->start_calls == 2) ctx->flag_on_second = flag_set;
}

static void ordered_rete_action(void *u, const char *action)
{
    ordered_dialog_ctx_t *ctx = u;
    (void)action;
    ++ctx->rete_calls;
}

typedef struct {
    div_osiris_runtime_t *rt;
    const div_osiris_story_db_t *db;
    uint32_t calls;
} reentrant_ctx_t;

static void reentrant_action(void *user, const div_osi_rt_action_t *act)
{
    reentrant_ctx_t *ctx = user;
    ++ctx->calls;
    if (act->rule_node_id == 3u)
        (void)div_osiris_rt_fire_event(ctx->rt, ctx->db, "Fact", NULL, 0, NULL, 0);
}

typedef struct {
    div_osiris_story_db_t *db;
    uint32_t calls;
    char first[48], second[48];
} free_graph_ctx_t;

static void free_graph_action(void *user, const div_osi_rt_action_t *act)
{
    free_graph_ctx_t *ctx = user;
    if (ctx->calls++ == 0u) {
        memcpy(ctx->first, act->action_name, sizeof(ctx->first));
        free(ctx->db->rete_graph);
        ctx->db->rete_graph = NULL;
        ctx->db->parsed_rete_count = 0u;
    } else {
        memcpy(ctx->second, act->action_name, sizeof(ctx->second));
    }
}


typedef struct {
    uint8_t *data;
    size_t len, cap;
} buf_t;

static void buf_grow(buf_t *b, size_t need)
{
    if (b->len + need <= b->cap) return;
    size_t nc = b->cap ? b->cap * 2u : 1024u;
    while (nc < b->len + need) nc *= 2u;
    b->data = realloc(b->data, nc);
    CHECK(b->data != NULL);
    b->cap = nc;
}

static void put_u8(buf_t *b, uint8_t v) { buf_grow(b, 1); b->data[b->len++] = v; }
static void put_u32(buf_t *b, uint32_t v)
{
    put_u8(b, (uint8_t)v); put_u8(b, (uint8_t)(v >> 8));
    put_u8(b, (uint8_t)(v >> 16)); put_u8(b, (uint8_t)(v >> 24));
}
static void put_xstr(buf_t *b, const char *s)
{
    for (size_t i = 0; s[i]; ++i) put_u8(b, (uint8_t)s[i] ^ DIV_OSIRIS_XOR_KEY);
    put_u8(b, DIV_OSIRIS_XOR_KEY);
}
static void put_arg_int(buf_t *b, int32_t v)
{
    put_u8(b, 0x30u); put_u32(b, 1u); put_u32(b, (uint32_t)v); put_u32(b, 1u);
}
static void put_arg_str(buf_t *b, uint32_t ty, const char *s)
{
    put_u8(b, 0x30u); put_u32(b, ty);
    if (ty == 3u) put_u8(b, 0u);
    put_xstr(b, s); put_u32(b, 1u);
}
static void put_call_hdr(buf_t *b, const char *fn, uint8_t argc)
{
    put_xstr(b, fn); put_u8(b, 1u); put_u8(b, argc); put_u8(b, 0u);
}

static void put_story_header(buf_t *b)
{
    memset(b, 0, sizeof(*b));
    buf_grow(b, DIV_OSIRIS_STORY_HEADER_END + 64u);
    memset(b->data, 0, DIV_OSIRIS_STORY_HEADER_END);
    b->data[0] = 0u;
    const char *banner = "Osiris save file syn. Version 1.4.";
    memcpy(b->data + 1u, banner, strlen(banner) + 1u);
    size_t off = 1u + strlen(banner) + 1u;
    b->data[off] = 1u; b->data[off + 1u] = 4u;
    const char *rt = "2.7.68";
    memcpy(b->data + off + 4u, rt, strlen(rt) + 1u);
    b->len = DIV_OSIRIS_STORY_HEADER_END;

    put_u32(b, 128u);
}

static void build_synthetic_story(buf_t *b)
{
    put_story_header(b);
    put_u32(b, 1u); /* 1 ident */
    put_xstr(b, "SYN_NPC_Test");
    for (int i = 0; i < 17; ++i) put_u8(b, 0u);

    put_u32(b, 1u); /* 1 func */
    put_u32(b, 42u); /* rete node count */
    /* func[0]: arity=2, 29-byte prefix */
    put_u32(b, 2u);
    for (int i = 0; i < 25; ++i) put_u8(b, 0u);
    put_xstr(b, "DefaultDialog");
    put_u32(b, 1u); put_u8(b, 0u);

    /* Empty retail RETE section between funcs and goals */
    put_u8(b, 1u); put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 0u);

    /* Goal table: 2 goals */
    put_u32(b, 2u);

    /* Goal 1: Synthetic root goal with 6 init calls (incl. 0xFFFFFFFF marker) */
    put_u32(b, 1u);
    put_xstr(b, "SYN_Opening");
    put_u8(b, 0u);   /* completed=0 */
    put_u32(b, 0u);  /* parent_count=0 */
    put_u32(b, 1u);  /* subgoal_count=1 */
    put_u32(b, 2u);  /* child id=2 */
    put_u8(b, 0u);   /* state */
    put_u32(b, 7u);  /* init_count */
    /* 1. DefaultDialog */
    put_call_hdr(b, "DefaultDialog", 3u);
    put_arg_str(b, 4u, "NPC_Syn_Guide");
    put_arg_str(b, 6u, "DLG_Syn_Guide");
    put_arg_str(b, 16u, "QST_Syn_Intro");
    put_u32(b, 0u);
    /* 2. Trader + SetTradeStats */
    put_call_hdr(b, "Trader", 2u);
    put_arg_str(b, 4u, "NPC_Syn_Guide");
    put_arg_str(b, 3u, "TRD_Syn_Goods");
    put_u32(b, 0u);
    put_call_hdr(b, "SetTradeStats", 4u);
    put_arg_str(b, 4u, "NPC_Syn_Guide");
    put_arg_int(b, 750);
    put_arg_int(b, 115);
    put_arg_int(b, 55);
    put_u32(b, 0u);
    /* 3. DialogEvent_QuestData */
    put_call_hdr(b, "DialogEvent_QuestData", 4u);
    put_arg_str(b, 6u, "DLG_Syn_Guide");
    put_arg_str(b, 3u, "EV_MeetGuide");
    put_arg_str(b, 16u, "QST_Syn_Intro");
    put_arg_int(b, 2);
    put_u32(b, 0u);
    /* 4. SetHitpoints */
    put_call_hdr(b, "SetHitpoints", 2u);
    put_arg_str(b, 4u, "NPC_Syn_Guide");
    put_arg_int(b, 120);
    put_u32(b, 0u);
    /* 5. ExpForLevel */
    put_call_hdr(b, "ExpForLevel", 2u);
    put_arg_int(b, 2);
    put_arg_int(b, 500);
    put_u32(b, 0u);
    /* 6. Empty marker (0xAD, 0xFFFFFFFF) */
    put_xstr(b, "");
    put_u32(b, 0xFFFFFFFFu);
    put_u32(b, 0u); /* exit_count */

    /* Goal 2: child goal */
    put_u32(b, 2u);
    put_xstr(b, "SYN_ChildGoal");
    put_u8(b, 1u);
    put_u32(b, 1u);
    put_u32(b, 1u); /* parent=1 */
    put_u32(b, 0u); /* subgoal_count=0 */
    put_u8(b, 2u);
    put_u32(b, 1u); /* init_count */
    put_call_hdr(b, "SetQuestStatus", 2u);
    put_arg_str(b, 16u, "QST_Syn_Intro");
    put_arg_int(b, 1);
    put_u32(b, 0u);
    put_u32(b, 0u); /* exit_count */

    /* 4-byte EOF trailer (matches retail story.000) */
    put_u32(b, 0u);
}

/* Fixtures emit the complete retail RETE preamble count, Rule tail, and empty Adapter/DB counts required by v4.1. */
static void build_proc_story(buf_t *b)
{
    put_story_header(b);
    put_u32(b, 0u); /* identifiers */
    put_u32(b, 2u); /* functions */
    put_u32(b, 3u); /* RETE nodes */
    const char *names[] = { "EvStart", "SubProc" };
    for (uint32_t i = 0u; i < 2u; ++i) {
        /* Zero-arity prefixes are 29 bytes for the first function and 34 thereafter. */
        for (uint32_t j = 0u; j < (i == 0u ? 8u : 13u); ++j) put_u8(b, 0u);
        put_u32(b, i + 1u);
        put_u8(b, i == 0u ? 1u : 5u);
        for (uint32_t j = 0u; j < 16u; ++j) put_u8(b, 0u);
        put_xstr(b, names[i]);
        put_u32(b, 0u); /* tail count */
    }
    put_u8(b, 1u); put_u32(b, 0u); put_u32(b, 3u); /* RETE preamble */
    for (uint32_t i = 0u; i < 2u; ++i) {
        put_u8(b, 2u); put_u32(b, i + 1u); put_u32(b, 0u);
        put_xstr(b, names[i]);
        put_u8(b, 0u); put_u32(b, 1u); /* one target edge */
        put_u32(b, i + 2u); put_u32(b, 0u); put_u32(b, 0u);
    }
    put_u8(b, 7u); put_u32(b, 3u); put_u32(b, 0u);
    put_xstr(b, "");
    for (uint32_t i = 0u; i < 12u; ++i) put_u8(b, 0u);
    put_u32(b, 2u); /* rule input */
    for (uint32_t i = 0u; i < 21u; ++i) put_u8(b, 0u);
    put_u32(b, 1u); put_xstr(b, "ProcAction");
    put_u8(b, 1u); put_u8(b, 0u); put_u8(b, 1u); put_u32(b, 0u);

    put_u8(b, 0u); put_u32(b, 0u); /* Rule tail */
    put_u32(b, 0u); put_u32(b, 0u); /* Adapter and DB tables */
    put_u32(b, 1u); put_u32(b, 1u); put_xstr(b, "ProcGoal");
    put_u8(b, 0u); put_u32(b, 0u); put_u32(b, 0u); put_u8(b, 0u);
    put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 0u); /* init, exit, trailer */
}

static void build_v41_story(buf_t *b, uint32_t truncate)
{
    put_story_header(b);
    put_u32(b, 0u); put_u32(b, 1u); put_u32(b, 6u);
    for (uint32_t i = 0u; i < 8u; ++i) put_u8(b, 0u);
    put_u32(b, 1u); put_u8(b, 1u);
    for (uint32_t i = 0u; i < 16u; ++i) put_u8(b, 0u);
    put_xstr(b, "Event"); put_u32(b, 0u);
    put_u8(b, 1u); put_u32(b, 0u); put_u32(b, 6u);
    for (uint32_t i = 1u; i <= 3u; ++i) {
        put_u8(b, (uint8_t)i); put_u32(b, i); put_u32(b, 0u); put_xstr(b, "Node");
        put_u8(b, (uint8_t)i); if (i != 3u) put_u32(b, 0u);
    }
    put_u8(b, 4u); put_u32(b, 4u); put_u32(b, 0u); put_xstr(b, "And");
    put_u32(b, 5u); put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 1u);
    put_u32(b, 2u); put_u32(b, 1u); put_u32(b, 2u);
    for (uint32_t i = 28u; i < 62u; ++i) put_u8(b, 0u);
    put_u8(b, 6u); put_u32(b, 5u); put_u32(b, 0u); put_xstr(b, "Rel");
    put_u32(b, 6u); put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 4u); put_u32(b, 1u);
    for (uint32_t i = 20u; i < 37u; ++i) put_u8(b, 0u);
    put_u8(b, 2u); put_u8(b, 3u);
    put_u8(b, 0x30u); put_u32(b, 1u); put_u32(b, 42u);
    put_u8(b, 0x30u); put_u32(b, 2u); put_u32(b, 0x3fc00000u); put_u32(b, 4u);
    put_u8(b, 7u); put_u32(b, 6u); put_u32(b, 0u); put_xstr(b, "Rule");
    for (uint32_t i = 0u; i < 12u; ++i) put_u8(b, 0u);
    put_u32(b, 5u); put_u32(b, 1u);
    for (uint32_t i = 20u; i < 37u; ++i) put_u8(b, 0u);
    put_u32(b, 1u); put_xstr(b, "Action"); put_u8(b, 1u); put_u8(b, 1u);
    put_u8(b, 1u); put_u8(b, 0x30u); put_u32(b, 1u); put_u32(b, 7u);
    put_u8(b, 0u); put_u8(b, 0u); put_u8(b, 1u); put_u8(b, 9u); put_u8(b, 0u); put_u8(b, 1u);
    put_u8(b, 1u); put_u32(b, 0u);
    put_u8(b, 0u); put_u32(b, 0u);
    size_t tables = b->len;
    put_u32(b, 2u); put_u32(b, 1u); put_u8(b, 1u); put_u8(b, 2u);
    put_u8(b, 0x30u); put_u32(b, 1u); put_u32(b, 99u);
    put_u8(b, 12u); for (uint32_t i = 0u; i < 12u; ++i) put_u8(b, (uint8_t)i);
    put_u8(b, 2u); put_u8(b, 0u); put_u8(b, 1u); put_u8(b, 2u); put_u8(b, 3u);
    put_u32(b, 2u); put_u8(b, 0u); put_u8(b, 0u); put_u8(b, 0u);
    put_u32(b, 1u); put_u32(b, 1u); put_u8(b, 3u);
    put_u32(b, 1u); put_u32(b, 2u); put_u32(b, 3u); put_u32(b, 1u); put_u8(b, 3u);
    put_u8(b, 0x30u); put_u32(b, 1u); put_u32(b, 17u);
    put_u8(b, 0x30u); put_u32(b, 2u); put_u32(b, 0x40200000u);
    put_u8(b, 0x30u); put_u32(b, 5u); put_xstr(b, "hello");
    if (truncate == 1u) b->len = tables + 6u;
    if (truncate == 2u) --b->len;
    put_u32(b, 1u); put_u32(b, 1u); put_xstr(b, "Goal");
    put_u8(b, 0u); put_u32(b, 0u); put_u32(b, 0u); put_u8(b, 0u);
    put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 0u);
}

static void build_action_arg_story(buf_t *b, bool phantom_header)
{
    put_story_header(b);
    put_u32(b, 0u); put_u32(b, 1u); put_u32(b, 2u);
    for (uint32_t i = 0u; i < 8u; ++i) put_u8(b, 0u);
    put_u32(b, 1u); put_u8(b, 1u);
    for (uint32_t i = 0u; i < 16u; ++i) put_u8(b, 0u);
    put_xstr(b, "OpenEv"); put_u32(b, 0u);
    put_u8(b, 1u); put_u32(b, 0u); put_u32(b, 2u);
    put_u8(b, 2u); put_u32(b, 1u); put_u32(b, 0u);
    put_xstr(b, "OpenEv"); put_u8(b, 0u); put_u32(b, 1u);
    put_u32(b, 2u); put_u32(b, 0u); put_u32(b, 0u);
    put_u8(b, 7u); put_u32(b, 2u); put_u32(b, 0u); put_xstr(b, "");
    for (uint32_t i = 0u; i < 12u; ++i) put_u8(b, 0u);
    put_u32(b, 1u);
    for (uint32_t i = 0u; i < 21u; ++i) put_u8(b, 0u);
    put_u32(b, 1u); put_xstr(b, "Open");
    put_u8(b, 1u); put_u8(b, 1u);
    if (phantom_header) {
        put_u8(b, 1u); put_u8(b, 0x30u); put_u32(b, 1u);
        /* Raw bytes: 02 | 03 00 00 00 | 00 00 00 00 | AD (looks like nt=2, id=3, ref=0, name=""). */
        put_u32(b, 0x00000302u);
        put_u8(b, 0u); put_u8(b, 0u); put_u8(b, 0u); put_u8(b, 0u);
        put_u8(b, 0u); put_u8(b, DIV_OSIRIS_XOR_KEY);
    } else {
        put_u8(b, 0u); put_u8(b, 0x30u); put_u32(b, 5u);
        put_xstr(b, "OBJECT_Test_Door");
        put_u8(b, 1u); put_u8(b, 0u); put_u8(b, 0u);
    }
    put_u8(b, 1u); put_u32(b, 0u);
    put_u8(b, 0u); put_u32(b, 0u); /* Rule tail */
    put_u32(b, 0u); put_u32(b, 0u); /* Adapter and DB tables */
    put_u32(b, 1u); put_u32(b, 1u); put_xstr(b, "Goal");
    put_u8(b, 0u); put_u32(b, 0u); put_u32(b, 0u); put_u8(b, 0u);
    put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 0u);
}

static void build_partial_action_arg_story(buf_t *b, uint32_t mode)
{
    put_story_header(b);
    put_u32(b, 0u); put_u32(b, 1u); put_u32(b, 3u);
    for (uint32_t i = 0u; i < 8u; ++i) put_u8(b, 0u);
    put_u32(b, 1u); put_u8(b, 1u);
    for (uint32_t i = 0u; i < 16u; ++i) put_u8(b, 0u);
    put_xstr(b, "OpenEv"); put_u32(b, 0u);
    put_u8(b, 1u); put_u32(b, 0u); put_u32(b, 3u);
    put_u8(b, 2u); put_u32(b, 1u); put_u32(b, 0u);
    put_xstr(b, "OpenEv"); put_u8(b, 0u); put_u32(b, 1u);
    put_u32(b, 3u); put_u32(b, 0u); put_u32(b, 0u);
    put_u8(b, 2u); put_u32(b, 2u); put_u32(b, 0u);
    put_xstr(b, "OtherEv"); put_u8(b, 0u); put_u32(b, 0u);
    put_u8(b, 7u); put_u32(b, 3u); put_u32(b, 0u); put_xstr(b, "");
    for (uint32_t i = 0u; i < 12u; ++i) put_u8(b, 0u);
    put_u32(b, 1u);
    for (uint32_t i = 0u; i < 21u; ++i) put_u8(b, 0u);
    put_u32(b, 1u); put_xstr(b, "SetLocation");
    put_u8(b, 1u); put_u8(b, mode == 2u ? 3u : 2u);
    for (uint32_t i = 0u; i < (mode == 2u ? 3u : 2u); ++i) {
        put_u8(b, mode == 0u && i == 1u ? 1u : 0u); put_u8(b, 0x30u);
        put_u32(b, 5u); put_xstr(b, i == 0u ? "OBJECT_Test_Door" : "Var1");
        if (mode == 0u && i == 1u) {
            put_u8(b, 0u); put_u8(b, 0u); put_u8(b, 1u);
            put_u8(b, 0u); put_u8(b, 0u); put_u8(b, 1u);
        } else {
            put_u8(b, mode == 1u && i == 1u ? 2u : 1u);
            put_u8(b, 0u); put_u8(b, 0u);
        }
    }
    put_u8(b, 1u); put_u32(b, 0u);
    put_u8(b, 0u); put_u32(b, 0u); /* Rule tail */
    put_u32(b, 0u); put_u32(b, 0u); /* Adapter and DB tables */
    put_u32(b, 1u); put_u32(b, 1u); put_xstr(b, "Goal");
    put_u8(b, 0u); put_u32(b, 0u); put_u32(b, 0u); put_u8(b, 0u);
    put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 0u);
}

static void build_multi_action_story(buf_t *b)
{
    put_story_header(b);
    put_u32(b, 0u); put_u32(b, 1u); put_u32(b, 2u);
    for (uint32_t i = 0u; i < 8u; ++i) put_u8(b, 0u);
    put_u32(b, 1u); put_u8(b, 1u);
    for (uint32_t i = 0u; i < 16u; ++i) put_u8(b, 0u);
    put_xstr(b, "OpenEv"); put_u32(b, 0u);
    put_u8(b, 1u); put_u32(b, 0u); put_u32(b, 2u);
    put_u8(b, 2u); put_u32(b, 1u); put_u32(b, 0u);
    put_xstr(b, "OpenEv"); put_u8(b, 0u); put_u32(b, 1u);
    put_u32(b, 2u); put_u32(b, 0u); put_u32(b, 0u);
    put_u8(b, 7u); put_u32(b, 2u); put_u32(b, 0u); put_xstr(b, "");
    for (uint32_t i = 0u; i < 12u; ++i) put_u8(b, 0u);
    put_u32(b, 1u);
    for (uint32_t i = 0u; i < 21u; ++i) put_u8(b, 0u);
    put_u32(b, 2u); put_xstr(b, "Open");
    put_u8(b, 1u); put_u8(b, 1u);
    put_u8(b, 0u); put_u8(b, 0x30u); put_u32(b, 5u); put_xstr(b, "OBJECT_Door_1");
    put_u8(b, 1u); put_u8(b, 0u); put_u8(b, 0u);
    put_u8(b, 1u); put_u32(b, 0u);
    put_xstr(b, "SetFlag"); put_u8(b, 1u); put_u8(b, 2u);
    put_u8(b, 0u); put_u8(b, 0x30u); put_u32(b, 5u); put_xstr(b, "FL_DoorOpened");
    put_u8(b, 1u); put_u8(b, 0u); put_u8(b, 0u);
    put_u8(b, 0u); put_u8(b, 0x30u); put_u32(b, 1u); put_u32(b, 1u);
    put_u8(b, 1u); put_u8(b, 0u); put_u8(b, 0u);
    put_u8(b, 1u); put_u32(b, 0u);
    put_u8(b, 0u); put_u32(b, 0u); /* Rule tail */
    put_u32(b, 0u); put_u32(b, 0u); /* Adapter and DB tables */
    put_u32(b, 1u); put_u32(b, 1u); put_xstr(b, "Goal");
    put_u8(b, 0u); put_u32(b, 0u); put_u32(b, 0u); put_u8(b, 0u);
    put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 0u);
}

typedef struct {
    int hp_calls, dlg_calls, tr_calls, quest_calls, flag_calls, enemy_calls, rete_calls;
    int last_hp, last_gold, last_qstat;
    char last_hp_target[48];
    char last_flag[48];
    char last_action[48];
    int32_t last_flag_value;
} cb_log_t;

static void cb_hp(void *u, const char *n, int32_t hp) { cb_log_t *l = u; l->hp_calls++; l->last_hp = hp; (void)snprintf(l->last_hp_target, sizeof(l->last_hp_target), "%s", n); }
static void cb_dlg(void *u, const char *n, const char *d) { cb_log_t *l = u; (void)n; (void)d; l->dlg_calls++; }
static void cb_tr(void *u, const char *n, const char *t, int32_t b, int32_t s, int32_t g) {
    cb_log_t *l = u; (void)n; (void)t; (void)b; (void)s; l->tr_calls++; l->last_gold = g;
}
static void cb_q(void *u, const char *q, int32_t st) { cb_log_t *l = u; (void)q; l->quest_calls++; l->last_qstat = st; }
static void cb_flag(void *u, const char *f, int32_t v) { cb_log_t *l = u; l->flag_calls++; l->last_flag_value = v; (void)snprintf(l->last_flag, sizeof(l->last_flag), "%s", f); }
static void cb_enemy(void *u, const char *n, const char *a) { cb_log_t *l = u; (void)n; (void)a; l->enemy_calls++; }
static void cb_rete(void *u, const char *a) { cb_log_t *l = u; l->rete_calls++; (void)snprintf(l->last_action, sizeof(l->last_action), "%s", a); }

static void check_utf8_dialog(void *u, const char *npc, const char *dialog)
{
    int *calls = u;
    CHECK(strcmp(npc, "Grim\xC3\xB6re ") == 0);
    CHECK(strcmp(dialog, "Caf\xC3\xA9 ") == 0);
    ++*calls;
}

static void check_utf8_boundary(void *u, const div_osi_rt_action_t *act)
{
    int *calls = u;
    for (size_t i = 0u; i < sizeof(act->arg0) - 2u; ++i) CHECK(act->arg0[i] == 'a');
    CHECK(act->arg0[sizeof(act->arg0) - 2u] == '\0');
    ++*calls;
}

static void check_utf8_invalid(void *u, const div_osi_rt_action_t *act)
{
    int *calls = u;
    CHECK(strcmp(act->arg0, "   /   / /Caf\xC3\xA9") == 0);
    ++*calls;
}

static void test_rete_utf8_arguments(void)
{
    div_osiris_rete_node_t nodes[] = {
        { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
        { .id = 2u, .node_type = 7u, .action_name = "StartDialog",
          .action_arg0 = "Grim\xC3\xB6re\t", .action_arg1 = "Caf\xC3\xA9\x7F" }
    };
    static char strings[] = "\0StartDialog\0Grim\xC3\xB6re\t\0Caf\xC3\xA9\x7F";
    div_osiris_rete_action_t actions[] = {
        { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog"),
          .arg1_off = 1u + sizeof("StartDialog") + sizeof("Grim\xC3\xB6re\t") }
    };
    static div_story_runtime_t rt;
    const div_story_callbacks_t cbs = { .on_start_dialog = check_utf8_dialog };
    int calls = 0;
    rt.has_story_db = true;
    rt.story_db.rete_graph = nodes; rt.story_db.parsed_rete_count = 2u;
    CHECK(div_story_runtime_fire_event(&rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &calls) != DIV_OSI_RT_FIRE_OOM);
    nodes[1].action_count = 1u;
    rt.story_db.rete_actions = actions; rt.story_db.rete_action_count = 1u;
    rt.story_db.rete_action_strings = strings; rt.story_db.rete_action_strings_len = sizeof(strings);
    CHECK(div_story_runtime_fire_event(&rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &calls) != DIV_OSI_RT_FIRE_OOM);
    CHECK(calls == 2);
    {
        static char invalid_strings[] = "\0StartDialog\0\xE0\x80\xAF/\xED\xA0\x80/\x80/Caf\xC3\xA9";
        rt.story_db.rete_action_strings = invalid_strings;
        rt.story_db.rete_action_strings_len = sizeof(invalid_strings);
        actions[0].arg1_off = 0u;
        static div_osiris_runtime_t ort;
        int invalid_calls = 0;
        CHECK(div_osiris_rt_fire_event_cb(&ort, &rt.story_db, "NewHour", NULL, 0,
                                          check_utf8_invalid, &invalid_calls) == 1u);
        CHECK(invalid_calls == 1);
    }
    {
        char pool[1u + sizeof("StartDialog") + sizeof(((div_osi_rt_action_t *)0)->arg0) + 1u] = {0};
        const size_t arg_off = 1u + sizeof("StartDialog");
        memcpy(pool + 1u, "StartDialog", sizeof("StartDialog"));
        memset(pool + arg_off, 'a', sizeof(((div_osi_rt_action_t *)0)->arg0) - 2u);
        memcpy(pool + arg_off + sizeof(((div_osi_rt_action_t *)0)->arg0) - 2u, "\xC3\xB6", 3u);
        actions[0].arg1_off = 0u;
        rt.story_db.rete_action_strings = pool;
        rt.story_db.rete_action_strings_len = sizeof(pool);
        static div_osiris_runtime_t ort;
        int boundary_calls = 0;
        CHECK(div_osiris_rt_fire_event_cb(&ort, &rt.story_db, "NewHour", NULL, 0,
                                          check_utf8_boundary, &boundary_calls) == 1u);
        CHECK(boundary_calls == 1);
    }
    rt.has_story_db = false;
    div_story_runtime_free(&rt);
}

static div_osi_query_res_t relational_time(void *user, const char *name,
                                           const div_osi_rt_val_t *args, uint8_t argc,
                                           div_osi_rt_val_t *out, uint8_t *count)
{
    (void)args; (void)argc;
    if (strcmp(name, "Time") != 0) return DIV_OSI_Q_UNKNOWN;
    const int32_t *values = user;
    for (uint32_t i = 0u; i < 3u; ++i)
        out[i] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = values[i] };
    *count = 3u;
    return DIV_OSI_Q_TRUE;
}

static div_osi_query_res_t relational_time_status(void *user, const char *name,
                                                  const div_osi_rt_val_t *args, uint8_t argc,
                                                  div_osi_rt_val_t *out, uint8_t *count)
{
    (void)name; (void)args; (void)argc; (void)out;
    if (count) *count = 0u;
    return *(const div_osi_query_res_t *)user;
}

static div_osi_query_res_t relational_flag(void *user, const char *name,
                                           const div_osi_rt_val_t *args, uint8_t argc,
                                           div_osi_rt_val_t *out, uint8_t *count)
{
    (void)user; (void)args;
    if (strcmp(name, "GlobalGetFlag") != 0 || argc != 1u || *count < 1u) return DIV_OSI_Q_UNKNOWN;
    out[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 1 };
    *count = 1u;
    return DIV_OSI_Q_TRUE;
}

static div_osi_query_res_t hero_level_cb(void *user, const char *name,
                                         const div_osi_rt_val_t *args, uint8_t argc,
                                         div_osi_rt_val_t *out, uint8_t *count)
{
    (void)user;
    if (strcmp(name, "CharacterGetLevel") != 0 || argc != 1u || *count < 1u) return DIV_OSI_Q_UNKNOWN;
    if (args[0].kind != DIV_OSI_VAL_STR || strcmp(args[0].str, "Hero") != 0) return DIV_OSI_Q_FALSE;
    out[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 7 };
    *count = 1u;
    return DIV_OSI_Q_TRUE;
}

static div_osi_query_res_t relational_string_flag(void *user, const char *name,
                                                  const div_osi_rt_val_t *args, uint8_t argc,
                                                  div_osi_rt_val_t *out, uint8_t *count)
{
    (void)user;
    CHECK(strcmp(name, "GlobalGetFlag") == 0);
    CHECK(argc == 1u);
    CHECK(args[0].kind == DIV_OSI_VAL_STR);
    CHECK(strcmp(args[0].str, "ENGINE_GAME") == 0);
    CHECK(*count >= 1u);
    out[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 1 };
    *count = 1u;
    return DIV_OSI_Q_TRUE;
}

typedef struct {
    const div_osiris_runtime_t *rt;
    uint8_t last_kind;
    uint64_t last_digest_len;
    uint8_t last_digest[32];
    uint32_t calls;
} rt_flag_cb_ctx_t;

static div_osi_query_res_t rt_global_flag_cb(void *user, const char *name,
                                             const div_osi_rt_val_t *args, uint8_t argc,
                                             div_osi_rt_val_t *out, uint8_t *count)
{
    rt_flag_cb_ctx_t *ctx = (rt_flag_cb_ctx_t *)user;
    if (!ctx || strcmp(name, "GlobalGetFlag") != 0 || argc != 1u || *count < 1u) return DIV_OSI_Q_UNKNOWN;
    ctx->calls++;
    ctx->last_kind = args[0].kind;
    ctx->last_digest_len = args[0].digest_len;
    memcpy(ctx->last_digest, args[0].digest, 32u);
    int32_t val = 0;
    bool found = false;
    if (args[0].kind == DIV_OSI_VAL_STR)
        found = div_osiris_rt_get_flag(ctx->rt, args[0].str, &val);
    else if (args[0].kind == DIV_OSI_RT_VAL_DIGEST)
        found = div_osiris_rt_get_flag_digest(ctx->rt, args[0].digest, args[0].digest_len, &val);
    else
        return DIV_OSI_Q_UNKNOWN;
    if (!found) { *count = 0u; return DIV_OSI_Q_FALSE; }
    out[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = val };
    *count = 1u;
    return DIV_OSI_Q_TRUE;
}

static div_osi_query_res_t relational_digest(void *user, const char *name,
                                             const div_osi_rt_val_t *args, uint8_t argc,
                                             div_osi_rt_val_t *out, uint8_t *count)
{
    (void)args;
    if (strcmp(name, "Time") != 0 || argc != 0u || *count < 1u) return DIV_OSI_Q_UNKNOWN;
    out[0] = *(const div_osi_rt_val_t *)user;
    *count = 1u;
    return DIV_OSI_Q_TRUE;
}

static div_osi_query_res_t short_time_cb(void *user, const char *name,
                                         const div_osi_rt_val_t *args, uint8_t argc,
                                         div_osi_rt_val_t *out_args, uint8_t *out_argc)
{
    (void)user; (void)name; (void)args; (void)argc;
    *out_argc = 1u;
    out_args[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 12 };
    return DIV_OSI_Q_TRUE;
}

static div_osi_query_res_t fixed_time_14_30_cb(void *user, const char *name,
                                               const div_osi_rt_val_t *args, uint8_t argc,
                                               div_osi_rt_val_t *out, uint8_t *count)
{
    (void)user; (void)args; (void)argc;
    if (strcmp(name, "Time") != 0 || *count < 2u) return DIV_OSI_Q_UNKNOWN;
    out[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 14 };
    out[1] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 30 };
    *count = 2u;
    return DIV_OSI_Q_TRUE;
}

static const char *checked_fact_string(const div_osiris_runtime_t *rt, uint32_t slot)
{
    CHECK(slot < rt->fact_count && slot < DIV_OSI_RT_MAX_FACTS);
    const div_osi_rt_fact_t *fact = &rt->facts[slot];
    const char *text;
    if (fact->sarg0_off == 1u) {
        CHECK(fact->sarg0_len > 0u && fact->sarg0_len < DIV_OSI_RT_FACT_STR_CAP);
        text = rt->fact_sarg0[slot];
    } else {
        CHECK(fact->sarg0_off >= 16u && fact->sarg0_off < UINT32_MAX - 1u);
        CHECK(fact->sarg0_len >= DIV_OSI_RT_FACT_STR_CAP);
        CHECK(rt->fact_sarg0_long_used <= DIV_OSI_RT_FACT_LONG_POOL_BYTES);
        uint32_t start = fact->sarg0_off - 16u;
        CHECK(start < rt->fact_sarg0_long_used);
        CHECK(fact->sarg0_len < rt->fact_sarg0_long_used - start);
        text = rt->fact_sarg0_long + start;
    }
    CHECK(text[fact->sarg0_len] == '\0');
    return text;
}

static void check_pooled_order(div_osiris_runtime_t *rt, const char *over_str)
{
    char over_lo[521], over_hi[522];
    memcpy(over_lo, over_str, 521u);
    over_lo[519] = 'a';
    memset(over_hi, 'z', 521u);
    over_hi[521] = '\0';
    char strings[1u + sizeof(over_hi)] = {0};
    div_osiris_rete_node_t nodes[] = {
        { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
        { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_Oversize" },
        { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u },
        { .id = 4u, .node_type = 6u, .left_id = 3u, .has_relop = 1u,
          .relop_lcol = 255u, .relop_rcol = 0u,
          .relop_lval = { .kind = DIV_OSI_VAL_STR, .str_off = 1u } },
        { .id = 5u, .node_type = 7u, .left_id = 4u, .action_name = "Ordered" }
    };
    div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 5u,
        .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
    div_osi_rt_action_t acts[1];
    const char *operands[] = { over_lo, over_hi, over_str };
    for (size_t i = 0u; i < 3u; ++i) {
        strcpy(strings + 1, operands[i]);
        nodes[3].relop_op = 0u;
        CHECK(div_osiris_rt_fire_event(rt, &graph, "NewHour", NULL, 0, acts, 1u) == (i == 0u ? 1u : 0u));
        nodes[3].relop_op = 2u;
        CHECK(div_osiris_rt_fire_event(rt, &graph, "NewHour", NULL, 0, acts, 1u) == (i == 1u ? 1u : 0u));
        nodes[3].relop_op = 4u;
        CHECK(div_osiris_rt_fire_event(rt, &graph, "NewHour", NULL, 0, acts, 1u) == (i == 2u ? 1u : 0u));
    }
}

static void test_pooled_serialization(div_osiris_runtime_t *src, div_osiris_runtime_t *dst,
                                      const char *over_str)
{
    memset(src, 0, sizeof(*src));
    CHECK(!div_osiris_rt_has_stored_strings(NULL));
    CHECK(!div_osiris_rt_has_stored_strings(src));
    CHECK(div_osiris_rt_assert_fact(src, "DB_Inline", "Hero", 0));
    CHECK(div_osiris_rt_assert_fact(src, "DB_Oversize", over_str, 0));
    CHECK(div_osiris_rt_has_stored_strings(src));
    check_pooled_order(src, over_str);

    size_t sz = 0u, written = 0u;
    CHECK(div_osiris_rt_serialize(src, NULL, 0u, &sz) == DIV_OK);
    const size_t tail = 24u + 2u * 85u + 2048u;
    const size_t long_entry = tail + 12u + 8u + strlen("Hero");
    CHECK(sz == long_entry + 8u + strlen(over_str));
    uint8_t *buf = malloc(sz + 1u);
    CHECK(buf != NULL);
    CHECK(div_osiris_rt_serialize(src, buf, sz, &written) == DIV_OK && written == sz);
    CHECK(memcmp(buf + tail, "DVFS1\0\0\0", 8u) == 0);
    CHECK(memcmp(buf + long_entry + 8u, over_str, strlen(over_str)) == 0);
    CHECK(div_osiris_rt_deserialize(NULL, buf, sz) == DIV_OK);
    CHECK(div_osiris_rt_deserialize_v2(dst, buf, tail) == DIV_OK);
    CHECK(dst->fact_count == 2u && !div_osiris_rt_has_stored_strings(dst));
    CHECK(div_osiris_rt_deserialize_v2(dst, buf, sz) == DIV_ERR_INVALID);
    CHECK(div_osiris_rt_deserialize_v3(dst, buf, tail) == DIV_ERR_INVALID);
    CHECK(div_osiris_rt_deserialize_v3(dst, buf, sz) == DIV_OK);
    CHECK(div_osiris_rt_has_stored_strings(dst));
    CHECK(strcmp(checked_fact_string(dst, 0u), "Hero") == 0);
    CHECK(strcmp(checked_fact_string(dst, 1u), over_str) == 0);
    for (unsigned int pass = 0u; pass < 3u; ++pass) {
        if (pass == 0u) memset(dst, 0xA5, sizeof(*dst));
        if (pass == 1u) memset(dst, 0, sizeof(*dst));
        if (pass == 2u) CHECK(div_osiris_rt_assert_fact(dst, "DB_Stale", "Old", 0));
        CHECK(div_osiris_rt_deserialize(dst, buf, sz) == DIV_OK);
        CHECK(dst->fact_count == 2u);
        CHECK(dst->fact_sarg0_long_used == strlen(over_str) + 1u);
        CHECK(strcmp(checked_fact_string(dst, 0u), "Hero") == 0);
        CHECK(strcmp(checked_fact_string(dst, 1u), over_str) == 0);
        check_pooled_order(dst, over_str);
    }

    /* Reuse the source as a byte-for-byte snapshot of the populated destination. */
    memcpy(src, dst, sizeof(*dst));
    buf[sz] = 0u;
    CHECK(div_osiris_rt_deserialize(dst, buf, sz - 1u) != DIV_OK);
    CHECK(memcmp(dst, src, sizeof(*dst)) == 0);
    CHECK(div_osiris_rt_deserialize(dst, buf, sz + 1u) != DIV_OK);
    CHECK(memcmp(dst, src, sizeof(*dst)) == 0);
    const struct { size_t offset; uint8_t value; } corruptions[] = {
        { tail, 'X' },                 /* Magic */
        { sz - 2u, 0u },              /* Embedded NUL */
        { sz - 1u, 'a' },             /* Digest mismatch */
        { 24u + 85u, 0u },            /* Inactive slot 1 */
        { long_entry, 0u },           /* Duplicate slot 0 */
        { long_entry + 4u, 7u }       /* 519 bytes instead of 520 */
    };
    for (size_t i = 0u; i < sizeof(corruptions) / sizeof(corruptions[0]); ++i) {
        size_t offset = corruptions[i].offset;
        uint8_t saved = buf[offset];
        buf[offset] = corruptions[i].value;
        CHECK(div_osiris_rt_deserialize(dst, buf, sz) != DIV_OK);
        CHECK(div_osiris_rt_deserialize_v3(dst, buf, sz) == DIV_ERR_INVALID);
        CHECK(memcmp(dst, src, sizeof(*dst)) == 0);
        buf[offset] = saved;
    }
    /* Reverse the complete entries so both still match their facts. */
    uint8_t first_entry[8u + sizeof("Hero") - 1u];
    uint8_t *entries = buf + tail + 12u;
    memcpy(first_entry, entries, sizeof(first_entry));
    memmove(entries, buf + long_entry, sz - long_entry);
    memcpy(buf + sz - sizeof(first_entry), first_entry, sizeof(first_entry));
    CHECK(div_osiris_rt_deserialize(dst, buf, sz) == DIV_ERR_INVALID);
    CHECK(memcmp(dst, src, sizeof(*dst)) == 0);
    memmove(buf + long_entry, entries, sz - long_entry);
    memcpy(entries, first_entry, sizeof(first_entry));
    /* Use legacy fact tags so only the DVFS1 tail disqualifies the payload. */
    buf[24u] = 1u;
    buf[24u + 85u] = 1u;
    CHECK(div_osiris_rt_deserialize_v1(NULL, buf, tail) == DIV_OK);
    CHECK(div_osiris_rt_deserialize_v1(dst, buf, sz) != DIV_OK);
    CHECK(memcmp(dst, src, sizeof(*dst)) == 0);
    free(buf);
}

static void test_empty_tuple_serialization(div_osiris_runtime_t *rt, div_osiris_runtime_t *dst)
{
    static const uint8_t expected_tail[] = {
        'D', 'V', 'F', 'S', '1', 0, 0, 0, 2, 0, 0, 0,
        0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff,
        1, 0, 0, 0, 0xfe, 0xff, 0xff, 0xff
    };
    uint8_t buf[24u + 3u * 85u + 2048u + sizeof(expected_tail)];
    size_t size = 0u, written = 0u;
    div_osiris_rt_init(rt);
    CHECK(div_osiris_rt_assert_fact(rt, "DB_EmptyOnly", "", 0));
    CHECK(div_osiris_rt_has_stored_strings(rt));
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Both", "", 0));
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Both", NULL, 0));
    CHECK(div_osiris_rt_assert_fact(rt, "DB_ZeroOnly", NULL, 0));
    CHECK(rt->fact_count == 3u);
    CHECK(rt->facts[0].sarg0_off == UINT32_MAX);
    CHECK(rt->facts[1].sarg0_off == UINT32_MAX - 1u);
    CHECK(rt->facts[2].sarg0_off == 0u);
    CHECK(div_osiris_rt_has_stored_strings(rt));
    CHECK(div_osiris_rt_serialize(rt, NULL, 0u, &size) == DIV_OK && size == sizeof(buf));
    CHECK(div_osiris_rt_serialize(rt, buf, sizeof(buf), &written) == DIV_OK && written == size);
    CHECK(memcmp(buf + written - sizeof(expected_tail), expected_tail, sizeof(expected_tail)) == 0);
    CHECK(div_osiris_rt_deserialize_v2(dst, buf, written) == DIV_ERR_INVALID);
    CHECK(div_osiris_rt_deserialize(NULL, buf, written) == DIV_OK);
    CHECK(div_osiris_rt_deserialize_v3(dst, buf, written) == DIV_OK);
    CHECK(dst->fact_count == 3u && div_osiris_rt_has_stored_strings(dst));
    for (uint32_t slot = 0u; slot < rt->fact_count; ++slot)
        CHECK(dst->facts[slot].sarg0_off == rt->facts[slot].sarg0_off);

    /* Each base fact starts with its active tag. Neither marker is valid on a nullary fact. */
    for (size_t i = 0u; i < 2u; ++i) {
        size_t active = 24u + i * 85u;
        CHECK(buf[active] == 1u);
        buf[active] = 2u;
        CHECK(div_osiris_rt_deserialize(NULL, buf, written) == DIV_ERR_INVALID);
        CHECK(div_osiris_rt_deserialize_v3(dst, buf, written) == DIV_ERR_INVALID);
        buf[active] = 1u;
    }

    /* The combined marker requires a zero integer in the second base fact. */
    buf[24u + 2u * 85u - 4u] = 1u;
    CHECK(div_osiris_rt_deserialize(NULL, buf, written) == DIV_ERR_INVALID);
    CHECK(div_osiris_rt_deserialize_v3(dst, buf, written) == DIV_ERR_INVALID);

    /* Replace the length and remove the payload so only the marker is invalid. */
    div_osiris_rt_init(rt);
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Text", "x", 0));
    CHECK(div_osiris_rt_serialize(rt, buf, sizeof(buf), &written) == DIV_OK);
    CHECK(written == 24u + 85u + 2048u + 12u + 8u + 1u);
    --written;
    for (size_t i = 0u; i < 2u; ++i) {
        memcpy(buf + written - 4u, expected_tail + 12u + i * 8u + 4u, 4u);
        CHECK(div_osiris_rt_deserialize(NULL, buf, written) == DIV_ERR_INVALID);
        CHECK(div_osiris_rt_deserialize_v3(dst, buf, written) == DIV_ERR_INVALID);
    }

    div_osiris_rt_init(rt);
    CHECK(div_osiris_rt_assert_fact(rt, "DB_ZeroOnly", NULL, 0));
    CHECK(!div_osiris_rt_has_stored_strings(rt));
    CHECK(div_osiris_rt_serialize(rt, buf, sizeof(buf), &written) == DIV_OK);
    CHECK(written == 24u + 85u + 2048u);
    CHECK(div_osiris_rt_deserialize_v2(dst, buf, written) == DIV_OK);
    CHECK(dst->fact_count == 1u && dst->facts[0].sarg0_off == 0u);
    CHECK(div_osiris_rt_has_fact(dst, "DB_ZeroOnly") && !div_osiris_rt_has_stored_strings(dst));
}

static void test_fact_pool_boundary(div_osiris_runtime_t *rt, div_osiris_runtime_t *dst)
{
    const size_t capacity = DIV_OSI_RT_FACT_LONG_POOL_BYTES;
    const size_t limit = DIV_OSI_RT_MAX_SERIAL_BYTES;
    CHECK(DIV_OSI_RT_FACT_STR_CAP == 512u);
    CHECK(capacity == 512u * 1024u);
    CHECK(limit == 2u * 1024u * 1024u);
    char long_arg[DIV_OSI_RT_FACT_STR_CAP + 1u];
    memset(long_arg, 'y', DIV_OSI_RT_FACT_STR_CAP);
    long_arg[DIV_OSI_RT_FACT_STR_CAP] = '\0';
    char *text = malloc(capacity + 1u);
    uint8_t *buf = malloc(limit + 2u);
    CHECK(text && buf);
    memset(text, 'x', capacity);
    text[capacity] = '\0';
    div_osiris_rt_init(rt);
    CHECK(div_osiris_rt_assert_fact(rt, "DB_TooLarge", text, 0));
    CHECK(rt->fact_count == 1u && rt->facts[0].sarg0_off == 0u);
    CHECK(rt->facts[0].sarg0_len == capacity && rt->fact_sarg0_long_used == 0u);
    CHECK(!div_osiris_rt_assert_fact(rt, "DB_TooLarge", text, 0));
    size_t written = 0u;
    CHECK(div_osiris_rt_serialize(rt, buf, limit, &written) == DIV_OK);
    CHECK(div_osiris_rt_deserialize(dst, buf, written) == DIV_OK);
    CHECK(dst->fact_count == 1u && dst->facts[0].sarg0_off == 0u);
    CHECK(dst->facts[0].sarg0_len == capacity && dst->fact_sarg0_long_used == 0u);

    div_osiris_rt_init(rt);
    text[capacity - 1u] = '\0';
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Full", text, 0));
    CHECK(rt->fact_sarg0_long_used == capacity);
    CHECK(rt->facts[0].sarg0_off == 16u);
    CHECK(strcmp(checked_fact_string(rt, 0u), text) == 0);
    memcpy(dst, rt, sizeof(*rt));
    div_osiris_rete_node_t node = { .id = 1u, .node_type = 1u, .node_arity = 1u, .name = "DB_Extra" };
    div_osiris_story_db_t db = { .rete_graph = &node, .parsed_rete_count = 1u };
    div_osiris_adapter_t adapter = { .id = 1u };
    div_osiris_story_db_t rel_db = { .rete_graph = &node, .parsed_rete_count = 1u,
        .adapters = &adapter, .adapter_count = 1u };
    CHECK(div_osiris_rt_fire_event(rt, &rel_db, "DB_Extra", long_arg, 0, NULL, 0u) == DIV_OSI_RT_FIRE_OOM);
    CHECK(memcmp(rt, dst, sizeof(*rt)) == 0);

    CHECK(div_osiris_rt_assert_fact(rt, "DB_ExtraLong", long_arg, 0));
    CHECK(rt->fact_count == 2u && rt->facts[1].sarg0_off == 0u);
    CHECK(rt->facts[1].sarg0_len == DIV_OSI_RT_FACT_STR_CAP);
    CHECK(rt->fact_sarg0_long_used == capacity);
    CHECK(memcmp(rt->fact_sarg0_long, text, capacity) == 0);
    CHECK(!div_osiris_rt_assert_fact(rt, "DB_ExtraLong", long_arg, 0));
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Extra", "x", 0));
    CHECK(rt->fact_count == 3u && rt->facts[2].sarg0_off == 1u);
    CHECK(strcmp(checked_fact_string(rt, 2u), "x") == 0);
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Empty", "", 0));
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Integer", NULL, 1));
    CHECK(div_osiris_rt_set_flag(rt, "ExtraFlag", 1));
    CHECK(div_osiris_rt_set_default_dialog(rt, "ExtraNpc", "ExtraDialog"));
    CHECK(rt->fact_sarg0_long_used == capacity);
    CHECK(div_osiris_rt_serialize(rt, buf, limit, &written) == DIV_OK && written <= limit);
    CHECK(div_osiris_rt_deserialize(NULL, buf, written) == DIV_OK);
    CHECK(div_osiris_rt_deserialize_v3(dst, buf, written) == DIV_OK);
    CHECK(dst->fact_count == 5u && dst->fact_sarg0_long_used == capacity);
    CHECK(dst->facts[0].sarg0_off == 16u);
    CHECK(strcmp(checked_fact_string(dst, 0u), text) == 0);
    CHECK(dst->facts[1].sarg0_off == 0u && dst->facts[1].sarg0_len == DIV_OSI_RT_FACT_STR_CAP);
    CHECK(dst->facts[2].sarg0_off == 1u);
    CHECK(strcmp(checked_fact_string(dst, 2u), "x") == 0);

    div_osiris_rt_init(rt);
    CHECK(rt->fact_sarg0_long_used == 0u);
    /* Load just the DVOS2 base to replay digest-only strings of 511 and 512 bytes. */
    const char *short_arg = long_arg + 1;
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Extra", short_arg, 0));
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Extra", long_arg, 0));
    CHECK(rt->fact_sarg0_long_used == sizeof(long_arg));
    CHECK(div_osiris_rt_serialize(rt, buf, limit, &written) == DIV_OK);
    const size_t header = 24u, fact_size = 85u;
    const size_t tail = header + 2u * fact_size + 2048u;
    CHECK(written > tail);
    CHECK(div_osiris_rt_deserialize_v2(rt, buf, tail) == DIV_OK);
    CHECK(rt->facts[0].sarg0_off == 0u && rt->facts[1].sarg0_off == 0u);
    CHECK(rt->fact_sarg0_long_used == 0u);
    CHECK(!div_osiris_rt_has_stored_strings(rt));
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Full", text, 0));
    CHECK(rt->fact_sarg0_long_used == capacity);
    CHECK(div_osiris_rt_fire_event(rt, &db, "DB_Extra", short_arg, 0, NULL, 0u) == 0u);
    CHECK(rt->fact_count == 3u && rt->facts[0].sarg0_off == 1u);
    CHECK(strcmp(checked_fact_string(rt, 0u), short_arg) == 0);
    CHECK(rt->fact_sarg0_long_used == capacity);
    CHECK(memcmp(rt->fact_sarg0_long, text, capacity) == 0);
    memcpy(dst, rt, sizeof(*rt));
    /* The DVOS2 digest-only fact already exists; a full pool skips optional
     * enrichment, so dispatch returns 0 and leaves its slot and runtime unchanged. */
    CHECK(div_osiris_rt_fire_event(rt, &rel_db, "DB_Extra", long_arg, 0, NULL, 0u) == 0u);
    CHECK(memcmp(rt, dst, sizeof(*rt)) == 0);
    div_osiris_rete_node_t rel_ev_nodes[] = {
        { .id = 1u, .node_type = 1u, .node_arity = 1u, .name = "DB_Extra" },
        { .id = 2u, .node_type = 2u, .node_arity = 1u, .name = "DB_Extra" },
        { .id = 3u, .node_type = 7u, .left_id = 2u, .action_name = "Dispatched" }
    };
    div_osiris_story_db_t rel_ev_db = { .rete_graph = rel_ev_nodes, .parsed_rete_count = 3u,
        .adapters = &adapter, .adapter_count = 1u };
    div_osi_rt_action_t ev_act = {0};
    CHECK(div_osiris_rt_fire_event(rt, &rel_ev_db, "DB_Extra", long_arg, 0, &ev_act, 1u) == 1u);
    CHECK(strcmp(ev_act.action_name, "Dispatched") == 0);
    CHECK(rt->fact_count == 3u && rt->facts[1].sarg0_off == 0u);
    CHECK(rt->fact_sarg0_long_used == capacity);
    CHECK(memcmp(rt->fact_sarg0_long, text, capacity) == 0);
    CHECK(div_osiris_rt_fire_event(rt, &db, "DB_Extra", long_arg, 0, NULL, 0u) == 0u);
    CHECK(rt->fact_count == 3u && rt->facts[1].sarg0_off == 0u);
    CHECK(div_osiris_rt_has_fact(rt, "DB_Extra"));
    CHECK(rt->fact_sarg0_long_used == capacity);
    CHECK(memcmp(rt->fact_sarg0_long, text, capacity) == 0);

    div_osiris_rete_node_t legacy_nodes[] = {
        { .id = 1u, .node_type = 1u, .node_arity = 0u, .name = "DB_DigestOnly" },
        { .id = 2u, .node_type = 7u, .left_id = 1u, .action_name = "Fired" }
    };
    div_osiris_story_db_t legacy_db = { .rete_graph = legacy_nodes, .parsed_rete_count = 2u };
    CHECK(div_osiris_rt_fire_event(rt, &legacy_db, "DB_DigestOnly", long_arg, 0, NULL, 0u) == 1u);
    CHECK(rt->fact_count == 4u && rt->facts[3].sarg0_off == 0u);
    CHECK(rt->facts[3].sarg0_len == DIV_OSI_RT_FACT_STR_CAP);
    CHECK(rt->fact_sarg0_long_used == capacity);
    CHECK(memcmp(rt->fact_sarg0_long, text, capacity) == 0);

    /* Exceed both the long-string pool and the serialized size limit. */
    memset(buf, 'z', limit + 1u);
    buf[limit + 1u] = '\0';
    CHECK(div_osiris_rt_fire_event(rt, &legacy_db, "DB_DigestOnly", (const char *)buf, 0, NULL, 0u) == 1u);
    CHECK(rt->fact_count == 5u && rt->facts[4].sarg0_off == 0u);
    CHECK(rt->facts[4].sarg0_len == limit + 1u);
    CHECK(rt->fact_sarg0_long_used == capacity);
    CHECK(memcmp(rt->fact_sarg0_long, text, capacity) == 0);

    /* Two half-pool strings fit on the wire but need two extra bytes for NULs.
     * Duplicate a valid entry and its fact, changing only the slot and integer. */
    div_osiris_rt_init(rt);
    text[capacity / 2u] = '\0';
    CHECK(div_osiris_rt_assert_fact(rt, "DB_Half", text, 0));
    CHECK(div_osiris_rt_serialize(rt, buf, limit, &written) == DIV_OK);
    const size_t entry_size = 8u + capacity / 2u;
    CHECK(written == header + fact_size + 2048u + 12u + entry_size);
    CHECK(written + fact_size + entry_size <= limit);
    memmove(buf + header + 2u * fact_size, buf + header + fact_size, written - header - fact_size);
    memcpy(buf + header + fact_size, buf + header, fact_size);
    buf[0] = 2u;
    buf[header + 2u * fact_size - 4u] = 1u;
    buf[tail + 8u] = 2u;
    uint8_t *first = buf + tail + 12u;
    memcpy(first + entry_size, first, entry_size);
    first[entry_size] = 1u;
    written += fact_size + entry_size;
    CHECK(div_osiris_rt_deserialize(NULL, buf, tail) == DIV_OK);
    memcpy(rt, dst, sizeof(*dst));
    CHECK(div_osiris_rt_deserialize(NULL, buf, written) == DIV_ERR_INVALID);
    CHECK(div_osiris_rt_deserialize(dst, buf, written) == DIV_ERR_INVALID);
    CHECK(memcmp(dst, rt, sizeof(*dst)) == 0);
    free(buf);
    free(text);
}

static void test_relational_hash_join(void)
{
    div_osiris_runtime_t *rt_big = calloc(1u, sizeof(*rt_big));
    div_osi_rt_action_t *acts_big = calloc(512u, sizeof(*acts_big));
    div_osiris_init_fact_t *facts = calloc(1024u, sizeof(*facts));
    div_osiris_val_t *vals = calloc(1536u, sizeof(*vals));
    CHECK(rt_big && acts_big && facts && vals);

    div_osiris_rete_node_t nodes[] = {
        { .id = 1u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_JoinL" },
        { .id = 2u, .node_type = 1u, .ref = 2u, .node_arity = 2u, .name = "DB_JoinR" },
        { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
        { .id = 4u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
        { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u },
        { .id = 6u, .node_type = 7u, .left_id = 5u, .action_count = 1u }
    };
    div_osiris_init_db_t init[] = {
        { .id = 1u, .arity = 1u, .fact_count = 512u },
        { .id = 2u, .arity = 2u, .fact_offset = 512u, .fact_count = 512u }
    };
    char strings[] = "\0Joined";
    div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 2u };
    div_osiris_rete_action_arg_t args[] = {
        { .is_var = 1u, .var_slot = 0u }, { .is_var = 1u, .var_slot = 1u }
    };
    div_osiris_story_db_t db = {
        .rete_graph = nodes, .parsed_rete_count = 6u, .init_dbs = init, .init_db_count = 2u,
        .init_facts = facts, .init_fact_count = 1024u, .init_fact_vals = vals, .init_fact_val_count = 1536u,
        .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = args, .rete_action_arg_count = 2u,
        .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings)
    };
    /* Reverse the right keys so matching by position would give the wrong payload. */
    for (uint32_t i = 0u; i < 512u; ++i) {
        facts[i] = (div_osiris_init_fact_t){ .val_offset = i, .col_count = 1u };
        vals[i] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (int32_t)i };
        uint32_t offset = 512u + 2u * i;
        facts[512u + i] = (div_osiris_init_fact_t){ .val_offset = offset, .col_count = 2u };
        vals[offset] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_FLOAT, .f32 = (float)(511u - i) };
        vals[offset + 1u] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (int32_t)i };
    }

    uint32_t fired = div_osiris_rt_fire_event_q(rt_big, &db, "NewHour", NULL, 0, acts_big, 512u, NULL, NULL);
    CHECK(fired == 512u);
    for (uint32_t i = 0u; i < fired; ++i) {
        const div_osi_rt_action_t *act = &acts_big[i];
        CHECK(strcmp(act->action_name, "Joined") == 0 && act->arg_count == 2u);
        CHECK(act->args[0].kind == DIV_OSI_VAL_INT && act->args[0].i32 == (int32_t)i);
        CHECK(act->args[1].kind == DIV_OSI_VAL_INT && act->args[1].i32 == (int32_t)(511u - i));
    }

    /* Replace right key 511 with 512, leaving only left key 511 unmatched. */
    nodes[2].node_type = 5u;
    vals[512].f32 = 512.0f;
    action.arg_count = 1u;
    CHECK(div_osiris_rt_fire_event_q(rt_big, &db, "NewHour", NULL, 0, acts_big, 512u, NULL, NULL) == 1u);
    CHECK(strcmp(acts_big[0].action_name, "Joined") == 0 && acts_big[0].arg_count == 1u);
    CHECK(acts_big[0].args[0].kind == DIV_OSI_VAL_INT && acts_big[0].args[0].i32 == 511);

    free(vals);
    free(facts);
    free(acts_big);
    free(rt_big);
}

static void test_relational_queries(void)
{
    buf_t story; build_v41_story(&story, 0u);
    div_osiris_story_db_t parsed = {0};
    CHECK(div_story000_parse_full(story.data, story.len, &parsed) == DIV_OK);
    div_osiris_story_db_t db = parsed;
    div_osiris_rete_node_t nodes[7] = {
        { .id = 1u, .node_type = 2u, .node_arity = 2u, .name = "NewHour" },
        { .id = 2u, .node_type = 3u, .name = "Time" },
        { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
        { .id = 4u, .node_type = 3u, .name = "IntegerSum" },
        { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u, .right_adapter_id = 2u },
        { .id = 6u, .node_type = 6u, .left_id = 5u, .has_relop = 1u,
          .relop_lcol = 5u, .relop_rcol = 255u, .relop_op = 4u,
          .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 30 } },
        { .id = 7u, .node_type = 7u, .left_id = 6u, .action_count = 1u }
    };
    uint8_t mapping[] = { 2u, 3u, 4u, 2u, 3u, 5u };
    div_osiris_adapter_t adapters[] = {
        { .id = 1u, .o2i_len = 3u },
        { .id = 2u, .o2i_len = 3u, .o2i_offset = 3u }
    };
    div_osiris_rete_action_t action = parsed.rete_actions[0];
    div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 5u };
    action.arg_offset = 0u; action.arg_count = 1u; action.has_iarg = 0u;
    db.rete_graph = nodes; db.parsed_rete_count = 7u;
    db.adapters = adapters; db.adapter_count = 2u; db.adapter_consts = NULL; db.adapter_const_count = 0u;
    db.adapter_o2i = mapping; db.adapter_o2i_count = 6u;
    db.rete_actions = &action; db.rete_action_count = 1u;
    db.rete_action_args = &arg; db.rete_action_arg_count = 1u;
    static div_osiris_runtime_t rt, copy;
    div_osi_rt_action_t out[1];
    int32_t clock_values[] = { 10, 20, 30 };
    memset(&rt, 0, sizeof(rt));
    CHECK(div_osiris_rt_fire_event_q(&rt, &db, "NewHour", "ENGINE_GAME", 0, out, 1u,
                                     relational_time, clock_values) == 1u);
    CHECK(out[0].has_iarg && out[0].iarg == 30);

    size_t size = 0u, written = 0u;
    CHECK(div_osiris_rt_serialize(&rt, NULL, 0u, &size) == DIV_OK);
    uint8_t *bytes = malloc(size); CHECK(bytes != NULL);
    CHECK(div_osiris_rt_serialize(&rt, bytes, size, &written) == DIV_OK && written == size);
    CHECK(div_osiris_rt_deserialize(&copy, bytes, size) == DIV_OK);
    uint8_t *bytes2 = malloc(size); CHECK(bytes2 != NULL);
    CHECK(div_osiris_rt_serialize(&copy, bytes2, size, &written) == DIV_OK && written == size);
    CHECK(memcmp(bytes, bytes2, size) == 0);
    free(bytes2); free(bytes);

    arg.var_slot = 0u;
    nodes[5].left_id = 1u; nodes[5].relop_lcol = 255u;
    const bool expected[3][6] = {
        { true, true, false, false, false, true },
        { false, true, false, true, true, false },
        { false, false, true, true, false, true }
    };
    for (uint32_t kind = DIV_OSI_VAL_INT; kind <= DIV_OSI_VAL_STR; ++kind) {
        for (uint32_t relation = 0u; relation < 3u; ++relation) {
            nodes[5].relop_lval = (div_osiris_val_t){ .kind = (uint8_t)kind };
            nodes[5].relop_rval = (div_osiris_val_t){ .kind = (uint8_t)kind };
            if (kind == DIV_OSI_VAL_INT) { nodes[5].relop_lval.i32 = (int32_t)relation; nodes[5].relop_rval.i32 = 1; }
            else if (kind == DIV_OSI_VAL_FLOAT) { nodes[5].relop_lval.f32 = (float)relation; nodes[5].relop_rval.f32 = 1.0f; }
            else {
                nodes[5].relop_lcol = 0u;
                nodes[5].relop_rval.str_off = parsed.init_fact_vals[2].str_off;
            }
            for (uint8_t op = 0u; op < 6u; ++op) {
                nodes[5].relop_op = op; memset(&rt, 0, sizeof(rt));
                const char *subject = kind == DIV_OSI_VAL_STR ? (relation == 0u ? "alpha" : relation == 1u ? "HELLO" : "zulu") : "ENGINE_GAME";
                CHECK(div_osiris_rt_fire_event_q(&rt, &db, "NewHour", subject, 0, out, 1u,
                                                 relational_time, clock_values) == (uint32_t)expected[relation][op]);
            }
            nodes[5].relop_lcol = 255u;
        }
    }
    arg.var_slot = 5u;
    nodes[5].left_id = 5u; nodes[5].relop_lcol = 5u; nodes[5].relop_op = 4u;
    nodes[5].relop_rval = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 2 };
    snprintf(nodes[3].name, sizeof(nodes[3].name), "%s", "IntegerDivide");
    clock_values[0] = 20; clock_values[1] = 10;
    memset(&rt, 0, sizeof(rt));
    CHECK(div_osiris_rt_fire_event_q(&rt, &db, "NewHour", "ENGINE_GAME", 0, out, 1u, relational_time, clock_values) == 1u);
    clock_values[1] = 0; memset(&rt, 0, sizeof(rt));
    CHECK(div_osiris_rt_fire_event_q(&rt, &db, "NewHour", "ENGINE_GAME", 0, out, 1u, relational_time, clock_values) == 0u);
    snprintf(nodes[3].name, sizeof(nodes[3].name), "%s", "IntegerProduct");
    clock_values[0] = INT32_MAX; clock_values[1] = 2; memset(&rt, 0, sizeof(rt));
    CHECK(div_osiris_rt_fire_event_q(&rt, &db, "NewHour", "ENGINE_GAME", 0, out, 1u, relational_time, clock_values) == 0u);
    snprintf(nodes[3].name, sizeof(nodes[3].name), "%s", "Random");
    adapters[1].o2i_len = 2u; mapping[4] = 5u; clock_values[0] = 100;
    nodes[5].relop_lcol = 5u; nodes[5].relop_rcol = 5u;
    memset(&rt, 0, sizeof(rt)); memset(&copy, 0, sizeof(copy));
    CHECK(div_osiris_rt_fire_event_q(&rt, &db, "NewHour", "ENGINE_GAME", 0, out, 1u, relational_time, clock_values) == 1u);
    int32_t random_value = out[0].iarg;
    CHECK(div_osiris_rt_fire_event_q(&copy, &db, "NewHour", "ENGINE_GAME", 0, out, 1u, relational_time, clock_values) == 1u);
    CHECK(out[0].iarg == random_value && random_value >= 0 && random_value < 100);
    nodes[2].node_type = 5u; nodes[5].left_id = 3u; nodes[5].relop_lcol = 0u; nodes[5].relop_rcol = 0u;
    snprintf(nodes[1].name, sizeof(nodes[1].name), "%s", "UnknownQuery");
    memset(&rt, 0, sizeof(rt));
    CHECK(div_osiris_rt_fire_event_q(&rt, &db, "NewHour", "ENGINE_GAME", 0, out, 1u, relational_time, clock_values) == 0u);
    {
        char strings[] = "\0FUNCTION_Math\0Action\0";
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .node_arity = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .left_adapter_id = 2u, .action_count = 1u }
        };
        uint8_t map[] = { 255u, 0u, 255u, 3u, 0u, 3u };
        div_osiris_adapter_t a[] = {
            { .id = 1u, .const_count = 2u, .o2i_len = 4u },
            { .id = 2u, .o2i_len = 2u, .o2i_offset = 4u }
        };
        div_osiris_adapter_const_t c[] = {
            { .col = 0u, .val = { .kind = DIV_OSI_VAL_STR, .str_off = 1u } },
            { .col = 2u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } }
        };
        div_osiris_rete_action_t act = { .name_off = 15u, .arg_count = 1u };
        div_osiris_rete_action_arg_t av = { .is_var = 1u, .var_slot = 3u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = a, .adapter_count = 2u, .adapter_o2i = map, .adapter_o2i_count = 6u,
            .adapter_consts = c, .adapter_const_count = 2u, .rete_actions = &act,
            .rete_action_count = 1u, .rete_action_args = &av, .rete_action_arg_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[2];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Hero", 10, acts, 2u, NULL, NULL) == 0u);
        /* Swap the event columns, then retain slot 3 through the Rule adapter. */
        uint8_t sparse_map[] = { 255u, 0u, 255u, 3u, 0u, 3u, 1u, 0u };
        div_osiris_adapter_t left_adapter = { .id = 3u, .o2i_len = 2u, .o2i_offset = 6u };
        div_osiris_adapter_t sparse_adapters[] = { a[0], a[1], left_adapter };
        g.adapters = sparse_adapters; g.adapter_count = 3u;
        n[2].left_adapter_id = 3u;
        g.adapter_o2i = sparse_map; g.adapter_o2i_count = 8u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Hero", 10, acts, 2u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].arg0, "Hero") == 0);

        /* Skip the first Time output without shifting the remaining columns. */
        snprintf(n[1].name, sizeof(n[1].name), "%s", "Time");
        n[0].arity_kind = 1u; n[2].left_adapter_id = 0u;
        g.adapters = a; g.adapter_count = 2u; a[0].const_count = 0u; a[0].o2i_len = 3u;
        uint8_t skip_map[] = { 255u, 0u, 255u };
        g.adapter_o2i = skip_map; g.adapter_o2i_count = 3u;
        n[3].left_adapter_id = 0u; av.var_slot = 0u;
        int32_t times[] = { 10, 20, 30 };
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, relational_time, times) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 20);

        /* Both constants and the function marker are supplied through the adapter. */
        snprintf(n[1].name, sizeof(n[1].name), "%s", "IntegerSum");
        c[1].col = 1u; c[1].val.i32 = 10;
        div_osiris_adapter_const_t sum_consts[] = { c[0], c[1],
            { .col = 2u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 20 } },
            { .col = 3u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 30 } } };
        g.adapter_consts = sum_consts; g.adapter_const_count = 4u;
        a[0].const_count = 4u; a[0].o2i_len = 0u; act.arg_count = 0u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 1u);
        sum_consts[3].val.i32 = 31;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 0u);
        n[2].node_type = 5u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 1u);
        sum_consts[3].val.i32 = 30;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 0u);
        snprintf(n[1].name, sizeof(n[1].name), "%s", "UnknownQuery");
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 0u);

        /* Retail conversion and real arithmetic names, checked as constrained outputs. */
        n[2].node_type = 4u;
        const char *names[] = { "Real", "Integer", "RealMin", "RealMax" };
        for (uint32_t i = 0u; i < 4u; ++i) {
            snprintf(n[1].name, sizeof(n[1].name), "%s", names[i]);
            sum_consts[1].val = (div_osiris_val_t){ .kind = i == 0u ? DIV_OSI_VAL_INT : DIV_OSI_VAL_FLOAT,
                                                    .i32 = 10, .f32 = 10.5f };
            sum_consts[2].val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_FLOAT, .f32 = 20.5f };
            sum_consts[2].col = 2u; sum_consts[3].col = 3u;
            if (i < 2u) {
                a[0].const_count = 3u;
                sum_consts[2].val = (div_osiris_val_t){ .kind = i == 0u ? DIV_OSI_VAL_FLOAT : DIV_OSI_VAL_INT,
                                                        .f32 = 10.0f, .i32 = 10 };
            } else {
                a[0].const_count = 4u;
                sum_consts[3].val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_FLOAT, .f32 = i == 2u ? 10.5f : 20.5f };
            }
            memset(&rt, 0, sizeof(rt));
            CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 1u);
        }

        /* Initial facts form a bag; an unbound action argument rejects each row. */
        div_osiris_init_db_t init_db = { .id = 1u, .arity = 1u, .fact_count = 2u };
        div_osiris_init_fact_t facts[] = { { .col_count = 1u }, { .val_offset = 1u, .col_count = 1u } };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_INT, .i32 = 10 },
                                    { .kind = DIV_OSI_VAL_INT, .i32 = 20 } };
        n[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 1u, .ref = 1u, .name = "DB_Rows" };
        n[2].node_type = 4u; n[2].right_adapter_id = 0u;
        g.init_dbs = &init_db; g.init_db_count = 1u; g.init_facts = facts; g.init_fact_count = 2u;
        g.init_fact_vals = vals; g.init_fact_val_count = 2u;
        act.arg_count = 1u; av.var_slot = 0u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 2u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 10 && acts[1].has_iarg && acts[1].iarg == 20);
        av.var_slot = 3u; memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 0u);

        /* A bound callback output must not become an input. */
        n[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 3u, .name = "GlobalGetFlag" };
        n[2].right_adapter_id = 1u; act.arg_count = 0u;
        div_osiris_adapter_const_t flag_consts[] = {
            { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 7 } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } }
        };
        g.adapter_consts = flag_consts; g.adapter_const_count = 2u;
        a[0].const_count = 2u; a[0].o2i_len = 0u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, relational_flag, NULL) == 1u);
        flag_consts[1].val.i32 = 2; memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, relational_flag, NULL) == 0u);

        snprintf(n[1].name, sizeof(n[1].name), "%s", "RealProduct");
        flag_consts[0].val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_FLOAT, .f32 = 1e30f };
        flag_consts[1].val = flag_consts[0].val;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 0u);

        n[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 1u, .ref = 1u, .name = "DB_Rows" };
        n[2].right_adapter_id = 0u; act.arg_count = 1u; av.var_slot = 0u;
        div_osiris_init_fact_t many_facts[260];
        div_osiris_val_t many_vals[260];
        for (uint32_t i = 0u; i < 260u; ++i) {
            many_facts[i] = (div_osiris_init_fact_t){ .val_offset = i, .col_count = 1u };
            many_vals[i] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (int32_t)i };
        }
        init_db.fact_count = 260u; g.init_facts = many_facts; g.init_fact_count = 260u;
        g.init_fact_vals = many_vals; g.init_fact_val_count = 260u;
        div_osi_rt_action_t *many_acts = calloc(260u, sizeof(*many_acts));
        CHECK(many_acts != NULL);
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, many_acts, 260u, NULL, NULL) == 260u);
        CHECK(many_acts[0].has_iarg && many_acts[0].iarg == 0);
        CHECK(many_acts[256].has_iarg && many_acts[256].iarg == 256);
        CHECK(many_acts[259].has_iarg && many_acts[259].iarg == 259);
        free(many_acts);

        init_db.fact_count = 2u; g.init_facts = facts; g.init_fact_count = 2u;
        g.init_fact_vals = vals; g.init_fact_val_count = 2u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_Rows", "Other", 99));
        div_osi_rt_action_t acts3[3];
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts3, 3u, NULL, NULL) == 3u);
        CHECK(acts3[0].has_iarg && acts3[0].iarg == 10);
        CHECK(acts3[1].has_iarg && acts3[1].iarg == 20);
        CHECK(strcmp(acts3[2].arg0, "Other") == 0);

        /* Compare strings beyond the old 127-byte boundary. */
        char long_pool[200] = {0}, long_arg[151];
        memset(long_pool + 1, 'x', 150u); long_pool[141] = 'A'; long_pool[151] = '\0';
        memcpy(long_arg, long_pool + 1, sizeof(long_arg)); long_arg[140] = 'B';
        memcpy(long_pool + 152, "Action", sizeof("Action"));
        div_osiris_rete_node_t long_nodes[] = {
            { .id = 1u, .node_type = 2u, .node_arity = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 6u, .left_id = 1u, .has_relop = 1u,
              .relop_lcol = 0u, .relop_rcol = 255u, .relop_op = 4u,
              .relop_rval = { .kind = DIV_OSI_VAL_STR, .str_off = 1u } },
            { .id = 3u, .node_type = 7u, .left_id = 2u, .action_count = 1u }
        };
        div_osiris_rete_action_t long_action = { .name_off = 152u };
        div_osiris_story_db_t long_db = { .rete_graph = long_nodes, .parsed_rete_count = 3u,
            .rete_actions = &long_action, .rete_action_count = 1u,
            .rete_action_strings = long_pool, .rete_action_strings_len = sizeof(long_pool) };
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &long_db, "NewHour", long_arg, 0, acts, 2u, NULL, NULL) == 0u);
        long_nodes[1].relop_op = 5u; memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &long_db, "NewHour", long_arg, 0, acts, 2u, NULL, NULL) == 1u);
        long_nodes[1].relop_op = 4u; memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &long_db, "NewHour", long_pool + 1, 0, acts, 2u, NULL, NULL) == 1u);

        /* A deep relational graph reports overflow. */
        div_osiris_rete_node_t deep_nodes[37] = {0};
        deep_nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "NewHour" };
        for (uint32_t i = 1u; i <= 35u; ++i) {
            deep_nodes[i] = (div_osiris_rete_node_t){ .id = i + 1u, .node_type = 6u,
                .left_id = i, .has_relop = 1u, .relop_lcol = 255u, .relop_rcol = 255u,
                .relop_op = 4u, .relop_lval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 },
                .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } };
        }
        deep_nodes[36] = (div_osiris_rete_node_t){ .id = 37u, .node_type = 7u,
            .left_id = 36u, .action_count = 1u };
        div_osiris_story_db_t deep_db = { .rete_graph = deep_nodes, .parsed_rete_count = 37u,
            .rete_actions = &act, .rete_action_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &deep_db, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == DIV_OSI_RT_FIRE_OOM);

        /* Random advances for each row and is reproducible in a fresh runtime. */
        div_osiris_rete_node_t random_nodes[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .name = "DB_Rows" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 3u, .name = "Random" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u, .right_adapter_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_count = 1u }
        };
        div_osiris_init_db_t random_init = { .id = 1u, .arity = 2u, .fact_count = 2u };
        div_osiris_init_fact_t random_facts[] = { { .col_count = 2u }, { .val_offset = 2u, .col_count = 2u } };
        div_osiris_val_t random_vals[] = {
            { .kind = DIV_OSI_VAL_INT, .i32 = 1000000 }, { .kind = DIV_OSI_VAL_INT, .i32 = 1 },
            { .kind = DIV_OSI_VAL_INT, .i32 = 1000000 }, { .kind = DIV_OSI_VAL_INT, .i32 = 2 }
        };
        uint8_t random_map[] = { 0u, 2u };
        div_osiris_adapter_t random_adapter = { .id = 1u, .o2i_len = 2u };
        div_osiris_rete_action_arg_t random_arg = { .is_var = 1u, .var_slot = 2u };
        div_osiris_rete_action_t random_action = { .name_off = 15u, .arg_count = 1u };
        div_osiris_story_db_t random_db = { .rete_graph = random_nodes, .parsed_rete_count = 6u,
            .init_dbs = &random_init, .init_db_count = 1u, .init_facts = random_facts, .init_fact_count = 2u,
            .init_fact_vals = random_vals, .init_fact_val_count = 4u, .adapters = &random_adapter,
            .adapter_count = 1u, .adapter_o2i = random_map, .adapter_o2i_count = 2u,
            .rete_actions = &random_action, .rete_action_count = 1u, .rete_action_args = &random_arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t random_copy[2];
        memset(&rt, 0, sizeof(rt)); memset(&copy, 0, sizeof(copy));
        CHECK(div_osiris_rt_fire_event_q(&rt, &random_db, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 2u);
        CHECK(acts[0].has_iarg && acts[1].has_iarg && acts[0].iarg != acts[1].iarg);
        CHECK(acts[0].iarg >= 0 && acts[0].iarg < 1000000 && acts[1].iarg >= 0 && acts[1].iarg < 1000000);
        CHECK(div_osiris_rt_fire_event_q(&copy, &random_db, "NewHour", NULL, 0, random_copy, 2u, NULL, NULL) == 2u);
        CHECK(random_copy[0].has_iarg && random_copy[1].has_iarg &&
              random_copy[0].iarg == acts[0].iarg && random_copy[1].iarg == acts[1].iarg);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_Left" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 1u, .ref = 2u, .node_arity = 1u, .name = "DB_Right" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u, .right_adapter_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 3u, .action_name = "Joined" },
            { .id = 7u, .node_type = 7u, .left_id = 1u, .action_name = "Sibling" }
        };
        div_osiris_init_db_t init[] = {
            { .id = 1u, .arity = 1u, .fact_count = 257u },
            { .id = 2u, .arity = 1u, .fact_offset = 260u, .fact_count = 260u }
        };
        div_osiris_init_fact_t facts[520];
        div_osiris_val_t vals[520];
        for (uint32_t i = 0u; i < 520u; ++i) {
            facts[i] = (div_osiris_init_fact_t){ .val_offset = i, .col_count = 1u };
            vals[i] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (int32_t)i };
        }
        uint8_t map[] = { 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 7u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 520u,
            .init_fact_vals = vals, .init_fact_val_count = 520u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t *acts = calloc(258u, sizeof(*acts));
        CHECK(acts != NULL);
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 258u, NULL, NULL) == 258u);
        CHECK(strcmp(acts[0].action_name, "Sibling") == 0);
        CHECK(strcmp(acts[1].action_name, "Joined") == 0);
        CHECK(strcmp(acts[257].action_name, "Joined") == 0);
        free(acts);

        /* Disjoint adapter columns make the two 260-row DBs a Cartesian join. */
        init[0].fact_count = 260u;
        n[5].left_id = 5u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, NULL, 0u, NULL, NULL) == DIV_OSI_RT_FIRE_OOM);
    }
    {
        char strings[] = "\0ENGINE_GAME\0";
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "GlobalGetFlag" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Flag" }
        };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 2u };
        div_osiris_adapter_const_t constants[] = {
            { .col = 0u, .val = { .kind = DIV_OSI_VAL_STR, .str_off = 1u } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_consts = constants,
            .adapter_const_count = 2u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u,
                                         relational_string_flag, NULL) == 1u);
    }
    {
        char strings[] = "\0Action";
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "Time" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 1u, .node_arity = 1u, .name = "DB_QueryDigest" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        const char target[] = "QueryDigestTarget";
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_QueryDigest", target, 0));
        div_osi_rt_val_t expected = { .kind = DIV_OSI_RT_VAL_DIGEST, .digest_len = strlen(target) };
        memcpy(expected.digest, rt.facts[0].sarg0_sha256, 32u);

        /* Deliver the query output directly, then join it with a digest-only fact. */
        rt.facts[0].sarg0_off = 0u;
        for (uint32_t pass = 0u; pass < 2u; ++pass) {
            n[5].left_id = pass == 0u ? 3u : 5u;
            CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u,
                                             relational_digest, &expected) == 1u);
            CHECK(acts[0].arg_count == 1u && acts[0].args[0].kind == DIV_OSI_RT_VAL_DIGEST);
            CHECK(acts[0].args[0].digest_len == expected.digest_len);
            CHECK(memcmp(acts[0].args[0].digest, expected.digest, 32u) == 0);
        }

        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_QueryDigest", target, 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u,
                                         relational_digest, &expected) == 1u);
        CHECK(acts[0].arg_count == 1u && acts[0].args[0].kind == DIV_OSI_VAL_STR);
        CHECK(strcmp(acts[0].args[0].str, target) == 0);

        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_QueryDigest", "QueryDigestOtherX", 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u,
                                         relational_digest, &expected) == 0u);
    }
    char over_str[521];
    memset(over_str, 'z', 520u);
    over_str[520] = '\0';
    {
        div_osiris_runtime_t *pool_rt = calloc(1u, sizeof(*pool_rt));
        char big_str[501], pred[32];
        CHECK(pool_rt != NULL);
        for (unsigned int i = 0u; i < 130u; ++i) {
            snprintf(big_str, sizeof(big_str), "%04u", i);
            memset(big_str + 4, 'x', 496u);
            big_str[500] = '\0';
            snprintf(pred, sizeof(pred), "DB_Pool_%u", i);
            CHECK(div_osiris_rt_assert_fact(pool_rt, pred, big_str, 1));
        }
        char new_big_str[501];
        snprintf(new_big_str, sizeof(new_big_str), "%04u", 130u);
        memset(new_big_str + 4, 'x', 496u);
        new_big_str[500] = '\0';
        CHECK(div_osiris_rt_assert_fact(pool_rt, "DB_Pool_Full", new_big_str, 1));
        CHECK(div_osiris_rt_has_fact(pool_rt, "DB_Pool_Full"));
        CHECK(strcmp(checked_fact_string(pool_rt, 130u), new_big_str) == 0);
        CHECK(div_osiris_rt_assert_fact(pool_rt, "DB_Oversize", over_str, 2));
        CHECK(div_osiris_rt_has_fact(pool_rt, "DB_Oversize"));
        CHECK(strcmp(checked_fact_string(pool_rt, 131u), over_str) == 0);
        CHECK(pool_rt->fact_count == 132u);
        pool_rt->facts[129].sarg0_off = 0u;
        char strings[509] = {0};
        memcpy(strings + 1, big_str, sizeof(big_str));
        memcpy(strings + 502, "Action", 7u);
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 2u, .name = "DB_Pool_129" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u },
            { .id = 5u, .node_type = 1u, .node_arity = 2u, .name = "DB_Pool_New" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_adapter_const_t constant = {
            .col = 0u, .val = { .kind = DIV_OSI_VAL_STR, .str_off = 1u }
        };
        uint8_t pool_map[] = { 0u, 0u };
        div_osiris_rete_action_t pool_action = { .name_off = 502u, .arg_count = 1u };
        div_osiris_rete_action_arg_t pool_arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t rel_db = { .rete_graph = n, .parsed_rete_count = 5u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_consts = &constant,
            .adapter_const_count = 1u, .adapter_o2i = pool_map, .adapter_o2i_count = 1u,
            .rete_actions = &pool_action, .rete_action_count = 1u,
            .rete_action_args = &pool_arg, .rete_action_arg_count = 1u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event_q(pool_rt, &rel_db, "DB_Pool_New", over_str, 1,
                                         acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_has_fact(pool_rt, "DB_Pool_New"));
        CHECK(pool_rt->fact_count == 133u);
        const char *original = checked_fact_string(pool_rt, 131u);
        const char *repeated = checked_fact_string(pool_rt, 132u);
        CHECK(repeated >= original + sizeof(over_str));
        CHECK(strcmp(repeated, original) == 0);
        CHECK(div_osiris_rt_fire_event_q(pool_rt, &rel_db, "DB_Pool_New", new_big_str, 1,
                                         acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_has_fact(pool_rt, "DB_Pool_New"));
        CHECK(pool_rt->fact_count == 134u);
        CHECK(strcmp(checked_fact_string(pool_rt, 133u), new_big_str) == 0);
        CHECK(div_osiris_rt_fire_event_q(pool_rt, &rel_db, "NewHour", NULL, 0, acts, 1u,
                                         NULL, NULL) == 1u);
        CHECK(acts[0].arg0[0] == '\0');
        CHECK(acts[0].arg_count == 1u && acts[0].args[0].kind == DIV_OSI_RT_VAL_DIGEST);
        CHECK(acts[0].args[0].digest_len == strlen(big_str));
        CHECK(memcmp(acts[0].args[0].digest, pool_rt->facts[129].sarg0_sha256, 32u) == 0);
        n[2].left_adapter_id = 1u; adapter.const_count = 1u; adapter.o2i_len = 1u;
        CHECK(div_osiris_rt_fire_event_q(pool_rt, &rel_db, "NewHour", NULL, 0, acts, 1u,
                                         NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].arg0, big_str) == 0);
        pool_map[0] = 255u;
        adapter.const_count = 0u; adapter.o2i_len = 2u;
        rel_db.adapter_o2i_count = 2u;
        CHECK(div_osiris_rt_fire_event_q(pool_rt, &rel_db, "NewHour", NULL, 0, acts, 1u,
                                         NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 1);

        div_osiris_rete_node_t legacy_nodes[] = {
            { .id = 1u, .node_type = 1u, .name = "DB_OversizeLegacy" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .action_name = "Fired" }
        };
        div_osiris_story_db_t legacy_db = { .rete_graph = legacy_nodes, .parsed_rete_count = 2u };
        CHECK(div_osiris_rt_fire_event(pool_rt, &legacy_db, "DB_OversizeLegacy", over_str, 2, acts, 1u) == 1u);
        free(pool_rt);
    }
    {
        char strings[] = "\0Action\0ConstArg1";
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_LegacyHero" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 2u };
        div_osiris_rete_action_arg_t args[] = {
            { .is_var = 1u, .var_slot = 0u },
            { .val = { .kind = DIV_OSI_VAL_STR, .str_off = 8u } }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = args,
            .rete_action_arg_count = 2u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_LegacyHero", "DynamicLegacyHero", 0));
        rt.facts[0].sarg0_off = 0u; /* DVOS1/DVOS2 retain only the digest and length. */
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].action_name, "Action") == 0 && acts[0].arg_count == 2u);
        CHECK(acts[0].args[0].kind == DIV_OSI_RT_VAL_DIGEST);
        CHECK(acts[0].args[0].digest_len == strlen("DynamicLegacyHero"));
        CHECK(memcmp(acts[0].args[0].digest, rt.facts[0].sarg0_sha256, 32u) == 0);
        CHECK(acts[0].arg0[0] == '\0' && strcmp(acts[0].arg1, "ConstArg1") == 0);
        CHECK(acts[0].args[1].kind == DIV_OSI_VAL_STR && strcmp(acts[0].args[1].str, "ConstArg1") == 0);
    }
    test_pooled_serialization(&rt, &copy, over_str);
    test_empty_tuple_serialization(&rt, &copy);
    test_fact_pool_boundary(&rt, &copy);
    {
        char strings[] = "\0Action\0ConstArg1";
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_BoundString" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 3u };
        div_osiris_rete_action_arg_t args[] = {
            { .is_var = 1u, .var_slot = 0u },
            { .val = { .kind = DIV_OSI_VAL_STR, .str_off = 8u } },
            { .is_var = 1u, .var_slot = 0u }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = args,
            .rete_action_arg_count = 3u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        char s511[512];
        memset(s511, 'Z', sizeof(s511) - 1u);
        s511[sizeof(s511) - 1u] = '\0';
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_BoundString", s511, 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].arg_count == 3u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_STR && strcmp(acts[0].args[0].str, s511) == 0);
        CHECK(strcmp(acts[0].arg0, s511) == 0);
        CHECK(acts[0].args[1].kind == DIV_OSI_VAL_STR && strcmp(acts[0].args[1].str, "ConstArg1") == 0);
        CHECK(strcmp(acts[0].arg1, "ConstArg1") == 0);
        CHECK(acts[0].args[2].kind == DIV_OSI_VAL_STR && strcmp(acts[0].args[2].str, s511) == 0);
        CHECK(acts[0].extra_arg_count == 1u);

        char s512[513];
        memcpy(s512, s511, sizeof(s511) - 1u);
        s512[511] = 'z';
        s512[512] = '\0';
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_BoundString", s512, 0));
        CHECK(rt.facts[0].sarg0_off == 16u && strcmp(rt.fact_sarg0_long, s512) == 0);
        const uint8_t *fact_digest = rt.facts[0].sarg0_sha256;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].arg_count == 3u);
        CHECK(acts[0].args[0].kind == DIV_OSI_RT_VAL_DIGEST && acts[0].args[0].digest_len == strlen(s512));
        CHECK(memcmp(acts[0].args[0].digest, fact_digest, 32u) == 0);
        CHECK(acts[0].args[0].str[0] == '\0' && acts[0].arg0[0] == '\0');
        CHECK(acts[0].args[1].kind == DIV_OSI_VAL_STR && strcmp(acts[0].args[1].str, "ConstArg1") == 0);
        CHECK(strcmp(acts[0].arg1, "ConstArg1") == 0);
        CHECK(acts[0].args[2].kind == DIV_OSI_RT_VAL_DIGEST && acts[0].args[2].digest_len == strlen(s512));
        CHECK(memcmp(acts[0].args[2].digest, fact_digest, 32u) == 0);
        CHECK(acts[0].extra_arg_count == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_FlagName" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u },
            { .id = 4u, .node_type = 3u, .name = "GlobalGetFlag" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u, .right_adapter_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Flag" }
        };
        uint8_t o2i_map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 1u, .const_count = 1u };
        div_osiris_adapter_const_t constant = { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 7 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = o2i_map, .adapter_o2i_count = 1u,
            .adapter_consts = &constant, .adapter_const_count = 1u };
        char flag512[513], flag512_upper[513];
        for (size_t i = 0u; i < 512u; ++i) {
            flag512[i] = (i % 2u == 0u) ? 'a' : 'B';
            flag512_upper[i] = (i % 2u == 0u) ? 'A' : 'B';
        }
        flag512[512] = '\0'; flag512_upper[512] = '\0';
        div_osi_rt_action_t acts[1];
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_FlagName", flag512, 0));
        rt_flag_cb_ctx_t ctx = { .rt = &rt };
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, rt_global_flag_cb, &ctx) == 0u);
        CHECK(ctx.calls == 1u && ctx.last_kind == DIV_OSI_RT_VAL_DIGEST && ctx.last_digest_len == 512u);
        CHECK(memcmp(ctx.last_digest, rt.facts[0].sarg0_sha256, 32u) == 0);
        CHECK(div_osiris_rt_set_flag(&rt, flag512_upper, 7));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, rt_global_flag_cb, &ctx) == 1u);
        CHECK(ctx.calls == 2u && ctx.last_kind == DIV_OSI_RT_VAL_DIGEST && ctx.last_digest_len == 512u);
        CHECK(memcmp(ctx.last_digest, rt.facts[0].sarg0_sha256, 32u) == 0);
        rt.facts[0].sarg0_off = 0u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, rt_global_flag_cb, &ctx) == 1u);
        CHECK(ctx.calls == 3u && ctx.last_kind == DIV_OSI_RT_VAL_DIGEST && ctx.last_digest_len == 512u);
        CHECK(memcmp(ctx.last_digest, rt.facts[0].sarg0_sha256, 32u) == 0);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .name = "DB_Gate" },
            { .id = 2u, .node_type = 3u, .name = "Time", .left_id = 1u },
            { .id = 3u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u },
            { .id = 5u, .node_type = 7u, .left_id = 4u, .action_name = "Fire" },
            { .id = 6u, .node_type = 3u, .name = "UnknownBuiltin" }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u };
        div_osi_rt_action_t acts[1];
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, short_time_cb, NULL) == 0u);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_Gate", NULL, 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, short_time_cb, NULL) == 1u);

        n[3].node_type = 5u; n[3].left_id = 3u; n[3].right_id = 2u;
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, short_time_cb, NULL) == 1u);
        n[1].left_id = 6u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, short_time_cb, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Seed" },
            { .id = 2u, .node_type = 3u, .name = "IntegerSum", .left_id = 1u },
            { .id = 3u, .node_type = 3u, .name = "IntegerProduct", .left_id = 2u, .left_adapter_id = 1u },
            { .id = 4u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 5u, .node_type = 4u, .left_id = 4u, .right_id = 3u, .right_adapter_id = 2u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_count = 1u }
        };
        uint8_t map[] = { 255u, 255u, 0u, 255u, 255u, 0u };
        div_osiris_adapter_t adapters[] = {
            { .id = 1u, .o2i_len = 3u },
            { .id = 2u, .o2i_offset = 3u, .o2i_len = 3u, .const_count = 1u }
        };
        div_osiris_adapter_const_t constant = { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 4 } };
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 2u };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_INT, .i32 = 2 },
                                   { .kind = DIV_OSI_VAL_INT, .i32 = 3 } };
        char strings[] = "\0Fire\0";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .adapters = adapters, .adapter_count = 2u, .adapter_o2i = map, .adapter_o2i_count = 6u,
            .adapter_consts = &constant, .adapter_const_count = 1u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = vals, .init_fact_val_count = 2u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, short_time_cb, NULL) == 1u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_INT && acts[0].args[0].i32 == 20);

        n[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 3u, .name = "Time" };
        n[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 3u, .name = "IntegerSum", .left_id = 1u };
        n[4].right_id = 2u;
        constant.val.i32 = 3;
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, short_time_cb, NULL) == 1u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_INT && acts[0].args[0].i32 == 15);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .name = "DB_A" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_B" },
            { .id = 3u, .node_type = 3u, .name = "Time", .left_id = 1u, .right_id = 2u,
              .left_adapter_id = 1u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Fire" }
        };
        uint8_t map[] = { 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_A", "a", 0, acts, 1u, short_time_cb, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_B", "b", 0, acts, 1u, short_time_cb, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_B", "a", 0, acts, 1u, short_time_cb, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Big257" },
            { .id = 2u, .node_type = 3u, .left_id = 1u, .name = "IntegerSum" },
            { .id = 3u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 4u, .node_type = 3u, .name = "UnknownBuiltin" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u },
            { .id = 6u, .node_type = 4u, .left_id = 5u, .right_id = 2u },
            { .id = 7u, .node_type = 7u, .left_id = 6u, .action_name = "Uncertain" },
            { .id = 8u, .node_type = 7u, .left_id = 3u, .action_name = "Sibling" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 257u };
        div_osiris_init_fact_t facts[257];
        div_osiris_val_t vals[514];
        for (uint32_t i = 0u; i < 257u; ++i) {
            facts[i] = (div_osiris_init_fact_t){ .val_offset = 2u * i, .col_count = 2u };
            vals[2u * i] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (int32_t)i };
            vals[2u * i + 1u] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 1 };
        }
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = facts, .init_fact_count = 257u,
            .init_fact_vals = vals, .init_fact_val_count = 514u };
        div_osi_rt_action_t acts[2];
        div_osiris_rt_init(&rt);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].action_name, "Sibling") == 0);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_Mixed1024" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Mixed" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 512u };
        div_osiris_init_fact_t *facts = calloc(512u, sizeof(*facts));
        div_osiris_val_t *vals = calloc(512u, sizeof(*vals));
        CHECK(facts != NULL && vals != NULL);
        for (uint32_t i = 0u; i < 512u; ++i) {
            facts[i] = (div_osiris_init_fact_t){ .val_offset = i, .col_count = 1u };
            vals[i] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (int32_t)i };
        }
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = facts, .init_fact_count = 512u,
            .init_fact_vals = vals, .init_fact_val_count = 512u };
        div_osiris_rt_init(&rt);
        for (int32_t i = 512; i < 1024; ++i)
            CHECK(div_osiris_rt_assert_fact(&rt, "DB_Mixed1024", NULL, i));
        CHECK(div_osiris_rt_fire_event_with_arity_cb_q(&rt, &g, "DB_Mixed1024", 2u, NULL, 0,
                                                      NULL, NULL, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_with_arity_cb_q(&rt, &g, "NewHour", 0u, NULL, 0,
                                                      NULL, NULL, NULL, NULL) == 1024u);
        free(facts); free(vals);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_RandIn" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 3u, .left_id = 3u, .name = "Random" },
            { .id = 5u, .node_type = 7u, .left_id = 4u, .action_count = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 4u, .action_offset = 1u, .action_count = 1u }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 1u };
        div_osiris_val_t val = { .kind = DIV_OSI_VAL_INT, .i32 = 1000000 };
        char strings[] = "\0RollA\0RollB";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg_count = 1u },
            { .name_off = 7u, .arg_offset = 1u, .arg_count = 1u }
        };
        div_osiris_rete_action_arg_t args[] = {
            { .is_var = 1u, .var_slot = 1u }, { .is_var = 1u, .var_slot = 1u }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = &val, .init_fact_val_count = 1u,
            .rete_actions = actions, .rete_action_count = 2u, .rete_action_args = args,
            .rete_action_arg_count = 2u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[2];
        div_osiris_rt_init(&rt);
        uint32_t fired = div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL);
        CHECK(fired == 2u);
        CHECK(strcmp(acts[0].action_name, "RollA") == 0);
        CHECK(strcmp(acts[1].action_name, "RollB") == 0);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_INT && acts[1].args[0].kind == DIV_OSI_VAL_INT);
        CHECK(acts[0].args[0].i32 == acts[1].args[0].i32);
    }
    {
        div_osiris_rete_node_t nodes[37] = {0};
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 1u, .name = "DB_Rollback" };
        for (uint32_t i = 1u; i <= 35u; ++i) {
            nodes[i] = (div_osiris_rete_node_t){ .id = i + 1u, .node_type = 6u,
                .left_id = i, .has_relop = 1u, .relop_lcol = 255u, .relop_rcol = 255u,
                .relop_op = 4u, .relop_lval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 },
                .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } };
        }
        nodes[36] = (div_osiris_rete_node_t){ .id = 37u, .node_type = 7u,
            .left_id = 36u, .action_name = "Fired" };
        div_osiris_story_db_t db = { .rete_graph = nodes, .parsed_rete_count = 37u };
        div_osiris_runtime_t *rollback_rt = calloc(1u, sizeof(*rollback_rt));
        div_osiris_runtime_t *before = calloc(1u, sizeof(*before));
        CHECK(rollback_rt != NULL && before != NULL);
        memset(rollback_rt->fact_sarg0[0], 0x5A, sizeof(rollback_rt->fact_sarg0[0]));
        memset(rollback_rt->fact_sarg0_long, 0x5A, 1024u);
        memcpy(before, rollback_rt, sizeof(*before));
        CHECK(div_osiris_rt_fire_event(rollback_rt, &db, "DB_Rollback", "RollbackSentinel", 0,
                                       NULL, 0u) == DIV_OSI_RT_FIRE_OOM);
        CHECK(memcmp(rollback_rt, before, sizeof(*rollback_rt)) == 0);
        CHECK(rollback_rt->fact_sarg0_long_used == 0u);
        CHECK(div_osiris_rt_fire_event(rollback_rt, &db, "DB_Rollback", over_str, 0,
                                       NULL, 0u) == DIV_OSI_RT_FIRE_OOM);
        CHECK(memcmp(rollback_rt, before, sizeof(*rollback_rt)) == 0);
        CHECK(rollback_rt->fact_sarg0_long_used == 0u);
        free(before);
        free(rollback_rt);
    }
    {
        char strings[1u + 512u] = {0};
        memset(strings + 1, 'x', 512u - 1u);
        strings[512u - 1u] = 'b';
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_MaxString" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u },
            { .id = 4u, .node_type = 6u, .left_id = 3u, .has_relop = 1u,
              .relop_lcol = 0u, .relop_rcol = 255u, .relop_op = 0u,
              .relop_rval = { .kind = DIV_OSI_VAL_STR, .str_off = 1u } },
            { .id = 5u, .node_type = 7u, .left_id = 4u, .action_name = "Ordered" }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 5u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_MaxString", strings + 1, 0));
        strings[512u - 1u] = 'c';
        CHECK(div_osiris_rt_fire_event(&rt, &g, "NewHour", NULL, 0, acts, 1u) == 1u);
        n[3].relop_op = 2u;
        strings[512u - 1u] = 'a';
        CHECK(div_osiris_rt_fire_event(&rt, &g, "NewHour", NULL, 0, acts, 1u) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 2u, .name = "DB_Proj" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u, .left_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        uint8_t map[] = { 255u, 255u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 2u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 2u };
        div_osi_rt_action_t acts[2];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_Proj", "Alpha", 1));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_Proj", "Beta", 2));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u,
                                         NULL, NULL) == 2u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 2u, .name = "DB_EmptyStr" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u, .left_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        char strings[] = "\0Action\0";
        uint8_t map[] = { 255u, 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 2u };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 2u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_EmptyStr", "", 77));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 77);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .arity_kind = 1u, .name = "SharedEv" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .action_name = "NullFired" },
            { .id = 3u, .node_type = 1u, .arity_kind = 2u, .name = "SharedEv" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 3u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "SharedEv", "Hero", 42, acts, 1u,
                                         NULL, NULL) == 0u);
    }
    {
        char strings[] = "\0FUNCTION_Math\0Action\0";
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u, .left_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 2u, .right_id = 3u,
              .left_adapter_id = 1u, .action_count = 1u }
        };
        uint8_t map[] = { 255u, 255u, 255u, 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 3u, .o2i_len = 4u };
        div_osiris_adapter_const_t constants[] = {
            { .col = 0u, .val = { .kind = DIV_OSI_VAL_STR, .str_off = 1u } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 3 } },
            { .col = 2u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 4 } }
        };
        div_osiris_rete_action_t action = { .name_off = 15u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_consts = constants,
            .adapter_const_count = 3u, .adapter_o2i = map, .adapter_o2i_count = 4u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 7);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "Time" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u, 0u, 255u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 3u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 10 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_consts = &constant,
            .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u };
        int32_t times[] = { 10, 20, 30 };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u,
                                         relational_time, times) == 0u);
    }
    {
        char strings[] = "\0Action\0";
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Rows" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 3u, .name = "IntegerDivide" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u, .right_adapter_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_count = 1u }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 2u };
        div_osiris_init_fact_t facts[] = { { .col_count = 2u }, { .val_offset = 2u, .col_count = 2u } };
        div_osiris_val_t vals[] = {
            { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT, .i32 = 0 },
            { .kind = DIV_OSI_VAL_INT, .i32 = 20 }, { .kind = DIV_OSI_VAL_INT, .i32 = 10 }
        };
        uint8_t map[] = { 0u, 1u, 2u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 3u };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 2u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = facts, .init_fact_count = 2u,
            .init_fact_vals = vals, .init_fact_val_count = 4u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 2);
        div_osiris_rete_node_t anti_nodes[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Rows" },
            { .id = 3u, .node_type = 3u, .name = "IntegerDivide" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 4u, .right_adapter_id = 2u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        uint8_t anti_map[] = { 0u, 1u, 2u, 0u, 255u, 255u };
        div_osiris_adapter_t anti_adapters[] = {
            { .id = 1u, .o2i_len = 3u },
            { .id = 2u, .o2i_len = 3u, .o2i_offset = 3u }
        };
        g.rete_graph = anti_nodes; g.adapters = anti_adapters; g.adapter_count = 2u;
        g.adapter_o2i = anti_map; g.adapter_o2i_count = 6u;
        g.rete_actions = NULL; g.rete_action_count = 0u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 1, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 20, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 99, acts, 1u, NULL, NULL) == 1u);
        init.fact_count = 1u; init.fact_offset = 0u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 1, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 99, acts, 1u, NULL, NULL) == 1u);
        init.fact_count = 1u; init.fact_offset = 1u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 1, acts, 1u, NULL, NULL) == 1u);
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 20, acts, 1u, NULL, NULL) == 0u);
    }
    {
        char strings[] = "\0Action\0";
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 2u, .name = "BinaryEvent" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .left_adapter_id = 1u, .action_count = 1u }
        };
        uint8_t map[] = { 255u, 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 2u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_STR, .str_off = 0u } };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 2u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_consts = &constant,
            .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 2u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        uint32_t fired = div_osiris_rt_fire_event_q(&rt, &g, "BinaryEvent", "", 42, acts, 1u, NULL, NULL);
        CHECK(fired == 1u && acts[0].has_iarg && acts[0].iarg == 42);
        memset(&rt, 0, sizeof(rt));
        fired = div_osiris_rt_fire_event_q(&rt, &g, "BinaryEvent", NULL, 42, acts, 1u, NULL, NULL);
        CHECK(fired == 1u && acts[0].has_iarg && acts[0].iarg == 42);
    }
    {
        char strings[] = "\0Action\0";
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_Int" },
            { .id = 3u, .node_type = 1u, .ref = 2u, .node_arity = 1u, .name = "DB_Float" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u },
            { .id = 5u, .node_type = 4u, .left_id = 1u, .right_id = 4u },
            { .id = 6u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 7u, .node_type = 4u, .left_id = 5u, .right_id = 6u, .right_adapter_id = 1u },
            { .id = 8u, .node_type = 7u, .left_id = 7u, .action_count = 1u }
        };
        div_osiris_init_db_t init[] = {
            { .id = 1u, .arity = 1u, .fact_count = 1u },
            { .id = 2u, .arity = 1u, .fact_offset = 1u, .fact_count = 1u }
        };
        div_osiris_init_fact_t facts[] = { { .col_count = 1u }, { .val_offset = 1u, .col_count = 1u } };
        div_osiris_val_t vals[] = {
            { .kind = DIV_OSI_VAL_INT, .i32 = 5 }, { .kind = DIV_OSI_VAL_FLOAT, .f32 = 5.0f }
        };
        uint8_t map[] = { 0u, 255u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 3u };
        div_osiris_adapter_const_t constant = { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 2u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .adapters = &adapter, .adapter_count = 1u,
            .adapter_consts = &constant, .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u &&
              acts[0].has_iarg && acts[0].iarg == 6);
        n[3].left_id = 3u; n[3].right_id = 2u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u &&
              acts[0].has_iarg && acts[0].iarg == 6);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "UnaryStr" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .left_adapter_id = 1u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 1u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_STR, .str_off = 0u } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 2u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_consts = &constant,
            .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "UnaryStr", "", 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "UnaryStr", NULL, 0, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "UnaryStr", "x", 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Rows" },
            { .id = 3u, .node_type = 3u, .name = "IntegerDivide" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 1u, .ref = 2u, .arity_kind = 1u, .name = "DB_Nullary_True" },
            { .id = 6u, .node_type = 5u, .left_id = 4u, .right_id = 5u },
            { .id = 7u, .node_type = 5u, .left_id = 1u, .right_id = 6u },
            { .id = 8u, .node_type = 7u, .left_id = 7u, .action_name = "Action" }
        };
        div_osiris_init_db_t init[] = { { .id = 1u, .arity = 2u, .fact_count = 1u },
                                        { .id = 2u, .fact_offset = 1u, .fact_count = 1u } };
        div_osiris_init_fact_t facts[] = { { .col_count = 2u }, {0} };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT } };
        uint8_t map[] = { 0u, 1u, 2u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 3u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 2u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 1, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Rows" },
            { .id = 3u, .node_type = 3u, .name = "IntegerDivide" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 4u, .right_adapter_id = 2u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 2u };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT } };
        uint8_t map[] = { 0u, 1u, 2u, 255u, 255u, 0u };
        div_osiris_adapter_t adapters[] = { { .id = 1u, .o2i_len = 3u },
            { .id = 2u, .const_count = 1u, .o2i_len = 3u, .o2i_offset = 3u } };
        div_osiris_adapter_const_t constant = { .col = 2u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 7 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .adapters = adapters, .adapter_count = 2u,
            .adapter_consts = &constant, .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 6u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 7, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 8, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_UnaryEmpty" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 1u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_STR, .str_off = 0u } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_consts = &constant, .adapter_const_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnaryEmpty", "", 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnaryEmpty", NULL, 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_Unknown" },
            { .id = 3u, .node_type = 6u, .left_id = 2u, .has_relop = 1u,
              .relop_lcol = 255u, .relop_rcol = 255u, .relop_op = 4u,
              .relop_lval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 },
              .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 2 } },
            { .id = 4u, .node_type = 1u, .node_arity = 1u, .name = "DB_Empty" },
            { .id = 5u, .node_type = 4u, .left_id = 2u, .right_id = 4u },
            { .id = 6u, .node_type = 5u, .left_id = 1u, .right_id = 3u },
            { .id = 7u, .node_type = 7u, .left_id = 6u, .action_name = "Action" }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 7u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_Unknown", "abc", 0));
        rt.facts[0].sarg0_off = 0u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        n[5].right_id = 5u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);

        /* Compare the legacy digest with matching and unrelated plaintext. */
        char strings[] = "\0ABC\0xyz";
        g.rete_action_strings = strings;
        g.rete_action_strings_len = sizeof(strings);
        n[5].right_id = 3u;
        n[2].relop_lcol = 0u;
        n[2].relop_rval = (div_osiris_val_t){ .kind = DIV_OSI_VAL_STR, .str_off = 1u };
        for (uint8_t op = 0u; op <= 3u; ++op) {
            bool inclusive = op == 1u || op == 3u; /* <= or >= */
            n[2].relop_op = op;
            n[5].node_type = 4u; /* And */
            CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == (inclusive ? 1u : 0u));
            n[5].node_type = 5u; /* NotAnd */
            CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == (inclusive ? 0u : 1u));
        }
        n[2].relop_rval.str_off = 5u;
        for (uint8_t op = 1u; op <= 3u; op += 2u) {
            n[2].relop_op = op;
            n[5].node_type = 4u;
            CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
            n[5].node_type = 5u;
            CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
        }
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_FullEmpty" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 1u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_STR, .str_off = 0u } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_consts = &constant, .adapter_const_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_FullEmpty", "", 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        constant.val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 0 };
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .action_count = 1u }
        };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t args[] = {
            { .val = { .kind = DIV_OSI_VAL_FLOAT, .f32 = 1.5f } },
            { .val = { .kind = DIV_OSI_VAL_FLOAT, .f32 = 2.5f } }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 2u,
            .adapters = &adapter, .adapter_count = 1u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = args,
            .rete_action_arg_count = 2u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_farg == 1u && acts[0].farg == 1.5f && acts[0].extra_arg_count == 0u);
        CHECK(acts[0].arg_count == 1u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_FLOAT && acts[0].args[0].f32 == 1.5f);
        action.arg_count = 2u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_farg == 1u && acts[0].farg == 1.5f && acts[0].extra_arg_count == 1u);
        CHECK(acts[0].arg_count == 2u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_FLOAT && acts[0].args[0].f32 == 1.5f);
        CHECK(acts[0].args[1].kind == DIV_OSI_VAL_FLOAT && acts[0].args[1].f32 == 2.5f);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "UnknownBuiltin" },
            { .id = 3u, .node_type = 1u, .name = "DB_Empty" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u },
            { .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Rows" },
            { .id = 3u, .node_type = 3u, .name = "IntegerDivide" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 1u, .ref = 2u, .name = "DB_Cover" },
            { .id = 6u, .node_type = 5u, .left_id = 4u, .right_id = 5u, .left_adapter_id = 2u },
            { .id = 7u, .node_type = 5u, .left_id = 1u, .right_id = 6u },
            { .id = 8u, .node_type = 7u, .left_id = 7u, .action_name = "Action" }
        };
        div_osiris_init_db_t init[] = { { .id = 1u, .arity = 2u, .fact_count = 1u },
            { .id = 2u, .fact_offset = 1u, .fact_count = 2u } };
        div_osiris_init_fact_t facts[] = { { .col_count = 2u }, { .val_offset = 2u, .col_count = 2u }, {0} };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT },
            { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT, .i32 = 9 } };
        uint8_t map[] = { 0u, 1u, 2u, 0u, 255u, 1u };
        div_osiris_adapter_t adapters[] = { { .id = 1u, .o2i_len = 3u },
            { .id = 2u, .o2i_offset = 3u, .o2i_len = 3u } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 3u,
            .init_fact_vals = vals, .init_fact_val_count = 4u, .adapters = adapters,
            .adapter_count = 2u, .adapter_o2i = map, .adapter_o2i_count = 6u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 1, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .arity_kind = 1u, .node_arity = 1u, .name = "DB_NullLegacy" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_NullLegacy", "", 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 5, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .action_count = 1u }
        };
        char strings[] = "\0Action\0A\0B\0C\0ENGINE_GAME\0TeleportToLocation";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 3u };
        div_osiris_rete_action_arg_t args[] = {
            { .val = { .kind = DIV_OSI_VAL_STR, .str_off = 8u } },
            { .val = { .kind = DIV_OSI_VAL_STR, .str_off = 10u } },
            { .val = { .kind = DIV_OSI_VAL_STR, .str_off = 12u } }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 2u,
            .adapters = &adapter, .adapter_count = 1u, .rete_actions = &action, .rete_action_count = 1u,
            .rete_action_args = args, .rete_action_arg_count = 3u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].arg0, "A") == 0 && strcmp(acts[0].arg1, "B") == 0 &&
              acts[0].extra_arg_count == 1u);
        CHECK(acts[0].arg_count == 3u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_STR && strcmp(acts[0].args[0].str, "A") == 0);
        CHECK(acts[0].args[1].kind == DIV_OSI_VAL_STR && strcmp(acts[0].args[1].str, "B") == 0);
        CHECK(acts[0].args[2].kind == DIV_OSI_VAL_STR && strcmp(acts[0].args[2].str, "C") == 0);
        action.name_off = 26u;
        args[0].val.str_off = 14u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].arg_count == 3u && acts[0].extra_arg_count == 0u);
        CHECK(strcmp(acts[0].args[0].str, "ENGINE_GAME") == 0 &&
              strcmp(acts[0].args[1].str, "B") == 0 && strcmp(acts[0].args[2].str, "C") == 0);
        CHECK(strcmp(acts[0].arg0, "B") == 0 && strcmp(acts[0].arg1, "C") == 0);
        action.name_off = 1u;
        args[0].val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 7 };
        args[1].val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 14 };
        args[2].val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 21 };
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 7 && acts[0].has_iarg1 && acts[0].iarg1 == 14 &&
              acts[0].extra_arg_count == 1u);
        CHECK(acts[0].arg_count == 3u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_INT && acts[0].args[0].i32 == 7);
        CHECK(acts[0].args[1].kind == DIV_OSI_VAL_INT && acts[0].args[1].i32 == 14);
        CHECK(acts[0].args[2].kind == DIV_OSI_VAL_INT && acts[0].args[2].i32 == 21);
        action.arg_count = 2u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 7 && acts[0].has_iarg1 && acts[0].iarg1 == 14 &&
              acts[0].extra_arg_count == 0u);
        CHECK(acts[0].arg_count == 2u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_INT && acts[0].args[0].i32 == 7 &&
              acts[0].args[0].str[0] == '\0' && acts[0].args[0].f32 == 0.0f);
        CHECK(acts[0].args[1].kind == DIV_OSI_VAL_INT && acts[0].args[1].i32 == 14);
        CHECK(acts[0].args[2].kind == 0u && acts[0].args[2].i32 == 0);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .arity_kind = 2u, .node_arity = 1u, .name = "DB_ZeroAndEmpty" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 1u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_consts = &constant, .adapter_const_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        for (uint32_t mode = 0u; mode < 2u; ++mode) {
            memset(&rt, 0, sizeof(rt));
            if (mode == 0u) {
                CHECK(div_osiris_rt_assert_fact(&rt, "DB_ZeroAndEmpty", NULL, 0));
                CHECK(div_osiris_rt_assert_fact(&rt, "DB_ZeroAndEmpty", "", 0));
            } else {
                (void)div_osiris_rt_fire_event_q(&rt, &g, "DB_ZeroAndEmpty", NULL, 0, acts, 1u, NULL, NULL);
                (void)div_osiris_rt_fire_event_q(&rt, &g, "DB_ZeroAndEmpty", "", 0, acts, 1u, NULL, NULL);
            }
            constant.val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT };
            CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
            constant.val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_STR };
            CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        }
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_Left" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 1u, .ref = 2u, .node_arity = 1u, .name = "DB_Right" },
            { .id = 5u, .node_type = 5u, .left_id = 3u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        div_osiris_init_db_t init[] = { { .id = 1u, .arity = 1u, .fact_count = 1u },
            { .id = 2u, .arity = 1u, .fact_offset = 1u, .fact_count = 1u } };
        div_osiris_init_fact_t facts[] = { { .col_count = 1u }, { .val_offset = 1u, .col_count = 1u } };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_FLOAT, .f32 = 1.0f },
            { .kind = DIV_OSI_VAL_FLOAT, .f32 = NAN } };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 2u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
{
    div_osiris_rete_node_t n[] = {
        { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
        { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 3u, .name = "DB_NaN" },
        { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
        { .id = 4u, .node_type = 3u, .name = "RealSum" },
        { .id = 5u, .node_type = 5u, .left_id = 3u, .right_id = 4u, .right_adapter_id = 1u },
        { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
    };
    div_osiris_init_db_t init = { .id = 1u, .arity = 3u, .fact_count = 1u };
    div_osiris_init_fact_t fact = { .col_count = 3u };
    div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_FLOAT, .f32 = 1.0f },
        { .kind = DIV_OSI_VAL_FLOAT, .f32 = 2.0f }, { .kind = DIV_OSI_VAL_FLOAT, .f32 = NAN } };
    uint8_t map[] = { 0u, 1u, 2u };
    div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 3u };
    div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
        .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
        .init_fact_vals = vals, .init_fact_val_count = 3u, .adapters = &adapter, .adapter_count = 1u,
        .adapter_o2i = map, .adapter_o2i_count = 3u };
    div_osi_rt_action_t acts[1];
    memset(&rt, 0, sizeof(rt));
    CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
}
{
    div_osiris_rete_node_t n[] = {
        { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
        { .id = 2u, .node_type = 3u, .name = "Time" },
        { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
        { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
    };
    div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u };
    div_osi_rt_action_t acts[1];
    div_osi_query_res_t status = DIV_OSI_Q_TRUE;
    memset(&rt, 0, sizeof(rt));
    CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, relational_time_status, &status) == 1u);
    status = DIV_OSI_Q_FALSE;
    CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, relational_time_status, &status) == 0u);
}
{
    div_osiris_rete_node_t n[38] = {0};
    n[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" };
    for (uint32_t id = 2u; id <= 37u; ++id) {
        if (id == 27u) continue;
        n[id - 1u] = (div_osiris_rete_node_t){ .id = id, .node_type = 6u,
            .left_id = id == 28u ? 26u : id - 1u, .has_relop = 1u,
            .relop_lcol = 255u, .relop_rcol = 255u, .relop_op = 4u,
            .relop_lval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 },
            .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } };
    }
    n[26] = (div_osiris_rete_node_t){ .id = 27u, .node_type = 7u, .left_id = 26u, .action_name = "Action" };
    n[37] = (div_osiris_rete_node_t){ .id = 38u, .node_type = 7u, .left_id = 37u, .action_name = "Action" };
    div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 38u };
    div_osi_rt_action_t acts[2];
    memset(&rt, 0, sizeof(rt));
    CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == DIV_OSI_RT_FIRE_OOM);
}
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .arity_kind = 1u, .name = "DB_NullDedup" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[2];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_NullDedup", NULL, 0));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_NullDedup", "", 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_Flt" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u, .right_adapter_id = 1u },
            { .id = 6u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 7u, .node_type = 4u, .left_id = 5u, .right_id = 6u, .right_adapter_id = 2u },
            { .id = 8u, .node_type = 7u, .left_id = 7u, .action_count = 1u }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 1u };
        div_osiris_val_t val = { .kind = DIV_OSI_VAL_FLOAT, .f32 = 5.0f };
        uint8_t map[] = { 255u, 255u, 0u, 0u, 255u, 1u };
        div_osiris_adapter_t adapters[] = { { .id = 1u, .const_count = 2u, .o2i_len = 3u },
            { .id = 2u, .const_offset = 2u, .const_count = 1u, .o2i_offset = 3u, .o2i_len = 3u } };
        div_osiris_adapter_const_t constants[] = {
            { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 2 } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 3 } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } }
        };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = &val, .init_fact_val_count = 1u, .adapters = adapters, .adapter_count = 2u,
            .adapter_o2i = map, .adapter_o2i_count = 6u, .adapter_consts = constants, .adapter_const_count = 3u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg, .rete_action_arg_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 6);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_UnpStr" },
            { .id = 3u, .node_type = 5u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnpStr", "abc", 0));
        rt.facts[0].sarg0_off = 0u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 5, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 2u, .name = "DB_BinDup" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[2];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_BinDup", NULL, 7));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_BinDup", "", 7));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 6u, .left_id = 1u, .has_relop = 1u,
              .relop_lcol = 255u, .relop_rcol = 255u, .relop_op = 5u,
              .relop_lval = { .kind = DIV_OSI_VAL_STR, .str_off = 1u },
              .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 5 } },
            { .id = 3u, .node_type = 7u, .left_id = 2u, .action_name = "Action" }
        };
        char strings[] = "\0abc";
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 3u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_Rows" },
            { .id = 3u, .node_type = 3u, .name = "IntegerDivide" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 1u, .ref = 2u, .node_arity = 2u, .name = "DB_Right" },
            { .id = 6u, .node_type = 5u, .left_id = 4u, .right_id = 5u, .left_adapter_id = 2u, .right_adapter_id = 3u },
            { .id = 7u, .node_type = 5u, .left_id = 1u, .right_id = 6u },
            { .id = 8u, .node_type = 7u, .left_id = 7u, .action_name = "Action" }
        };
        div_osiris_init_db_t init[] = { { .id = 1u, .arity = 1u, .fact_count = 1u },
            { .id = 2u, .arity = 2u, .fact_offset = 1u, .fact_count = 1u } };
        div_osiris_init_fact_t facts[] = { { .col_count = 1u }, { .val_offset = 1u, .col_count = 2u } };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_INT, .i32 = 1 },
            { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT, .i32 = 99 } };
        uint8_t map[] = { 255u, 255u, 1u, 0u, 1u, 0u, 2u };
        div_osiris_adapter_t adapters[] = { { .id = 1u, .const_count = 2u, .o2i_len = 3u },
            { .id = 2u, .o2i_offset = 3u, .o2i_len = 2u }, { .id = 3u, .o2i_offset = 5u, .o2i_len = 2u } };
        div_osiris_adapter_const_t constants[] = { { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 0 } } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 2u,
            .init_fact_vals = vals, .init_fact_val_count = 3u, .adapters = adapters, .adapter_count = 3u,
            .adapter_o2i = map, .adapter_o2i_count = 7u, .adapter_consts = constants, .adapter_const_count = 2u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 1, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .arity_kind = 2u, .node_arity = 1u, .name = "DB_UpgDual" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 1u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_STR } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_consts = &constant, .adapter_const_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_UpgDual", "", 0, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UpgDual", NULL, 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        constant.val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = 0 };
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Rows" },
            { .id = 3u, .node_type = 3u, .name = "IntegerDivide" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 1u, .ref = 2u, .arity_kind = 1u, .name = "DB_True" },
            { .id = 6u, .node_type = 4u, .left_id = 4u, .right_id = 5u },
            { .id = 7u, .node_type = 5u, .left_id = 1u, .right_id = 6u },
            { .id = 8u, .node_type = 7u, .left_id = 7u, .action_name = "Action" }
        };
        div_osiris_init_db_t init[] = { { .id = 1u, .arity = 2u, .fact_count = 1u },
            { .id = 2u, .fact_offset = 1u, .fact_count = 1u } };
        div_osiris_init_fact_t facts[] = { { .col_count = 2u }, { .val_offset = 2u } };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT, .i32 = 0 } };
        uint8_t map[] = { 0u, 1u, 2u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 3u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u, .init_dbs = init, .init_db_count = 2u,
            .init_facts = facts, .init_fact_count = 2u, .init_fact_vals = vals, .init_fact_val_count = 2u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 1, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 99, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 3u };
        div_osiris_adapter_const_t constants[] = { { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } },
            { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 2 } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_consts = constants, .adapter_const_count = 3u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Left" },
            { .id = 3u, .node_type = 3u, .name = "IntegerDivide" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 1u, .ref = 2u, .node_arity = 2u, .name = "DB_Right" },
            { .id = 6u, .node_type = 4u, .left_id = 4u, .right_id = 5u },
            { .id = 7u, .node_type = 5u, .left_id = 1u, .right_id = 6u, .right_adapter_id = 2u },
            { .id = 8u, .node_type = 7u, .left_id = 7u, .action_name = "Action" }
        };
        div_osiris_init_db_t init[] = { { .id = 1u, .arity = 2u, .fact_count = 1u },
            { .id = 2u, .arity = 2u, .fact_offset = 1u, .fact_count = 1u } };
        div_osiris_init_fact_t facts[] = { { .col_count = 2u }, { .val_offset = 2u, .col_count = 2u } };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT, .i32 = 0 },
            { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT, .i32 = 0 } };
        uint8_t map[] = { 0u, 1u, 2u, 0u, 255u, 255u };
        div_osiris_adapter_t adapters[] = { { .id = 1u, .o2i_len = 3u },
            { .id = 2u, .o2i_offset = 3u, .o2i_len = 3u } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u, .init_dbs = init, .init_db_count = 2u,
            .init_facts = facts, .init_fact_count = 2u, .init_fact_vals = vals, .init_fact_val_count = 4u,
            .adapters = adapters, .adapter_count = 2u, .adapter_o2i = map, .adapter_o2i_count = 6u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 1, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 99, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .arity_kind = 2u, .node_arity = 1u, .name = "DB_NullAndEmpty" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 1u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 0 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_consts = &constant, .adapter_const_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_with_arity(&rt, &g, "DB_NullAndEmpty", 1u, NULL, 0, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event_with_arity(&rt, &g, "DB_NullAndEmpty", 2u, "", 0, acts, 1u) == 0u);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_NullAndEmpty", NULL, 0));
        CHECK(rt.fact_count == 1u && rt.facts[0].active == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);
        CHECK(div_osiris_rt_has_stored_strings(&rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        constant.val = (div_osiris_val_t){ .kind = DIV_OSI_VAL_STR };
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "UnknownBuiltin" },
            { .id = 3u, .node_type = 6u, .left_id = 2u, .has_relop = 1u,
              .relop_lcol = 255u, .relop_rcol = 255u, .relop_op = 4u,
              .relop_lval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 },
              .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } },
            { .id = 4u, .node_type = 5u, .left_id = 1u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 7u, .left_id = 4u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 1u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 7 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 5u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_consts = &constant, .adapter_const_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 7, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 8, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .arity_kind = 1u, .name = "DB_One" },
            { .id = 3u, .node_type = 3u, .name = "UnknownBuiltin" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        div_osiris_init_db_t init = { .id = 1u, .fact_count = 1u };
        div_osiris_init_fact_t fact = {0};
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 1u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 7 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u, .init_dbs = &init,
            .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_consts = &constant, .adapter_const_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 7, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 8, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 2u, .name = "DB_BinaryEmpty" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 2u };
        div_osiris_adapter_const_t constants[] = {
            { .col = 0u, .val = { .kind = DIV_OSI_VAL_STR } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 0 } }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_consts = constants, .adapter_const_count = 2u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_with_arity(&rt, &g, "DB_BinaryEmpty", 1u, NULL, 0, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event_with_arity(&rt, &g, "DB_BinaryEmpty", 2u, "", 0, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 3u, .name = "DB_Ternary" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Positive" },
            { .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Negative" }
        };
        uint8_t map[] = { 0u, 1u, 2u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 3u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u, .adapters = &adapter,
            .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u };
        div_osi_rt_action_t acts[2];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_Ternary", "Hero", 5));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Hero", 0, acts, 2u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Other", 0, acts, 2u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "UnknownBuiltin" },
            { .id = 3u, .node_type = 1u, .ref = 1u, .arity_kind = 2u, .node_arity = 1u, .name = "DB_Keys" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .left_adapter_id = 1u },
            { .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 1u };
        div_osiris_val_t val = { .kind = DIV_OSI_VAL_INT, .i32 = 7 };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u, .init_dbs = &init,
            .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = &val, .init_fact_val_count = 1u, .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 7, acts, 1u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 8, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .arity_kind = 2u, .node_arity = 1u, .name = "DB_UnDup" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[2];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnDup", NULL, 5));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnDup", "", 5));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 5, acts, 2u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .arity_kind = 2u, .node_arity = 1u, .name = "DB_DualZeroDup" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[2];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_DualZeroDup", NULL, 0, acts, 2u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_DualZeroDup", "", 0, acts, 2u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_DualZeroDup", NULL, 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "", 0, acts, 2u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_UnpLeft" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnpLeft", "Hero", 0));
        rt.facts[0].sarg0_off = 0u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Hero", 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Other", 0, acts, 1u, NULL, NULL) == 0u);

        div_osiris_rete_node_t both_db[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_UnpLeft" },
            { .id = 3u, .node_type = 1u, .node_arity = 1u, .name = "DB_Right" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u },
            { .id = 5u, .node_type = 4u, .left_id = 4u, .right_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        g.rete_graph = both_db;
        g.parsed_rete_count = 6u;
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_Right", "Hero", 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnpLeft", "Hero", 0));
        rt.facts[0].sarg0_off = 0u;
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_Right", "Other", 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 0u, .name = "DB_SparseJoin" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u, .left_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        uint8_t map[] = { 1u, 0u };
        char strings[] = "\0Action";
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 2u };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 2u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_SparseJoin", "Hero", 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
        arg.var_slot = 1u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].arg0, "Hero") == 0);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 2u, .name = "DB_LeftSel" },
            { .id = 3u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_RightBig" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u },
            { .id = 5u, .node_type = 4u, .left_id = 4u, .right_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        char strings[] = "\0Hero\0Other";
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 270u };
        div_osiris_init_fact_t facts[270] = {0};
        div_osiris_val_t vals[540] = {0};
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = facts, .init_fact_count = 270u,
            .init_fact_vals = vals, .init_fact_val_count = 540u, .adapters = &adapter, .adapter_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        for (uint32_t i = 0u; i < 270u; ++i) {
            facts[i] = (div_osiris_init_fact_t){ .val_offset = 2u * i, .col_count = 2u };
            vals[2u * i] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_STR, .str_off = i == 0u ? 1u : 6u };
            vals[2u * i + 1u] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = i == 0u ? 1 : 2 };
        }
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_LeftSel", "Hero", 1));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_LeftSel", "Unk", 2));
        rt.facts[1].sarg0_off = 0u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);

        n[0].arity_kind = 2u; n[0].node_arity = 2u;
        n[3].left_id = 3u; n[3].right_id = 1u;
        n[5].left_id = 4u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Hero", 1, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_LeftTwo" },
            { .id = 3u, .node_type = 1u, .ref = 2u, .node_arity = 0u, .arity_kind = 0u, .name = "DB_RightDyn" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .left_adapter_id = 1u, .right_id = 3u },
            { .id = 5u, .node_type = 4u, .left_id = 4u, .right_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_count = 1u }
        };
        char strings[] = "\0Action\0A\0B\0X";
        div_osiris_init_db_t init[] = {
            { .id = 1u, .arity = 1u, .fact_count = 2u },
            { .id = 2u, .arity = 0u, .fact_offset = 2u, .fact_count = 2u }
        };
        div_osiris_init_fact_t facts[] = {
            { .val_offset = 0u, .col_count = 1u },
            { .val_offset = 1u, .col_count = 1u },
            { .val_offset = 2u, .col_count = 0u },
            { .val_offset = 2u, .col_count = 2u }
        };
        div_osiris_val_t vals[] = {
            { .kind = DIV_OSI_VAL_STR, .str_off = 8u },
            { .kind = DIV_OSI_VAL_STR, .str_off = 10u },
            { .kind = DIV_OSI_VAL_STR, .str_off = 12u },
            { .kind = DIV_OSI_VAL_STR, .str_off = 10u }
        };
        uint8_t map[] = { 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 1u };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 4u,
            .init_fact_vals = vals, .init_fact_val_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 1u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[3];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 3u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].arg0, "X") == 0);
        arg.var_slot = 1u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 3u, NULL, NULL) == 3u);
        CHECK(strcmp(acts[0].arg0, "A") == 0 && strcmp(acts[1].arg0, "B") == 0 &&
              strcmp(acts[2].arg0, "B") == 0);
    }
    {
        div_osiris_rete_node_t null_node = { .id = 1u, .node_type = 1u,
            .arity_kind = 1u, .name = "DB_PosArity" };
        div_osiris_story_db_t null_db = { .rete_graph = &null_node, .parsed_rete_count = 1u };
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .node_arity = 1u, .arity_kind = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .arity_kind = 0u, .name = "DB_PosArity" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .right_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_with_arity(&rt, &null_db, "DB_PosArity", 1u, NULL, 0, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Hero", 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .name = "DB_NonRel" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .action_name = "Action" }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 2u, .adapter_count = 0u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event(&rt, &g, "DB_NonRel", "Hero", 0, acts, 1u) == 1u);
        CHECK(div_osiris_rt_has_fact(&rt, "DB_NonRel"));
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 3u, .node_type = 4u, .left_id = 2u, .left_adapter_id = 1u, .right_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        uint8_t map[] = { 0u, 255u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 3u, .const_count = 1u };
        div_osiris_adapter_const_t constant = { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 5 } };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u,
            .adapter_consts = &constant, .adapter_const_count = 1u, .rete_actions = &action,
            .rete_action_count = 1u, .rete_action_args = &arg, .rete_action_arg_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 10, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 15);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_BigA" },
            { .id = 2u, .node_type = 1u, .ref = 2u, .node_arity = 2u, .name = "DB_BigB" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        char strings[] = "\0Hero\0A_other\0B_other";
        div_osiris_init_db_t init[] = {
            { .id = 1u, .arity = 2u, .fact_count = 270u },
            { .id = 2u, .arity = 2u, .fact_offset = 270u, .fact_count = 270u }
        };
        div_osiris_init_fact_t facts[540] = {0};
        div_osiris_val_t vals[1080] = {0};
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 540u,
            .init_fact_vals = vals, .init_fact_val_count = 1080u, .adapters = &adapter, .adapter_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        for (uint32_t i = 0u; i < 540u; ++i) {
            uint32_t row = i % 270u;
            bool hero = i == 0u || i == 539u;
            facts[i] = (div_osiris_init_fact_t){ .val_offset = 2u * i, .col_count = 2u };
            vals[2u * i] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_STR,
                .str_off = hero ? 1u : (i < 270u ? 6u : 14u) };
            vals[2u * i + 1u] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT,
                .i32 = hero ? 1 : (int32_t)row };
        }
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
    }
    {
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_NoMut", "Hero", 1));
        rt.facts[0].sarg0_off = 0u;
        CHECK(!div_osiris_rt_assert_fact(&rt, "DB_NoMut", "Hero", 1));
        CHECK(rt.facts[0].sarg0_off == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 3u, .name = "Random" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_TwoRows" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .left_adapter_id = 1u },
            { .id = 4u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_count = 1u }
        };
        char strings[] = "\0Action";
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 2u };
        div_osiris_init_fact_t facts[] = {
            { .val_offset = 0u, .col_count = 1u }, { .val_offset = 1u, .col_count = 1u }
        };
        div_osiris_val_t vals[] = {
            { .kind = DIV_OSI_VAL_INT, .i32 = 1 }, { .kind = DIV_OSI_VAL_INT, .i32 = 2 }
        };
        uint8_t map[] = { 255u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 2u, .const_count = 1u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1000000 } };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = facts, .init_fact_count = 2u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .adapters = &adapter, .adapter_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 2u, .adapter_consts = &constant, .adapter_const_count = 1u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[2];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 2u);
        CHECK(acts[0].has_iarg && acts[1].has_iarg && acts[0].iarg != acts[1].iarg);
        n[2].left_id = 2u; n[2].right_id = 1u;
        n[2].left_adapter_id = 0u; n[2].right_adapter_id = 1u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL) == 2u);
        CHECK(acts[0].has_iarg && acts[1].has_iarg && acts[0].iarg != acts[1].iarg);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .name = "DB_DigA" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_DigB" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_DigA", "Secret", 0));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_DigB", "Secret", 0));
        rt.facts[0].sarg0_off = 0u; rt.facts[1].sarg0_off = 0u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_DigA", "Secret", 0));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_DigB", "Other", 0));
        rt.facts[0].sarg0_off = 0u; rt.facts[1].sarg0_off = 0u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_DisjA" },
            { .id = 2u, .node_type = 1u, .ref = 2u, .node_arity = 2u, .name = "DB_DisjB" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        char strings[] = "\0A\0B";
        div_osiris_init_db_t init[] = {
            { .id = 1u, .arity = 2u, .fact_count = 600u },
            { .id = 2u, .arity = 2u, .fact_offset = 600u, .fact_count = 600u }
        };
        div_osiris_init_fact_t *facts = calloc(1200u, sizeof(*facts));
        div_osiris_val_t *vals = calloc(2400u, sizeof(*vals));
        CHECK(facts != NULL && vals != NULL);
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 1200u,
            .init_fact_vals = vals, .init_fact_val_count = 2400u, .adapters = &adapter, .adapter_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        for (uint32_t i = 0u; i < 1200u; ++i) {
            facts[i] = (div_osiris_init_fact_t){ .val_offset = 2u * i, .col_count = 2u };
            vals[2u * i] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_STR, .str_off = i < 600u ? 1u : 3u };
            vals[2u * i + 1u] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (int32_t)(i % 600u) };
        }
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
        free(vals);
        free(facts);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "Random" },
            { .id = 3u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .left_adapter_id = 1u,
              .right_id = 3u, .right_adapter_id = 2u },
            { .id = 5u, .node_type = 4u, .left_id = 4u, .right_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_count = 1u }
        };
        uint8_t map[] = { 255u, 0u, 0u, 255u, 1u };
        div_osiris_adapter_t adapters[] = {
            { .id = 1u, .const_count = 1u, .o2i_len = 2u },
            { .id = 2u, .const_offset = 1u, .const_count = 1u, .o2i_offset = 2u, .o2i_len = 3u }
        };
        div_osiris_adapter_const_t constants[] = {
            { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 10 } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } }
        };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .adapters = adapters, .adapter_count = 2u, .adapter_o2i = map, .adapter_o2i_count = 5u,
            .adapter_consts = constants, .adapter_const_count = 2u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg >= 1 && acts[0].iarg <= 10);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_UnkLeft" },
            { .id = 2u, .node_type = 1u, .ref = 2u, .node_arity = 1u, .name = "DB_NanRight" },
            { .id = 3u, .node_type = 6u, .left_id = 2u, .has_relop = 1u,
              .relop_lcol = 0u, .relop_rcol = 0u, .relop_op = 4u },
            { .id = 4u, .node_type = 4u, .left_id = 1u, .right_id = 3u },
            { .id = 5u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 6u, .node_type = 4u, .left_id = 4u, .right_id = 5u },
            { .id = 7u, .node_type = 7u, .left_id = 6u, .action_name = "Action" }
        };
        div_osiris_init_db_t init[] = {
            { .id = 1u, .arity = 1u, .fact_count = 2000u },
            { .id = 2u, .arity = 1u, .fact_offset = 2000u, .fact_count = 200u }
        };
        div_osiris_init_fact_t *facts = calloc(2200u, sizeof(*facts));
        div_osiris_val_t *vals = calloc(2200u, sizeof(*vals));
        CHECK(facts != NULL && vals != NULL);
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 7u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 2200u,
            .init_fact_vals = vals, .init_fact_val_count = 2200u, .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        for (uint32_t i = 0u; i < 2200u; ++i) {
            facts[i] = (div_osiris_init_fact_t){ .val_offset = i, .col_count = 1u };
            vals[i] = i < 2000u ? (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (int32_t)i }
                                : (div_osiris_val_t){ .kind = DIV_OSI_VAL_FLOAT, .f32 = NAN };
        }
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == DIV_OSI_RT_FIRE_OOM);
        free(vals);
        free(facts);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        uint8_t map[] = { 0u, 0u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 3u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 7 } };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u,
            .adapter_consts = &constant, .adapter_const_count = 1u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 14);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "Time" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 2u };
        div_osiris_adapter_const_t constants[] = {
            { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 12 } },
            { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 30 } }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_consts = constants, .adapter_const_count = 2u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, short_time_cb, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_EmptyProbe" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_NumRt" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 500u };
        div_osiris_init_fact_t *facts = calloc(500u, sizeof(*facts));
        div_osiris_val_t *vals = calloc(500u, sizeof(*vals));
        CHECK(facts != NULL && vals != NULL);
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = facts, .init_fact_count = 500u,
            .init_fact_vals = vals, .init_fact_val_count = 500u, .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        for (uint32_t i = 0u; i < 500u; ++i) {
            facts[i] = (div_osiris_init_fact_t){ .val_offset = i, .col_count = 1u };
            vals[i] = (div_osiris_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (int32_t)(9000u + i) };
        }
        memset(&rt, 0, sizeof(rt));
        for (int32_t i = 1; i <= 600; ++i)
            CHECK(div_osiris_rt_assert_fact(&rt, "DB_NumRt", NULL, i));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
        free(vals);
        free(facts);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .arity_kind = 2u, .name = "DB_BothZero" }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        div_osiris_rt_fire_event_with_arity(&rt, &g, "DB_BothZero", 2u, NULL, 0, acts, 1u);
        div_osiris_rt_fire_event_with_arity(&rt, &g, "DB_BothZero", 2u, "", 0, acts, 1u);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_BothZero", NULL, 0));
        CHECK(!div_osiris_rt_assert_fact(&rt, "DB_BothZero", NULL, 0));
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .arity_kind = 2u, .name = "DB_DupEmpty" }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_DupEmpty", NULL, 0));
        CHECK(rt.fact_count == 1u && rt.facts[0].active == 1u && rt.facts[0].sarg0_off == 0u);
        CHECK(div_osiris_rt_fire_event_with_arity(&rt, &g, "DB_DupEmpty", 2u, "", 0, acts, 1u) == 0u);
        CHECK(rt.fact_count == 1u && rt.facts[0].active == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);
        CHECK(!div_osiris_rt_assert_fact(&rt, "DB_DupEmpty", "", 0));
        CHECK(rt.fact_count == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .arity_kind = 2u, .name = "DB_DupZero" }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_DupZero", "", 0));
        CHECK(rt.fact_count == 1u && rt.facts[0].active == 1u && rt.facts[0].sarg0_off == UINT32_MAX);
        CHECK(div_osiris_rt_fire_event_with_arity(&rt, &g, "DB_DupZero", 2u, NULL, 0, acts, 1u) == 0u);
        CHECK(rt.fact_count == 1u && rt.facts[0].active == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);
        CHECK(!div_osiris_rt_assert_fact(&rt, "DB_DupZero", NULL, 0));
        CHECK(rt.fact_count == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 3u, .name = "Random" },
            { .id = 2u, .node_type = 1u, .node_arity = 3u, .arity_kind = 2u, .ref = 1u, .name = "DB_PartBound" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .left_adapter_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_count = 1u }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 1u };
        div_osiris_val_t val = { .kind = DIV_OSI_VAL_INT, .i32 = 10 };
        uint8_t map[] = { 0u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 2u };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = &val, .init_fact_val_count = 1u, .adapters = &adapter, .adapter_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 2u, .rete_actions = &action, .rete_action_count = 1u,
            .rete_action_args = &arg, .rete_action_arg_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        for (uint32_t i = 0u; i < 257u; ++i)
            CHECK(div_osiris_rt_assert_fact(&rt, "DB_PartBound", NULL, (int32_t)(i + 1u)));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg >= 0 && acts[0].iarg < 10);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_DigDup" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_DigDup", "Secret", 0));
        rt.facts[0].sarg0_off = 0u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_DigDup", "Secret", 0, acts, 1u, NULL, NULL) != DIV_OSI_RT_FIRE_OOM);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .name = "DB_1024" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        for (int32_t i = 1; i <= 1024; ++i)
            CHECK(div_osiris_rt_assert_fact(&rt, "DB_1024", NULL, i));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 1024, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "Time" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 2u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 12 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 2u,
            .adapter_consts = &constant, .adapter_const_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, short_time_cb, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "UnknownBuiltin" },
            { .id = 3u, .node_type = 3u, .name = "Random" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .right_adapter_id = 1u },
            { .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        uint8_t map[] = { 255u, 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 2u };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 10 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 2u,
            .adapter_consts = &constant, .adapter_const_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "Random" },
            { .id = 3u, .node_type = 3u, .name = "Random" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .left_adapter_id = 1u, .right_id = 3u, .right_adapter_id = 2u },
            { .id = 5u, .node_type = 4u, .left_id = 4u, .right_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_count = 1u }
        };
        uint8_t map[] = { 0u, 1u, 255u, 0u };
        div_osiris_adapter_t adapters[] = {
            { .id = 1u, .o2i_len = 2u },
            { .id = 2u, .const_count = 1u, .o2i_offset = 2u, .o2i_len = 2u }
        };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1000000 } };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .adapters = adapters, .adapter_count = 2u, .adapter_o2i = map, .adapter_o2i_count = 4u,
            .adapter_consts = &constant, .adapter_const_count = 1u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg >= 0);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .node_arity = 1u, .arity_kind = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .arity_kind = 2u, .name = "DB_UnStrDup" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[2];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnStrDup", "Hero", 1));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnStrDup", "Hero", 2));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Hero", 0, acts, 2u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .node_arity = 3u, .arity_kind = 2u, .name = "TernaryEv" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 3u, .name = "DB_Ternary" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 3u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 3u };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_STR, .str_off = 0u },
            { .kind = DIV_OSI_VAL_INT, .i32 = 5 }, { .kind = DIV_OSI_VAL_INT, .i32 = 99 } };
        char strings[] = "Hero";
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = vals, .init_fact_val_count = 3u, .adapters = &adapter, .adapter_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "TernaryEv", "Hero", 5, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .node_arity = 3u, .arity_kind = 2u, .name = "TernaryEv" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Binary" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .left_adapter_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 2u };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_STR, .str_off = 0u },
            { .kind = DIV_OSI_VAL_INT, .i32 = 5 } };
        char strings[] = "Hero";
        uint8_t map[] = { 0u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 2u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .adapters = &adapter, .adapter_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 2u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "TernaryEv", "Hero", 5, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_NaNTime" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 3u, .name = "Time" },
            { .id = 5u, .node_type = 5u, .left_id = 3u, .right_id = 4u, .right_adapter_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Fire" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 2u };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_FLOAT, .f32 = NAN },
                                     { .kind = DIV_OSI_VAL_INT, .i32 = 99 } };
        uint8_t map[] = { 0u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 2u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .adapters = &adapter, .adapter_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 2u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, fixed_time_14_30_cb, NULL) == 1u);
        vals[1].i32 = 30;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, fixed_time_14_30_cb, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .arity_kind = 2u, .name = "DB_ParamTrig" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .left_adapter_id = 1u, .action_count = 1u }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 1u };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 2u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 1u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[4];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_ParamTrig", "First", 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].arg0, "First") == 0);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_ParamTrig", "Second", 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].arg0, "Second") == 0);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_ParamTrig", "First", 0, acts, 4u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .arity_kind = 0u, .name = "DB_LegacyEmpty" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .left_adapter_id = 1u, .action_count = 1u }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 1u };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 2u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 1u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[4];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacyEmpty", "", 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_STR && acts[0].args[0].str[0] == '\0');
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacyEmpty", NULL, 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_INT && acts[0].args[0].i32 == 0);
        CHECK(rt.fact_count == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacyEmpty", NULL, 0, acts, 4u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacyEmpty", "", 0, acts, 4u, NULL, NULL) == 0u);
        uint8_t buf[4096];
        size_t written = 0u;
        CHECK(div_osiris_rt_serialize(&rt, buf, sizeof(buf), &written) == DIV_OK);
        CHECK(div_osiris_rt_deserialize_v3(&rt, buf, written) == DIV_OK);
        CHECK(rt.fact_count == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);

        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacyEmpty", NULL, 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_INT && acts[0].args[0].i32 == 0);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacyEmpty", "", 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(acts[0].args[0].kind == DIV_OSI_VAL_STR && acts[0].args[0].str[0] == '\0');
        CHECK(rt.fact_count == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacyEmpty", NULL, 0, acts, 4u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacyEmpty", "", 0, acts, 4u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .arity_kind = 2u, .name = "DB_Self" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .arity_kind = 2u, .name = "DB_Self" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .left_adapter_id = 1u, .right_adapter_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        uint8_t map[] = { 0u, 1u };
        div_osiris_adapter_t adapters[] = { { .id = 1u, .o2i_len = 1u },
            { .id = 2u, .o2i_offset = 1u, .o2i_len = 1u } };
        char strings[] = "\0Pair";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 2u };
        div_osiris_rete_action_arg_t args[] = { { .is_var = 1u, .var_slot = 0u }, { .is_var = 1u, .var_slot = 1u } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = adapters, .adapter_count = 2u, .adapter_o2i = map, .adapter_o2i_count = 2u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = args,
            .rete_action_arg_count = 2u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[4];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_Self", "A", 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].arg0, "A") == 0 && strcmp(acts[0].arg1, "A") == 0);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_Self", "B", 0, acts, 4u, NULL, NULL) == 3u);
        bool ba = false, bb = false, ab = false;
        for (uint32_t i = 0u; i < 3u; ++i) {
            ba |= strcmp(acts[i].arg0, "B") == 0 && strcmp(acts[i].arg1, "A") == 0;
            bb |= strcmp(acts[i].arg0, "B") == 0 && strcmp(acts[i].arg1, "B") == 0;
            ab |= strcmp(acts[i].arg0, "A") == 0 && strcmp(acts[i].arg1, "B") == 0;
            CHECK(strcmp(acts[i].arg0, "A") != 0 || strcmp(acts[i].arg1, "A") != 0);
        }
        CHECK(ba && bb && ab);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .arity_kind = 0u, .name = "DB_LegacySelf" },
            { .id = 2u, .node_type = 1u, .node_arity = 1u, .arity_kind = 0u, .name = "DB_LegacySelf" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .left_adapter_id = 1u, .right_adapter_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        uint8_t map[] = { 0u, 1u };
        div_osiris_adapter_t adapters[] = { { .id = 1u, .o2i_len = 1u },
            { .id = 2u, .o2i_offset = 1u, .o2i_len = 1u } };
        char strings[] = "\0Pair";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 2u };
        div_osiris_rete_action_arg_t args[] = { { .is_var = 1u, .var_slot = 0u }, { .is_var = 1u, .var_slot = 1u } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = adapters, .adapter_count = 2u, .adapter_o2i = map, .adapter_o2i_count = 2u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = args,
            .rete_action_arg_count = 2u, .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[4];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacySelf", "", 0, acts, 4u, NULL, NULL) == 1u);
        uint32_t fired = div_osiris_rt_fire_event_q(&rt, &g, "DB_LegacySelf", NULL, 0, acts, 4u, NULL, NULL);
        CHECK(fired == 3u);
        CHECK(rt.fact_count == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);
        bool old_empty_delta_zero = false;
        for (uint32_t i = 0u; i < fired; ++i) {
            old_empty_delta_zero |= acts[i].args[0].kind == DIV_OSI_VAL_STR && acts[i].args[0].str[0] == '\0' &&
                acts[i].args[1].kind == DIV_OSI_VAL_INT && acts[i].args[1].i32 == 0;
        }
        CHECK(old_empty_delta_zero);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .arity_kind = 2u, .name = "DB_NegSelf" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Link" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .left_adapter_id = 1u, .right_adapter_id = 2u },
            { .id = 4u, .node_type = 5u, .left_id = 3u, .right_id = 1u, .right_adapter_id = 3u },
            { .id = 5u, .node_type = 7u, .left_id = 4u, .action_name = "Fire" }
        };
        uint8_t map[] = { 0u, 0u, 1u, 1u };
        div_osiris_adapter_t adapters[] = { { .id = 1u, .o2i_len = 1u },
            { .id = 2u, .o2i_offset = 1u, .o2i_len = 2u }, { .id = 3u, .o2i_offset = 3u, .o2i_len = 1u } };
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 2u };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_STR, .str_off = 0u }, { .kind = DIV_OSI_VAL_STR, .str_off = 2u } };
        char strings[] = "B\0A";
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 5u,
            .adapters = adapters, .adapter_count = 3u, .adapter_o2i = map, .adapter_o2i_count = 4u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[4];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_NegSelf", "A", 0));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_NegSelf", "B", 0, acts, 4u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .arity_kind = 1u, .name = "DB_Many" },
            { .id = 3u, .node_type = 5u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_init_db_t init = { .id = 1u, .fact_count = 260u };
        div_osiris_init_fact_t facts[260] = {0};
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = facts, .init_fact_count = 260u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 2u, .arity_kind = 2u, .name = "DB_BinNullEmpty" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .left_adapter_id = 1u, .action_name = "Action" }
        };
        uint8_t map[] = { 0u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 2u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 2u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 2u };
        div_osi_rt_action_t acts[4];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_BinNullEmpty", NULL, 5, acts, 4u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_BinNullEmpty", "", 5, acts, 4u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_BinNullEmpty", "", 6, acts, 4u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_BinNullEmpty", NULL, 6, acts, 4u, NULL, NULL) == 0u);
        n[0].node_arity = 1u; strcpy(n[0].name, "DB_UnDupTrigger");
        adapter.o2i_len = 1u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_UnDupTrigger", "Hero", 1, acts, 4u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_UnDupTrigger", "Hero", 2, acts, 4u, NULL, NULL) == 0u);
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_UnDupTrigger", NULL, 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_UnDupTrigger", "", 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(rt.fact_count == 1u && rt.facts[0].sarg0_off == UINT32_MAX - 1u);
        uint8_t buf[4096];
        size_t written = 0u;
        CHECK(div_osiris_rt_serialize(&rt, buf, sizeof(buf), &written) == DIV_OK);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_UnDupTrigger", NULL, 0, acts, 4u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_UnDupTrigger", "", 0, acts, 4u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[26] = {0};
        n[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u,
            .arity_kind = 1u, .name = "NewHour" };
        for (uint32_t id = 2u; id <= 25u; ++id)
            n[id - 1u] = (div_osiris_rete_node_t){ .id = id, .node_type = 4u,
                .left_id = id - 1u, .right_id = id - 1u, .has_relop = 0u };
        n[25] = (div_osiris_rete_node_t){ .id = 26u, .node_type = 7u,
            .left_id = 25u, .action_name = "Diamond" };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 26u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(strcmp(acts[0].action_name, "Diamond") == 0);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "Time" },
            { .id = 3u, .node_type = 6u, .left_id = 2u, .left_adapter_id = 1u,
              .has_relop = 1u, .relop_lcol = 1u, .relop_rcol = 255u,
              .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 0 }, .relop_op = 3u },
            { .id = 4u, .node_type = 5u, .left_id = 1u, .right_id = 3u },
            { .id = 5u, .node_type = 7u, .left_id = 4u, .action_name = "Fire" }
        };
        uint8_t map[] = { 0u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 2u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 5u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 2u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 5, acts, 1u, short_time_cb, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 12, acts, 1u, short_time_cb, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_InitDup" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 2u };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_STR, .str_off = 0u },
                                    { .kind = DIV_OSI_VAL_INT, .i32 = 5 } };
        char strings[] = "Hero";
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings), .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[4];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_InitDup", "Hero", 5, acts, 4u, NULL, NULL) == 0u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 4u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_InitDup", "Other", 6));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 4u, NULL, NULL) == 2u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 1u, .node_arity = 1u, .arity_kind = 2u, .name = "DB_DigRestore" },
            { .id = 2u, .node_type = 7u, .left_id = 1u, .left_adapter_id = 1u, .action_name = "Fire" }
        };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 2u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_DigRestore", "Secret", 0));
        rt.facts[0].sarg0_off = 0u;
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "DB_DigRestore", "Secret", 0, acts, 1u, NULL, NULL) == 0u);
        CHECK(strcmp(checked_fact_string(&rt, 0u), "Secret") == 0);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_NaNConst" },
            { .id = 3u, .node_type = 5u, .left_id = 1u, .right_id = 2u, .right_adapter_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Fire" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 2u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 2u };
        div_osiris_val_t vals[] = { { .kind = DIV_OSI_VAL_FLOAT, .f32 = NAN },
                                    { .kind = DIV_OSI_VAL_INT, .i32 = 8 } };
        div_osiris_adapter_const_t constant = { .col = 0u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 7 } };
        uint8_t map[] = { 0u, 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 2u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = vals, .init_fact_val_count = 2u, .adapters = &adapter, .adapter_count = 1u,
            .adapter_consts = &constant, .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 2u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        vals[1].i32 = 7;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 3u, .node_type = 6u, .left_id = 2u, .left_adapter_id = 1u,
              .has_relop = 1u, .relop_lcol = 1u, .relop_rcol = 255u,
              .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 5 }, .relop_op = 2u },
            { .id = 4u, .node_type = 4u, .left_id = 1u, .right_id = 3u },
            { .id = 5u, .node_type = 7u, .left_id = 4u, .action_count = 1u }
        };
        uint8_t map[] = { 0u, 255u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 3u };
        div_osiris_adapter_const_t constant = { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 5u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_consts = &constant,
            .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 10, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 11);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 2, acts, 1u, NULL, NULL) == 0u);
        n[3].node_type = 5u;
        n[4].action_count = 0u;
        strcpy(n[4].action_name, "Fire");
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 2, acts, 1u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 10, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 3u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_Target" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .left_adapter_id = 1u,
              .right_id = 3u, .right_adapter_id = 2u },
            { .id = 5u, .node_type = 4u, .left_id = 1u, .right_id = 4u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Hit" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 1u };
        div_osiris_val_t val = { .kind = DIV_OSI_VAL_INT, .i32 = 11 };
        uint8_t map[] = { 0u, 255u, 1u, 1u };
        div_osiris_adapter_t adapters[] = {
            { .id = 1u, .const_count = 1u, .o2i_len = 3u },
            { .id = 2u, .o2i_offset = 3u, .o2i_len = 1u }
        };
        div_osiris_adapter_const_t constant = { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = &val, .init_fact_val_count = 1u, .adapters = adapters, .adapter_count = 2u,
            .adapter_consts = &constant, .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 4u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 10, acts, 1u, NULL, NULL) == 1u);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 5, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 2u, .name = "DB_Outer" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 1u, .ref = 2u, .node_arity = 1u, .name = "DB_Left" },
            { .id = 5u, .node_type = 1u, .ref = 3u, .node_arity = 2u, .name = "DB_Right" },
            { .id = 6u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 7u, .node_type = 4u, .left_id = 5u, .right_id = 6u, .right_adapter_id = 1u },
            { .id = 8u, .node_type = 5u, .left_id = 4u, .right_id = 7u },
            { .id = 9u, .node_type = 4u, .left_id = 3u, .right_id = 8u },
            { .id = 10u, .node_type = 7u, .left_id = 9u, .action_name = "Bad" }
        };
        div_osiris_init_db_t init[] = {
            { .id = 1u, .arity = 2u, .fact_count = 1u },
            { .id = 2u, .arity = 1u, .fact_offset = 1u, .fact_count = 1u },
            { .id = 3u, .arity = 2u, .fact_offset = 2u, .fact_count = 1u }
        };
        div_osiris_init_fact_t facts[] = {
            { .col_count = 2u }, { .val_offset = 2u, .col_count = 1u },
            { .val_offset = 3u, .col_count = 2u }
        };
        div_osiris_val_t vals[] = {
            { .kind = DIV_OSI_VAL_INT, .i32 = 10 }, { .kind = DIV_OSI_VAL_INT, .i32 = 99 },
            { .kind = DIV_OSI_VAL_INT, .i32 = 10 }, { .kind = DIV_OSI_VAL_INT, .i32 = 10 },
            { .kind = DIV_OSI_VAL_INT, .i32 = 5 }
        };
        uint8_t map[] = { 0u, 255u, 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 3u };
        div_osiris_adapter_const_t constant = { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 0 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 10u,
            .init_dbs = init, .init_db_count = 3u, .init_facts = facts, .init_fact_count = 3u,
            .init_fact_vals = vals, .init_fact_val_count = 5u, .adapters = &adapter, .adapter_count = 1u,
            .adapter_consts = &constant, .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_FloatInt" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 5u, .node_type = 4u, .left_id = 3u, .right_id = 4u, .right_adapter_id = 1u },
            { .id = 6u, .node_type = 7u, .left_id = 5u, .action_name = "Action" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 1u };
        div_osiris_val_t val = { .kind = DIV_OSI_VAL_FLOAT, .f32 = 5.0f };
        uint8_t map[] = { 0u, 255u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 3u };
        div_osiris_adapter_const_t constant = { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 6u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = &val, .init_fact_val_count = 1u, .adapters = &adapter, .adapter_count = 1u,
            .adapter_consts = &constant, .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_FloatInt", NULL, 5));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .node_arity = 0u, .arity_kind = 0u, .name = "UnkArityEv" },
            { .id = 2u, .node_type = 1u, .node_arity = 0u, .arity_kind = 0u, .name = "DB_UnkArity" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Action" }
        };
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_assert_fact(&rt, "DB_UnkArity", "", 5));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "UnkArityEv", "", 5, acts, 1u, NULL, NULL) == 1u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_BigDisjoint" },
            { .id = 3u, .node_type = 5u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Fire" }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 256u };
        div_osiris_init_fact_t facts[256] = {0};
        div_osiris_val_t vals[256] = {0};
        for (uint32_t i = 0u; i < 256u; ++i) {
            facts[i].val_offset = i; facts[i].col_count = 1u;
            vals[i].kind = DIV_OSI_VAL_INT; vals[i].i32 = (int32_t)i;
        }
        div_osiris_adapter_t adapter = { .id = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = facts, .init_fact_count = 256u,
            .init_fact_vals = vals, .init_fact_val_count = 256u, .adapters = &adapter, .adapter_count = 1u };
        div_osi_rt_action_t acts[1];
        div_osiris_runtime_t *big_rt = calloc(1u, sizeof(*big_rt));
        CHECK(big_rt != NULL);
        for (uint32_t i = 0u; i < 1024u; ++i)
            CHECK(div_osiris_rt_assert_fact(big_rt, "DB_BigDisjoint", NULL, 1000 + (int32_t)i));
        CHECK(div_osiris_rt_fire_event_q(big_rt, &g, "NewHour", NULL, 9999, acts, 1u, NULL, NULL) == 1u);
        free(big_rt);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 3u, .node_type = 6u, .left_id = 2u, .left_adapter_id = 1u,
              .has_relop = 1u, .relop_lcol = 1u, .relop_rcol = 255u,
              .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 5 }, .relop_op = 2u },
            { .id = 4u, .node_type = 4u, .left_id = 3u, .right_id = 1u },
            { .id = 5u, .node_type = 7u, .left_id = 4u, .action_count = 1u }
        };
        uint8_t map[] = { 0u, 255u, 1u };
        div_osiris_adapter_t adapter = { .id = 1u, .const_count = 1u, .o2i_len = 3u };
        div_osiris_adapter_const_t constant = { .col = 1u, .val = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 5u,
            .adapters = &adapter, .adapter_count = 1u, .adapter_consts = &constant,
            .adapter_const_count = 1u, .adapter_o2i = map, .adapter_o2i_count = 3u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 10, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 11);
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 2, acts, 1u, NULL, NULL) == 0u);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_InitOnly" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        div_osiris_init_db_t init = { .id = 1u, .arity = 1u, .fact_count = 1u };
        div_osiris_init_fact_t fact = { .col_count = 1u };
        div_osiris_val_t val = { .kind = DIV_OSI_VAL_INT, .i32 = 42 };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 0u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u,
            .init_dbs = &init, .init_db_count = 1u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = &val, .init_fact_val_count = 1u, .adapters = NULL, .adapter_count = 0u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 1u, NULL, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 42);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 2u, .node_arity = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 3u, .name = "CharacterGetLevel" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u,
              .left_adapter_id = 0u, .right_adapter_id = 0u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_count = 1u }
        };
        char strings[] = "\0Action";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 1u };
        div_osiris_rete_action_arg_t arg = { .is_var = 1u, .var_slot = 1u };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 4u, .adapter_count = 0u,
            .rete_actions = &action, .rete_action_count = 1u, .rete_action_args = &arg,
            .rete_action_arg_count = 1u, .rete_action_strings = strings,
            .rete_action_strings_len = sizeof(strings) };
        div_osi_rt_action_t acts[1];
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Hero", 0, acts, 1u, hero_level_cb, NULL) == 1u);
        CHECK(acts[0].has_iarg && acts[0].iarg == 7);
    }
    {
        const int32_t x = 10, y = 20;
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_First" },
            { .id = 3u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .left_adapter_id = 1u },
            { .id = 5u, .node_type = 1u, .ref = 2u, .node_arity = 1u, .name = "DB_Second" },
            { .id = 6u, .node_type = 4u, .left_id = 5u, .right_id = 4u, .left_adapter_id = 2u },
            { .id = 7u, .node_type = 4u, .left_id = 1u, .right_id = 6u },
            { .id = 8u, .node_type = 7u, .left_id = 7u, .action_count = 1u }
        };
        char strings[] = "\0Action\0tag\0other";
        div_osiris_init_db_t init[] = {
            { .id = 1u, .arity = 1u, .fact_count = 1u },
            { .id = 2u, .arity = 1u, .fact_offset = 1u, .fact_count = 1u },
            { .id = 3u, .arity = 2u, .fact_offset = 2u, .fact_count = 1u },
            { .id = 4u, .arity = 2u, .fact_offset = 3u, .fact_count = 2u }
        };
        div_osiris_init_fact_t facts[] = {
            { .col_count = 1u }, { .val_offset = 1u, .col_count = 1u },
            { .val_offset = 2u, .col_count = 2u },
            { .val_offset = 4u, .col_count = 2u }, { .val_offset = 6u, .col_count = 2u }
        };
        div_osiris_val_t vals[] = {
            { .kind = DIV_OSI_VAL_INT, .i32 = x }, { .kind = DIV_OSI_VAL_INT, .i32 = y },
            { .kind = DIV_OSI_VAL_INT, .i32 = x }, { .kind = DIV_OSI_VAL_STR, .str_off = 8u },
            { .kind = DIV_OSI_VAL_INT, .i32 = y }, { .kind = DIV_OSI_VAL_STR, .str_off = 12u },
            { .kind = DIV_OSI_VAL_INT, .i32 = y }, { .kind = DIV_OSI_VAL_STR, .str_off = 8u }
        };
        uint8_t map[] = { 0u, 4u, 1u, 3u };
        div_osiris_adapter_t a[] = {
            { .id = 1u, .o2i_len = 1u },
            { .id = 2u, .o2i_offset = 2u, .o2i_len = 1u }
        };
        div_osiris_rete_action_t act = { .name_off = 1u, .arg_count = 3u };
        div_osiris_rete_action_arg_t args[] = {
            { .is_var = 1u, .var_slot = 0u }, { .is_var = 1u, .var_slot = 1u },
            { .is_var = 1u, .var_slot = 2u }, { .is_var = 1u, .var_slot = 3u }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u,
            .init_dbs = init, .init_db_count = 4u, .init_facts = facts, .init_fact_count = 5u,
            .init_fact_vals = vals, .init_fact_val_count = 8u,
            .adapters = a, .adapter_count = 2u, .adapter_o2i = map, .adapter_o2i_count = 4u,
            .rete_actions = &act, .rete_action_count = 1u, .rete_action_args = args, .rete_action_arg_count = 4u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };

        /* DB_Second supplies the missing operand on either side of the nested join. */
        for (uint32_t order = 0u; order < 2u; ++order) {
            n[5].left_id = order == 0u ? 5u : 4u;
            n[5].right_id = order == 0u ? 4u : 5u;
            n[5].left_adapter_id = order == 0u ? 2u : 0u;
            n[5].right_adapter_id = order == 0u ? 0u : 2u;
            memset(&rt, 0, sizeof(rt));
            CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, out, 1u, NULL, NULL) == 1u);
            CHECK(out[0].arg_count == 3u);
            CHECK(out[0].args[0].kind == DIV_OSI_VAL_INT && out[0].args[0].i32 == x);
            CHECK(out[0].args[1].kind == DIV_OSI_VAL_INT && out[0].args[1].i32 == y);
            CHECK(out[0].args[2].kind == DIV_OSI_VAL_INT && out[0].args[2].i32 == x + y);
        }

        /* The enclosing join matches the tag at compacted slot 3 against sparse slot 4. */
        n[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 1u, .ref = 3u,
                                        .node_arity = 2u, .name = "DB_Sparse" };
        n[4].ref = 4u;
        n[4].node_arity = 2u;
        n[5] = (div_osiris_rete_node_t){ .id = 6u, .node_type = 4u, .left_id = 5u,
                                        .right_id = 4u, .left_adapter_id = 2u };
        a[0].o2i_len = 2u;
        a[1].o2i_len = 2u;
        act.arg_count = 4u;
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, out, 1u, NULL, NULL) == 1u);
        CHECK(out[0].arg_count == 4u);
        CHECK(out[0].args[0].kind == DIV_OSI_VAL_INT && out[0].args[0].i32 == x);
        CHECK(out[0].args[1].kind == DIV_OSI_VAL_INT && out[0].args[1].i32 == y);
        CHECK(out[0].args[2].kind == DIV_OSI_VAL_INT && out[0].args[2].i32 == x + y);
        CHECK(out[0].args[3].kind == DIV_OSI_VAL_STR && strcmp(out[0].args[3].str, "tag") == 0);
    }
    {
        div_osiris_rete_node_t n[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NewHour" },
            { .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 3u, .name = "DB_DynMath" },
            { .id = 3u, .node_type = 3u, .name = "IntegerSum" },
            { .id = 4u, .node_type = 4u, .left_id = 2u, .left_adapter_id = 1u, .right_id = 3u },
            { .id = 5u, .node_type = 1u, .ref = 2u, .node_arity = 3u, .name = "DB_OuterMath" },
            { .id = 6u, .node_type = 4u, .left_id = 5u, .left_adapter_id = 2u, .right_id = 4u },
            { .id = 7u, .node_type = 4u, .left_id = 1u, .right_id = 6u },
            { .id = 8u, .node_type = 7u, .left_id = 7u, .action_count = 1u }
        };
        char strings[] = "\0Action\0FUNCTION_Math\0Tag";
        div_osiris_init_db_t init[] = {
            { .id = 1u, .arity = 3u, .fact_count = 1u },
            { .id = 2u, .arity = 3u, .fact_offset = 1u, .fact_count = 1u }
        };
        div_osiris_init_fact_t facts[] = {
            { .col_count = 3u }, { .val_offset = 3u, .col_count = 3u }
        };
        div_osiris_val_t vals[] = {
            { .kind = DIV_OSI_VAL_STR, .str_off = 8u },
            { .kind = DIV_OSI_VAL_INT, .i32 = 2 },
            { .kind = DIV_OSI_VAL_STR, .str_off = 22u },
            { .kind = DIV_OSI_VAL_INT, .i32 = 3 },
            { .kind = DIV_OSI_VAL_INT, .i32 = 5 },
            { .kind = DIV_OSI_VAL_STR, .str_off = 22u }
        };
        uint8_t map[] = { 0u, 1u, 4u, 2u, 3u, 4u };
        div_osiris_adapter_t adapters[] = {
            { .id = 1u, .o2i_len = 3u }, { .id = 2u, .o2i_offset = 3u, .o2i_len = 3u }
        };
        div_osiris_rete_action_t action = { .name_off = 1u, .arg_count = 2u };
        div_osiris_rete_action_arg_t args[] = {
            { .is_var = 1u, .var_slot = 3u }, { .is_var = 1u, .var_slot = 4u }
        };
        div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 8u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = facts, .init_fact_count = 2u,
            .init_fact_vals = vals, .init_fact_val_count = 6u, .adapters = adapters, .adapter_count = 2u,
            .adapter_o2i = map, .adapter_o2i_count = 6u, .rete_actions = &action, .rete_action_count = 1u,
            .rete_action_args = args, .rete_action_arg_count = 2u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, out, 1u, NULL, NULL) == 1u);
        CHECK(out[0].arg_count == 2u);
        CHECK(out[0].args[0].kind == DIV_OSI_VAL_INT && out[0].args[0].i32 == 5);
        CHECK(out[0].args[1].kind == DIV_OSI_VAL_STR && strcmp(out[0].args[1].str, "Tag") == 0);
    }
    {
        div_osiris_rete_node_t n[35] = {0};
        n[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .node_arity = 1u, .name = "NewHour" };
        n[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 1u, .ref = 1u, .node_arity = 1u, .name = "DB_Empty" };
        for (uint32_t i = 2u; i < 32u; ++i)
            n[i] = (div_osiris_rete_node_t){ .id = i + 1u, .node_type = 4u, .left_id = i, .right_id = i };
        n[32] = (div_osiris_rete_node_t){ .id = 33u, .node_type = 1u, .ref = 2u, .node_arity = 1u, .name = "DB_Hint" };
        n[33] = (div_osiris_rete_node_t){ .id = 34u, .node_type = 4u, .left_id = 33u, .left_adapter_id = 1u, .right_id = 32u };
        n[34] = (div_osiris_rete_node_t){ .id = 35u, .node_type = 4u, .left_id = 1u, .right_id = 34u };
        div_osiris_rete_node_t graph[36];
        memcpy(graph, n, sizeof(n));
        graph[35] = (div_osiris_rete_node_t){ .id = 36u, .node_type = 7u, .left_id = 35u, .action_count = 1u };
        char strings[] = "\0Action\0Hero";
        div_osiris_init_db_t init[] = { { .id = 1u, .arity = 1u },
                                       { .id = 2u, .arity = 1u, .fact_count = 1u } };
        div_osiris_init_fact_t fact = { .col_count = 1u };
        div_osiris_val_t val = { .kind = DIV_OSI_VAL_STR, .str_off = 8u };
        uint8_t map[] = { 0u };
        div_osiris_adapter_t adapter = { .id = 1u, .o2i_len = 1u };
        div_osiris_rete_action_t act = { .name_off = 1u };
        div_osiris_story_db_t g = { .rete_graph = graph, .parsed_rete_count = 36u,
            .init_dbs = init, .init_db_count = 2u, .init_facts = &fact, .init_fact_count = 1u,
            .init_fact_vals = &val, .init_fact_val_count = 1u, .adapters = &adapter, .adapter_count = 1u,
            .adapter_o2i = map, .adapter_o2i_count = 1u, .rete_actions = &act, .rete_action_count = 1u,
            .rete_action_strings = strings, .rete_action_strings_len = sizeof(strings) };
        memset(&rt, 0, sizeof(rt));
        CHECK(div_osiris_rt_fire_event_q(&rt, &g, "NewHour", "Hero", 0, out, 1u, NULL, NULL) == 0u);
    }
{
    div_osiris_rete_node_t n[] = {
        { .id = 1u, .node_type = 2u, .name = "NewHour" },
        { .id = 2u, .node_type = 7u, .left_id = 3u, .action_name = "Downstream" },
        { .id = 3u, .node_type = 6u, .left_id = 1u, .has_relop = 1u,
          .relop_lcol = 255u, .relop_rcol = 255u, .relop_op = 4u,
          .relop_lval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 },
          .relop_rval = { .kind = DIV_OSI_VAL_INT, .i32 = 1 } },
        { .id = 4u, .node_type = 1u, .name = "Unused" },
        { .id = 5u, .node_type = 7u, .left_id = 1u, .target_id = 3u, .action_name = "Upstream" }
    };
    div_osiris_adapter_t adapter = { .id = 1u };
    div_osiris_story_db_t g = { .rete_graph = n, .parsed_rete_count = 5u,
                                .adapters = &adapter, .adapter_count = 1u };
    div_osi_rt_action_t acts[2];
    memset(&rt, 0, sizeof(rt));
    uint32_t fired = div_osiris_rt_fire_event_q(&rt, &g, "NewHour", NULL, 0, acts, 2u, NULL, NULL);
    CHECK(fired == 2u);
    CHECK(strcmp(acts[0].action_name, "Upstream") == 0);
    CHECK(strcmp(acts[1].action_name, "Downstream") == 0);
}
    div_story000_db_free(&parsed); free(story.data);
}

int main(void)
{
    test_relational_queries();
    test_relational_hash_join();
    {
        div_story_runtime_t rt = {0};
        CHECK(div_story_runtime_push_pending_effect(&rt, 0u, DIV_STORY_EFFECT_SET_HP, 1u, 50));
        CHECK(div_story_runtime_push_pending_effect(&rt, 0u, DIV_STORY_EFFECT_RESURRECT, 1u, 0));
        CHECK(div_story_runtime_push_pending_effect(&rt, 0u, DIV_STORY_EFFECT_SET_HP, 1u, 10));
        CHECK(rt.pending_effect_count == 2u && rt.pending_effects[0].kind == DIV_STORY_EFFECT_RESURRECT &&
              rt.pending_effects[1].kind == DIV_STORY_EFFECT_SET_HP && rt.pending_effects[1].value == 10);
        div_story_runtime_remove_pending_effect(&rt, 0u, DIV_STORY_EFFECT_RESURRECT, 1u);
        CHECK(rt.pending_effect_count == 1u && rt.pending_effects[0].value == 10);
        CHECK(div_story_runtime_push_pending_effect(&rt, 1u, DIV_STORY_EFFECT_SET_HP, 1u, 20));
        CHECK(rt.pending_effect_count == 2u && rt.pending_effects[0].map_id == 0u &&
              rt.pending_effects[1].map_id == 1u && rt.pending_effects[1].value == 20);
        div_story_runtime_remove_pending_effect(&rt, 0u, DIV_STORY_EFFECT_SET_HP, 1u);
        CHECK(rt.pending_effect_count == 1u && rt.pending_effects[0].map_id == 1u &&
              rt.pending_effects[0].value == 20);
        CHECK(div_story_runtime_push_pending_effect(&rt, DIV_STORY_EFFECT_ANY_MAP, DIV_STORY_EFFECT_OPEN_DOOR, 1u, 0));
        CHECK(rt.pending_effect_count == 2u && rt.pending_effects[1].map_id == DIV_STORY_EFFECT_ANY_MAP);
        div_story_runtime_remove_pending_effect(&rt, DIV_STORY_EFFECT_ANY_MAP, DIV_STORY_EFFECT_OPEN_DOOR, 1u);
        CHECK(rt.pending_effect_count == 1u && rt.pending_effects[0].map_id == 1u);
        CHECK(div_story_runtime_push_pending_effect(&rt, DIV_STORY_EFFECT_ANY_MAP, DIV_STORY_EFFECT_SET_HP, 1u, 1));
        CHECK(rt.pending_effect_count == 2u && rt.pending_effects[1].map_id == DIV_STORY_EFFECT_ANY_MAP);
        div_story_runtime_remove_pending_effect(&rt, DIV_STORY_EFFECT_ANY_MAP, DIV_STORY_EFFECT_SET_HP, 1u);
        rt.is_bd = true;
        CHECK(!div_story_runtime_push_pending_effect(&rt, DIV_STORY_EFFECT_ANY_MAP, DIV_STORY_EFFECT_OPEN_DOOR, 1u, 0));
        CHECK(!div_story_runtime_push_pending_effect(&rt, DIV_STORY_EFFECT_ANY_MAP, DIV_STORY_EFFECT_SET_HP, 1u, 1));
        rt.is_bd = false;
        CHECK(!div_story_runtime_push_pending_effect(&rt, DIV_STORY_EFFECT_ANY_MAP + 1u, DIV_STORY_EFFECT_OPEN_DOOR, 1u, 0));
        CHECK(!div_story_runtime_push_pending_effect(&rt, DIV_STORY_EFFECT_ANY_MAP + 1u, DIV_STORY_EFFECT_SET_HP, 1u, 1));
        CHECK(!div_story_runtime_push_pending_effect(&rt, 0u, DIV_STORY_EFFECT_SET_HP, 1u, 0));
        CHECK(!div_story_runtime_push_pending_effect(&rt, 0u, DIV_STORY_EFFECT_SET_HP, 1u, -1));
        CHECK(!div_story_runtime_push_pending_effect(&rt, 0u, DIV_STORY_EFFECT_SET_HP, 0u, 1));
        CHECK(!div_story_runtime_push_pending_effect(&rt, 0u, 0u, 1u, 1));
        CHECK(!div_story_runtime_push_pending_effect(&rt, 0u, 6u, 1u, 1));
        div_story_runtime_clear_pending_effects(&rt);
        for (uint32_t i = 0u; i < DIV_STORY_MAX_PENDING_EFFECTS; ++i) {
            CHECK(div_story_runtime_push_pending_effect(&rt, 0u, DIV_STORY_EFFECT_SET_HP, (uint64_t)i + 1u, 1));
        }
        div_story_pending_effect_t first = rt.pending_effects[0];
        CHECK(!div_story_runtime_push_pending_effect(&rt, 0u, DIV_STORY_EFFECT_SET_HP, DIV_STORY_MAX_PENDING_EFFECTS + 1u, 1));
        CHECK(rt.pending_effect_count == DIV_STORY_MAX_PENDING_EFFECTS &&
              memcmp(&rt.pending_effects[0], &first, sizeof first) == 0);
        CHECK(!div_story_runtime_reserve_pending_effects(&rt, 1u));
        CHECK(div_story_runtime_push_pending_effect(&rt, 0u, DIV_STORY_EFFECT_SET_HP, 1u, 2));
        CHECK(rt.pending_effect_count == DIV_STORY_MAX_PENDING_EFFECTS &&
              rt.pending_effects[rt.pending_effect_count - 1u].value == 2);
        div_story_runtime_free(&rt);
    }

    divinity_init();
    CHECK(div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_CLASSIC, 1u) == DIV_OK);
    test_rete_utf8_arguments();
    div_ada_osiris_reset();

    buf_t b;
    build_synthetic_story(&b);

    div_osiris_story_db_t db = {0};
    CHECK(div_story000_parse_full(b.data, b.len, &db) == DIV_OK);
    CHECK(db.goal_count == 2u);
    CHECK(db.call_count == 8u);
    CHECK(db.goals[0].subgoal_count == 1u && db.goals[0].subgoal_ids[0] == 2u);
    CHECK(db.goals[1].parent_count == 1u && db.goals[1].parent_ids[0] == 1u);
    CHECK(db.npc_dialog_count == 1u);
    CHECK(strcmp(db.npc_dialogs[0].dialog_name, "DLG_Syn_Guide") == 0);
    CHECK(db.trader_count == 1u && db.traders[0].gold == 750 &&
          db.traders[0].buy_pct == 115 && db.traders[0].sell_pct == 55);
    CHECK(db.quest_event_count == 1u && db.quest_events[0].status == 2);
    CHECK(db.xp_table[2] == 500u);

    /* Reject truncated buffer cleanly */
    div_osiris_story_db_t bad = {0};
    CHECK(div_story000_parse_full(b.data, b.len - 20u, &bad) != DIV_OK);
    CHECK(bad.goals == NULL && bad.calls == NULL);

    /* Exercise div_story_runtime callback bridge */
    static div_story_runtime_t rt; memset(&rt, 0, sizeof(rt));
    rt.story_db = db;
    rt.has_story_db = true;
    cb_log_t log = {0};
    div_story_callbacks_t cbs = {
        .on_set_hp = cb_hp, .on_start_dialog = cb_dlg, .on_set_default_dialog = cb_dlg,
        .on_set_trader = cb_tr, .on_quest_update = cb_q, .on_set_flag = cb_flag,
        .on_set_enemy = cb_enemy, .on_rete_action = cb_rete
    };
    uint32_t disp = div_story_runtime_execute_init_goals(&rt, &cbs, &log);
    CHECK(disp >= 4u);
    CHECK(log.hp_calls == 1 && log.last_hp == 120);
    CHECK(log.dlg_calls == 1);
    CHECK(log.tr_calls == 1 && log.last_gold == 750);
    CHECK(log.quest_calls == 1 && log.last_qstat == 1);
    CHECK(div_story_runtime_find_npc_dialog(&rt, "npc_syn_guide") != NULL);
    CHECK(div_story_runtime_find_trader(&rt, "NPC_SYN_GUIDE") != NULL);
    /* Verify Aleroth alias fallback cleanly matches retail npc_name substrings */
    {
        div_osiris_npc_dialog_bind_t alias_bind = {.npc_name = "ALE_Mardaneus_01", .dialog_name = "DLG_Mard"};
        static div_story_runtime_t art; memset(&art, 0, sizeof(art));
        art.has_story_db = true;
        art.story_db.npc_dialog_count = 1;
        art.story_db.npc_dialogs = &alias_bind;
        const div_osiris_npc_dialog_bind_t *hit = div_story_runtime_find_npc_dialog(&art, "Elder Healer");
        CHECK(hit != NULL && strcmp(hit->dialog_name, "DLG_Mard") == 0);
    }

    /* Fire dialog event -> quest update callback */
    uint32_t evf = div_story_runtime_fire_event(&rt, DIV_OSI_EV_DIALOG_ENDED, "DLG_Syn_Guide", 0, 0, &cbs, &log);
    CHECK(evf == 1u && log.quest_calls == 2 && log.last_qstat == 2);
    CHECK(div_story_runtime_fire_event(&rt, DIV_OSI_EV_GLOBAL_FLAG_SET, "FL_Syn", 1, 0, &cbs, &log) == 1u);
    CHECK(log.flag_calls == 1);

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 3u }
        };
        static char strings[] = "\0GlobalFlagSet\0FLAG_FIRST\0Open\0DoorTarget\0SetQuestStatus\0Q_AFTER";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("GlobalFlagSet"), .has_iarg = 1u, .iarg = 1 },
            { .name_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_FIRST"),
              .arg0_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_FIRST") + sizeof("Open") },
            { .name_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_FIRST") + sizeof("Open") + sizeof("DoorTarget"),
              .arg0_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_FIRST") + sizeof("Open") + sizeof("DoorTarget") + sizeof("SetQuestStatus"),
              .has_iarg = 1u, .iarg = 1 }
        };
        static div_story_runtime_t order_rt;
        order_rt.has_story_db = true;
        order_rt.story_db.rete_graph = nodes; order_rt.story_db.parsed_rete_count = 2u;
        order_rt.story_db.rete_actions = actions; order_rt.story_db.rete_action_count = 3u;
        order_rt.story_db.rete_action_strings = strings; order_rt.story_db.rete_action_strings_len = sizeof(strings);
        effect_order_ctx_t ctx = { .rt = &order_rt };
        const div_story_callbacks_t callbacks = { .on_set_flag = order_flag, .on_quest_update = order_quest,
            .on_collect_effect_targets = order_collect, .on_apply_loaded_effect = order_apply };
        CHECK(div_story_runtime_fire_event(&order_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &callbacks, &ctx) != DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.flag_calls == 1 && ctx.open_calls == 1 && ctx.quest_calls == 1);
        order_rt.has_story_db = false;
        div_story_runtime_free(&order_rt);
        order_rt.has_story_db = true;
        order_rt.story_db.rete_graph = nodes; order_rt.story_db.parsed_rete_count = 2u;
        order_rt.story_db.rete_actions = actions; order_rt.story_db.rete_action_count = 3u;
        order_rt.story_db.rete_action_strings = strings; order_rt.story_db.rete_action_strings_len = sizeof(strings);
        ctx = (effect_order_ctx_t){ .rt = &order_rt };
        const div_story_callbacks_t fill_callbacks = { .on_set_flag = fill_reserved_flag,
            .on_collect_effect_targets = order_collect, .on_apply_loaded_effect = fill_reserved_apply };
        CHECK(div_story_runtime_fire_event(&order_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &fill_callbacks, &ctx) != DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.flag_calls == 1 && order_rt.active_effect_plans == NULL);
        bool found = false;
        for (uint32_t i = 0u; i < order_rt.pending_effect_count; ++i)
            if (order_rt.pending_effects[i].map_id == 0u && order_rt.pending_effects[i].world_instance_id == 555u &&
                order_rt.pending_effects[i].kind == DIV_STORY_EFFECT_OPEN_DOOR) found = true;
        CHECK(found);
        order_rt.has_story_db = false;
        div_story_runtime_free(&order_rt);
        order_rt.has_story_db = true;
        order_rt.story_db.rete_graph = nodes; order_rt.story_db.parsed_rete_count = 2u;
        order_rt.story_db.rete_actions = actions; order_rt.story_db.rete_action_count = 3u;
        order_rt.story_db.rete_action_strings = strings; order_rt.story_db.rete_action_strings_len = sizeof(strings);
        CHECK(div_story_runtime_reserve_pending_effects(&order_rt, DIV_STORY_MAX_PENDING_EFFECTS));
        order_rt.pending_effects[0] = (div_story_pending_effect_t){DIV_STORY_EFFECT_OPEN_DOOR, 0u, 555u, 0};
        for (uint32_t i = 1u; i < DIV_STORY_MAX_PENDING_EFFECTS; ++i)
            order_rt.pending_effects[i] = (div_story_pending_effect_t){DIV_STORY_EFFECT_OPEN_DOOR, 0u, (uint64_t)i + 1000u, 0};
        order_rt.pending_effect_count = DIV_STORY_MAX_PENDING_EFFECTS;
        ctx = (effect_order_ctx_t){ .rt = &order_rt };
        const div_story_callbacks_t remove_callbacks = { .on_set_flag = remove_planned_flag,
            .on_collect_effect_targets = order_collect, .on_apply_loaded_effect = fill_reserved_apply };
        CHECK(div_story_runtime_fire_event(&order_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &remove_callbacks, &ctx) != DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.flag_calls == 1 && order_rt.pending_effect_count == DIV_STORY_MAX_PENDING_EFFECTS &&
              order_rt.active_effect_plans == NULL);
        found = false;
        for (uint32_t i = 0u; i < order_rt.pending_effect_count; ++i)
            if (order_rt.pending_effects[i].map_id == 0u && order_rt.pending_effects[i].world_instance_id == 555u &&
                order_rt.pending_effects[i].kind == DIV_STORY_EFFECT_OPEN_DOOR) found = true;
        CHECK(found);
        order_rt.has_story_db = false;
        div_story_runtime_free(&order_rt);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 1u }
        };
        static char strings[] = "\0Open\0DoorTarget";
        div_osiris_rete_action_t action = { .name_off = 1u, .arg0_off = 1u + sizeof("Open") };
        div_osiris_call_t call = { .name = "SetHitpoints", .argc = 2u };
        strcpy(call.args[0].str_val, "NpcTarget");
        call.args[1].int_val = 100;
        static div_story_runtime_t effect_rt;
        effect_rt.has_story_db = true;
        effect_rt.story_db.rete_graph = nodes; effect_rt.story_db.parsed_rete_count = 2u;
        effect_rt.story_db.rete_actions = &action; effect_rt.story_db.rete_action_count = 1u;
        effect_rt.story_db.rete_action_strings = strings; effect_rt.story_db.rete_action_strings_len = sizeof(strings);
        effect_rt.story_db.calls = &call; effect_rt.story_db.call_count = 1u;
        effect_rt.pending_effects = calloc(DIV_STORY_MAX_PENDING_EFFECTS, sizeof(*effect_rt.pending_effects));
        CHECK(effect_rt.pending_effects != NULL);
        effect_rt.pending_effect_count = effect_rt.pending_effect_cap = DIV_STORY_MAX_PENDING_EFFECTS;
        effect_capacity_ctx_t ctx = { .loaded = true };
        const div_story_callbacks_t effect_cbs = { .on_collect_effect_targets = capacity_collect_targets,
                                                   .on_apply_loaded_effect = capacity_apply_loaded,
                                                   .on_open_door = capacity_open, .on_set_hp = capacity_hp };
        CHECK(div_story_runtime_fire_event(&effect_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &effect_cbs, &ctx) != DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.open_calls == 1);
        CHECK(div_story_runtime_execute_init_goals(&effect_rt, &effect_cbs, &ctx) == 1u && ctx.hp_calls == 1);
        ctx.loaded = false;
        div_story_callbacks_t loaded_cbs = effect_cbs;
        loaded_cbs.on_open_loaded_door = capacity_open_loaded;
        CHECK(div_story_runtime_fire_event(&effect_rt, DIV_OSI_EV_OBJECT_USED, "door", 0, 0, &loaded_cbs, &ctx) != DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.loaded_open_calls == 1 && ctx.open_calls == 1);
        CHECK(div_story_runtime_fire_event(&effect_rt, DIV_OSI_EV_OBJECT_USED, "door", 0, 0, &effect_cbs, &ctx) == DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.open_calls == 1);
        --effect_rt.pending_effect_count;
        CHECK(div_story_runtime_fire_event(&effect_rt, DIV_OSI_EV_OBJECT_USED, "door", 0, 0, &effect_cbs, &ctx) != DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.open_calls == 1);
        CHECK(effect_rt.pending_effect_count == DIV_STORY_MAX_PENDING_EFFECTS);
        CHECK(effect_rt.pending_effects[effect_rt.pending_effect_count - 1u].kind == DIV_STORY_EFFECT_OPEN_DOOR &&
              effect_rt.pending_effects[effect_rt.pending_effect_count - 1u].map_id == 0u &&
              effect_rt.pending_effects[effect_rt.pending_effect_count - 1u].world_instance_id == 123u);
        effect_rt.pending_effects[effect_rt.pending_effect_count - 1u].world_instance_id = 124u;
        CHECK(div_story_runtime_fire_event(&effect_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &effect_cbs, &ctx) == DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.open_calls == 1);
        CHECK(div_story_runtime_execute_init_goals(&effect_rt, &effect_cbs, &ctx) == 0u && ctx.hp_calls == 1);
        div_story_callbacks_t standalone_cbs = effect_cbs;
        standalone_cbs.on_rete_action = capacity_rete;
        div_osi_rt_action_t standalone = { .action_name = "Open", .arg0 = "DoorTarget" };
        div_story_runtime_dispatch_rete_action(&effect_rt, &standalone, &standalone_cbs, &ctx);
        CHECK(ctx.rete_calls == 0);
        strcpy(standalone.action_name, "Resurrect");
        div_story_runtime_dispatch_rete_action(&effect_rt, &standalone, &standalone_cbs, &ctx);
        CHECK(ctx.rete_calls == 0);
        effect_rt.pending_effects[0].kind = DIV_STORY_EFFECT_OPEN_DOOR;
        effect_rt.pending_effects[0].map_id = 0u;
        effect_rt.pending_effects[0].world_instance_id = 123u;
        CHECK(div_story_runtime_fire_event(&effect_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &effect_cbs, &ctx) != DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.open_calls == 1);
        effect_rt.has_story_db = false;
        div_story_runtime_free(&effect_rt);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_name = "SetHitpoints" }
        };
        static div_story_runtime_t bridge; memset(&bridge, 0, sizeof(bridge));
        bridge.has_story_db = true;
        bridge.story_db.rete_graph = nodes;
        bridge.story_db.parsed_rete_count = 2u;
        CHECK(div_story_runtime_fire_event(&bridge, DIV_OSI_EV_NEW_HOUR, "Hero", 42, 0, &cbs, &log) == 1u);
        CHECK(log.rete_calls == 1 && strcmp(log.last_action, "SetHitpoints") == 0);
        CHECK(log.hp_calls == 1 && log.last_hp == 120 && log.enemy_calls == 0 && log.flag_calls == 1);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "GlobalFlagSet" },
            { .id = 2u, .node_type = 7u, .action_name = "GlobalClearFlag" }
        };
        static div_story_runtime_t bridge; memset(&bridge, 0, sizeof(bridge));
        int32_t value = -1;
        bridge.has_story_db = true;
        bridge.story_db.rete_graph = nodes;
        bridge.story_db.parsed_rete_count = 2u;
        CHECK(div_story_runtime_fire_event(&bridge, DIV_OSI_EV_GLOBAL_FLAG_SET, "GlobalClearFlag", 42, 0, NULL, NULL) == 2u);
        CHECK(div_osiris_rt_get_flag(&bridge.osiris_rt, "GlobalClearFlag", &value) && value == 42);
        cb_log_t flag_log = {0};
        CHECK(div_story_runtime_fire_event(&bridge, DIV_OSI_EV_NEW_HOUR, "Hero", 42, 0, &cbs, &flag_log) == 0u);
        (void)snprintf(nodes[0].name, sizeof(nodes[0].name), "%s", "NewHour");
        CHECK(div_story_runtime_fire_event(&bridge, DIV_OSI_EV_NEW_HOUR, "Hero", 42, 0, &cbs, &flag_log) == 1u);
        CHECK(flag_log.rete_calls == 1 && strcmp(flag_log.last_action, "GlobalClearFlag") == 0);
        CHECK(flag_log.flag_calls == 0 && flag_log.hp_calls == 0 && flag_log.enemy_calls == 0);
        CHECK(div_osiris_rt_get_flag(&bridge.osiris_rt, "GlobalClearFlag", &value) && value == 42);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 3u, .name = "First" },
            { .id = 2u, .node_type = 1u, .target_id = 3u, .name = "Fact" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .target_id = 4u },
            { .id = 4u, .node_type = 7u, .action_name = "And" },
            { .id = 5u, .node_type = 2u, .target_id = 6u, .name = "Check" },
            { .id = 6u, .node_type = 5u, .left_id = 5u, .right_id = 2u, .target_id = 7u },
            { .id = 7u, .node_type = 7u, .action_name = "NotAnd" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 7u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[4];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", "Alice", 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fact", "Alice", 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", "Bob", 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Check", "Bob", 0, acts, 4) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fact", "\x80", 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", "\x81", 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", " ", 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", "\x80", 0, acts, 4) == 1u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fact", "\x01", 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", "\x01", 0, acts, 4) == 1u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Check", "alice", 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", "alice", 0, acts, 4) == 1u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", NULL, 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fact", NULL, 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", "", 0, acts, 4) == 1u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", "Bob", 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", "Alice", 1, acts, 4) == 0u);
        const char *long_subject = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-long-subject-A";
        const char *other_subject = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-long-subject-B";
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fact", long_subject, 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", long_subject, 0, acts, 4) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Check", long_subject, 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "First", other_subject, 0, acts, 4) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Check", other_subject, 0, acts, 4) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 1u, .target_id = 4u, .name = "DB1" },
            { .id = 2u, .node_type = 1u, .target_id = 4u, .name = "DB2" },
            { .id = 3u, .node_type = 1u, .target_id = 5u, .name = "DB3" },
            { .id = 4u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 5u, .node_type = 4u, .left_id = 4u, .right_id = 3u, .target_id = 6u },
            { .id = 6u, .node_type = 7u, .action_name = "Joined" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 6u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "DB1", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "DB2", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "DB3", NULL, 0, NULL, 0) == 1u);
        div_osiris_rt_init(&ort);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "DB3", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "DB1", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "DB2", NULL, 0, NULL, 0) == 1u);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 1u, .name = "Fact" },
            { .id = 2u, .node_type = 2u, .target_id = 3u, .name = "Check" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .target_id = 4u },
            { .id = 4u, .node_type = 7u, .action_name = "Joined" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 4u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        for (int32_t i = 0; i < 45; ++i)
            (void)div_osiris_rt_fire_event(&ort, &graph, "Fact", NULL, i, NULL, 0);
        CHECK(ort.fact_count == 45u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Check", NULL, 44, acts, 1) == 1u);
        CHECK(strcmp(acts[0].action_name, "Joined") == 0);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 1u, .target_id = 3u, .name = "Left" },
            { .id = 2u, .node_type = 1u, .name = "Right" },
            { .id = 3u, .node_type = 5u, .left_id = 1u, .right_id = 2u, .target_id = 4u },
            { .id = 4u, .node_type = 4u, .left_id = 3u, .right_id = 5u, .target_id = 6u },
            { .id = 5u, .node_type = 1u, .target_id = 4u, .name = "Trigger" },
            { .id = 6u, .node_type = 7u, .action_name = "Rule" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 6u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Left", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Trigger", NULL, 0, NULL, 0) == 1u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Right", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Trigger", NULL, 0, NULL, 0) == 0u);
    }

    /* Exercise compiled RETE graph runtime: Event -> AND join -> Rule action + NOT-AND + flag/defdlg */
    {
        div_osiris_rete_node_t syn_nodes[5];
        memset(syn_nodes, 0, sizeof(syn_nodes));
        syn_nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .target_id = 3u, .name = "NewHour" };
        syn_nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 1u, .target_id = 3u, .name = "Time" };
        syn_nodes[2] = (div_osiris_rete_node_t){ .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .target_id = 4u };
        syn_nodes[3] = (div_osiris_rete_node_t){ .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "UpdateTime" };
        syn_nodes[4] = (div_osiris_rete_node_t){ .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 2u, .target_id = 4u };
        div_osiris_story_db_t rdb = { .parsed_rete_count = 5u, .rete_graph = syn_nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osiris_rt_init(&ort);
        div_osi_rt_action_t acts[8];
        /* Only Time active -> AND does not fire */
        CHECK(div_osiris_rt_fire_event(&ort, &rdb, "Time", NULL, 12, acts, 8) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &rdb, "NewHour", NULL, 13, acts, 8) == 0u);
        /* Matching arguments activate the AND join. */
        uint32_t nf = div_osiris_rt_fire_event(&ort, &rdb, "NewHour", NULL, 12, acts, 8);
        CHECK(nf == 1u && strcmp(acts[0].action_name, "UpdateTime") == 0);
        CHECK(ort.total_rules_fired == 1u && ort.total_steps > 0u && ort.total_steps <= DIV_OSI_RT_MAX_STEPS);
        int32_t fval = 0;
        CHECK(div_osiris_rt_set_flag(&ort, "QUEST_FLAG_SYN", 7));
        CHECK(div_osiris_rt_get_flag(&ort, "quest_flag_syn", &fval) && fval == 7);
        CHECK(div_osiris_rt_set_default_dialog(&ort, "NPC_Hero", "DLG_Updated"));
        const char *dd = div_osiris_rt_get_default_dialog(&ort, "npc_hero");
        CHECK(dd != NULL && strcmp(dd, "DLG_Updated") == 0);
        CHECK(div_osiris_rt_has_fact(&ort, "Time"));
        CHECK(!div_osiris_rt_has_fact(&ort, "NewHour"));
    }

    /* A left-less NOT-AND can be an explicit rule parent. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 1u, .name = "Fact" },
            { .id = 2u, .node_type = 2u, .target_id = 4u, .name = "Event" },
            { .id = 3u, .node_type = 5u, .right_id = 1u },
            { .id = 4u, .node_type = 7u, .left_id = 3u, .action_name = "Allowed" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 4u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 1u);
        (void)div_osiris_rt_assert_fact(&ort, "Fact", NULL, 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 0u);
    }

    /* Positive pass-through activation precedes negation. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "Go" },
            { .id = 2u, .node_type = 2u, .is_proc = 1u, .target_id = 3u, .name = "Other" },
            { .id = 3u, .node_type = 3u },
            { .id = 4u, .node_type = 5u, .left_id = 1u, .right_id = 3u, .target_id = 5u },
            { .id = 5u, .node_type = 7u, .action_name = "Blocked" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 5u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Go", NULL, 0, NULL, 0) == 0u);
    }

    /* Missing left input must exclude the negated incoming DB edge. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 3u, .name = "Event" },
            { .id = 2u, .node_type = 1u, .target_id = 3u, .name = "Fact" },
            { .id = 3u, .node_type = 5u, .right_id = 2u, .target_id = 4u },
            { .id = 4u, .node_type = 7u, .action_name = "Action" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 4u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 1u);
        (void)div_osiris_rt_fire_event(&ort, &graph, "Fact", NULL, 0, NULL, 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 0u);
    }

    /* A direct event can trigger a rule whose explicit DB parent is stored. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 1u, .name = "Fact" },
            { .id = 2u, .node_type = 2u, .target_id = 3u, .name = "Event" },
            { .id = 3u, .node_type = 7u, .left_id = 1u, .action_name = "Action" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 3u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 0u);
        (void)div_osiris_rt_fire_event(&ort, &graph, "Fact", NULL, 0, NULL, 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 1u);
    }

    /* Rule targets chain within the same event. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "Event" },
            { .id = 2u, .node_type = 7u, .target_id = 3u, .action_name = "First" },
            { .id = 3u, .node_type = 7u, .action_name = "Second" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 3u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 2u);
    }

    /* An event entering either traversal order resolves an incoming-edge cycle. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 3u, .target_id = 2u },
            { .id = 2u, .node_type = 3u, .target_id = 1u },
            { .id = 3u, .node_type = 2u, .target_id = 2u, .name = "Event" },
            { .id = 4u, .node_type = 7u, .left_id = 1u, .action_name = "Action" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 4u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 1u);
        div_osiris_rete_node_t swap = nodes[0]; nodes[0] = nodes[1]; nodes[1] = swap;
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 1u);
    }

    /* A 64-node pass-through cycle uses a bounded worklist. */
    {
        const uint32_t size = 64u;
        div_osiris_rete_node_t *nodes = calloc((size_t)size + 2u, sizeof(*nodes));
        CHECK(nodes != NULL);
        for (uint32_t i = 0u; i < size; ++i)
            nodes[i] = (div_osiris_rete_node_t){ .id = i + 1u, .node_type = 3u, .target_id = (i + 1u) % size + 1u };
        nodes[size] = (div_osiris_rete_node_t){ .id = size + 1u, .node_type = 2u, .target_id = 1u, .name = "Event" };
        nodes[size + 1u] = (div_osiris_rete_node_t){ .id = size + 2u, .node_type = 7u, .left_id = size, .action_name = "Rule" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = size + 2u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        uint32_t fired = div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0);
        CHECK(fired == 1u && ort.total_steps < 512u);
        free(nodes);
    }

    /* A filter preserves BFS action order even with reversed rule storage. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 4u, .node_type = 7u, .action_name = "Second" },
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "Event" },
            { .id = 3u, .node_type = 3u, .target_id = 4u },
            { .id = 2u, .node_type = 7u, .target_id = 3u, .action_name = "First" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 4u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t actions[2];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, actions, 2u) == 2u &&
              actions[0].rule_node_id == 2u && actions[1].rule_node_id == 4u);
    }

    {
        div_osiris_rete_node_t nodes[142] = {0};
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .target_id = 2u, .name = "Chain140" };
        for (uint32_t i = 1u; i <= 140u; ++i)
            nodes[i] = (div_osiris_rete_node_t){ .id = i + 1u, .node_type = 3u, .left_id = i, .target_id = i + 2u };
        nodes[141] = (div_osiris_rete_node_t){ .id = 142u, .node_type = 7u, .left_id = 141u, .action_name = "End140" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 142u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Chain140", NULL, 0, acts, 1u) == 1u);
        CHECK(strcmp(acts[0].action_name, "End140") == 0);
    }
    {
        div_osiris_rete_node_t *nodes = calloc(16385u, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .target_id = 2u, .name = "HighIdx" };
        nodes[16384] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 7u, .action_name = "HighRule" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 16385u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "HighIdx", NULL, 0, acts, 1u) == 1u);
        CHECK(strcmp(acts[0].action_name, "HighRule") == 0);
        free(nodes);
    }

    /* A stored fact satisfies a cycle before a new event enters it. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 3u, .target_id = 2u },
            { .id = 2u, .node_type = 3u, .target_id = 1u },
            { .id = 3u, .node_type = 1u, .target_id = 1u, .name = "Fact" },
            { .id = 4u, .node_type = 2u, .target_id = 2u, .name = "Event" },
            { .id = 5u, .node_type = 7u, .left_id = 1u, .action_name = "Action" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 5u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        (void)div_osiris_rt_fire_event(&ort, &graph, "Fact", NULL, 0, NULL, 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 1u);
    }

    /* Nested events cannot change the outer event's already evaluated rules. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 3u, .name = "Event" },
            { .id = 2u, .node_type = 1u, .name = "Fact" },
            { .id = 3u, .node_type = 7u, .action_name = "First" },
            { .id = 4u, .node_type = 7u, .left_id = 2u, .right_id = 1u, .action_name = "Second" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 4u, .rete_graph = nodes };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        reentrant_ctx_t ctx = { .rt = &ort, .db = &graph };
        CHECK(div_osiris_rt_fire_event_cb(&ort, &graph, "Event", NULL, 0, reentrant_action, &ctx) == 1u && ctx.calls == 1u);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 16u, .node_type = 5u, .left_id = 1u, .right_id = 15u },
            { .id = 15u, .node_type = 5u, .left_id = 1u, .right_id = 14u },
            { .id = 14u, .node_type = 5u, .left_id = 1u, .right_id = 13u },
            { .id = 13u, .node_type = 5u, .left_id = 1u, .right_id = 12u },
            { .id = 12u, .node_type = 5u, .left_id = 1u, .right_id = 11u },
            { .id = 11u, .node_type = 5u, .left_id = 1u, .right_id = 2u },
            { .id = 1u, .node_type = 2u, .target_id = 20u, .name = "Chain" },
            { .id = 2u, .node_type = 1u, .name = "Seed" },
            { .id = 20u, .node_type = 7u, .left_id = 16u, .action_name = "ChainAction" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 9u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Seed", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Chain", NULL, 0, NULL, 0) == 1u);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "False" },
            { .id = 2u, .node_type = 2u, .target_id = 3u, .name = "Trigger" },
            { .id = 3u, .node_type = 3u, .left_id = 1u, .right_id = 2u, .target_id = 4u },
            { .id = 4u, .node_type = 7u, .action_name = "Unexpected" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 4u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Trigger", NULL, 0, NULL, 0) == 0u);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Known" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 1u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Known", NULL, 0, NULL, 0) == 0u);
        uint64_t steps_before = ort.total_steps;
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Unknown", NULL, 0, NULL, 0) == 0u);
        CHECK(steps_before == ort.total_steps);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Event" },
            { .id = 2u, .node_type = 3u, .right_id = 1u },
            { .id = 3u, .node_type = 7u, .left_id = 2u, .action_name = "Rule" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 3u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 1u);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Event" },
            { .id = 2u, .node_type = 2u, .name = "Event" },
            { .id = 3u, .node_type = 5u, .left_id = 1u, .right_id = 4u },
            { .id = 4u, .node_type = 5u, .left_id = 2u, .right_id = 3u },
            { .id = 5u, .node_type = 7u, .left_id = 3u, .action_name = "Rule" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 5u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 0u);
        div_osiris_rete_node_t swap = nodes[2]; nodes[2] = nodes[3]; nodes[3] = swap;
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 0u);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 3u, .target_id = 2u },
            { .id = 2u, .node_type = 3u, .target_id = 1u },
            { .id = 3u, .node_type = 5u, .left_id = 4u, .right_id = 1u, .target_id = 5u },
            { .id = 4u, .node_type = 2u, .target_id = 3u, .name = "Check" },
            { .id = 5u, .node_type = 7u, .action_name = "Allowed" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 5u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t action = {0};
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Check", NULL, 0, &action, 1u) == 1u);
        CHECK(strcmp(action.action_name, "Allowed") == 0);
    }
    {
        const uint32_t rules = DIV_OSI_RT_MAX_STEPS + 16u;
        div_osiris_rete_node_t *nodes = calloc((size_t)rules + 1u, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "Fanout" };
        for (uint32_t i = 0u; i < rules; ++i)
            nodes[i + 1u] = (div_osiris_rete_node_t){ .id = i + 2u, .node_type = 7u, .left_id = 1u, .action_name = "Rule" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = rules + 1u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fanout", NULL, 0, NULL, 0) == DIV_OSI_RT_FIRE_OOM);
        CHECK(ort.total_steps == 0u && ort.total_rules_fired == 0u);
        free(nodes);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Start", .target_id = 2u },
            { .id = 2u, .node_type = 2u, .name = "Other", .target_id = 3u },
            { .id = 3u, .node_type = 7u, .action_name = "Routed" },
            { .id = 4u, .node_type = 7u, .left_id = 2u, .action_name = "FalseBinding" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 4u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Start", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Other", NULL, 0, NULL, 0) == 2u);
        CHECK(div_osiris_rt_set_flag(&ort, "Flag", 1));
        CHECK(div_osiris_rt_assert_fact(&ort, "Fact", NULL, 0));
        div_osiris_rt_init(&ort);
        CHECK(ort.fact_count == 0u && ort.flag_count == 0u && ort.total_steps == 0u);
        CHECK(!div_osiris_rt_has_fact(&ort, "Fact"));
    }

    {
        const char *long_pred_a = "123456789012345678901234567890123456789012345678abcdefghijkl";
        const char *long_pred_b = "123456789012345678901234567890123456789012345678abcdefghijkm";
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_assert_fact(&ort, long_pred_a, NULL, 0));
        CHECK(div_osiris_rt_assert_fact(&ort, long_pred_b, NULL, 0));
        CHECK(ort.fact_count == 2u);
        CHECK(!div_osiris_rt_assert_fact(&ort, long_pred_a, NULL, 0));
        CHECK(!div_osiris_rt_assert_fact(&ort, long_pred_b, NULL, 0));
        CHECK(ort.fact_count == 2u);
        CHECK(div_osiris_rt_has_fact(&ort, long_pred_a));
        CHECK(div_osiris_rt_has_fact(&ort, long_pred_b));
    }

    /* A failed join is retried after its second input activates. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "Go" },
            { .id = 2u, .node_type = 4u, .left_id = 1u, .right_id = 4u, .target_id = 5u },
            { .id = 3u, .node_type = 3u, .target_id = 4u },
            { .id = 4u, .node_type = 3u, .target_id = 2u },
            { .id = 5u, .node_type = 7u, .action_name = "Joined" },
            { .id = 6u, .node_type = 2u, .target_id = 3u, .name = "Go" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 6u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Go", NULL, 0, NULL, 0) == 1u);
    }
    /* The negated entry edge is outside the positive cycle. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 3u, .left_id = 2u },
            { .id = 2u, .node_type = 3u, .left_id = 1u },
            { .id = 3u, .node_type = 2u, .target_id = 4u, .name = "Check" },
            { .id = 4u, .node_type = 5u, .left_id = 3u, .right_id = 1u, .target_id = 5u },
            { .id = 5u, .node_type = 7u, .action_name = "Allowed" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 5u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t action = {0};
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Check", NULL, 0, &action, 1u) == 1u);
        CHECK(strcmp(action.action_name, "Allowed") == 0);
    }
    /* Shared subgraphs must be evaluated once per traversal. */
    {
        div_osiris_rete_node_t nodes[66] = {0};
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "Dia" };
        for (uint32_t level = 0u; level < 32u; ++level) {
            uint32_t left = level ? 2u * level : 1u;
            uint32_t right = level ? left + 1u : 1u;
            for (uint32_t branch = 0u; branch < 2u; ++branch) {
                uint32_t i = 1u + 2u * level + branch;
                nodes[i] = (div_osiris_rete_node_t){ .id = i + 1u, .node_type = 4u,
                                                    .left_id = left, .right_id = right };
            }
        }
        nodes[65] = (div_osiris_rete_node_t){ .id = 66u, .node_type = 7u,
                                               .left_id = 64u, .right_id = 65u, .action_name = "Diamond" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 66u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Dia", NULL, 0, NULL, 0) == 1u);
        CHECK(ort.total_steps < 256u);
    }

    {
        div_osiris_rete_node_t nodes[604] = {0};
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "Fan" };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 1u, .name = "UnboundFact" };
        for (uint32_t i = 0u; i < 600u; ++i)
            nodes[i + 2u] = (div_osiris_rete_node_t){ .id = i + 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u };
        nodes[602] = (div_osiris_rete_node_t){ .id = 603u, .node_type = 2u, .target_id = 604u, .name = "Fan" };
        nodes[603] = (div_osiris_rete_node_t){ .id = 604u, .node_type = 7u, .left_id = 603u, .action_name = "Direct" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 604u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort)); div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fan", NULL, 0, acts, 1u) == 1u);
        CHECK(strcmp(acts[0].action_name, "Direct") == 0);
    }
    {
        div_osiris_rete_node_t *nodes = calloc(17500u, sizeof(*nodes)); CHECK(nodes != NULL);
        for (uint32_t i = 16384u; i < 17434u; ++i)
            nodes[i] = (div_osiris_rete_node_t){ .id = i + 1u, .node_type = 2u, .name = "Many" };
        nodes[17433].target_id = 17435u;
        nodes[17434] = (div_osiris_rete_node_t){ .id = 17435u, .node_type = 7u, .left_id = 17434u, .action_name = "LastMany" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 17500u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort)); div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Many", NULL, 0, acts, 1u) == 1u);
        CHECK(strcmp(acts[0].action_name, "LastMany") == 0);
        free(nodes);
    }
    {
        div_osiris_rete_node_t nodes[203] = {0};
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 1u, .name = "Seed200" };
        for (uint32_t i = 1u; i <= 200u; ++i)
            nodes[i] = (div_osiris_rete_node_t){ .id = i + 1u, .node_type = 3u, .left_id = i };
        nodes[201] = (div_osiris_rete_node_t){ .id = 202u, .node_type = 7u, .left_id = 201u, .action_name = "Deep200" };
        nodes[202] = (div_osiris_rete_node_t){ .id = 203u, .node_type = 2u, .target_id = 202u, .name = "Check200" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 203u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort)); div_osi_rt_action_t acts[1];
        (void)div_osiris_rt_fire_event(&ort, &graph, "Seed200", NULL, 0, NULL, 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Check200", NULL, 0, acts, 1u) == 1u);
        CHECK(strcmp(acts[0].action_name, "Deep200") == 0);
    }

    {
        div_osiris_rete_node_t *nodes = calloc(3u, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .target_id = 2u, .name = "FreeEv" };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 7u, .target_id = 3u, .action_name = "First" };
        nodes[2] = (div_osiris_rete_node_t){ .id = 3u, .node_type = 7u, .action_name = "Second" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 3u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        free_graph_ctx_t ctx = { .db = &graph };
        uint32_t fired = div_osiris_rt_fire_event_cb(&ort, &graph, "FreeEv", NULL, 0, free_graph_action, &ctx);
        CHECK(fired == 2u && ctx.calls == 2u);
        CHECK(strcmp(ctx.first, "First") == 0 && strcmp(ctx.second, "Second") == 0);
    }
    {
        div_osiris_rete_node_t nodes[53] = {0};
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 1u, .target_id = 2u, .name = "CycSeed" };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 3u, .target_id = 3u };
        nodes[2] = (div_osiris_rete_node_t){ .id = 3u, .node_type = 3u, .target_id = 2u };
        nodes[3] = (div_osiris_rete_node_t){ .id = 4u, .node_type = 2u, .target_id = 53u, .name = "CycGo" };
        uint32_t a = 2u, b = 2u;
        for (uint32_t k = 0u; k < 24u; ++k) {
            uint32_t index = 4u + 2u * k;
            nodes[index] = (div_osiris_rete_node_t){ .id = index + 1u, .node_type = 4u, .left_id = a, .right_id = b };
            nodes[index + 1u] = (div_osiris_rete_node_t){ .id = index + 2u, .node_type = 4u, .left_id = a, .right_id = b };
            a = index + 1u; b = index + 2u;
        }
        nodes[52] = (div_osiris_rete_node_t){ .id = 53u, .node_type = 7u, .left_id = a, .action_name = "CycEnd" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 53u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort)); div_osi_rt_action_t acts[1];
        (void)div_osiris_rt_fire_event(&ort, &graph, "CycSeed", NULL, 0, NULL, 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "CycGo", NULL, 0, acts, 1u) == 1u);
        CHECK(strcmp(acts[0].action_name, "CycEnd") == 0);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 4u, .name = "Order" },
            { .id = 2u, .node_type = 2u, .target_id = 3u, .name = "Order" },
            { .id = 3u, .node_type = 7u, .target_id = 5u, .action_name = "First" },
            { .id = 4u, .node_type = 7u, .left_id = 5u, .action_name = "Second" },
            { .id = 5u, .node_type = 3u }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 5u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t actions[2];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Order", NULL, 0, actions, 2u) == 2u);
        CHECK(actions[0].rule_node_id == 3u && actions[1].rule_node_id == 4u);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 4u, .name = "Order2" },
            { .id = 2u, .node_type = 2u, .target_id = 6u, .name = "Order2" },
            { .id = 6u, .node_type = 3u, .target_id = 3u },
            { .id = 3u, .node_type = 7u, .target_id = 5u, .action_name = "First" },
            { .id = 4u, .node_type = 7u, .left_id = 5u, .action_name = "Second" },
            { .id = 5u, .node_type = 3u }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 6u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t actions[2];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Order2", NULL, 0, actions, 2u) == 2u &&
              actions[0].rule_node_id == 3u && actions[1].rule_node_id == 4u);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 6u, .name = "CycOrd" },
            { .id = 2u, .node_type = 2u, .target_id = 3u, .name = "CycOrd" },
            { .id = 3u, .node_type = 3u, .target_id = 4u },
            { .id = 4u, .node_type = 3u, .target_id = 3u },
            { .id = 5u, .node_type = 7u, .left_id = 4u, .target_id = 7u, .action_name = "Up" },
            { .id = 6u, .node_type = 7u, .left_id = 7u, .action_name = "Down" },
            { .id = 7u, .node_type = 3u }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 7u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t actions[2];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "CycOrd", NULL, 0, actions, 2u) == 2u &&
              actions[0].rule_node_id == 5u && actions[1].rule_node_id == 6u);
    }

    {
        enum { COUNT = 80, NODE_COUNT = 2 + COUNT * 2 + 1 };
        div_osiris_rete_node_t *nodes = calloc(NODE_COUNT, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "Ev" };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 2u, .name = "Never" };
        for (uint32_t i = 0u; i < COUNT; ++i) {
            nodes[2u + i] = (div_osiris_rete_node_t){ .id = 3u + i, .node_type = 4u,
                                                      .left_id = 1u, .right_id = 2u };
            nodes[2u + COUNT + i] = (div_osiris_rete_node_t){ .id = 3u + COUNT + i,
                .node_type = 3u, .left_id = i ? 2u + COUNT + i : 1u };
        }
        nodes[NODE_COUNT - 1] = (div_osiris_rete_node_t){ .id = 3u + COUNT * 2u,
            .node_type = 7u, .left_id = 2u + COUNT * 2u, .action_name = "Reached" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = NODE_COUNT };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Ev", NULL, 0, acts, 1u) == 1u &&
              strcmp(acts[0].action_name, "Reached") == 0 && ort.total_steps < 500u);
        free(nodes);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Ev", .target_id = 2u },
            { .id = 2u, .node_type = 2u, .name = "OtherEv" },
            { .id = 3u, .node_type = 5u, .right_id = 2u, .target_id = 4u },
            { .id = 4u, .node_type = 7u, .action_name = "BadRule" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 4u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Ev", NULL, 0, acts, 1u) == 0u);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Tie", .target_id = 2u },
            { .id = 2u, .node_type = 3u },
            { .id = 3u, .node_type = 7u, .left_id = 2u, .action_name = "First" },
            { .id = 4u, .node_type = 7u, .left_id = 2u, .action_name = "Second" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 4u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Tie", NULL, 0, acts, 1u) == 2u &&
              acts[0].rule_node_id == 3u && strcmp(acts[0].action_name, "First") == 0);
    }
    {
        enum { COUNT = 400, NODE_COUNT = 2 + COUNT * 2 };
        div_osiris_rete_node_t *nodes = calloc(NODE_COUNT, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 1u, .name = "Never", .target_id = 3u };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 2u, .name = "Fan" };
        for (uint32_t i = 0u; i < COUNT; ++i) {
            nodes[2u + i] = (div_osiris_rete_node_t){ .id = 3u + i, .node_type = 3u,
                .target_id = i + 1u < COUNT ? 4u + i : 0u };
            nodes[2u + COUNT + i] = (div_osiris_rete_node_t){ .id = 3u + COUNT + i,
                .node_type = 7u, .left_id = 2u, .right_id = 2u + COUNT, .action_name = "Leaf" };
        }
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = NODE_COUNT };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fan", NULL, 0, acts, 1u) == 0u);
        free(nodes);
    }

    {
        enum { NODE_COUNT = 4u + 4094u };
        div_osiris_rete_node_t *nodes = calloc(NODE_COUNT, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "Ev", .target_id = 2u };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 3u, .target_id = 3u };
        nodes[2] = (div_osiris_rete_node_t){ .id = 3u, .node_type = 7u, .action_name = "TargetWon" };
        nodes[3] = (div_osiris_rete_node_t){ .id = 4u, .node_type = 1u, .name = "Never" };
        for (uint32_t i = 0u; i < 4094u; ++i) {
            nodes[4u + i] = (div_osiris_rete_node_t){ .id = 5u + i, .node_type = 4u,
                .left_id = 1u, .right_id = 4u };
        }
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = NODE_COUNT };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Ev", NULL, 0, acts, 1u) == 1u &&
              strcmp(acts[0].action_name, "TargetWon") == 0 && ort.total_steps <= DIV_OSI_RT_MAX_STEPS);
        free(nodes);
    }
    {
        enum { NODE_COUNT = 1002u };
        div_osiris_rete_node_t *nodes = calloc(NODE_COUNT, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "PChain" };
        for (uint32_t i = 0u; i < 1000u; ++i) {
            nodes[1u + i] = (div_osiris_rete_node_t){ .id = 2u + i, .node_type = 3u,
                .left_id = 1u + i };
        }
        nodes[1001] = (div_osiris_rete_node_t){ .id = 1002u, .node_type = 7u,
            .left_id = 1001u, .action_name = "PChainEnd" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = NODE_COUNT };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        uint32_t fired = div_osiris_rt_fire_event(&ort, &graph, "PChain", NULL, 0, acts, 1u);
        CHECK(fired == 1u && strcmp(acts[0].action_name, "PChainEnd") == 0 && ort.total_steps <= 1002u);
        free(nodes);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "RMark", .target_id = 2u },
            { .id = 2u, .node_type = 2u, .is_proc = 1u, .name = "MidProc", .target_id = 3u },
            { .id = 3u, .node_type = 7u, .action_name = "RMarkDone" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 3u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        uint32_t fired = div_osiris_rt_fire_event(&ort, &graph, "RMark", NULL, 0, acts, 1u);
        CHECK(fired == 1u && (ort.active_node_marks[2u >> 5] & (UINT32_C(1) << (2u & 31u))) != 0u);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Ev", .target_id = 4u },
            { .id = 2u, .node_type = 1u, .name = "Never" },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 3u, .target_id = 3u }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 4u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Ev", NULL, 0, NULL, 0) == 0u && ort.total_steps == 2u);
    }

    {
        enum { NODE_COUNT = 5u + 4094u };
        div_osiris_rete_node_t *nodes = calloc(NODE_COUNT, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "Burst", .target_id = 3u };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 2u, .name = "Burst", .target_id = 6u };
        nodes[2] = (div_osiris_rete_node_t){ .id = 3u, .node_type = 5u, .right_id = 5u, .target_id = 4u };
        nodes[3] = (div_osiris_rete_node_t){ .id = 4u, .node_type = 7u, .action_name = "EarlyNotAnd" };
        nodes[4] = (div_osiris_rete_node_t){ .id = 5u, .node_type = 1u, .name = "Never" };
        for (uint32_t i = 0u; i < 4094u; ++i)
            nodes[5u + i] = (div_osiris_rete_node_t){ .id = 6u + i, .node_type = 3u,
                .target_id = i + 1u < 4094u ? 7u + i : 0u };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = NODE_COUNT };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Burst", NULL, 0, acts, 1u) == 1u &&
              strcmp(acts[0].action_name, "EarlyNotAnd") == 0 && ort.total_steps <= DIV_OSI_RT_MAX_STEPS);
        free(nodes);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "CycFirst", .target_id = 3u },
            { .id = 2u, .node_type = 2u, .name = "CycFirst", .target_id = 5u },
            { .id = 3u, .node_type = 7u, .target_id = 4u, .action_name = "CycleRule" },
            { .id = 4u, .node_type = 3u, .target_id = 3u },
            { .id = 5u, .node_type = 7u, .action_name = "LaterRule" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 5u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[2];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "CycFirst", NULL, 0, acts, 2u) == 2u &&
              acts[0].rule_node_id == 3u && acts[1].rule_node_id == 5u);
    }
    {
        div_osiris_rete_node_t *nodes = calloc(42u, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 5u, .right_id = 2u, .target_id = 42u };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 4u, .left_id = 3u, .right_id = 4u };
        for (uint32_t k = 0u; k < 18u; ++k) {
            uint32_t left = k < 17u ? 2u * (k + 1u) + 3u : 1u;
            uint32_t right = k < 17u ? 2u * (k + 1u) + 4u : 1u;
            nodes[2u + 2u * k] = (div_osiris_rete_node_t){ .id = 3u + 2u * k, .node_type = 4u, .left_id = left, .right_id = right };
            nodes[3u + 2u * k] = (div_osiris_rete_node_t){ .id = 4u + 2u * k, .node_type = 4u, .left_id = left, .right_id = right };
        }
        nodes[38] = (div_osiris_rete_node_t){ .id = 39u, .node_type = 2u, .name = "NegDia" };
        nodes[39] = (div_osiris_rete_node_t){ .id = 40u, .node_type = 1u, .name = "SavedFact", .target_id = 42u };
        nodes[40] = (div_osiris_rete_node_t){ .id = 41u, .node_type = 7u, .action_name = "SavedRule", .left_id = 39u, .right_id = 42u };
        nodes[41] = (div_osiris_rete_node_t){ .id = 42u, .node_type = 3u };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 42u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        (void)div_osiris_rt_fire_event(&ort, &graph, "SavedFact", NULL, 0, NULL, 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "NegDia", NULL, 0, acts, 1u) == 1u &&
              strcmp(acts[0].action_name, "SavedRule") == 0);
        free(nodes);
    }

    {
        for (uint32_t trunc = 0u; trunc < 3u; ++trunc) {
            buf_t story; build_v41_story(&story, trunc);
            div_osiris_story_db_t graph = {0};
            div_status_t st = div_story000_parse_full(story.data, story.len, &graph);
            CHECK(st == (trunc ? DIV_ERR_INVALID : DIV_OK));
            if (!trunc) {
                CHECK(graph.parsed_rete_count == 6u);
                CHECK(graph.rete_graph[0].node_arity == 1u && graph.rete_graph[1].node_arity == 2u && graph.rete_graph[2].node_arity == 3u);
                CHECK(graph.rete_graph[3].right_id == 2u && graph.rete_graph[3].left_adapter_id == 1u && graph.rete_graph[3].right_adapter_id == 2u);
                CHECK(graph.rete_graph[4].has_relop && graph.rete_graph[4].relop_op == 4u && graph.rete_graph[4].relop_lcol == 2u && graph.rete_graph[4].relop_rcol == 3u);
                CHECK(graph.rete_graph[4].relop_lval.i32 == 42 && graph.rete_graph[4].relop_rval.f32 == 1.5f);
                CHECK(graph.rete_graph[5].left_adapter_id == 1u && graph.rete_actions[0].arg_count == 1u);
                CHECK(graph.rete_action_args[0].is_var == 1u && graph.rete_action_args[0].var_slot == 9u);
                CHECK(graph.adapter_count == 2u && graph.adapters[0].o2i_len == 12u && graph.adapter_o2i[11] == 11u && graph.adapter_i2o_count == 4u);
                CHECK(graph.adapter_consts[0].col == 2u && graph.adapter_consts[0].val.i32 == 99);
                CHECK(graph.init_db_count == 1u && graph.init_fact_count == 1u && graph.init_fact_val_count == 3u);
                CHECK(graph.init_fact_vals[0].i32 == 17 && graph.init_fact_vals[1].f32 == 2.5f);
                CHECK(strcmp(graph.rete_action_strings + graph.init_fact_vals[2].str_off, "hello") == 0);
            }
            div_story000_db_free(&graph); free(story.data);
        }
    }

    {
        buf_t story;
        build_proc_story(&story);
        div_osiris_story_db_t graph = {0};
        CHECK(div_story000_parse_full(story.data, story.len, &graph) == DIV_OK);
        free(story.data);
        CHECK(graph.parsed_rete_count == 3u);
        CHECK(strcmp(graph.rete_graph[0].name, "EvStart") == 0 && graph.rete_graph[0].is_proc == 0u);
        CHECK(strcmp(graph.rete_graph[1].name, "SubProc") == 0 && graph.rete_graph[1].is_proc == 1u);
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t action;
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "SubProc", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "EvStart", NULL, 0, &action, 1u) == 1u);
        CHECK(strcmp(action.action_name, "ProcAction") == 0);
        div_story000_db_free(&graph);
    }

    {
        buf_t story;
        build_action_arg_story(&story, false);
        div_osiris_story_db_t graph = {0};
        CHECK(div_story000_parse_full(story.data, story.len, &graph) == DIV_OK);
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        CHECK(ort != NULL);
        div_osi_rt_action_t act;
        uint32_t fired = div_osiris_rt_fire_event(ort, &graph, "OpenEv", NULL, 0, &act, 1u);
        CHECK(fired == 1u);
        CHECK(strcmp(act.action_name, "Open") == 0);
        CHECK(strcmp(act.arg0, "OBJECT_Test_Door") == 0);
        free(ort);
        div_story000_db_free(&graph);
        free(story.data);
    }

    {
        buf_t story;
        build_action_arg_story(&story, true);
        div_osiris_story_db_t graph = {0};
        div_status_t st = div_story000_parse_full(story.data, story.len, &graph);
        CHECK(st == DIV_OK && graph.parsed_rete_count == 2u);
        div_story000_db_free(&graph);
        free(story.data);
    }

    {
        buf_t story;
        for (uint32_t mode = 0u; mode < 3u; ++mode) {
            build_partial_action_arg_story(&story, mode);
            div_osiris_story_db_t graph = {0};
            if (mode == 1u) {
                CHECK(div_story000_parse_full(story.data, story.len, &graph) == DIV_ERR_INVALID);
                div_story000_db_free(&graph);
                free(story.data);
                continue;
            }
            CHECK(div_story000_parse_full(story.data, story.len, &graph) == DIV_OK);
            CHECK(graph.parsed_rete_count >= 3u);
            const div_osiris_rete_node_t *rn = NULL;
            for (uint32_t i = 0u; i < graph.parsed_rete_count; ++i) {
                if (graph.rete_graph[i].node_type == 7u) rn = &graph.rete_graph[i];
            }
            CHECK(rn != NULL);
            CHECK(strcmp(rn->action_name, "SetLocation") == 0 && rn->action_arg0[0] == '\0' &&
                  rn->action_arg1[0] == '\0' && rn->action_has_iarg == 0u);
            div_story000_db_free(&graph);
            free(story.data);
        }
    }

    {
        buf_t story;
        build_multi_action_story(&story);
        div_osiris_story_db_t graph = {0};
        CHECK(div_story000_parse_full(story.data, story.len, &graph) == DIV_OK);
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        CHECK(ort != NULL);
        div_osi_rt_action_t acts[4];
        uint32_t fired = div_osiris_rt_fire_event(ort, &graph, "OpenEv", NULL, 0, acts, 4u);
        CHECK(fired == 2u);
        CHECK(ort->total_rules_fired == 1u);
        CHECK(strcmp(acts[0].action_name, "Open") == 0 && strcmp(acts[0].arg0, "OBJECT_Door_1") == 0);
        CHECK(strcmp(acts[1].action_name, "SetFlag") == 0 && strcmp(acts[1].arg0, "FL_DoorOpened") == 0 &&
              acts[1].has_iarg == 1u && acts[1].iarg == 1);
        free(ort);
        div_story000_db_free(&graph);
        free(story.data);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "EvBack", .target_id = 2u },
            { .id = 2u, .node_type = 1u, .name = "DB_Gate", .target_id = 3u },
            { .id = 3u, .node_type = 2u, .is_proc = 1u, .name = "GateProc", .target_id = 5u },
            { .id = 4u, .node_type = 2u, .name = "EvBack", .target_id = 5u },
            { .id = 5u, .node_type = 4u, .left_id = 4u, .right_id = 3u, .target_id = 6u },
            { .id = 6u, .node_type = 7u, .action_name = "BehindGate" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 6u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "EvBack", NULL, 0, acts, 1u) == 0u);
        CHECK(div_osiris_rt_assert_fact(&ort, "DB_Gate", NULL, 0));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "EvBack", NULL, 0, acts, 1u) == 1u);
        CHECK(strcmp(acts[0].action_name, "BehindGate") == 0);
    }

    {
        /* Unfired non-proc event node must not pass incoming activation to downstream proc/rule. */
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "EvGo", .target_id = 2u },
            { .id = 2u, .node_type = 2u, .name = "EvNever", .target_id = 3u },
            { .id = 3u, .node_type = 2u, .is_proc = 1u, .name = "DownProc", .target_id = 5u },
            { .id = 4u, .node_type = 2u, .name = "EvGo", .target_id = 5u },
            { .id = 5u, .node_type = 4u, .left_id = 4u, .right_id = 3u, .target_id = 6u },
            { .id = 6u, .node_type = 7u, .action_name = "ShouldNotFire" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 6u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "EvGo", NULL, 0, NULL, 0) == 0u);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "RouteStart", .target_id = 2u },
            { .id = 2u, .node_type = 1u, .name = "RouteDB", .target_id = 3u },
            { .id = 3u, .node_type = 7u, .action_name = "RouteAction" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 3u };
        static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "RouteStart", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_assert_fact(&ort, "RouteDB", NULL, 0));
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "RouteStart", NULL, 0, NULL, 0) == 1u);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Active", .target_id = 3u },
            { .id = 2u, .node_type = 2u, .name = "Inactive", .target_id = 5u },
            { .id = 3u },
            { .id = 4u, .node_type = 2u, .name = "Active", .target_id = 5u },
            { .id = 5u, .node_type = 5u, .right_id = 3u, .target_id = 7u },
            { .id = 6u, .node_type = 7u, .left_id = 3u, .action_name = "Positive" },
            { .id = 7u, .node_type = 7u, .action_name = "Negated" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 7u };
        const div_osiris_rete_node_t conditions[] = {
            { .id = 3u, .node_type = 6u },
            { .id = 3u, .node_type = 3u, .name = "ObjectInInventory" }
        };
        for (uint32_t i = 0u; i < 2u; ++i) {
            nodes[2] = conditions[i];
            static div_osiris_runtime_t ort; memset(&ort, 0, sizeof(ort));
            div_osi_rt_action_t action;
            CHECK(div_osiris_rt_fire_event(&ort, &graph, "Active", NULL, 0, NULL, 0) == 0u);
            CHECK(div_osiris_rt_fire_event(&ort, &graph, "Inactive", NULL, 0, &action, 1u) == 1u);
            CHECK(strcmp(action.action_name, "Negated") == 0);
        }
    }

    {
        char long_a[61], long_b[61], upper_a[61], dialog[61], pred[48];
        memset(long_a, 'a', 60u); long_a[60] = '\0';
        memcpy(long_b, long_a, sizeof(long_a)); long_b[59] = 'b';
        memset(upper_a, 'A', 60u); upper_a[60] = '\0';
        memset(dialog, 'd', 60u); dialog[60] = '\0';
        memset(pred, 'p', 47u); pred[47] = '\0';
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        div_osiris_runtime_t *dst = calloc(1u, sizeof(*dst));
        CHECK(ort != NULL && dst != NULL);
        CHECK(div_osiris_rt_set_flag(ort, long_a, 11));
        CHECK(div_osiris_rt_set_flag(ort, long_b, 22));
        CHECK(div_osiris_rt_set_flag(ort, long_a, 33));
        CHECK(div_osiris_rt_set_flag(ort, long_b, 44));
        int32_t value = 0;
        CHECK(ort->flag_count == 2u);
        CHECK(div_osiris_rt_get_flag(ort, long_a, &value) && value == 33);
        CHECK(div_osiris_rt_get_flag(ort, long_b, &value) && value == 44);
        CHECK(div_osiris_rt_get_flag(ort, upper_a, &value) && value == 33);
        CHECK(div_osiris_rt_set_default_dialog(ort, long_a, "First"));
        CHECK(div_osiris_rt_set_default_dialog(ort, long_b, "Second"));
        CHECK(div_osiris_rt_set_default_dialog(ort, long_a, dialog));
        CHECK(div_osiris_rt_set_default_dialog(ort, long_b, "Updated"));
        CHECK(ort->defdlg_count == 2u);
        const char *got = div_osiris_rt_get_default_dialog(ort, long_a);
        CHECK(got != NULL && strlen(got) == 60u && strcmp(got, dialog) == 0);
        got = div_osiris_rt_get_default_dialog(ort, long_b);
        CHECK(got != NULL && strcmp(got, "Updated") == 0);
        got = div_osiris_rt_get_default_dialog(ort, upper_a);
        CHECK(got != NULL && strcmp(got, dialog) == 0);

        CHECK(div_osiris_rt_assert_fact(ort, pred, "argument", 42));
        char k200a[201], k200b[201], dlg70[71];
        memset(k200a, (int)'k', 200u); k200a[200] = '\0';
        memcpy(k200b, k200a, sizeof(k200a)); k200b[199] = 'b';
        k200a[199] = 'a';
        memset(dlg70, (int)'D', 70u); dlg70[70] = '\0';
        char dlg63[64]; memset(dlg63, (int)'D', 63u); dlg63[63] = '\0';
        CHECK(div_osiris_rt_set_flag(ort, k200a, 1));
        CHECK(div_osiris_rt_set_flag(ort, k200b, 2));
        CHECK(div_osiris_rt_set_flag(ort, k200a, 3));
        CHECK(ort->flag_count == 4u);
        CHECK(div_osiris_rt_get_flag(ort, k200a, &value) && value == 3);
        CHECK(div_osiris_rt_get_flag(ort, k200b, &value) && value == 2);
        CHECK(div_osiris_rt_assert_fact(ort, k200a, k200b, 42));
        CHECK(div_osiris_rt_has_fact(ort, k200a));
        CHECK(!div_osiris_rt_set_default_dialog(ort, k200a, dlg70));
        CHECK(ort->defdlg_count == 2u);
        CHECK(div_osiris_rt_set_default_dialog(ort, k200a, dlg63));
        CHECK(!div_osiris_rt_set_default_dialog(ort, k200a, dlg70));
        got = div_osiris_rt_get_default_dialog(ort, k200a);
        CHECK(got != NULL && strlen(got) == 63u && strncmp(got, dlg70, 63u) == 0);
        CHECK(ort->fact_count == 2u && ort->defdlg_count == 3u);
        ort->total_steps = 17u;
        ort->total_rules_fired = 5u;
        ort->active_node_marks[3] = 4u;
        size_t sz = 0u, written = 0u;
        CHECK(div_osiris_rt_serialize(ort, NULL, 0u, &sz) == DIV_OK);
        uint8_t *buf = malloc(sz);
        CHECK(buf != NULL);
        CHECK(div_osiris_rt_serialize(ort, buf, sz, &written) == DIV_OK && written == sz);
        CHECK(div_osiris_rt_deserialize(NULL, buf, sz) == DIV_OK);
        memset(dst, 0xA5, sizeof(*dst));
        CHECK(div_osiris_rt_deserialize(dst, buf, sz) == DIV_OK);
        CHECK(dst->fact_count == 2u && div_osiris_rt_has_fact(dst, k200a));
        CHECK(dst->flag_count == 4u && div_osiris_rt_get_flag(dst, long_a, &value) && value == 33);
        CHECK(div_osiris_rt_get_flag(dst, long_b, &value) && value == 44);
        CHECK(div_osiris_rt_get_flag(dst, k200a, &value) && value == 3);
        CHECK(div_osiris_rt_get_flag(dst, k200b, &value) && value == 2);
        CHECK(dst->defdlg_count == 3u);
        got = div_osiris_rt_get_default_dialog(dst, k200a);
        CHECK(got != NULL && strlen(got) == 63u && strncmp(got, dlg70, 63u) == 0);
        got = div_osiris_rt_get_default_dialog(dst, long_a);
        CHECK(got != NULL && strcmp(got, dialog) == 0);
        got = div_osiris_rt_get_default_dialog(dst, long_b);
        CHECK(got != NULL && strcmp(got, "Updated") == 0);
        CHECK(dst->total_steps == 17u && dst->total_rules_fired == 5u);
        CHECK(memcmp(dst->active_node_marks, ort->active_node_marks, sizeof(ort->active_node_marks)) == 0);
        CHECK(div_osiris_rt_deserialize(dst, buf, sz) == DIV_OK);
        CHECK(div_osiris_rt_deserialize(dst, buf, sz - 1u) != DIV_OK && dst->total_steps == 17u);
        uint8_t *trailing = malloc(sz + 1u);
        CHECK(trailing != NULL);
        memcpy(trailing, buf, sz);
        trailing[sz] = 0u;
        CHECK(div_osiris_rt_deserialize(dst, trailing, sz + 1u) != DIV_OK && dst->total_steps == 17u);
        buf[24u] = 2u;
        CHECK(div_osiris_rt_deserialize(dst, buf, sz) != DIV_OK && dst->total_steps == 17u);
        buf[24u] = 1u;
        uint8_t saved_len[8];
        memcpy(saved_len, buf + 24u + 1u + 32u, sizeof(saved_len));
        memset(buf + 24u + 1u + 32u, 0, 8u);
        CHECK(div_osiris_rt_deserialize(dst, buf, sz) != DIV_OK && dst->total_steps == 17u);
        memcpy(buf + 24u + 1u + 32u, saved_len, sizeof(saved_len));
        size_t dlg_off = 24u + (size_t)ort->fact_count * 85u + (size_t)ort->flag_count * 45u + 1u + 32u + 8u;
        uint8_t saved_dialog[64];
        memcpy(saved_dialog, buf + dlg_off, sizeof(saved_dialog));
        memset(buf + dlg_off, 'x', 64u);
        CHECK(div_osiris_rt_deserialize(dst, buf, sz) != DIV_OK && dst->total_steps == 17u);
        memcpy(buf + dlg_off, saved_dialog, sizeof(saved_dialog));
        CHECK(!div_osiris_rt_assert_fact(dst, k200a, k200b, 42));
        dst->fact_count = 1u;
        CHECK(dst->fact_count == 1u && div_osiris_rt_has_fact(dst, pred));
        CHECK(!div_osiris_rt_assert_fact(dst, pred, "argument", 42));
        CHECK(div_osiris_rt_assert_fact(dst, pred, "other", 42));
        free(trailing);
        free(buf);
        free(dst);
        free(ort);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "InvEv", .target_id = 3u },
            { .id = 2u, .node_type = 3u, .name = "ObjectInInventory", .left_id = 0u, .right_id = 0u },
            { .id = 3u, .node_type = 4u, .left_id = 1u, .right_id = 2u, .target_id = 4u },
            { .id = 4u, .node_type = 7u, .action_name = "AndRule" },
            { .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 2u, .target_id = 6u },
            { .id = 6u, .node_type = 7u, .action_name = "NotAndRule" },
            { .id = 7u, .node_type = 2u, .name = "InvEv", .target_id = 5u }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 7u };
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        CHECK(ort != NULL);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "InvEv", NULL, 0, NULL, 0u) == 0u);
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 6u };
        CHECK(div_osiris_rt_fire_event(ort, &graph, "InvEv", NULL, 0, NULL, 0u) == 0u);
        free(ort);
    }

    {
        div_osiris_runtime_t *first = calloc(1u, sizeof(*first));
        div_osiris_runtime_t *second = calloc(1u, sizeof(*second));
        CHECK(first != NULL && second != NULL);
        CHECK(div_osiris_rt_set_default_dialog(first, "Npc", "LongDialogName_Before_Overwrite"));
        CHECK(div_osiris_rt_set_default_dialog(first, "Npc", "Short"));
        CHECK(div_osiris_rt_set_default_dialog(second, "Npc", "Short"));
        size_t first_size = 0u, second_size = 0u, written = 0u;
        CHECK(div_osiris_rt_serialize(first, NULL, 0u, &first_size) == DIV_OK);
        CHECK(div_osiris_rt_serialize(second, NULL, 0u, &second_size) == DIV_OK);
        CHECK(first_size == second_size);
        uint8_t *first_bytes = malloc(first_size), *second_bytes = malloc(second_size);
        CHECK(first_bytes != NULL && second_bytes != NULL);
        CHECK(div_osiris_rt_serialize(first, first_bytes, first_size, &written) == DIV_OK && written == first_size);
        CHECK(div_osiris_rt_serialize(second, second_bytes, second_size, &written) == DIV_OK && written == second_size);
        CHECK(memcmp(first_bytes, second_bytes, first_size) == 0);
        free(first_bytes);
        free(second_bytes);
        free(first);
        free(second);
    }

    {
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        div_osiris_runtime_t *dst = calloc(1u, sizeof(*dst));
        CHECK(ort != NULL && dst != NULL);
        char key[48], dialog[48];
        CHECK(div_osiris_rt_set_flag(ort, "Flag0", 0));
        CHECK(div_osiris_rt_set_default_dialog(ort, "Npc0", "Dialog0"));
        const char *p0 = div_osiris_rt_get_default_dialog(ort, "Npc0");
        CHECK(p0 != NULL && strcmp(p0, "Dialog0") == 0);
        for (uint32_t i = 1u; i < DIV_OSI_RT_MAX_FLAGS; ++i) {
            (void)snprintf(key, sizeof(key), "Flag%u", i);
            CHECK(div_osiris_rt_set_flag(ort, key, (int32_t)i));
        }
        for (uint32_t i = 1u; i < DIV_OSI_RT_MAX_DEF_DLGS; ++i) {
            (void)snprintf(key, sizeof(key), "Npc%u", i);
            (void)snprintf(dialog, sizeof(dialog), "Dialog%u", i);
            CHECK(div_osiris_rt_set_default_dialog(ort, key, dialog));
        }
        CHECK(p0 == div_osiris_rt_get_default_dialog(ort, "Npc0") && strcmp(p0, "Dialog0") == 0);
        CHECK(!div_osiris_rt_set_flag(ort, "Flag1024", 1024));
        CHECK(!div_osiris_rt_set_default_dialog(ort, "Npc1024", "Dialog1024"));
        CHECK(ort->flag_count == DIV_OSI_RT_MAX_FLAGS && ort->defdlg_count == DIV_OSI_RT_MAX_DEF_DLGS);
        int32_t value;
        CHECK(div_osiris_rt_get_flag(ort, "Flag0", &value) && value == 0);
        CHECK(div_osiris_rt_get_default_dialog(ort, "Npc0") == p0 && strcmp(p0, "Dialog0") == 0);
        CHECK(div_osiris_rt_set_default_dialog(ort, "Npc1", p0));
        CHECK(strcmp(div_osiris_rt_get_default_dialog(ort, "Npc1"), "Dialog0") == 0);
        CHECK(div_osiris_rt_set_flag(ort, "Flag0", 9999));
        CHECK(div_osiris_rt_set_default_dialog(ort, "Npc0", "Updated0"));
        CHECK(div_osiris_rt_get_flag(ort, "Flag0", &value) && value == 9999);
        CHECK(strcmp(div_osiris_rt_get_default_dialog(ort, "Npc0"), "Updated0") == 0);
        size_t size = 0u, written = 0u;
        CHECK(div_osiris_rt_serialize(ort, NULL, 0u, &size) == DIV_OK);
        uint8_t *serialized = malloc(size);
        CHECK(serialized != NULL);
        CHECK(div_osiris_rt_serialize(ort, serialized, size, &written) == DIV_OK && written == size);
        CHECK(div_osiris_rt_deserialize(dst, serialized, size) == DIV_OK);
        CHECK(dst->flag_count == DIV_OSI_RT_MAX_FLAGS && dst->defdlg_count == DIV_OSI_RT_MAX_DEF_DLGS);
        CHECK(div_osiris_rt_get_flag(dst, "Flag0", &value) && value == 9999);
        CHECK(strcmp(div_osiris_rt_get_default_dialog(dst, "Npc0"), "Updated0") == 0);
        CHECK(div_osiris_rt_get_flag(dst, "Flag1023", &value) && value == 1023);
        CHECK(strcmp(div_osiris_rt_get_default_dialog(dst, "Npc1023"), "Dialog1023") == 0);
        free(serialized);
        free(dst);
        free(ort);
    }

    {
        div_story_runtime_t *srt = calloc(1u, sizeof(*srt));
        CHECK(srt != NULL);
        dispatch_log_t log = {0};
        const div_story_callbacks_t cbs = {
            .on_open_door = log_open, .on_set_flag = log_flag, .on_teleport = log_tp,
            .on_quest_update = log_quest, .on_set_default_dialog = log_default_dialog,
            .on_start_dialog = log_start_dialog, .on_resurrect = log_resurrect,
            .on_rete_action = log_rete
        };
        div_osi_rt_action_t act = {0};
        int32_t v = 0;
        strcpy(act.action_name, "Open"); strcpy(act.arg0, "OBJECT_Cell_Door");
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.open_calls == 1 && strcmp(log.last_open, "OBJECT_Cell_Door") == 0);

        strcpy(act.action_name, "SetFlag"); strcpy(act.arg0, "Quest_Flag"); act.has_iarg = 1; act.iarg = 7;
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.flag_calls == 1 && strcmp(log.last_flag, "Quest_Flag") == 0 && log.last_flag_val == 7);
        CHECK(div_osiris_rt_get_flag(&srt->osiris_rt, "Quest_Flag", &v) && v == 7);

        act = (div_osi_rt_action_t){0};
        strcpy(act.action_name, "SetDialogEvent"); strcpy(act.arg0, "DLG_Lanilor"); strcpy(act.arg1, "HealDone");
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.flag_calls == 2 && strcmp(log.last_flag, "HealDone") == 0 && log.last_flag_val == 1);
        CHECK(div_osiris_rt_get_flag(&srt->osiris_rt, "HealDone", &v) && v == 1);

        strcpy(act.action_name, "TeleportToLocation"); strcpy(act.arg0, "PLAYER"); strcpy(act.arg1, "LOC_Aleroth");
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.tp_calls == 1 && strcmp(log.last_tp, "LOC_Aleroth") == 0);
        strcpy(act.arg0, "NPC_Lanilor");
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.tp_calls == 1);

        strcpy(act.action_name, "SetQuestCompleted"); strcpy(act.arg0, "Quest_A");
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.quest_calls == 1 && strcmp(log.last_quest, "Quest_A") == 0 && log.last_qstat == 2);

        strcpy(act.action_name, "DefaultDialog"); strcpy(act.arg0, "NPC_Lanilor"); strcpy(act.arg1, "DLG_After");
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.defdlg_calls == 1 && log.startdlg_calls == 0 && strcmp(log.last_dlg, "DLG_After") == 0);
        const char *dialog = div_osiris_rt_get_default_dialog(&srt->osiris_rt, "NPC_Lanilor");
        CHECK(dialog != NULL && strcmp(dialog, "DLG_After") == 0);

        const div_story_callbacks_t default_only_cbs = {
            .on_set_default_dialog = NULL, .on_start_dialog = log_start_dialog
        };
        strcpy(act.arg0, "NPC_DefaultOnly"); strcpy(act.arg1, "DLG_DefaultOnly");
        int startdlg_calls = log.startdlg_calls;
        div_story_runtime_dispatch_rete_action(srt, &act, &default_only_cbs, &log);
        dialog = div_osiris_rt_get_default_dialog(&srt->osiris_rt, "NPC_DefaultOnly");
        CHECK(log.startdlg_calls == startdlg_calls && dialog != NULL && strcmp(dialog, "DLG_DefaultOnly") == 0);

        strcpy(act.arg0, "NPC_Lanilor");
        strcpy(act.action_name, "StartDialog"); strcpy(act.arg1, "DLG_Urgent");
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.startdlg_calls == 1 && log.defdlg_calls == 1 && strcmp(log.last_start_dlg, "DLG_Urgent") == 0);
        dialog = div_osiris_rt_get_default_dialog(&srt->osiris_rt, "NPC_Lanilor");
        CHECK(dialog != NULL && strcmp(dialog, "DLG_After") == 0);

        strcpy(act.action_name, "SetAndStartDialog");
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.startdlg_calls == 2 && strcmp(log.last_start_dlg, "DLG_Urgent") == 0);
        dialog = div_osiris_rt_get_default_dialog(&srt->osiris_rt, "NPC_Lanilor");
        CHECK(dialog != NULL && strcmp(dialog, "DLG_Urgent") == 0);

        strcpy(act.action_name, "Resurrect");
        div_story_runtime_dispatch_rete_action(srt, &act, &cbs, &log);
        CHECK(log.res_calls == 1 && strcmp(log.last_res, "NPC_Lanilor") == 0);
        CHECK(log.rete_calls == 10);
        div_story_runtime_free(srt);
        free(srt);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 2u }
        };
        static char action_strings[] = "\0GlobalFlagSet\0FLAG_AFTER_DUP\0StartDialog\0Dup Display Name\0dlg_dup";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("GlobalFlagSet"), .has_iarg = 1u, .iarg = 1 },
            { .name_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_AFTER_DUP"),
              .arg0_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_AFTER_DUP") + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_AFTER_DUP") + sizeof("StartDialog") + sizeof("Dup Display Name") }
        };
        static div_story_runtime_t dup_rt;
        dup_rt.pending_dialogs = calloc(DIV_STORY_MAX_PENDING_DIALOGS, sizeof(*dup_rt.pending_dialogs));
        CHECK(dup_rt.pending_dialogs != NULL);
        for (uint32_t i = 0u; i < DIV_STORY_MAX_PENDING_DIALOGS; ++i) {
            div_story_pending_dialog_t *entry = &dup_rt.pending_dialogs[i];
            entry->world_instance_id = 100u + i; entry->npc_index = 1u;
            strcpy(entry->npc_name, "NPC_Dup"); strcpy(entry->dialog_name, "dlg_dup");
        }
        dup_rt.pending_dialog_count = dup_rt.pending_dialog_cap = DIV_STORY_MAX_PENDING_DIALOGS;
        dup_rt.has_story_db = true;
        dup_rt.story_db.rete_graph = nodes; dup_rt.story_db.parsed_rete_count = 2u;
        dup_rt.story_db.rete_actions = actions; dup_rt.story_db.rete_action_count = 2u;
        dup_rt.story_db.rete_action_strings = action_strings;
        dup_rt.story_db.rete_action_strings_len = sizeof(action_strings);
        dispatch_log_t dup_log = {0};
        const div_story_callbacks_t dup_cbs = {
            .on_resolve_dialog_target = resolve_dup_dialog, .on_start_dialog = log_start_dialog
        };
        int32_t value = 0;
        CHECK(div_story_runtime_fire_event(&dup_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0,
                                           &dup_cbs, &dup_log) != DIV_OSI_RT_FIRE_OOM);
        CHECK(div_osiris_rt_get_flag(&dup_rt.osiris_rt, "FLAG_AFTER_DUP", &value) && value == 1);
        dup_rt.has_story_db = false;
        div_story_runtime_free(&dup_rt);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 2u }
        };
        static char action_strings[] = "\0DefaultDialog\0NPC_East_Guard\0dlg1\0StartDialog\0NPC_Guard\0dlg2";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("DefaultDialog"),
              .arg1_off = 1u + sizeof("DefaultDialog") + sizeof("NPC_East_Guard") },
            { .name_off = 1u + sizeof("DefaultDialog") + sizeof("NPC_East_Guard") + sizeof("dlg1"),
              .arg0_off = 1u + sizeof("DefaultDialog") + sizeof("NPC_East_Guard") + sizeof("dlg1") + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("DefaultDialog") + sizeof("NPC_East_Guard") + sizeof("dlg1") + sizeof("StartDialog") + sizeof("NPC_Guard") }
        };
        static div_story_runtime_t alias_rt;
        alias_rt.pending_dialogs = calloc(DIV_STORY_MAX_PENDING_DIALOGS, sizeof(*alias_rt.pending_dialogs));
        CHECK(alias_rt.pending_dialogs != NULL);
        for (uint32_t i = 0u; i < DIV_STORY_MAX_PENDING_DIALOGS; ++i) {
            div_story_pending_dialog_t *entry = &alias_rt.pending_dialogs[i];
            entry->world_instance_id = 100u + i; entry->npc_index = 1u;
            strcpy(entry->npc_name, "NPC_Dup"); strcpy(entry->dialog_name, "dlg_dup");
        }
        alias_rt.pending_dialog_count = alias_rt.pending_dialog_cap = DIV_STORY_MAX_PENDING_DIALOGS;
        alias_rt.has_story_db = true;
        alias_rt.story_db.rete_graph = nodes; alias_rt.story_db.parsed_rete_count = 2u;
        alias_rt.story_db.rete_actions = actions; alias_rt.story_db.rete_action_count = 2u;
        alias_rt.story_db.rete_action_strings = action_strings;
        alias_rt.story_db.rete_action_strings_len = sizeof(action_strings);
        alias_dialog_ctx_t ctx = { .rt = &alias_rt };
        const div_story_callbacks_t alias_cbs = {
            .on_resolve_dialog_target = resolve_alias_dialog,
            .on_set_default_dialog = alias_default_dialog, .on_start_dialog = log_start_dialog
        };
        uint32_t result = div_story_runtime_fire_event(&alias_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0,
                                                       &alias_cbs, &ctx);
        CHECK(result != DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.log.defdlg_calls == 1 && ctx.log.startdlg_calls == 1);
        CHECK(alias_rt.pending_dialog_count == DIV_STORY_MAX_PENDING_DIALOGS);
        CHECK(alias_rt.pending_dialogs[0].world_instance_id == 101u);
        CHECK(alias_rt.pending_dialogs[DIV_STORY_MAX_PENDING_DIALOGS - 1u].world_instance_id == 201u &&
              alias_rt.pending_dialogs[DIV_STORY_MAX_PENDING_DIALOGS - 1u].npc_index == 2u);
        alias_rt.has_story_db = false;
        div_story_runtime_free(&alias_rt);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_name = "StartDialog",
              .action_arg0 = "NPC_New", .action_arg1 = "dlg_new" }
        };
        static div_story_runtime_t full_rt;
        full_rt.has_story_db = true;
        full_rt.story_db.rete_graph = nodes; full_rt.story_db.parsed_rete_count = 2u;
        for (uint32_t i = 0u; i < DIV_OSI_RT_MAX_DEF_DLGS; ++i) {
            char npc[32];
            (void)snprintf(npc, sizeof(npc), "NPC_%u", i);
            CHECK(div_osiris_rt_set_default_dialog(&full_rt.osiris_rt, npc, "dlg_existing"));
        }
        dispatch_log_t full_log = {0};
        const div_story_callbacks_t full_cbs = {
            .on_start_dialog = log_start_dialog, .on_rete_action = log_rete
        };
        const char *names[] = { "DefaultDialog", "SetAndStartDialog" };
        for (size_t i = 0u; i < 2u; ++i) {
            strcpy(nodes[1].action_name, names[i]);
            CHECK(div_story_runtime_fire_event(&full_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0,
                                               &full_cbs, &full_log) == DIV_OSI_RT_FIRE_OOM);
            CHECK(full_log.startdlg_calls == 0 && full_log.rete_calls == 0);
            div_osi_rt_action_t act = {0};
            strcpy(act.action_name, names[i]); strcpy(act.arg0, "NPC_New"); strcpy(act.arg1, "dlg_new");
            div_story_runtime_dispatch_rete_action(&full_rt, &act, &full_cbs, &full_log);
            CHECK(full_log.startdlg_calls == 0 && full_log.rete_calls == 0);
        }
        const char *start_names[] = { "StartDialog", "StartDialogForNpc" };
        for (size_t i = 0u; i < 2u; ++i) {
            strcpy(nodes[1].action_name, start_names[i]);
            CHECK(div_story_runtime_fire_event(&full_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0,
                                               &full_cbs, &full_log) != DIV_OSI_RT_FIRE_OOM);
            CHECK(full_log.startdlg_calls == (int)(2u * i + 1u) &&
                  full_log.rete_calls == (int)(2u * i + 1u));
            div_osi_rt_action_t act = {0};
            strcpy(act.action_name, start_names[i]); strcpy(act.arg0, "NPC_New"); strcpy(act.arg1, "dlg_new");
            div_story_runtime_dispatch_rete_action(&full_rt, &act, &full_cbs, &full_log);
            CHECK(full_log.startdlg_calls == (int)(2u * i + 2u) &&
                  full_log.rete_calls == (int)(2u * i + 2u));
        }
        full_rt.has_story_db = false;
        div_story_runtime_free(&full_rt);
    }

    {
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        CHECK(ort != NULL);
        for (uint32_t i = 0u; i < DIV_OSI_RT_MAX_FACTS; ++i) {
            char fact[32];
            (void)snprintf(fact, sizeof(fact), "Fact_%u", i);
            CHECK(div_osiris_rt_assert_fact(ort, fact, NULL, 0));
        }
        CHECK(!div_osiris_rt_assert_fact(ort, "OverflowFact", NULL, 0));
        CHECK(div_osiris_rt_has_fact(ort, "Fact_0"));
        CHECK(!div_osiris_rt_has_fact(ort, "OverflowFact"));
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "OverflowEvent" },
            { .id = 2u, .node_type = 7u, .action_name = "OverflowAction" }
        };
        div_osiris_story_db_t db = { .parsed_rete_count = 2u, .rete_graph = nodes };
        div_osi_rt_action_t action;
        CHECK(div_osiris_rt_fire_event(ort, &db, "OverflowEvent", NULL, 0, &action, 1) == 1u);
        CHECK(strcmp(action.action_name, "OverflowAction") == 0);
        CHECK(div_osiris_rt_has_fact(ort, "Fact_0"));
        nodes[0].node_type = 1u;
        (void)snprintf(nodes[0].name, sizeof(nodes[0].name), "%s", "OverflowDB");
        CHECK(div_osiris_rt_fire_event(ort, &db, "OverflowDB", NULL, 0, &action, 1) == DIV_OSI_RT_FIRE_OOM);
        CHECK(div_osiris_rt_has_fact(ort, "Fact_0"));
        free(ort);

        div_osiris_runtime_t *fresh = calloc(1u, sizeof(*fresh));
        CHECK(fresh != NULL);
        nodes[0].node_type = 2u;
        (void)snprintf(nodes[0].name, sizeof(nodes[0].name), "%s", "NewHour");
        for (int32_t i = 0; i < 20; ++i) {
            CHECK(div_osiris_rt_fire_event(fresh, &db, "NewHour", NULL, i, &action, 1) == 1u);
        }
        CHECK(fresh->fact_count == 0u);
        CHECK(!div_osiris_rt_has_fact(fresh, "NewHour"));
        for (uint32_t i = 0u; i < DIV_OSI_RT_MAX_FACTS + 1u; ++i) {
            (void)snprintf(nodes[0].name, sizeof(nodes[0].name), "Transient_%u", i);
            CHECK(div_osiris_rt_fire_event(fresh, &db, nodes[0].name, NULL, 0, &action, 1) == 1u);
        }
        CHECK(fresh->fact_count == 0u);
        nodes[0].node_type = 1u;
        (void)snprintf(nodes[0].name, sizeof(nodes[0].name), "%s", "FreshDB");
        CHECK(div_osiris_rt_fire_event(fresh, &db, "FreshDB", NULL, 0, &action, 1) == 1u);
        CHECK(fresh->fact_count == 1u && div_osiris_rt_has_fact(fresh, "FreshDB"));
        free(fresh);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 2u }
        };
        static char strings[] = "\0Resurrect\0NPC_Target\0StartDialog\0dlg_live";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("Resurrect") },
            { .name_off = 1u + sizeof("Resurrect") + sizeof("NPC_Target"),
              .arg0_off = 1u + sizeof("Resurrect"),
              .arg1_off = 1u + sizeof("Resurrect") + sizeof("NPC_Target") + sizeof("StartDialog") }
        };
        static div_story_runtime_t live_rt;
        live_rt.has_story_db = true;
        live_rt.story_db.rete_graph = nodes; live_rt.story_db.parsed_rete_count = 2u;
        live_rt.story_db.rete_actions = actions; live_rt.story_db.rete_action_count = 2u;
        live_rt.story_db.rete_action_strings = strings; live_rt.story_db.rete_action_strings_len = sizeof(strings);
        live_target_ctx_t ctx = {0};
        const div_story_callbacks_t cbs = { .on_resurrect = mutate_target, .on_resolve_dialog_target = resolve_live_target, .on_start_dialog = noop_start_dialog };
        CHECK(div_story_runtime_fire_event(&live_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &ctx) != DIV_OSI_RT_FIRE_OOM);
        CHECK(live_rt.pending_dialog_count == 1u);
        CHECK(live_rt.pending_dialogs[0].map_id == 3u && live_rt.pending_dialogs[0].world_instance_id == 777u &&
              live_rt.pending_dialogs[0].npc_index == 9u);
        live_rt.has_story_db = false;
        div_story_runtime_free(&live_rt);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 2u }
        };
        static char strings[] = "\0GlobalFlagSet\0FLAG_NO_RESOLVER\0StartDialog\0NPC_Log\0dlg_log";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("GlobalFlagSet"), .has_iarg = 1u, .iarg = 1 },
            { .name_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_NO_RESOLVER"),
              .arg0_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_NO_RESOLVER") + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("GlobalFlagSet") + sizeof("FLAG_NO_RESOLVER") + sizeof("StartDialog") + sizeof("NPC_Log") }
        };
        static div_story_runtime_t queue_rt;
        queue_rt.pending_dialogs = calloc(DIV_STORY_MAX_PENDING_DIALOGS, sizeof(*queue_rt.pending_dialogs));
        CHECK(queue_rt.pending_dialogs != NULL);
        queue_rt.pending_dialog_count = queue_rt.pending_dialog_cap = DIV_STORY_MAX_PENDING_DIALOGS;
        queue_rt.has_story_db = true;
        queue_rt.story_db.rete_graph = nodes; queue_rt.story_db.parsed_rete_count = 2u;
        queue_rt.story_db.rete_actions = actions; queue_rt.story_db.rete_action_count = 2u;
        queue_rt.story_db.rete_action_strings = strings; queue_rt.story_db.rete_action_strings_len = sizeof(strings);
        dispatch_log_t log = {0};
        const div_story_callbacks_t cbs = { .on_start_dialog = log_start_dialog };
        int32_t value = 0;
        CHECK(div_story_runtime_fire_event(&queue_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &log) != DIV_OSI_RT_FIRE_OOM);
        CHECK(div_osiris_rt_get_flag(&queue_rt.osiris_rt, "FLAG_NO_RESOLVER", &value) && value == 1);
        CHECK(log.startdlg_calls == 1 && queue_rt.pending_dialog_count == DIV_STORY_MAX_PENDING_DIALOGS);
        queue_rt.has_story_db = false;
        div_story_runtime_free(&queue_rt);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 2u }
        };
        static char strings[] = "\0StartDialog\0NPC_Same\0dlg_same";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_Same") },
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_Same") }
        };
        static div_story_runtime_t same_rt;
        same_rt.pending_dialogs = calloc(DIV_STORY_MAX_PENDING_DIALOGS, sizeof(*same_rt.pending_dialogs));
        CHECK(same_rt.pending_dialogs != NULL);
        same_rt.pending_dialog_count = DIV_STORY_MAX_PENDING_DIALOGS - 1u;
        same_rt.pending_dialog_cap = DIV_STORY_MAX_PENDING_DIALOGS;
        same_rt.has_story_db = true;
        same_rt.story_db.rete_graph = nodes; same_rt.story_db.parsed_rete_count = 2u;
        same_rt.story_db.rete_actions = actions; same_rt.story_db.rete_action_count = 2u;
        same_rt.story_db.rete_action_strings = strings; same_rt.story_db.rete_action_strings_len = sizeof(strings);
        dispatch_log_t log = {0};
        const div_story_callbacks_t cbs = {
            .on_resolve_dialog_target = resolve_same_dialog, .on_start_dialog = log_start_dialog
        };
        CHECK(div_story_runtime_fire_event(&same_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &log) != DIV_OSI_RT_FIRE_OOM);
        CHECK(same_rt.pending_dialog_count == DIV_STORY_MAX_PENDING_DIALOGS);
        CHECK(log.startdlg_calls == 2);
        same_rt.has_story_db = false;
        div_story_runtime_free(&same_rt);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 2u }
        };
        static char dup_strings[] = "\0StartDialog\0NPC_Dup_A\0dlg_dup\0NPC_Dup_B";
        static char new_strings[] = "\0StartDialog\0NPC_New_A\0dlg_new_a\0NPC_New_B\0dlg_new_b";
        div_osiris_rete_action_t dup_actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_Dup_A") },
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog") + sizeof("NPC_Dup_A") + sizeof("dlg_dup"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_Dup_A") }
        };
        div_osiris_rete_action_t new_actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_New_A") },
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog") + sizeof("NPC_New_A") + sizeof("dlg_new_a"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_New_A") + sizeof("dlg_new_a") + sizeof("NPC_New_B") }
        };
        const div_story_callbacks_t cbs = {
            .on_resolve_dialog_target = resolve_distinct_dialog, .on_start_dialog = log_start_dialog
        };
        for (uint32_t scenario = 0u; scenario < 2u; ++scenario) {
            static div_story_runtime_t distinct_rt;
            uint32_t count = DIV_STORY_MAX_PENDING_DIALOGS - scenario;
            distinct_rt.pending_dialogs = calloc(DIV_STORY_MAX_PENDING_DIALOGS, sizeof(*distinct_rt.pending_dialogs));
            CHECK(distinct_rt.pending_dialogs != NULL);
            for (uint32_t i = 0u; i < count; ++i) {
                div_story_pending_dialog_t *entry = &distinct_rt.pending_dialogs[i];
                entry->world_instance_id = 100u + i; entry->npc_index = 1u;
                strcpy(entry->npc_name, "NPC_Dup"); strcpy(entry->dialog_name, "dlg_dup");
            }
            distinct_rt.pending_dialog_count = count;
            distinct_rt.pending_dialog_cap = DIV_STORY_MAX_PENDING_DIALOGS;
            distinct_rt.has_story_db = true;
            distinct_rt.story_db.rete_graph = nodes; distinct_rt.story_db.parsed_rete_count = 2u;
            distinct_rt.story_db.rete_actions = scenario == 0u ? dup_actions : new_actions;
            distinct_rt.story_db.rete_action_count = 2u;
            distinct_rt.story_db.rete_action_strings = scenario == 0u ? dup_strings : new_strings;
            distinct_rt.story_db.rete_action_strings_len = scenario == 0u ? sizeof(dup_strings) : sizeof(new_strings);
            dispatch_log_t log = {0};
            uint32_t result = div_story_runtime_fire_event(&distinct_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &log);
            if (scenario == 0u) {
                CHECK(result != DIV_OSI_RT_FIRE_OOM);
                CHECK(log.startdlg_calls == 2);
            } else {
                CHECK(result != DIV_OSI_RT_FIRE_OOM);
                CHECK(log.startdlg_calls == 2);
                CHECK(distinct_rt.pending_dialog_count == DIV_STORY_MAX_PENDING_DIALOGS);
                CHECK(distinct_rt.pending_dialogs[0].world_instance_id == 101u);
                CHECK(distinct_rt.pending_dialogs[DIV_STORY_MAX_PENDING_DIALOGS - 2u].world_instance_id == 900001u);
                CHECK(distinct_rt.pending_dialogs[DIV_STORY_MAX_PENDING_DIALOGS - 1u].world_instance_id == 900002u);
            }
            if (scenario == 0u) CHECK(distinct_rt.pending_dialog_count == count);
            distinct_rt.has_story_db = false;
            div_story_runtime_free(&distinct_rt);
        }
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 2u }
        };
        static char strings[] = "\0StartDialog\0NPC_Alias_A\0dlg_dup\0NPC_Alias_B";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_Alias_A") },
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog") + sizeof("NPC_Alias_A") + sizeof("dlg_dup"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_Alias_A") }
        };
        const div_story_callbacks_t cbs = {
            .on_resolve_dialog_target = resolve_sync_alias_dialog,
            .on_start_dialog = log_start_dialog
        };
        for (uint32_t scenario = 0u; scenario < 2u; ++scenario) {
            static div_story_runtime_t sync_rt;
            sync_rt.pending_dialogs = calloc(DIV_STORY_MAX_PENDING_DIALOGS, sizeof(*sync_rt.pending_dialogs));
            CHECK(sync_rt.pending_dialogs != NULL);
            for (uint32_t i = 0u; i < DIV_STORY_MAX_PENDING_DIALOGS; ++i) {
                div_story_pending_dialog_t *entry = &sync_rt.pending_dialogs[i];
                entry->world_instance_id = 100u + i; entry->npc_index = 1u;
                strcpy(entry->npc_name, "NPC_Dup"); strcpy(entry->dialog_name, "dlg_dup");
            }
            sync_rt.pending_dialog_count = sync_rt.pending_dialog_cap = DIV_STORY_MAX_PENDING_DIALOGS;
            sync_rt.has_story_db = true;
            sync_rt.story_db.rete_graph = nodes; sync_rt.story_db.parsed_rete_count = 2u;
            sync_rt.story_db.rete_actions = actions; sync_rt.story_db.rete_action_count = 2u;
            sync_rt.story_db.rete_action_strings = strings; sync_rt.story_db.rete_action_strings_len = sizeof(strings);
            sync_alias_ctx_t ctx = { .rt = &sync_rt, .new_target = scenario != 0u };
            uint32_t result = div_story_runtime_fire_event(&sync_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &ctx);
            if (scenario == 0u) {
                CHECK(result != DIV_OSI_RT_FIRE_OOM);
                CHECK(ctx.log.startdlg_calls == 2 && sync_rt.alias_count == 1u);
            } else {
                CHECK(result != DIV_OSI_RT_FIRE_OOM);
                CHECK(ctx.log.startdlg_calls == 2 && sync_rt.alias_count == 1u);
                CHECK(sync_rt.pending_dialog_count == DIV_STORY_MAX_PENDING_DIALOGS);
                CHECK(sync_rt.pending_dialogs[DIV_STORY_MAX_PENDING_DIALOGS - 1u].world_instance_id == 999999u);
            }
            sync_rt.has_story_db = false;
            div_story_runtime_free(&sync_rt);
        }
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 3u }
        };
        static char strings[] = "\0StartDialog\0NPC_Dup_A\0dlg_dup\0GlobalFlagSet\0FLAG_LATER\0NPC_Dup_B";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_Dup_A") },
            { .name_off = 1u + sizeof("StartDialog") + sizeof("NPC_Dup_A") + sizeof("dlg_dup"),
              .arg0_off = 1u + sizeof("StartDialog") + sizeof("NPC_Dup_A") + sizeof("dlg_dup") + sizeof("GlobalFlagSet"),
              .has_iarg = 1u, .iarg = 1 },
            { .name_off = 1u,
              .arg0_off = 1u + sizeof("StartDialog") + sizeof("NPC_Dup_A") + sizeof("dlg_dup") + sizeof("GlobalFlagSet") + sizeof("FLAG_LATER"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("NPC_Dup_A") }
        };
        static div_story_runtime_t ordered_rt;
        ordered_rt.pending_dialogs = calloc(DIV_STORY_MAX_PENDING_DIALOGS, sizeof(*ordered_rt.pending_dialogs));
        CHECK(ordered_rt.pending_dialogs != NULL);
        for (uint32_t i = 0u; i < DIV_STORY_MAX_PENDING_DIALOGS; ++i) {
            div_story_pending_dialog_t *entry = &ordered_rt.pending_dialogs[i];
            entry->world_instance_id = 100u + i; entry->npc_index = 1u;
            strcpy(entry->npc_name, "NPC_Dup"); strcpy(entry->dialog_name, "dlg_dup");
        }
        ordered_rt.pending_dialog_count = ordered_rt.pending_dialog_cap = DIV_STORY_MAX_PENDING_DIALOGS;
        ordered_rt.has_story_db = true;
        ordered_rt.story_db.rete_graph = nodes; ordered_rt.story_db.parsed_rete_count = 2u;
        ordered_rt.story_db.rete_actions = actions; ordered_rt.story_db.rete_action_count = 3u;
        ordered_rt.story_db.rete_action_strings = strings; ordered_rt.story_db.rete_action_strings_len = sizeof(strings);
        ordered_dialog_ctx_t ctx = { .rt = &ordered_rt };
        const div_story_callbacks_t cbs = {
            .on_resolve_dialog_target = resolve_distinct_dialog,
            .on_start_dialog = ordered_start_dialog, .on_rete_action = ordered_rete_action
        };
        uint32_t result = div_story_runtime_fire_event(&ordered_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &ctx);
        CHECK(result != DIV_OSI_RT_FIRE_OOM);
        CHECK(ctx.start_calls == 2 && ctx.rete_calls == 3);
        CHECK(ctx.flag_on_first == 0 && ctx.flag_on_second == 1);
        ordered_rt.has_story_db = false;
        div_story_runtime_free(&ordered_rt);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 2u }
        };
        static char strings[] = "\0Open\0Door_1\0StartDialog\0Dup Display Name\0dlg_dup";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("Open") },
            { .name_off = 1u + sizeof("Open") + sizeof("Door_1"),
              .arg0_off = 1u + sizeof("Open") + sizeof("Door_1") + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("Open") + sizeof("Door_1") + sizeof("StartDialog") + sizeof("Dup Display Name") }
        };
        static div_story_runtime_t test_rt;
        test_rt.pending_dialogs = calloc(DIV_STORY_MAX_PENDING_DIALOGS, sizeof(*test_rt.pending_dialogs));
        CHECK(test_rt.pending_dialogs != NULL);
        for (uint32_t i = 0u; i < DIV_STORY_MAX_PENDING_DIALOGS; ++i) {
            div_story_pending_dialog_t *entry = &test_rt.pending_dialogs[i];
            entry->world_instance_id = 100u + i; entry->npc_index = 1u;
            strcpy(entry->npc_name, "NPC_Dup"); strcpy(entry->dialog_name, "dlg_dup");
        }
        test_rt.pending_dialog_count = test_rt.pending_dialog_cap = DIV_STORY_MAX_PENDING_DIALOGS;
        test_rt.has_story_db = true;
        test_rt.story_db.rete_graph = nodes; test_rt.story_db.parsed_rete_count = 2u;
        test_rt.story_db.rete_actions = actions; test_rt.story_db.rete_action_count = 2u;
        test_rt.story_db.rete_action_strings = strings; test_rt.story_db.rete_action_strings_len = sizeof(strings);
        dispatch_log_t log = {0};
        const div_story_callbacks_t cbs = {
            .on_open_door = log_open, .on_resolve_dialog_target = resolve_dup_dialog,
            .on_start_dialog = log_start_dialog
        };
        uint32_t result = div_story_runtime_fire_event(&test_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &log);
        CHECK(result != DIV_OSI_RT_FIRE_OOM);
        CHECK(log.open_calls == 1 && log.startdlg_calls == 1);
        test_rt.has_story_db = false;
        div_story_runtime_free(&test_rt);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "NewHour" },
            { .id = 2u, .node_type = 7u, .action_offset = 0u, .action_count = 2u }
        };
        static char strings[] = "\0StartDialog\0Dup_2\0dlg_dup\0NPC_Up\0dlg_up";
        div_osiris_rete_action_t actions[] = {
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("Dup_2") },
            { .name_off = 1u, .arg0_off = 1u + sizeof("StartDialog") + sizeof("Dup_2") + sizeof("dlg_dup"),
              .arg1_off = 1u + sizeof("StartDialog") + sizeof("Dup_2") + sizeof("dlg_dup") + sizeof("NPC_Up") }
        };
        static div_story_runtime_t test_rt;
        test_rt.pending_dialogs = calloc(DIV_STORY_MAX_PENDING_DIALOGS, sizeof(*test_rt.pending_dialogs));
        CHECK(test_rt.pending_dialogs != NULL);
        for (uint32_t i = 0u; i < DIV_STORY_MAX_PENDING_DIALOGS; ++i) {
            div_story_pending_dialog_t *entry = &test_rt.pending_dialogs[i];
            if (i < 2u) {
                entry->npc_index = DIV_STORY_PENDING_UNRESOLVED_NPC;
                strcpy(entry->npc_name, i == 0u ? "NPC_Popped" : "NPC_Up");
                strcpy(entry->dialog_name, i == 0u ? "dlg_pop" : "dlg_up");
            } else {
                entry->world_instance_id = 100u + i; entry->npc_index = 1u;
                strcpy(entry->npc_name, "NPC_Dup"); strcpy(entry->dialog_name, "dlg_dup");
            }
        }
        test_rt.pending_dialog_count = test_rt.pending_dialog_cap = DIV_STORY_MAX_PENDING_DIALOGS;
        test_rt.has_story_db = true;
        test_rt.story_db.rete_graph = nodes; test_rt.story_db.parsed_rete_count = 2u;
        test_rt.story_db.rete_actions = actions; test_rt.story_db.rete_action_count = 2u;
        test_rt.story_db.rete_action_strings = strings; test_rt.story_db.rete_action_strings_len = sizeof(strings);
        pop_dialog_ctx_t ctx = { .rt = &test_rt };
        const div_story_callbacks_t cbs = {
            .on_resolve_dialog_target = resolve_pop_dialog, .on_start_dialog = pop_start_dialog
        };
        uint32_t result = div_story_runtime_fire_event(&test_rt, DIV_OSI_EV_NEW_HOUR, NULL, 0, 0, &cbs, &ctx);
        CHECK(result != DIV_OSI_RT_FIRE_OOM);
        CHECK(test_rt.pending_dialog_count == DIV_STORY_MAX_PENDING_DIALOGS - 1u);
        CHECK(test_rt.pending_dialogs[0].world_instance_id == 500u &&
              test_rt.pending_dialogs[0].npc_index == 9u &&
              strcmp(test_rt.pending_dialogs[0].npc_name, "NPC_Up") == 0);
        test_rt.has_story_db = false;
        div_story_runtime_free(&test_rt);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 1u, .name = "DB_Xp", .arity_kind = 2u, .target_id = 2u },
            { .id = 2u, .node_type = 7u, .action_name = "AwardXp" },
            { .id = 3u, .node_type = 1u, .name = "DB_Once", .arity_kind = 1u, .target_id = 4u },
            { .id = 4u, .node_type = 7u, .action_name = "AwardOnce" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 4u };
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        div_osi_rt_action_t acts[1];
        CHECK(ort != NULL);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DB_Xp", "Hero", 1, acts, 1u) == 1u);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DB_Xp", "Hero", 1, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DB_Xp", "Hero", 2, acts, 1u) == 1u);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DB_Xp", "Hero", 2, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DB_Once", NULL, 0, acts, 1u) == 1u);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DB_Once", NULL, 0, acts, 1u) == 0u);
        free(ort);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "ParamEv", .arity_kind = 2u, .target_id = 2u },
            { .id = 2u, .node_type = 7u, .action_name = "ParamRule" },
            { .id = 3u, .node_type = 2u, .name = "NullEv", .arity_kind = 1u, .target_id = 4u },
            { .id = 4u, .node_type = 7u, .action_name = "NullRule" },
            { .id = 5u, .node_type = 2u, .name = "SharedEv", .arity_kind = 1u, .target_id = 6u },
            { .id = 6u, .node_type = 7u, .action_name = "SharedNullRule" },
            { .id = 7u, .node_type = 2u, .name = "SharedEv", .arity_kind = 2u, .target_id = 8u },
            { .id = 8u, .node_type = 7u, .action_name = "SharedParamRule" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 8u };
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        div_osi_rt_action_t acts[1];
        CHECK(ort != NULL);
        CHECK(div_osiris_rt_fire_event_with_arity(ort, &graph, "ParamEv", 1u, NULL, 0, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event_with_arity(ort, &graph, "NullEv", 2u, NULL, 0, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event_with_arity(ort, &graph, "ParamEv", 2u, NULL, 0, acts, 1u) == 1u);
        CHECK(div_osiris_rt_fire_event_with_arity(ort, &graph, "NullEv", 1u, NULL, 0, acts, 1u) == 1u);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "NullEv", "Hero", 42, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "SharedEv", "Hero", 42, acts, 1u) == 1u);
        CHECK(strcmp(acts[0].action_name, "SharedParamRule") == 0);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "SharedEv", NULL, 0, acts, 1u) == 1u);
        CHECK(strcmp(acts[0].action_name, "SharedNullRule") == 0);
        free(ort);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "DanglingDirect", .target_id = 2u },
            { .id = 2u, .node_type = 5u, .left_id = 1u, .right_id = 999u, .target_id = 3u },
            { .id = 3u, .node_type = 7u, .action_name = "DirectAction" },
            { .id = 4u, .node_type = 2u, .name = "DanglingNested", .target_id = 5u },
            { .id = 5u, .node_type = 5u, .left_id = 4u, .right_id = 6u, .target_id = 7u },
            { .id = 6u, .node_type = 3u, .left_id = 999u },
            { .id = 7u, .node_type = 7u, .action_name = "NestedAction" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 7u };
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        div_osi_rt_action_t acts[1];
        CHECK(ort != NULL);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DanglingDirect", NULL, 0, acts, 1u) == 0u);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DanglingNested", NULL, 0, acts, 1u) == 0u);
        free(ort);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .arity_kind = 1u, .name = "NullEv" },
            { .id = 2u, .node_type = 2u, .arity_kind = 2u, .name = "ParamEv" },
            { .id = 3u, .node_type = 1u, .arity_kind = 2u, .name = "DB_Pop" },
            { .id = 4u, .node_type = 4u, .left_id = 1u, .right_id = 3u, .target_id = 6u },
            { .id = 5u, .node_type = 5u, .left_id = 1u, .right_id = 3u, .target_id = 7u },
            { .id = 6u, .node_type = 7u, .action_name = "And" },
            { .id = 7u, .node_type = 7u, .action_name = "NotAnd" },
            { .id = 8u, .node_type = 4u, .left_id = 2u, .right_id = 3u, .target_id = 6u },
            { .id = 9u, .node_type = 5u, .left_id = 2u, .right_id = 3u, .target_id = 7u }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 9u };
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        div_osi_rt_action_t acts[2];
        CHECK(ort != NULL);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "NullEv", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        CHECK(div_osiris_rt_assert_fact(ort, "DB_Pop", "Hero", 42));
        CHECK(div_osiris_rt_fire_event(ort, &graph, "NullEv", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "ParamEv", "Other", 7, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "ParamEv", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        free(ort);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Ev", .target_id = 3u },
            { .id = 2u, .node_type = 1u, .name = "UnsetFact" },
            { .id = 3u, .node_type = 6u, .name = "Opaque", .left_id = 1u, .right_id = 2u },
            { .id = 4u, .node_type = 5u, .left_id = 1u, .right_id = 3u, .target_id = 5u },
            { .id = 5u, .node_type = 7u, .action_name = "Rule" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 5u };
        div_osi_rt_action_t acts[1];
        for (uint32_t type = 3u; type <= 6u; type += 3u) {
            div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
            CHECK(ort != NULL);
            nodes[2].node_type = type;
            CHECK(div_osiris_rt_fire_event(ort, &graph, "Ev", NULL, 0, acts, 1u) == 1u);
            CHECK(div_osiris_rt_fire_event(ort, &graph, "UnsetFact", NULL, 0, acts, 1u) != DIV_OSI_RT_FIRE_OOM);
            CHECK(div_osiris_rt_fire_event(ort, &graph, "Ev", NULL, 0, acts, 1u) == 0u);
            free(ort);
        }
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Ev", .target_id = 3u },
            { .id = 2u, .node_type = 1u, .name = "DB_Blocked" },
            { .id = 3u, .node_type = 5u, .left_id = 1u, .right_id = 2u, .target_id = 4u },
            { .id = 4u, .node_type = 7u, .action_name = "NotAnd" },
            { .id = 5u, .node_type = 2u, .name = "Ev", .target_id = 6u },
            { .id = 6u, .node_type = 4u, .left_id = 5u, .right_id = 2u, .target_id = 7u },
            { .id = 7u, .node_type = 7u, .action_name = "And" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 7u };
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        div_osiris_runtime_t *dst = calloc(1u, sizeof(*dst));
        div_osi_rt_action_t acts[2];
        CHECK(ort != NULL && dst != NULL);
        nodes[1].arity_kind = 1u;
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DB_Blocked", "Hero", 42, acts, 2u) == 0u);
        CHECK(ort->fact_count == 0u);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DB_Blocked", NULL, 0, acts, 2u) != DIV_OSI_RT_FIRE_OOM);
        CHECK(ort->fact_count == 1u && ort->facts[0].active == 2u &&
              ort->facts[0].sarg0_len == 0u && ort->facts[0].iarg0 == 0);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "Ev", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        nodes[1].arity_kind = 0u;
        CHECK(div_osiris_rt_fire_event(ort, &graph, "Ev", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        nodes[1].arity_kind = 2u;
        CHECK(div_osiris_rt_fire_event(ort, &graph, "Ev", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DB_Blocked", "", 0, acts, 2u) != DIV_OSI_RT_FIRE_OOM);
        CHECK(ort->fact_count == 2u && ort->facts[1].active == 3u);
        size_t size = 0u, written = 0u;
        CHECK(div_osiris_rt_serialize(ort, NULL, 0u, &size) == DIV_OK);
        uint8_t *serialized = malloc(size);
        CHECK(serialized != NULL);
        CHECK(div_osiris_rt_serialize(ort, serialized, size, &written) == DIV_OK && written == size);
        CHECK(div_osiris_rt_deserialize(dst, serialized, size) == DIV_OK);
        CHECK(dst->fact_count == 2u && dst->facts[0].active == 2u && dst->facts[1].active == 3u);
        CHECK(div_osiris_rt_deserialize_v1(NULL, serialized, size) != DIV_OK);
        serialized[24u + 85u] = 0u;
        CHECK(div_osiris_rt_deserialize_v1(NULL, serialized, size) != DIV_OK);
        serialized[24u] = 0u;
        serialized[24u + 85u] = 3u;
        CHECK(div_osiris_rt_deserialize_v1(NULL, serialized, size) != DIV_OK);
        dst->facts[0].active = 0u;
        nodes[1].arity_kind = 1u;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        /* A direct parameterized assertion must not activate a nullary DB. */
        memset(dst, 0, sizeof(*dst));
        strcpy(nodes[1].name, "DB_Direct");
        CHECK(div_osiris_rt_assert_fact(dst, "DB_Direct", "Hero", 42));
        CHECK(dst->fact_count == 1u && dst->facts[0].active == 3u);
        for (uint8_t arity = 0u; arity <= 2u; ++arity) {
            nodes[1].arity_kind = arity;
            CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
            CHECK(strcmp(acts[0].action_name, arity == 1u ? "NotAnd" : "And") == 0);
        }
        /* Simulate a legacy serialized parameterized fact. */
        dst->facts[0].sarg0_off = 0u;
        CHECK(div_osiris_rt_serialize(dst, serialized, size, &written) == DIV_OK);
        CHECK(div_osiris_rt_deserialize_v1(NULL, serialized, written) != DIV_OK);
        serialized[24u] = 1u;
        CHECK(div_osiris_rt_deserialize_v1(NULL, serialized, written) == DIV_OK);
        CHECK(div_osiris_rt_deserialize(dst, serialized, written) == DIV_OK);
        nodes[1].arity_kind = 1u;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Other", 99, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        uint32_t legacy_count = dst->fact_count;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "DB_Direct", "Other", 99, acts, 2u) != DIV_OSI_RT_FIRE_OOM);
        CHECK(dst->fact_count == legacy_count);

        memset(dst, 0, sizeof(*dst));
        strcpy(nodes[1].name, "DB_Upgrade");
        nodes[1].arity_kind = 2u;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "DB_Upgrade", "", 0, acts, 2u) != DIV_OSI_RT_FIRE_OOM);
        CHECK(dst->fact_count == 1u && dst->facts[0].active == 3u);
        CHECK(div_osiris_rt_assert_fact(dst, "DB_Upgrade", NULL, 0));
        CHECK(dst->fact_count == 1u && dst->facts[0].active == 1u);
        nodes[1].arity_kind = 1u;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        CHECK(div_osiris_rt_fire_event(dst, &graph, "DB_Upgrade", NULL, 0, acts, 2u) != DIV_OSI_RT_FIRE_OOM);
        CHECK(dst->fact_count == 1u);

        memset(dst, 0, sizeof(*dst));
        strcpy(nodes[1].name, "SharedDB");
        nodes[1].arity_kind = 1u;
        div_osiris_rete_node_t shared_nodes[8];
        memcpy(shared_nodes, nodes, sizeof(nodes));
        shared_nodes[7] = (div_osiris_rete_node_t){ .id = 8u, .node_type = 1u,
                                                    .name = "SharedDB", .arity_kind = 2u };
        graph.rete_graph = shared_nodes;
        graph.parsed_rete_count = 8u;
        CHECK(div_osiris_rt_assert_fact(dst, "SharedDB", "Hero", 42));
        dst->facts[0].sarg0_off = 0u; /* Legacy saves carry only the digest. */
        CHECK(div_osiris_rt_serialize(dst, serialized, size, &written) == DIV_OK);
        serialized[24u] = 1u;
        CHECK(div_osiris_rt_deserialize_v1(NULL, serialized, written) == DIV_OK);
        CHECK(div_osiris_rt_deserialize(dst, serialized, written) == DIV_OK);
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        shared_nodes[1].arity_kind = 2u;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        shared_nodes[1].arity_kind = 1u;
        memset(dst, 0, sizeof(*dst));
        /* A parameterized source must not trigger the nullary source's rule. */
        shared_nodes[1].target_id = 7u;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "SharedDB", "Hero", 42, acts, 2u) == 0u);
        CHECK(dst->fact_count == 1u && dst->facts[0].active == 3u);
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        shared_nodes[1].target_id = 0u;
        memset(dst, 0, sizeof(*dst));
        CHECK(div_osiris_rt_fire_event(dst, &graph, "SharedDB", NULL, 0, acts, 2u) != DIV_OSI_RT_FIRE_OOM);
        CHECK(dst->fact_count == 1u && dst->facts[0].active == 2u);
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        shared_nodes[1].arity_kind = 2u;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        CHECK(div_osiris_rt_fire_event_with_arity(dst, &graph, "SharedDB", 2u, NULL, 0, acts, 2u) != DIV_OSI_RT_FIRE_OOM);
        CHECK(dst->fact_count == 2u && dst->facts[1].active == 3u);
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        /* Change the parameterized empty tuple into a conflicting legacy fact. */
        CHECK(div_osiris_rt_serialize(dst, serialized, size, &written) == DIV_OK);
        serialized[24u + 85u] = 1u;
        CHECK(div_osiris_rt_deserialize(ort, serialized, written) != DIV_OK);
        serialized[24u] = 1u;
        serialized[24u + 85u] = 2u;
        CHECK(div_osiris_rt_deserialize(ort, serialized, written) != DIV_OK);
        CHECK(dst->fact_count == 2u && dst->facts[0].active == 2u && dst->facts[1].active == 3u);
        shared_nodes[1].arity_kind = 2u;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", NULL, 0, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        shared_nodes[1].arity_kind = 1u;
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "And") == 0);
        memset(dst, 0, sizeof(*dst));
        CHECK(div_osiris_rt_fire_event(dst, &graph, "SharedDB", "", 0, acts, 2u) != DIV_OSI_RT_FIRE_OOM);
        CHECK(dst->fact_count == 1u && dst->facts[0].active == 3u);
        CHECK(div_osiris_rt_fire_event(dst, &graph, "Ev", "Hero", 42, acts, 2u) == 1u);
        CHECK(strcmp(acts[0].action_name, "NotAnd") == 0);
        memset(dst, 0, sizeof(*dst));
        CHECK(div_osiris_rt_fire_event_with_arity(dst, &graph, "SharedDB", 1u, "Hero", 42, acts, 2u) == 0u);
        CHECK(dst->fact_count == 0u);
        free(serialized);
        free(dst);
        free(ort);
    }

    {
        const uint32_t depth = DIV_OSI_RT_MAX_STEPS + 8u;
        div_osiris_rete_node_t *nodes = calloc((size_t)depth + 3u, sizeof(*nodes));
        div_osiris_runtime_t *ort = calloc(1u, sizeof(*ort));
        CHECK(nodes != NULL && ort != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 1u, .name = "DeepDB" };
        for (uint32_t i = 0u; i < depth; ++i)
            nodes[i + 1u] = (div_osiris_rete_node_t){ .id = i + 2u, .node_type = 3u, .left_id = i + 1u };
        nodes[depth + 1u] = (div_osiris_rete_node_t){ .id = depth + 2u, .node_type = 2u,
            .name = "DeepDB", .target_id = depth + 3u };
        nodes[depth + 2u] = (div_osiris_rete_node_t){ .id = depth + 3u, .node_type = 7u,
            .left_id = depth + 1u, .action_name = "DeepRule" };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = depth + 3u };
        ort->active_node_marks[0] = 0x80u;
        CHECK(div_osiris_rt_fire_event(ort, &graph, "DeepDB", NULL, 0, NULL, 0u) == DIV_OSI_RT_FIRE_OOM);
        CHECK(!div_osiris_rt_has_fact(ort, "DeepDB"));
        CHECK(ort->active_node_marks[0] == 0x80u);
        free(ort);
        free(nodes);
    }

    div_story_runtime_free(&rt);
    free(b.data);
    divinity_final();
    puts("test_osiris_rete_vm: OK");
    return 0;
}
