/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/osiris.h"
#include "div_story_runtime.h"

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

int main(void)
{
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
