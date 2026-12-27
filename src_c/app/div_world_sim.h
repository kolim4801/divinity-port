/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIV_WORLD_SIM_H
#define DIV_WORLD_SIM_H
#include "divinity/abi.h"
#include "divinity/formats.h"
#include "div_story_runtime.h"
#include "../setup/div_sha256.h"
#define DIV_SIM_MAX_CMD_QUEUE 8u
#define DIV_SIM_MAX_ITEMS 16
#define DIV_SIM_MAX_ENTITIES 32
#define DIV_SIM_MAX_PATH 64
#define DIV_SIM_MAX_PROJ 8
#define DIV_SIM_MAX_POPUPS 16
enum { DIV_ITEM_POTION_HP=1, DIV_ITEM_POTION_MP, DIV_ITEM_WEAPON, DIV_ITEM_ARMOR, DIV_ITEM_PYRAMID, DIV_ITEM_KEY, DIV_ITEM_FOOD, DIV_ITEM_MISC };
enum { DIV_ENT_NPC=1, DIV_ENT_ENEMY, DIV_ENT_CHEST, DIV_ENT_BARREL, DIV_ENT_DOOR, DIV_ENT_LOOT };
enum { DIV_PROJ_FIREBALL=1, DIV_PROJ_BARREL=2 };
enum { DIV_CMD_NONE=0, DIV_CMD_MOVE=1, DIV_CMD_ATTACK=2, DIV_CMD_FIREBALL=3, DIV_CMD_BARREL=4, DIV_CMD_HEAL=5, DIV_CMD_PYRAMID=6, DIV_CMD_USE_ITEM=7, DIV_CMD_INTERACT=8, DIV_CMD_LOOT_ALL=9 };
typedef struct { uint32_t cmd; uint32_t entity_id; double x, y; } div_sim_cmd_t;
typedef struct { uint32_t id, kind; char name[32]; int32_t qty, value; bool equipped; } div_sim_item_t;
typedef struct { int32_t hp, max_hp, mp, max_mp, stamina, level, xp, xp_next; int32_t str, agi, intel, con, stat_points, gold, atk, def; } div_sim_hero_t;
typedef struct { uint32_t id, kind; char name[40]; double x, y, home_x, home_y; uint32_t sprite_id; int32_t hp, max_hp, atk, xp_value, gold_value; bool alive, looted, open, aggro; float attack_cd; uint32_t npc_index; } div_sim_entity_t;
typedef struct { bool active; uint32_t kind; double x, y, vx, vy, tx, ty; int32_t damage; float ttl; uint32_t target_id; } div_sim_proj_t;
typedef struct { bool active; double x, y; float ttl; uint32_t rgb; char text[32]; } div_sim_popup_t;
typedef struct {
 bool is_bd, dk_joined, paused; uint32_t party_active;
 double x, y, dkx, dky, spawn_x, spawn_y; float hero_yaw, dk_yaw;
 double pyramid_x, pyramid_y; bool pyramid_placed;
 float roof_alpha, attack_cd, anim_time, footstep_timer;
 uint32_t kills, saves_done, rng_state, target_entity_id;
 double path_x[DIV_SIM_MAX_PATH], path_y[DIV_SIM_MAX_PATH]; uint32_t path_len, path_idx;
 bool pending_dialog; uint32_t pending_dialog_npc;
 div_sim_cmd_t cmd_queue[DIV_SIM_MAX_CMD_QUEUE]; uint32_t cmd_queue_len;
 uint32_t queued_cmd, queued_entity_id; double queued_x, queued_y;
 div_sim_hero_t hero; div_sim_item_t items[DIV_SIM_MAX_ITEMS]; uint32_t item_count;
 div_sim_entity_t entities[DIV_SIM_MAX_ENTITIES]; uint32_t entity_count;
 div_sim_proj_t projs[DIV_SIM_MAX_PROJ]; div_sim_popup_t popups[DIV_SIM_MAX_POPUPS];
} div_world_sim_t;
void div_world_sim_init(div_world_sim_t *, bool, bool, double, double);
uint32_t div_world_sim_find_path(div_world_sim_t *, div_world_scene_t *, double, double, double, double);
void div_world_sim_add_popup(div_world_sim_t *, double, double, uint32_t, const char *);
void div_world_sim_add_item(div_world_sim_t *, uint32_t, const char *, int32_t, int32_t);
bool div_world_sim_use_item(div_world_sim_t *, uint32_t, char *, size_t);
bool div_world_sim_cast_fireball(div_world_sim_t *, div_story_runtime_t *, char *, size_t);
bool div_world_sim_cast_heal(div_world_sim_t *, char *, size_t);
bool div_world_sim_use_pyramid(div_world_sim_t *, char *, size_t);
bool div_world_sim_throw_barrel(div_world_sim_t *, char *, size_t);
bool div_world_sim_interact_entity(div_world_sim_t *, div_story_runtime_t *, uint32_t, bool *, uint32_t *, char *, size_t);
bool div_world_sim_allocate_stat(div_world_sim_t *, uint32_t);
void div_world_sim_queue_cmd(div_world_sim_t *, uint32_t, uint32_t, double, double);
void div_world_sim_apply_enemy_damage(div_world_sim_t *, div_story_runtime_t *, div_sim_entity_t *, int32_t);
void div_world_sim_tick(div_world_sim_t *, div_world_scene_t *, div_story_runtime_t *, float, double, double, bool *, bool *);
div_status_t div_world_sim_save_file(const div_world_sim_t *, const div_story_runtime_t *, const char *);
div_status_t div_world_sim_load_file(div_world_sim_t *, div_story_runtime_t *, const char *);
#endif
