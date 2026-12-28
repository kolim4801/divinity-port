/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIV_STORY_RUNTIME_H
#define DIV_STORY_RUNTIME_H

#include "divinity/abi.h"
#include "divinity/formats.h"
#include "divinity/osiris.h"
#include "div_osiris_runtime.h"

#define DIV_STORY_MAX_QUESTS 16u

enum { DIV_QUEST_INACTIVE = 0, DIV_QUEST_ACTIVE = 1, DIV_QUEST_COMPLETED = 2 };
enum { DIV_DLG_EFF_CLOSE = 0, DIV_DLG_EFF_NEXT = 1, DIV_DLG_EFF_HEAL = 2,
       DIV_DLG_EFF_GIVE_POTION = 3, DIV_DLG_EFF_UNLOCK_DK = 4,
       DIV_DLG_EFF_COMPLETE_QUEST = 5 };

typedef struct { uint32_t id; char title[96]; char description[256]; char reward[96]; int32_t morality; uint8_t state; } div_story_quest_t;
typedef struct { char text[128]; uint32_t osiris_fact_id; uint32_t quest_id; uint32_t next_stage; uint8_t effect; uint32_t node_gidx; uint32_t dialog_id; bool is_dd1; bool is_page_turn; uint32_t choice_page; } div_story_dialog_choice_t;
typedef struct { char speaker[64]; char body[320]; div_story_dialog_choice_t choices[5]; uint32_t choice_count; uint32_t voice_cue_id; uint32_t dialog_id; } div_story_dialog_t;
typedef struct {
    char speaker[64];
    char filename[64];
    char (*npc_lines)[240];
    uint32_t npc_line_count;
    uint32_t npc_line_cap;
    char (*hero_choices)[128];
    uint8_t *hero_reply_stage;
    uint32_t hero_choice_count;
    uint32_t hero_choice_cap;
} div_story_bd_dialog_t;
typedef struct {
    void (*on_set_hp)(void *user, const char *npc_name, int32_t hp);
    void (*on_resurrect)(void *user, const char *npc_name);
    void (*on_set_trader)(void *user, const char *npc_name, const char *table_name, int32_t buy_pct, int32_t sell_pct, int32_t gold);
    void (*on_quest_update)(void *user, const char *quest_name, int32_t status);
    void (*on_add_xp)(void *user, int32_t xp);
    void (*on_teleport)(void *user, const char *target_name);
    void (*on_start_dialog)(void *user, const char *npc_name, const char *dialog_name);
    void (*on_set_enemy)(void *user, const char *npc_name, const char *alignment);
    void (*on_play_movie)(void *user, const char *movie_name);
    void (*on_open_door)(void *user, const char *obj_name);
    void (*on_set_flag)(void *user, const char *flag_name, int32_t val);
    void (*on_rete_action)(void *user, const char *action_name);
} div_story_callbacks_t;

typedef struct {
    uint32_t compiled_func_count, compiled_rete_count;
    bool has_story_db;
    div_osiris_story_db_t story_db;
    div_osiris_runtime_t osiris_rt;
    uint32_t init_calls_dispatched;
    uint32_t events_dispatched;
    bool has_dd1_dialogs;
    bool current_dd1_open;
    uint32_t current_dd1_dialog_id, current_dd1_node_gidx, dd1_choice_page;
    uint32_t bd_choice_page;
    div_dd1_dialog_ids_t dd1_ids;
    div_dd1_dialog_txt_t dd1_txt;
    div_dd1_dialogs_div_t dd1_div;
    uint64_t dd1_flags[32];
    div_story_quest_t *all_quests;
    uint32_t all_quest_count, all_quest_cap;
    div_story_bd_dialog_t *all_bd_dialogs;
    uint32_t all_bd_dialog_count, all_bd_dialog_cap;
    div_text_cmp_t text_table;
    uint32_t osiris_string_count;
    uint32_t dialog_id_count;
    div_story_quest_t quests[DIV_STORY_MAX_QUESTS];
    uint32_t quest_count;
    uint32_t next_quest_id;
    uint32_t kill_quest_id;
    uint32_t kill_enemy_kind;
    bool kill_enemy_exact;
    uint32_t osiris_rules_executed;
    uint32_t osiris_goals_completed;
    char hint_lines[8][128];
    uint32_t hint_count;
    char npc_dlg_names[8][64];
    uint32_t npc_dlg_count;
    div_story_bd_dialog_t bd_dialogs[8];
    uint32_t bd_dialog_count;
} div_story_runtime_t;

/* The caller must initialize divinity and Ada before initializing this runtime. */
div_status_t div_story_runtime_init(div_story_runtime_t *rt, const char *data_dir, bool is_bd);
bool div_story_runtime_build_dd1_tree(div_story_runtime_t *rt, uint32_t dialog_id, uint32_t node_gidx, div_story_dialog_t *out_dlg);
void div_story_runtime_set_dd1_flag(div_story_runtime_t *rt, uint32_t flag_id, bool value);
bool div_story_runtime_get_dd1_flag(const div_story_runtime_t *rt, uint32_t flag_id);
void div_story_runtime_build_dialog(div_story_runtime_t *rt, bool is_bd, uint32_t npc_index, uint32_t stage, div_story_dialog_t *out_dlg);
void div_story_runtime_build_dialog_for_npc(div_story_runtime_t *rt, bool is_bd, const char *npc_name, uint32_t npc_index, uint32_t stage, div_story_dialog_t *out_dlg);
uint32_t div_story_runtime_journal_count(const div_story_runtime_t *rt);
const div_story_quest_t *div_story_runtime_journal_get(const div_story_runtime_t *rt, uint32_t index);
div_status_t div_story_runtime_choose(div_story_runtime_t *rt, const div_story_dialog_choice_t *choice, char *out_msg, size_t msg_cap);
void div_story_runtime_on_enemy_killed(div_story_runtime_t *rt, uint32_t enemy_kind);
uint32_t div_story_runtime_execute_init_goals(div_story_runtime_t *rt, const div_story_callbacks_t *cbs, void *user);
uint32_t div_story_runtime_fire_event(div_story_runtime_t *rt, div_osiris_engine_event_t ev,
                                      const char *subject, int32_t arg0, int32_t arg1,
                                      const div_story_callbacks_t *cbs, void *user);
const div_osiris_npc_dialog_bind_t *div_story_runtime_find_npc_dialog(const div_story_runtime_t *rt, const char *npc_name);
const div_osiris_trade_bind_t *div_story_runtime_find_trader(const div_story_runtime_t *rt, const char *npc_name);
uint32_t div_story_runtime_completed_count(const div_story_runtime_t *rt);
void div_story_runtime_free(div_story_runtime_t *rt);
#endif
