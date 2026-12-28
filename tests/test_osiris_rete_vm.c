/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/osiris.h"
#include "div_story_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "CHECK failed at line %d: %s\n", __LINE__, #expr); abort(); } } while (0)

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

    /* Dummy RETE bytes between funcs and goals */
    put_u32(b, 0x11223344u);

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
    put_u8(b, 1u); put_u32(b, 0u); put_u32(b, 0u); /* RETE preamble */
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

    put_u32(b, 1u); put_u32(b, 1u); put_xstr(b, "ProcGoal");
    put_u8(b, 0u); put_u32(b, 0u); put_u32(b, 0u); put_u8(b, 0u);
    put_u32(b, 0u); put_u32(b, 0u); put_u32(b, 0u); /* init, exit, trailer */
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

int main(void)
{
    divinity_init();
    CHECK(div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_CLASSIC, 1u) == DIV_OK);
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
    div_story_runtime_t rt = {0};
    rt.story_db = db;
    rt.has_story_db = true;
    cb_log_t log = {0};
    div_story_callbacks_t cbs = {
        .on_set_hp = cb_hp, .on_start_dialog = cb_dlg,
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
        div_story_runtime_t art = {0};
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
            { .id = 2u, .node_type = 7u, .action_name = "SetHitpoints" }
        };
        div_story_runtime_t bridge = {0};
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
        div_story_runtime_t bridge = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort;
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
        div_osiris_rt_set_flag(&ort, "QUEST_FLAG_SYN", 7);
        CHECK(div_osiris_rt_get_flag(&ort, "quest_flag_syn", &fval) && fval == 7);
        div_osiris_rt_set_default_dialog(&ort, "NPC_Hero", "DLG_Updated");
        const char *dd = div_osiris_rt_get_default_dialog(&ort, "npc_hero");
        CHECK(dd != NULL && strcmp(dd, "DLG_Updated") == 0);
        CHECK(div_osiris_rt_has_fact(&ort, "NewHour"));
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
        div_osiris_runtime_t ort = {0};
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 1u);
        (void)div_osiris_rt_assert_fact(&ort, "Fact", NULL, 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Event", NULL, 0, NULL, 0) == 0u);
    }

    /* Positive pass-through activation precedes negation. */
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .target_id = 2u, .name = "Go" },
            { .id = 2u, .node_type = 2u, .target_id = 3u, .name = "Other" },
            { .id = 3u, .node_type = 3u },
            { .id = 4u, .node_type = 5u, .left_id = 1u, .right_id = 3u, .target_id = 5u },
            { .id = 5u, .node_type = 7u, .action_name = "Blocked" }
        };
        div_osiris_story_db_t graph = { .parsed_rete_count = 5u, .rete_graph = nodes };
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Trigger", NULL, 0, NULL, 0) == 0u);
    }
    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "Known" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 1u };
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fanout", NULL, 0, NULL, 0) <= DIV_OSI_RT_MAX_STEPS);
        CHECK(ort.total_steps <= DIV_OSI_RT_MAX_STEPS);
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
        div_osiris_runtime_t ort = {0};
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Start", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Other", NULL, 0, NULL, 0) == 2u);
        div_osiris_rt_set_flag(&ort, "Flag", 1);
        CHECK(div_osiris_rt_assert_fact(&ort, "Fact", NULL, 0));
        div_osiris_rt_init(&ort);
        CHECK(ort.fact_count == 0u && ort.flag_count == 0u && ort.total_steps == 0u);
        CHECK(!div_osiris_rt_has_fact(&ort, "Fact"));
    }

    {
        const char *long_pred_a = "123456789012345678901234567890123456789012345678abcdefghijkl";
        const char *long_pred_b = "123456789012345678901234567890123456789012345678abcdefghijkm";
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0}; div_osi_rt_action_t acts[1];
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
        div_osiris_runtime_t ort = {0}; div_osi_rt_action_t acts[1];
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
        div_osiris_runtime_t ort = {0}; div_osi_rt_action_t acts[1];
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0}; div_osi_rt_action_t acts[1];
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
        div_osi_rt_action_t acts[1];
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Fan", NULL, 0, acts, 1u) == 0u);
        free(nodes);
    }

    {
        enum { NODE_COUNT = 4u + 4095u };
        div_osiris_rete_node_t *nodes = calloc(NODE_COUNT, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "Ev", .target_id = 2u };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 3u, .target_id = 3u };
        nodes[2] = (div_osiris_rete_node_t){ .id = 3u, .node_type = 7u, .action_name = "TargetWon" };
        nodes[3] = (div_osiris_rete_node_t){ .id = 4u, .node_type = 1u, .name = "Never" };
        for (uint32_t i = 0u; i < 4095u; ++i) {
            nodes[4u + i] = (div_osiris_rete_node_t){ .id = 5u + i, .node_type = 4u,
                .left_id = 1u, .right_id = 4u };
        }
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = NODE_COUNT };
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "Ev", NULL, 0, NULL, 0) == 0u && ort.total_steps == 2u);
    }

    {
        enum { NODE_COUNT = 5u + 4096u };
        div_osiris_rete_node_t *nodes = calloc(NODE_COUNT, sizeof(*nodes));
        CHECK(nodes != NULL);
        nodes[0] = (div_osiris_rete_node_t){ .id = 1u, .node_type = 2u, .name = "Burst", .target_id = 3u };
        nodes[1] = (div_osiris_rete_node_t){ .id = 2u, .node_type = 2u, .name = "Burst", .target_id = 6u };
        nodes[2] = (div_osiris_rete_node_t){ .id = 3u, .node_type = 5u, .right_id = 5u, .target_id = 4u };
        nodes[3] = (div_osiris_rete_node_t){ .id = 4u, .node_type = 7u, .action_name = "EarlyNotAnd" };
        nodes[4] = (div_osiris_rete_node_t){ .id = 5u, .node_type = 1u, .name = "Never" };
        for (uint32_t i = 0u; i < 4096u; ++i)
            nodes[5u + i] = (div_osiris_rete_node_t){ .id = 6u + i, .node_type = 3u,
                .target_id = i + 1u < 4096u ? 7u + i : 0u };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = NODE_COUNT };
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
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
        div_osiris_runtime_t ort = {0};
        div_osi_rt_action_t acts[1];
        (void)div_osiris_rt_fire_event(&ort, &graph, "SavedFact", NULL, 0, NULL, 0);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "NegDia", NULL, 0, acts, 1u) == 1u &&
              strcmp(acts[0].action_name, "SavedRule") == 0);
        free(nodes);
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
        div_osiris_runtime_t ort = {0};
        div_osi_rt_action_t action;
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "SubProc", NULL, 0, NULL, 0) == 0u);
        CHECK(div_osiris_rt_fire_event(&ort, &graph, "EvStart", NULL, 0, &action, 1u) == 1u);
        CHECK(strcmp(action.action_name, "ProcAction") == 0);
        div_story000_db_free(&graph);
    }

    {
        div_osiris_rete_node_t nodes[] = {
            { .id = 1u, .node_type = 2u, .name = "RouteStart", .target_id = 2u },
            { .id = 2u, .node_type = 1u, .name = "RouteDB", .target_id = 3u },
            { .id = 3u, .node_type = 7u, .action_name = "RouteAction" }
        };
        div_osiris_story_db_t graph = { .rete_graph = nodes, .parsed_rete_count = 3u };
        div_osiris_runtime_t ort = {0};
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
            div_osiris_runtime_t ort = {0};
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
        div_osiris_rt_set_flag(ort, long_a, 11);
        div_osiris_rt_set_flag(ort, long_b, 22);
        div_osiris_rt_set_flag(ort, long_a, 33);
        div_osiris_rt_set_flag(ort, long_b, 44);
        int32_t value = 0;
        CHECK(ort->flag_count == 2u);
        CHECK(div_osiris_rt_get_flag(ort, long_a, &value) && value == 33);
        CHECK(div_osiris_rt_get_flag(ort, long_b, &value) && value == 44);
        CHECK(div_osiris_rt_get_flag(ort, upper_a, &value) && value == 33);
        div_osiris_rt_set_default_dialog(ort, long_a, "First");
        div_osiris_rt_set_default_dialog(ort, long_b, "Second");
        div_osiris_rt_set_default_dialog(ort, long_a, dialog);
        div_osiris_rt_set_default_dialog(ort, long_b, "Updated");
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
        div_osiris_rt_set_flag(ort, k200a, 1);
        div_osiris_rt_set_flag(ort, k200b, 2);
        div_osiris_rt_set_flag(ort, k200a, 3);
        CHECK(ort->flag_count == 4u);
        CHECK(div_osiris_rt_get_flag(ort, k200a, &value) && value == 3);
        CHECK(div_osiris_rt_get_flag(ort, k200b, &value) && value == 2);
        CHECK(div_osiris_rt_assert_fact(ort, k200a, k200b, 42));
        CHECK(div_osiris_rt_has_fact(ort, k200a));
        div_osiris_rt_set_default_dialog(ort, k200a, dlg70);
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
        free(ort);
    }

    div_story_runtime_free(&rt);
    free(b.data);
    divinity_final();
    puts("test_osiris_rete_vm: OK");
    return 0;
}
