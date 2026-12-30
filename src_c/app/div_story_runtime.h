/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIV_STORY_RUNTIME_H
#define DIV_STORY_RUNTIME_H

#include "divinity/abi.h"
#include "divinity/formats.h"
#include "divinity/osiris.h"
#include "div_osiris_runtime.h"

#define DIV_STORY_MAX_PENDING_EFFECTS 4096u
#define DIV_STORY_MAX_LOADED_EFFECT_TARGETS 256u
#define DIV_STORY_MAX_TIMERS 64u
/* DD1 (!is_bd) campaign-global retail targets, including doors and actors; rejected for BD. */
#define DIV_STORY_EFFECT_ANY_MAP 6u

typedef enum { DIV_STORY_EFFECT_SET_HP = 1u, DIV_STORY_EFFECT_SET_ENEMY = 2u,
    DIV_STORY_EFFECT_OPEN_DOOR = 3u, DIV_STORY_EFFECT_SET_TRADER = 4u,
    DIV_STORY_EFFECT_RESURRECT = 5u } div_story_effect_kind_t;
typedef struct {
    uint8_t kind;
    uint32_t map_id;
    uint64_t world_instance_id;
    int32_t value;
} div_story_pending_effect_t;

#define DIV_STORY_MAX_QUESTS 16u
#define DIV_STORY_MAX_ALIASES 1024u
#define DIV_STORY_MAX_PENDING_DIALOGS 65536u /* Bounded FIFO queue cap (matches DIVS1 v9/v10 limit); pushing a new distinct entry at capacity evicts the oldest unread entry. */
#define DIV_STORY_PENDING_UNRESOLVED_NPC UINT32_MAX

enum { DIV_QUEST_INACTIVE = 0, DIV_QUEST_ACTIVE = 1, DIV_QUEST_COMPLETED = 2 };
enum { DIV_DLG_EFF_CLOSE = 0, DIV_DLG_EFF_NEXT = 1, DIV_DLG_EFF_HEAL = 2,
       DIV_DLG_EFF_GIVE_POTION = 3, DIV_DLG_EFF_UNLOCK_DK = 4,
       DIV_DLG_EFF_COMPLETE_QUEST = 5 };

typedef struct { uint32_t id; char title[96]; char description[256]; char reward[96]; int32_t morality; uint8_t state; } div_story_quest_t;
typedef struct { char text[128]; uint32_t osiris_fact_id; uint32_t quest_id; uint32_t next_stage; uint8_t effect; uint32_t node_gidx; uint32_t dialog_id; bool is_dd1; bool is_page_turn; uint32_t choice_page; } div_story_dialog_choice_t;
typedef struct { char speaker[64]; char body[320]; div_story_dialog_choice_t choices[5]; uint32_t choice_count; uint32_t voice_cue_id; char voice_cue_name[64]; uint32_t dialog_id; } div_story_dialog_t;
typedef struct {
    uint32_t map_id;
    uint32_t entity_id;
    uint64_t world_instance_id;
    uint32_t npc_index;
    char osiris_name[512];
} div_story_alias_t;
typedef struct {
    uint32_t map_id;
    uint32_t entity_id;
    uint64_t world_instance_id;
    uint32_t npc_index;
    char npc_name[512];
    char dialog_name[64];
} div_story_pending_dialog_t;
typedef struct {
    char speaker[64];
    char filename[64];
    uint32_t act_id;
    int32_t dlg_id;
    char (*npc_lines)[240];
    char (*npc_voice_names)[48];
    uint32_t npc_line_count;
    uint32_t npc_line_cap;
    char (*hero_choices)[128];
    uint8_t *hero_reply_stage;
    uint32_t hero_choice_count;
    uint32_t hero_choice_cap;
} div_story_bd_dialog_t;
typedef struct {
    uint32_t map_id;
    uint64_t world_instance_id;
} div_story_effect_target_t;

typedef struct {
    char name[64];
    double remaining;
    bool active;
} div_story_timer_t;

typedef struct {
    void (*on_set_hp)(void *user, const char *npc_name, int32_t hp);
    void (*on_resurrect)(void *user, const char *npc_name);
    void (*on_set_trader)(void *user, const char *npc_name, const char *table_name, int32_t buy_pct, int32_t sell_pct, int32_t gold);
    void (*on_quest_update)(void *user, const char *quest_name, int32_t status);
    void (*on_add_xp)(void *user, int32_t xp);
    void (*on_teleport)(void *user, const char *target_name);
    void (*on_start_dialog)(void *user, const char *npc_name, const char *dialog_name);
    bool (*on_resolve_dialog_target)(void *user, const char *npc_name, const char *dialog_name,
                                     uint32_t *out_map_id, uint32_t *out_entity_id,
                                     uint64_t *out_world_instance_id, uint32_t *out_npc_index,
                                     bool *out_active, bool *out_needs_alias);
    void (*on_set_default_dialog)(void *user, const char *npc_name, const char *dialog_name);
    void (*on_set_enemy)(void *user, const char *npc_name, const char *alignment);
    void (*on_play_movie)(void *user, const char *movie_name);
    void (*on_open_door)(void *user, const char *obj_name);
    void (*on_set_flag)(void *user, const char *flag_name, int32_t val);
    void (*on_rete_action)(void *user, const char *action_name);
    void (*on_open_loaded_door)(void *user, const char *obj_name);
    uint32_t (*on_collect_effect_targets)(void *user, uint8_t kind, const char *target_name,
                                          uint32_t *out_loaded_ids, uint32_t max_loaded_ids,
                                          uint32_t *out_loaded_count,
                                          div_story_effect_target_t *out_unloaded, uint32_t max_unloaded);
    void (*on_apply_loaded_effect)(void *user, uint8_t kind, const uint32_t *loaded_ids,
                                   uint32_t loaded_count, int32_t value);
    /* Optional read-only relational RETE builtin query handler; user is its context. */
    div_osi_rt_builtin_query_fn on_builtin_query;
    void (*on_give_item)(void *user, const char *npc_name, const char *item_name, int32_t qty);
    void (*on_take_item)(void *user, const char *npc_name, const char *item_name, int32_t qty);
    void (*on_add_gold)(void *user, int32_t amount);
    void (*on_lock_door)(void *user, const char *obj_name, bool locked);
    void (*on_close_door)(void *user, const char *obj_name);
    void (*on_kill_actor)(void *user, const char *npc_name);
    void (*on_move_actor)(void *user, const char *npc_name, const char *loc_name);
    void (*on_destroy_object)(void *user, const char *obj_name);
    void (*on_play_sound)(void *user, const char *sound_name);
    void (*on_party_change)(void *user, const char *npc_name, bool joined);
    void (*on_set_reputation)(void *user, int32_t amount, bool delta);
    void (*on_open_trade)(void *user, const char *npc_name);
    void (*on_change_map)(void *user, uint32_t map_or_act);
} div_story_callbacks_t;

typedef struct {
    uint32_t compiled_func_count, compiled_rete_count;
    uint32_t init_meta_count;
    uint32_t init_meta_a[256];
    uint32_t init_meta_b[256];
    bool has_story_db;
    div_osiris_story_db_t story_db;
    div_osiris_runtime_t osiris_rt;
    uint32_t init_calls_dispatched;
    uint32_t events_dispatched;
    bool has_dd1_dialogs;
    bool is_bd;
    bool current_dd1_open;
    uint32_t current_dd1_dialog_id, current_dd1_node_gidx, dd1_choice_page;
    uint32_t bd_choice_page;
    char current_dialog_name[64];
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
    div_story_alias_t *aliases;
    uint32_t alias_count;
    uint32_t alias_cap;
    div_story_pending_dialog_t *pending_dialogs;
    uint32_t pending_dialog_count;
    uint32_t pending_dialog_cap;
    uint64_t pending_dialog_gen;
    div_story_pending_effect_t *pending_effects;
    uint32_t pending_effect_count;
    uint32_t pending_effect_cap;
    void *active_effect_plans;
    div_story_timer_t timers[DIV_STORY_MAX_TIMERS];
    bool is_bd_story_loaded;
} div_story_runtime_t;

/* The caller must initialize divinity and Ada before initializing this runtime. */
div_status_t div_story_runtime_init(div_story_runtime_t *rt, const char *data_dir, bool is_bd);
/* Loads story assets into *rt without mutating Ada VM state; call div_story_runtime_sync_ada() to commit. */
div_status_t div_story_runtime_load(div_story_runtime_t *rt, const char *data_dir, bool is_bd);
bool div_story_runtime_reload_bd_act_story(div_story_runtime_t *rt, const char *data_dir, uint32_t act);
bool div_story_runtime_start_timer(div_story_runtime_t *rt, const char *name, float seconds);
/* Returns the number of timers that expired during this tick. */
uint32_t div_story_runtime_tick_timers(div_story_runtime_t *rt, float dt, const div_story_callbacks_t *cbs, void *user);
void div_story_runtime_sync_ada(const div_story_runtime_t *rt);
bool div_story_runtime_build_dd1_tree(div_story_runtime_t *rt, uint32_t dialog_id, uint32_t node_gidx, div_story_dialog_t *out_dlg);
void div_story_runtime_set_dd1_flag(div_story_runtime_t *rt, uint32_t flag_id, bool value);
bool div_story_runtime_get_dd1_flag(const div_story_runtime_t *rt, uint32_t flag_id);
void div_story_runtime_build_dialog(div_story_runtime_t *rt, bool is_bd, uint32_t npc_index, uint32_t stage, div_story_dialog_t *out_dlg);
void div_story_runtime_build_dialog_for_npc(div_story_runtime_t *rt, bool is_bd, const char *npc_name, uint32_t npc_index, uint32_t stage, div_story_dialog_t *out_dlg);
/* Builds an exact named dialog directly without consulting dynamic overrides or NPC alias bindings. */
bool div_story_runtime_build_dialog_by_name(div_story_runtime_t *rt, bool is_bd, const char *dialog_name, uint32_t stage, div_story_dialog_t *out_dlg);
/* Returns true if dialog_name resolves to a buildable DD1 tree or usable BD dialog. */
bool div_story_runtime_dialog_exists(const div_story_runtime_t *rt, bool is_bd, const char *dialog_name);
/* Returns true if dialog_name refers to a valid DD1 dialog tree (even if currently flag-gated) or usable BD dialog. */
bool div_story_runtime_dialog_defined(const div_story_runtime_t *rt, bool is_bd, const char *dialog_name);
/* Resolves the canonical dialog name that div_story_runtime_build_dialog_for_npc would open without mutating state. */
bool div_story_runtime_resolve_npc_dialog_name(const div_story_runtime_t *rt, bool is_bd,
                                               const char *npc_name, uint32_t npc_index,
                                               char *out_name, size_t cap);
/* Returns canonical dialog identifier (BD dialog filename when resolved via speaker or filename; otherwise dialog_name). */
const char *div_story_runtime_canonical_dialog_name(const div_story_runtime_t *rt, bool is_bd,
                                                    const char *dialog_name);
uint32_t div_story_runtime_journal_count(const div_story_runtime_t *rt);
const div_story_quest_t *div_story_runtime_journal_get(const div_story_runtime_t *rt, uint32_t index);
div_status_t div_story_runtime_choose(div_story_runtime_t *rt, const div_story_dialog_choice_t *choice, char *out_msg, size_t msg_cap);
void div_story_runtime_on_enemy_killed(div_story_runtime_t *rt, uint32_t enemy_kind);
uint32_t div_story_runtime_execute_init_goals(div_story_runtime_t *rt, const div_story_callbacks_t *cbs, void *user);
void div_story_runtime_dispatch_rete_action(div_story_runtime_t *rt, const div_osi_rt_action_t *act,
                                            const div_story_callbacks_t *cbs, void *user);
/* Fails closed on RETE or storage exhaustion without firing callbacks.
 * on_collect_effect_targets and on_apply_loaded_effect form a paired protocol;
 * unless both are set, legacy callbacks are used. The collector reports loaded
 * IDs via out_loaded_count and unloaded targets via its return value from one
 * preflight snapshot; exceeding either supplied maximum fails the event.
 * fire_event and execute_init_goals reserve exact pending capacity upfront and
 * apply each step's pre-resolved loaded IDs (when count is nonzero) and unloaded
 * targets in strict RETE action order. OBJECT_USED fallback runs after RETE
 * actions when on_open_loaded_door is NULL. */
uint32_t div_story_runtime_fire_event(div_story_runtime_t *rt, div_osiris_engine_event_t ev,
                                      const char *subject, int32_t arg0, int32_t arg1,
                                      const div_story_callbacks_t *cbs, void *user);
const div_osiris_npc_dialog_bind_t *div_story_runtime_find_npc_dialog(const div_story_runtime_t *rt, const char *npc_name);
const div_osiris_trade_bind_t *div_story_runtime_find_trader(const div_story_runtime_t *rt, const char *npc_name);
uint32_t div_story_runtime_completed_count(const div_story_runtime_t *rt);
bool div_story_runtime_set_alias(div_story_runtime_t *rt, uint32_t map_id, uint32_t entity_id, uint64_t world_instance_id, uint32_t npc_index, const char *osiris_name);
const char *div_story_runtime_find_alias(const div_story_runtime_t *rt, uint32_t map_id, uint32_t entity_id, uint64_t world_instance_id, uint32_t npc_index);
void div_story_runtime_clear_aliases(div_story_runtime_t *rt);
bool div_story_runtime_reserve_pending_dialogs(div_story_runtime_t *rt, uint32_t additional_count);
bool div_story_runtime_push_pending_dialog(div_story_runtime_t *rt, const div_story_pending_dialog_t *req);
bool div_story_runtime_pop_pending_dialog(div_story_runtime_t *rt, div_story_pending_dialog_t *out);
void div_story_runtime_clear_pending_dialogs(div_story_runtime_t *rt);
/* Exceeding capacity fails without eviction; updating an existing (map_id, kind, world_instance_id) succeeds at capacity.
 * map_id <= DIV_STORY_EFFECT_ANY_MAP: 0..5 are specific maps/acts; 6 (DIV_STORY_EFFECT_ANY_MAP) is for DD1 (!is_bd) campaign-global retail targets (doors and actors) and is rejected for BD (is_bd). */
bool div_story_runtime_reserve_pending_effects(div_story_runtime_t *rt, uint32_t additional_count);
bool div_story_runtime_push_pending_effect(div_story_runtime_t *rt, uint32_t map_id, uint8_t kind, uint64_t world_instance_id, int32_t value);
void div_story_runtime_remove_pending_effect(div_story_runtime_t *rt, uint32_t map_id, uint8_t kind, uint64_t world_instance_id);
void div_story_runtime_clear_pending_effects(div_story_runtime_t *rt);
void div_story_runtime_free(div_story_runtime_t *rt);
#endif
