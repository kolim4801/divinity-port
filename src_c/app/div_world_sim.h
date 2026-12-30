/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIV_WORLD_SIM_H
#define DIV_WORLD_SIM_H
#include <stdalign.h>
#include "divinity/abi.h"
#include "divinity/formats.h"
#include "div_story_runtime.h"
#include "../setup/div_sha256.h"
#define DIV_SIM_MAX_CMD_QUEUE 8u
#define DIV_SIM_MAX_ITEMS 16
#define DIV_SIM_EXTRA_ITEMS 48u
#define DIV_SIM_TOTAL_ITEMS 64u
#define DIV_SIM_MAX_ENTITIES 128
#define DIV_SIM_MAX_SAVED_LOOT DIV_SIM_MAX_ENTITIES
#define DIV_SIM_MAX_SAVED_ENEMIES 16u
#define DIV_SIM_MAX_PATH 64
#define DIV_SIM_MAX_PROJ 8
#define DIV_SIM_MAX_POPUPS 16
#define DIV_SIM_MAX_FX 32u
#define DIV_SIM_MAX_MERCHANT_ITEMS 8u
#define DIV_SIM_MAX_SKILLS 96u
enum { DIV_SIM_MAX_KILLED_QUEUE = DIV_SIM_MAX_ENTITIES, DIV_SIM_MAX_ITEM_QUEUE = 16u };
typedef struct { uint32_t npc_index; uint64_t world_instance_id; char name[40]; int32_t x, y; } div_sim_killed_ev_t;
typedef struct { uint32_t kind; char name[32]; int32_t qty; } div_sim_item_ev_t;
enum { DIV_ITEM_POTION_HP=1, DIV_ITEM_POTION_MP, DIV_ITEM_WEAPON, DIV_ITEM_ARMOR, DIV_ITEM_PYRAMID, DIV_ITEM_KEY, DIV_ITEM_FOOD, DIV_ITEM_MISC };
enum { DIV_ENT_NPC=1, DIV_ENT_ENEMY, DIV_ENT_CHEST, DIV_ENT_BARREL, DIV_ENT_DOOR, DIV_ENT_LOOT, DIV_ENT_PORTAL=7, DIV_ENT_TRAP=8, DIV_ENT_LEVER=9, DIV_ENT_SWITCH=10 };
enum { DIV_DOLL_WARRIOR=0, DIV_DOLL_MAGE=1, DIV_DOLL_RANGER=2, DIV_DOLL_ROGUE=3 };
enum { DIV_ANIM_IDLE=0, DIV_ANIM_WALK=1, DIV_ANIM_ATTACK=2, DIV_ANIM_DIE=3 };
enum { DIV_AI_MELEE=0, DIV_AI_RANGED=1, DIV_AI_CASTER=2, DIV_AI_GUARD=3, DIV_AI_BOSS=4 };
enum { DIV_STATUS_POISON=1u, DIV_STATUS_FREEZE=2u, DIV_STATUS_STUN=4u, DIV_STATUS_BURN=8u };
enum { DIV_PROJ_FIREBALL=1, DIV_PROJ_BARREL=2, DIV_PROJ_ARROW=3 };
enum { DIV_FX_HIT=1, DIV_FX_FIRE=2, DIV_FX_HEAL=3, DIV_FX_SPARK=4, DIV_FX_POISON=5, DIV_FX_ICE=6 };
enum { DIV_CMD_NONE=0, DIV_CMD_MOVE=1, DIV_CMD_ATTACK=2, DIV_CMD_FIREBALL=3, DIV_CMD_BARREL=4, DIV_CMD_HEAL=5, DIV_CMD_PYRAMID=6, DIV_CMD_USE_ITEM=7, DIV_CMD_INTERACT=8, DIV_CMD_LOOT_ALL=9, DIV_CMD_USE_POTION=10 };
typedef struct { uint32_t cmd; uint32_t entity_id; double x, y; } div_sim_cmd_t;
typedef struct { uint32_t id, kind; char name[32]; int32_t qty, value; bool equipped; uint8_t slot, charm_bonus; int32_t power, durability, max_durability, weight; } div_sim_item_t;
typedef struct { int32_t hp, max_hp, mp, max_mp, stamina, level, xp, xp_next; int32_t str, agi, intel, con, stat_points, gold, atk, def; int32_t base_atk, base_def; uint8_t trade_skill, lockpick_skill, pickpocket_skill, crime_heat; } div_sim_hero_t;
typedef struct { uint32_t id, kind; uint64_t world_instance_id; char name[40]; double x, y, home_x, home_y; uint32_t sprite_id; int32_t hp, max_hp, atk, xp_value, gold_value; bool alive, looted, open, aggro; float attack_cd; uint32_t npc_index; uint8_t dir8, anim_state, ai_role, status_mask; float anim_timer, status_timer; char creature_dir[32]; uint32_t portal_target_map; int32_t portal_tx, portal_ty; bool is_merchant; uint8_t lock_level; } div_sim_entity_t;
typedef struct { bool active; uint32_t kind; double x, y, vx, vy, tx, ty; int32_t damage; float ttl; uint32_t target_id; bool from_enemy; uint8_t status_apply; } div_sim_proj_t;
typedef struct { bool active; double x, y; float ttl; uint32_t rgb; char text[32]; } div_sim_popup_t;
typedef struct { bool active; uint8_t kind; double x, y; float age, max_age; uint32_t rgb; } div_sim_fx_t;
enum { DIV_WPN_UNARMED=0, DIV_WPN_SWORD=1, DIV_WPN_AXE=2, DIV_WPN_SPEAR=3, DIV_WPN_BOW=4, DIV_WPN_CROSSBOW=5, DIV_WPN_STAFF=6, DIV_WPN_DAGGER=7, DIV_WPN_CLUB=8 };
enum { DIV_DK_STANCE_AGGRESSIVE=0, DIV_DK_STANCE_DEFENSIVE=1, DIV_DK_STANCE_PASSIVE=2 };
enum { DIV_SIM_MAX_MERCHANTS=16u, DIV_SIM_MAX_LOG=32u };
typedef struct { int32_t speed, survival, offense, defense, max_stamina, reputation, sight, min_dmg, max_dmg, crit_chance; int32_t resists[7]; uint8_t weapon_class, running; float invisible_timer; uint32_t aura_mask; } div_sim_hero_ext_t;
typedef struct { int32_t min_dmg, max_dmg, resist_bonus[7], stat_bonus[4], charm_bonuses[7]; uint8_t weapon_class, sockets_max, sockets_used, rarity; bool unidentified; char affix[24]; uint32_t sprite_icon_id; } div_sim_item_ext_t;
typedef struct { float ent_anim_time; int32_t level, defense, min_dmg, max_dmg, resists[7]; uint8_t faction_id; bool fleeing, is_summon; float summon_ttl; bool has_move_target; double move_tx, move_ty; } div_sim_ent_ext_t;
typedef struct { uint64_t merchant_key; int32_t gold, attitude; uint32_t item_count; div_sim_item_t items[DIV_SIM_MAX_MERCHANT_ITEMS]; } div_sim_merchant_t;
typedef struct {
 uint32_t current_map_or_act; uint8_t character_class, character_gender; uint32_t portrait_id; uint8_t hero_dir8, hero_anim_state, dk_dir8, dk_anim_state; bool map_transition_pending; uint32_t pending_target_map; int32_t pending_target_tx, pending_target_ty;
 uint32_t map_defeated_mask[6], map_looted_mask[6], map_door_mask[6];
 uint64_t *cleared_instances[6]; uint32_t cleared_instance_count[6], cleared_instance_cap[6];
 uint32_t saved_loot_count[6]; float saved_loot_x[6][DIV_SIM_MAX_SAVED_LOOT], saved_loot_y[6][DIV_SIM_MAX_SAVED_LOOT];
 uint32_t saved_enemy_count[6]; uint64_t saved_enemy_key[6][DIV_SIM_MAX_SAVED_ENEMIES]; int32_t saved_enemy_hp[6][DIV_SIM_MAX_SAVED_ENEMIES];
 float saved_enemy_x[6][DIV_SIM_MAX_SAVED_ENEMIES], saved_enemy_y[6][DIV_SIM_MAX_SAVED_ENEMIES];
 bool map_pyramid_placed[6]; double map_pyramid_x[6], map_pyramid_y[6];
 bool is_bd, dk_joined, bd_started_joined, paused; uint32_t party_active;
 double x, y, dkx, dky, spawn_x, spawn_y; float hero_yaw, dk_yaw;
 double pyramid_x, pyramid_y; bool pyramid_placed;
 float roof_alpha, attack_cd, anim_time, footstep_timer;
 uint32_t kills, saves_done, rng_state, target_entity_id;
 double path_x[DIV_SIM_MAX_PATH], path_y[DIV_SIM_MAX_PATH]; uint32_t path_len, path_idx;
 bool pending_dialog; uint32_t pending_dialog_npc;
 div_sim_cmd_t cmd_queue[DIV_SIM_MAX_CMD_QUEUE]; uint32_t cmd_queue_len;
 uint32_t queued_cmd, queued_entity_id; double queued_x, queued_y;
 div_sim_hero_t hero; div_sim_item_t items[DIV_SIM_MAX_ITEMS]; uint32_t item_count;
 div_sim_entity_t entities[DIV_SIM_MAX_ENTITIES]; uint32_t entity_count, next_entity_id;
 div_sim_proj_t projs[DIV_SIM_MAX_PROJ]; div_sim_popup_t popups[DIV_SIM_MAX_POPUPS];
 uint8_t hero_status_mask; float hero_status_timer; float status_tick_accum;
 bool doll_active; double doll_x, doll_y; int32_t doll_hp, doll_max_hp; float doll_attack_cd;
 div_sim_fx_t fx[DIV_SIM_MAX_FX]; uint32_t fx_head;
 div_sim_item_t merchant_items[DIV_SIM_MAX_MERCHANT_ITEMS]; uint32_t merchant_item_count;
 /* v4 RPG systems extension */
 uint8_t skill_levels[DIV_SIM_MAX_SKILLS];
 float skill_cds[DIV_SIM_MAX_SKILLS];
 uint32_t skill_hotbar[6];
 int32_t skill_points;
 div_sim_hero_t dk_hero;
 uint8_t doll_class;
 bool in_battlefield;
 uint32_t bf_floor, bf_return_map;
 double bf_return_x, bf_return_y;
 bool game_over;
 uint32_t active_book_idx;
 float haste_timer, warcry_timer;
 /* v5 environment/exploration persistence extension */
 float day_phase;
 uint32_t shroud_explored_count;
 /* v6 64-slot inventory extension */
 uint32_t extra_item_count;
 div_sim_item_t extra_items[DIV_SIM_EXTRA_ITEMS];
 /* v13 independent BD Death Knight inventory & skills extension (serialized in DVDK1 chunk) */
 alignas(double) alignas(uint64_t) alignas(void *) uint32_t dk_item_count;
 div_sim_item_t dk_items[DIV_SIM_MAX_ITEMS];
 uint8_t dk_skill_levels[DIV_SIM_MAX_SKILLS];
 float dk_skill_cds[DIV_SIM_MAX_SKILLS];
 int32_t dk_skill_points;
 float dk_warcry_timer, dk_haste_timer;
 bool retail_world_active;
 /* Status timer order follows the status bits: poison, freeze, stun, burn. */
 float hero_status_timers[4];
 float dk_status_timers[4];
 float ent_status_timers[DIV_SIM_MAX_ENTITIES][4];
 div_sim_killed_ev_t killed_queue[DIV_SIM_MAX_KILLED_QUEUE];
 uint32_t killed_queue_len;
 div_sim_item_ev_t item_queue[DIV_SIM_MAX_ITEM_QUEUE];
 uint32_t item_queue_len;
 bool dd1_game_over_enabled;
 div_sim_hero_ext_t hero_ext, dk_ext;
 div_sim_item_ext_t item_ext[DIV_SIM_TOTAL_ITEMS], dk_item_ext[DIV_SIM_MAX_ITEMS];
 div_sim_ent_ext_t ent_ext[DIV_SIM_MAX_ENTITIES];
 bool pyr_placed[2]; double pyr_x[2], pyr_y[2]; uint32_t pyr_map[2];
 uint8_t dk_stance;
 int32_t doll_atk, doll_def, doll_level; char doll_equip[4][32];
 div_sim_merchant_t merchants[DIV_SIM_MAX_MERCHANTS]; uint32_t merchant_count, active_merchant_slot;
 char combat_log[DIV_SIM_MAX_LOG][96]; uint32_t combat_log_count, combat_log_head;
 uint32_t extra_sight_radius;
 bool bd_bf_unlocked, shift_run;
 char retail_skill_names[DIV_SIM_MAX_SKILLS][48];
 const div_treasure_table_t *loot_treasure;
 const div_itemgen_table_t *loot_itemgen;
 double hero_stamina_accum, dk_stamina_accum;
 float dk_attack_cd;
 div_sim_item_t doll_items[2]; div_sim_item_ext_t doll_item_ext[2];
 div_sim_item_ext_t merchant_item_ext[DIV_SIM_MAX_MERCHANT_ITEMS];
 div_sim_item_ext_t merchants_item_ext[DIV_SIM_MAX_MERCHANTS][DIV_SIM_MAX_MERCHANT_ITEMS];
} div_world_sim_t;
bool div_world_sim_generate_loot(div_world_sim_t *, const div_treasure_table_t *, const div_itemgen_table_t *, int32_t, char *, size_t, uint32_t *, int32_t *, int32_t *, uint8_t *);
void div_world_sim_set_loot_tables(div_world_sim_t *, const div_treasure_table_t *, const div_itemgen_table_t *);
void div_world_sim_log(div_world_sim_t *, const char *);
void div_world_sim_set_skill_names(div_world_sim_t *, const char *const *, uint32_t);
void div_world_sim_set_dk_stance(div_world_sim_t *, uint8_t);
bool div_world_sim_drop_pyramid_at(div_world_sim_t *, uint32_t, double, double, char *, size_t);
bool div_world_sim_pickup_pyramid(div_world_sim_t *, uint32_t, char *, size_t);
bool div_world_sim_identify_item(div_world_sim_t *, uint32_t, char *, size_t);
bool div_world_sim_equip_doll(div_world_sim_t *, uint32_t, char *, size_t);
bool div_world_sim_select_merchant(div_world_sim_t *, uint64_t, const char *);
bool div_world_sim_cast_at(div_world_sim_t *, div_story_runtime_t *, uint32_t, double, double, char *, size_t);
bool div_world_sim_cast_at_scene(div_world_sim_t *, div_world_scene_t *, div_story_runtime_t *, uint32_t, double, double, char *, size_t);
void div_world_sim_set_retail_mode(div_world_sim_t *s, bool retail_active);
void div_world_sim_add_xp(div_world_sim_t *s, int32_t amount);
bool div_world_sim_pop_killed_event(div_world_sim_t *s, div_sim_killed_ev_t *out);
bool div_world_sim_pop_item_event(div_world_sim_t *s, div_sim_item_ev_t *out);
uint32_t div_world_sim_total_items(const div_world_sim_t *s);
div_sim_item_t *div_world_sim_item_at(div_world_sim_t *s, uint32_t idx);
const div_sim_item_t *div_world_sim_item_at_const(const div_world_sim_t *s, uint32_t idx);
uint8_t div_world_sim_dir8_from_vec(double, double);
size_t div_world_sim_stream_dynamic_entities(div_world_sim_t *, div_world_scene_t *, double);
size_t div_world_sim_stream_retail_population(div_world_sim_t *, const div_retail_world_pop_t *, double);
div_status_t div_world_sim_transition_map(div_world_sim_t *, div_world_scene_t *, const char *, const char *, uint32_t, int32_t, int32_t);
/* Caller must pass uninitialized/zeroed storage; call div_world_sim_free() before re-initializing an active sim. */
void div_world_sim_init(div_world_sim_t *, bool, bool, double, double);
/* Caller must pass a zero-initialized or div_world_sim_init()-initialized *s; existing cleared_instances are freed on success. Call div_world_sim_free() when done. */
void div_world_sim_free(div_world_sim_t *s);
void div_world_sim_set_map(div_world_sim_t *s, uint32_t map_or_act);
uint32_t div_world_sim_find_path(div_world_sim_t *, div_world_scene_t *, double, double, double, double);
void div_world_sim_add_popup(div_world_sim_t *, double, double, uint32_t, const char *);
void div_world_sim_spawn_fx(div_world_sim_t *, uint8_t kind, double x, double y, uint32_t rgb, float max_age);
void div_world_sim_add_item(div_world_sim_t *, uint32_t, const char *, int32_t, int32_t);
void div_world_sim_recalc_stats(div_world_sim_t *);
bool div_world_sim_unequip_slot(div_world_sim_t *, uint8_t slot, char *, size_t);
int32_t div_world_sim_repair_all_cost(const div_world_sim_t *);
bool div_world_sim_repair_all(div_world_sim_t *, char *, size_t);
bool div_world_sim_alchemy(div_world_sim_t *, char *, size_t);
bool div_world_sim_alchemy_recipe(div_world_sim_t *, uint32_t recipe_idx, char *, size_t);
bool div_world_sim_enchant(div_world_sim_t *, char *, size_t);
bool div_world_sim_item_is_charm(const div_sim_item_t *it);
bool div_world_sim_socket_charm(div_world_sim_t *, uint32_t gear_idx, uint32_t charm_idx, char *, size_t);
int32_t div_world_sim_carry_weight(const div_world_sim_t *);
int32_t div_world_sim_max_carry_weight(const div_world_sim_t *);
bool div_world_sim_learn_skill(div_world_sim_t *, uint32_t skill_id, char *, size_t);
bool div_world_sim_use_skill(div_world_sim_t *, uint32_t skill_id, div_story_runtime_t *, char *, size_t);
bool div_world_sim_use_skill_scene(div_world_sim_t *, div_world_scene_t *, uint32_t skill_id, div_story_runtime_t *, char *, size_t);
bool div_world_sim_set_doll_class(div_world_sim_t *, uint8_t doll_class, char *, size_t);
bool div_world_sim_enter_battlefield(div_world_sim_t *, char *, size_t);
bool div_world_sim_exit_battlefield(div_world_sim_t *, char *, size_t);
void div_world_sim_respawn(div_world_sim_t *);
void div_world_sim_apply_xp_table(div_world_sim_t *, const uint32_t *xp_table, uint32_t count);
bool div_world_sim_lockpick(div_world_sim_t *, uint32_t entity_id, char *, size_t);
bool div_world_sim_pickpocket(div_world_sim_t *, uint32_t entity_id, char *, size_t);
int32_t div_world_sim_barter_buy_pct(const div_world_sim_t *);
int32_t div_world_sim_barter_sell_pct(const div_world_sim_t *);
bool div_world_sim_buy_item(div_world_sim_t *, uint32_t merchant_idx, char *, size_t);
bool div_world_sim_sell_item(div_world_sim_t *, uint32_t item_idx, char *, size_t);
bool div_world_sim_toggle_doll(div_world_sim_t *, char *, size_t);
bool div_world_sim_use_item(div_world_sim_t *, uint32_t, char *, size_t);
bool div_world_sim_use_potion(div_world_sim_t *s, uint32_t kind, char *out, size_t cap);
bool div_world_sim_has_potion(const div_world_sim_t *s, uint32_t kind);
bool div_world_sim_cast_fireball(div_world_sim_t *, div_story_runtime_t *, char *, size_t);
bool div_world_sim_cast_heal(div_world_sim_t *, char *, size_t);
bool div_world_sim_use_pyramid(div_world_sim_t *, char *, size_t);
bool div_world_sim_throw_barrel(div_world_sim_t *, char *, size_t);
bool div_world_sim_interact_entity(div_world_sim_t *, div_story_runtime_t *, uint32_t, bool *, uint32_t *, char *, size_t);
bool div_world_sim_allocate_stat(div_world_sim_t *, uint32_t);
/* Switch active leader, clearing the previous leader's path, melee target and queued commands; return true if changed. */
bool div_world_sim_set_party_active(div_world_sim_t *s, uint32_t next);
void drop_queued_item_slot(div_world_sim_t *, bool, uint32_t);
void div_world_sim_queue_cmd(div_world_sim_t *, uint32_t, uint32_t, double, double);
void div_world_sim_apply_enemy_damage(div_world_sim_t *, div_story_runtime_t *, div_sim_entity_t *, int32_t);
void div_world_sim_tick(div_world_sim_t *, div_world_scene_t *, div_story_runtime_t *, float, double, double, bool *, bool *);
#define DIV_SIM_THUMB_BYTES (160u * 120u * 3u)
#define DIV_SIM_THUMB_MAGIC "DVTH1\x00\x00\x00"
#define DIV_SIM_DK_MAGIC "DVDK1\0\0\0"

typedef struct { uint64_t a, b, c; } div_save_file_id_t;

#define DIV_SIM_AUTOMAP_SHROUD_BYTES (128u * 256u)
#define DIV_SIM_SCENE_SHROUD_BYTES (1u + 513u * 1025u)

typedef struct {
    uint8_t automap[DIV_SIM_AUTOMAP_SHROUD_BYTES];
    uint8_t *scene_shroud;
    size_t scene_shroud_len;
    bool has_automap;
} div_world_sim_shroud_t;

div_status_t div_world_sim_save_file_ex(const div_world_sim_t *s, const div_story_runtime_t *story,
    const char *path, const uint8_t *thumb_rgb, size_t thumb_len,
    const uint8_t *automap_shroud, size_t automap_len, const uint8_t *scene_shroud, size_t scene_shroud_len);
/* *out_shroud must be zero-initialized or previously loaded; its scene_shroud is freed and replaced on success, untouched on error. */
div_status_t div_world_sim_load_file_with_shroud(div_world_sim_t *s, div_story_runtime_t *story,
    const char *path, bool allow_symlink, const uint8_t expected_sha256[32], div_world_sim_shroud_t *out_shroud);
size_t div_world_sim_payload_size(uint32_t version);

div_status_t div_world_sim_save_file_with_thumb(const div_world_sim_t *s, const div_story_runtime_t *story, const char *path, const uint8_t *thumb_rgb, size_t thumb_len);
div_status_t div_world_sim_probe_save_file(bool expected_is_bd, const div_story_runtime_t *story,
    const char *path, bool allow_symlink, const div_save_file_id_t *skip_ids, size_t skip_id_count,
    div_save_file_id_t *out_file_id, uint8_t *out_thumb_rgb, bool *out_has_thumb, uint8_t out_sha256[32]);
div_status_t div_world_sim_load_file_ex(div_world_sim_t *s, div_story_runtime_t *story, const char *path, bool allow_symlink, const uint8_t expected_sha256[32]);
div_status_t div_world_sim_save_file(const div_world_sim_t *, const div_story_runtime_t *, const char *);
/* Caller must pass a zero-initialized or div_world_sim_init()-initialized *s; existing cleared_instances are freed on success. Call div_world_sim_free() when done. */
div_status_t div_world_sim_load_file(div_world_sim_t *, div_story_runtime_t *, const char *);
#endif
