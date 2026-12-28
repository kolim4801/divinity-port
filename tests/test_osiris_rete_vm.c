/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/osiris.h"
#include "div_story_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "CHECK failed at line %d: %s\n", __LINE__, #expr); abort(); } } while (0)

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

static void build_synthetic_story(buf_t *b)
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

typedef struct {
    int hp_calls, dlg_calls, tr_calls, quest_calls, flag_calls;
    int last_hp, last_gold, last_qstat;
} cb_log_t;

static void cb_hp(void *u, const char *n, int32_t hp) { cb_log_t *l = u; (void)n; l->hp_calls++; l->last_hp = hp; }
static void cb_dlg(void *u, const char *n, const char *d) { cb_log_t *l = u; (void)n; (void)d; l->dlg_calls++; }
static void cb_tr(void *u, const char *n, const char *t, int32_t b, int32_t s, int32_t g) {
    cb_log_t *l = u; (void)n; (void)t; (void)b; (void)s; l->tr_calls++; l->last_gold = g;
}
static void cb_q(void *u, const char *q, int32_t st) { cb_log_t *l = u; (void)q; l->quest_calls++; l->last_qstat = st; }
static void cb_flag(void *u, const char *f, int32_t v) { cb_log_t *l = u; (void)f; (void)v; l->flag_calls++; }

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
        .on_set_trader = cb_tr, .on_quest_update = cb_q, .on_set_flag = cb_flag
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
        /* Now NewHour fires -> AND fires UpdateTime rule! */
        uint32_t nf = div_osiris_rt_fire_event(&ort, &rdb, "NewHour", NULL, 13, acts, 8);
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

    div_story_runtime_free(&rt);
    free(b.data);
    divinity_final();
    puts("test_osiris_rete_vm: OK");
    return 0;
}
