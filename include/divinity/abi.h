#ifndef DIVINITY_ABI_H
#define DIVINITY_ABI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#define DIV_ABI_ASSERT static_assert
#else
#define DIV_ABI_ASSERT _Static_assert
#endif

#define DIV_ABI_VERSION 1u
#define DIV_MAX_PLAYERS 4u
#define DIV_MAX_AUDIO_EVENTS 8u

typedef int32_t div_status_t;
enum {
    DIV_OK = 0,
    DIV_ERR_INVALID = 1,
    DIV_ERR_BOUNDS = 2,
    DIV_ERR_VERSION = 3,
    DIV_ERR_UNSUPPORTED = 4,
    DIV_ERR_CHECKSUM = 5,
    DIV_ERR_DUPLICATE = 6,
    DIV_ERR_INTERNAL = 7
};

typedef uint32_t div_campaign_id_t;
enum {
    DIV_CAMPAIGN_DD1 = 1u,
    DIV_CAMPAIGN_BD = 2u,
    DIV_CAMPAIGN_LMK_MUSEUM = 3u,
    DIV_CAMPAIGN_RIFT = 4u
};

#define DIV_RULE_CLASSIC UINT32_C(0)
#define DIV_RULE_MODERN_BALANCE (UINT32_C(1) << 0)
#define DIV_RULE_RANDOMIZER (UINT32_C(1) << 1)
#define DIV_RULE_ENDLESS_RIFT (UINT32_C(1) << 2)
#define DIV_RULE_NIGHTMARE (UINT32_C(1) << 3)

typedef struct {
    uint8_t bytes[32];
} div_sha256_t;

typedef struct {
    int16_t move_x;
    int16_t move_y;
    uint32_t buttons;
    int32_t target_x;
    int32_t target_y;
    uint32_t target_id;
    uint8_t action_kind;
    uint8_t active;
    uint16_t reserved;
} div_input_frame_t;

typedef struct {
    uint64_t tick;
    uint32_t active_mask;
    uint32_t reserved;
    div_input_frame_t players[DIV_MAX_PLAYERS];
} div_tick_input_batch_t;

typedef struct {
    uint32_t entity_id;
    int32_t pos_x_q16;
    int32_t pos_y_q16;
    int32_t hp;
    int32_t max_hp;
    uint16_t mana;
    uint16_t max_mana;
    uint8_t status_flags;
    uint8_t active;
    uint8_t cc_ticks;
    uint8_t level;
    uint32_t reserved;
} div_player_snapshot_t;

typedef struct {
    uint64_t tick;
    uint32_t campaign_id;
    uint32_t rules_flags;
    uint32_t entity_count;
    uint32_t door_open_mask;
    uint32_t light_version;
    uint32_t reserved;
    div_player_snapshot_t players[DIV_MAX_PLAYERS];
} div_render_snapshot_t;

typedef struct {
    uint16_t event_kind;
    uint16_t cue_id;
    int32_t world_x;
    int32_t world_y;
    uint16_t gain_q12;
    uint16_t flags;
} div_audio_event_t;

typedef struct {
    uint64_t tick;
    uint32_t count;
    uint32_t eax_preset;
    div_audio_event_t events[DIV_MAX_AUDIO_EVENTS];
} div_audio_event_batch_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t fact_count;
    uint32_t rule_count;
    uint32_t goal_count;
    uint32_t string_count;
    uint32_t event_count;
    uint32_t reserved;
} div_osiris_ir_header_t;

typedef struct {
    uint32_t magic;
    uint32_t schema_version;
    uint32_t mode;
    uint32_t source_build;
    uint64_t import_id;
    uint32_t hero_archetype;
    uint32_t gold_share;
    uint32_t item_ids[3];
    uint32_t skill_mask;
    uint8_t hero_name[16];
    div_sha256_t digest;
} div_legacy_record_t;

typedef struct {
    uint32_t connected_mask;
    uint32_t soul_forge_active;
    uint32_t active_act;
    uint32_t paused;
    uint32_t shared_hp;
    uint32_t shared_max_hp;
    uint32_t vote_mask;
    uint32_t reserved;
} div_coop_state_t;

DIV_ABI_ASSERT(sizeof(div_sha256_t) == 32, "sha256 size");
DIV_ABI_ASSERT(offsetof(div_sha256_t, bytes) == 0, "sha256.bytes offset");

DIV_ABI_ASSERT(sizeof(div_input_frame_t) == 24, "input_frame size");
DIV_ABI_ASSERT(offsetof(div_input_frame_t, move_x) == 0, "input_frame.move_x offset");
DIV_ABI_ASSERT(offsetof(div_input_frame_t, move_y) == 2, "input_frame.move_y offset");
DIV_ABI_ASSERT(offsetof(div_input_frame_t, buttons) == 4, "input_frame.buttons offset");
DIV_ABI_ASSERT(offsetof(div_input_frame_t, target_x) == 8, "input_frame.target_x offset");
DIV_ABI_ASSERT(offsetof(div_input_frame_t, target_y) == 12, "input_frame.target_y offset");
DIV_ABI_ASSERT(offsetof(div_input_frame_t, target_id) == 16, "input_frame.target_id offset");
DIV_ABI_ASSERT(offsetof(div_input_frame_t, action_kind) == 20, "input_frame.action_kind offset");
DIV_ABI_ASSERT(offsetof(div_input_frame_t, active) == 21, "input_frame.active offset");
DIV_ABI_ASSERT(offsetof(div_input_frame_t, reserved) == 22, "input_frame.reserved offset");

DIV_ABI_ASSERT(sizeof(div_tick_input_batch_t) == 112, "tick_input_batch size");
DIV_ABI_ASSERT(offsetof(div_tick_input_batch_t, tick) == 0, "tick_input_batch.tick offset");
DIV_ABI_ASSERT(offsetof(div_tick_input_batch_t, active_mask) == 8, "tick_input_batch.active_mask offset");
DIV_ABI_ASSERT(offsetof(div_tick_input_batch_t, reserved) == 12, "tick_input_batch.reserved offset");
DIV_ABI_ASSERT(offsetof(div_tick_input_batch_t, players) == 16, "tick_input_batch.players offset");

DIV_ABI_ASSERT(sizeof(div_player_snapshot_t) == 32, "player_snapshot size");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, entity_id) == 0, "player_snapshot.entity_id offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, pos_x_q16) == 4, "player_snapshot.pos_x_q16 offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, pos_y_q16) == 8, "player_snapshot.pos_y_q16 offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, hp) == 12, "player_snapshot.hp offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, max_hp) == 16, "player_snapshot.max_hp offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, mana) == 20, "player_snapshot.mana offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, max_mana) == 22, "player_snapshot.max_mana offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, status_flags) == 24, "player_snapshot.status_flags offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, active) == 25, "player_snapshot.active offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, cc_ticks) == 26, "player_snapshot.cc_ticks offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, level) == 27, "player_snapshot.level offset");
DIV_ABI_ASSERT(offsetof(div_player_snapshot_t, reserved) == 28, "player_snapshot.reserved offset");

DIV_ABI_ASSERT(sizeof(div_render_snapshot_t) == 160, "render_snapshot size");
DIV_ABI_ASSERT(offsetof(div_render_snapshot_t, tick) == 0, "render_snapshot.tick offset");
DIV_ABI_ASSERT(offsetof(div_render_snapshot_t, campaign_id) == 8, "render_snapshot.campaign_id offset");
DIV_ABI_ASSERT(offsetof(div_render_snapshot_t, rules_flags) == 12, "render_snapshot.rules_flags offset");
DIV_ABI_ASSERT(offsetof(div_render_snapshot_t, entity_count) == 16, "render_snapshot.entity_count offset");
DIV_ABI_ASSERT(offsetof(div_render_snapshot_t, door_open_mask) == 20, "render_snapshot.door_open_mask offset");
DIV_ABI_ASSERT(offsetof(div_render_snapshot_t, light_version) == 24, "render_snapshot.light_version offset");
DIV_ABI_ASSERT(offsetof(div_render_snapshot_t, reserved) == 28, "render_snapshot.reserved offset");
DIV_ABI_ASSERT(offsetof(div_render_snapshot_t, players) == 32, "render_snapshot.players offset");

DIV_ABI_ASSERT(sizeof(div_audio_event_t) == 16, "audio_event size");
DIV_ABI_ASSERT(offsetof(div_audio_event_t, event_kind) == 0, "audio_event.event_kind offset");
DIV_ABI_ASSERT(offsetof(div_audio_event_t, cue_id) == 2, "audio_event.cue_id offset");
DIV_ABI_ASSERT(offsetof(div_audio_event_t, world_x) == 4, "audio_event.world_x offset");
DIV_ABI_ASSERT(offsetof(div_audio_event_t, world_y) == 8, "audio_event.world_y offset");
DIV_ABI_ASSERT(offsetof(div_audio_event_t, gain_q12) == 12, "audio_event.gain_q12 offset");
DIV_ABI_ASSERT(offsetof(div_audio_event_t, flags) == 14, "audio_event.flags offset");

DIV_ABI_ASSERT(sizeof(div_audio_event_batch_t) == 144, "audio_event_batch size");
DIV_ABI_ASSERT(offsetof(div_audio_event_batch_t, tick) == 0, "audio_event_batch.tick offset");
DIV_ABI_ASSERT(offsetof(div_audio_event_batch_t, count) == 8, "audio_event_batch.count offset");
DIV_ABI_ASSERT(offsetof(div_audio_event_batch_t, eax_preset) == 12, "audio_event_batch.eax_preset offset");
DIV_ABI_ASSERT(offsetof(div_audio_event_batch_t, events) == 16, "audio_event_batch.events offset");

DIV_ABI_ASSERT(sizeof(div_osiris_ir_header_t) == 32, "osiris_ir_header size");
DIV_ABI_ASSERT(offsetof(div_osiris_ir_header_t, magic) == 0, "osiris_ir_header.magic offset");
DIV_ABI_ASSERT(offsetof(div_osiris_ir_header_t, version) == 4, "osiris_ir_header.version offset");
DIV_ABI_ASSERT(offsetof(div_osiris_ir_header_t, fact_count) == 8, "osiris_ir_header.fact_count offset");
DIV_ABI_ASSERT(offsetof(div_osiris_ir_header_t, rule_count) == 12, "osiris_ir_header.rule_count offset");
DIV_ABI_ASSERT(offsetof(div_osiris_ir_header_t, goal_count) == 16, "osiris_ir_header.goal_count offset");
DIV_ABI_ASSERT(offsetof(div_osiris_ir_header_t, string_count) == 20, "osiris_ir_header.string_count offset");
DIV_ABI_ASSERT(offsetof(div_osiris_ir_header_t, event_count) == 24, "osiris_ir_header.event_count offset");
DIV_ABI_ASSERT(offsetof(div_osiris_ir_header_t, reserved) == 28, "osiris_ir_header.reserved offset");

DIV_ABI_ASSERT(sizeof(div_legacy_record_t) == 96, "legacy_record size");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, magic) == 0, "legacy_record.magic offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, schema_version) == 4, "legacy_record.schema_version offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, mode) == 8, "legacy_record.mode offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, source_build) == 12, "legacy_record.source_build offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, import_id) == 16, "legacy_record.import_id offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, hero_archetype) == 24, "legacy_record.hero_archetype offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, gold_share) == 28, "legacy_record.gold_share offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, item_ids) == 32, "legacy_record.item_ids offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, skill_mask) == 44, "legacy_record.skill_mask offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, hero_name) == 48, "legacy_record.hero_name offset");
DIV_ABI_ASSERT(offsetof(div_legacy_record_t, digest) == 64, "legacy_record.digest offset");

DIV_ABI_ASSERT(sizeof(div_coop_state_t) == 32, "coop_state size");
DIV_ABI_ASSERT(offsetof(div_coop_state_t, connected_mask) == 0, "coop_state.connected_mask offset");
DIV_ABI_ASSERT(offsetof(div_coop_state_t, soul_forge_active) == 4, "coop_state.soul_forge_active offset");
DIV_ABI_ASSERT(offsetof(div_coop_state_t, active_act) == 8, "coop_state.active_act offset");
DIV_ABI_ASSERT(offsetof(div_coop_state_t, paused) == 12, "coop_state.paused offset");
DIV_ABI_ASSERT(offsetof(div_coop_state_t, shared_hp) == 16, "coop_state.shared_hp offset");
DIV_ABI_ASSERT(offsetof(div_coop_state_t, shared_max_hp) == 20, "coop_state.shared_max_hp offset");
DIV_ABI_ASSERT(offsetof(div_coop_state_t, vote_mask) == 24, "coop_state.vote_mask offset");
DIV_ABI_ASSERT(offsetof(div_coop_state_t, reserved) == 28, "coop_state.reserved offset");

#undef DIV_ABI_ASSERT

void divinity_init(void);
void divinity_final(void);
uint32_t div_ada_abi_version(void);
int32_t div_ada_init(uint32_t campaign_id, uint32_t rules_flags, uint64_t seed);
int32_t div_ada_reset(uint64_t seed);
int32_t div_ada_step_tick(const div_tick_input_batch_t *inputs,
                         div_render_snapshot_t *out_render,
                         div_audio_event_batch_t *out_audio);
int32_t div_ada_state_sha256(div_sha256_t *out_hash);
int32_t div_ada_serialize_snapshot(uint8_t *out_buf, size_t capacity, size_t *out_len);
int32_t div_ada_restore_snapshot(const uint8_t *buf, size_t len);
int32_t div_ada_validate_snapshot(const uint8_t *buf, size_t len);

void div_ada_osiris_reset(void);
int32_t div_ada_osiris_assert_fact(uint32_t id, uint32_t arg0, uint32_t arg1);
int32_t div_ada_osiris_retract_fact(uint32_t id);
int32_t div_ada_osiris_has_fact(uint32_t id, uint32_t *out_present);
/* Registers a goal in the active state. */
int32_t div_ada_osiris_register_goal(uint32_t id, uint32_t parent_id);
/* Action and goal-state codes are defined in divinity/osiris.h. */
int32_t div_ada_osiris_register_rule(uint32_t id, uint32_t cond_fact_id,
                                    uint32_t action_kind, uint32_t target_id,
                                    uint32_t arg0, uint32_t arg1);
/* Work budget must fit in a positive int32_t. */
int32_t div_ada_osiris_step(uint32_t work_budget, uint32_t *out_executed,
                           uint32_t *out_budget_hit);
int32_t div_ada_osiris_goal_state(uint32_t id, uint32_t *out_state);
int32_t div_ada_osiris_digest(div_sha256_t *out_hash);

void div_ada_quest_reset(void);
/* Nonzero inputs set the flag. Reads produce 0 or 1. */
int32_t div_ada_quest_set_flag(uint32_t flag_id, uint32_t value);
int32_t div_ada_quest_get_flag(uint32_t flag_id, uint32_t *out_value);
/* Opens at stage zero with no owner. */
int32_t div_ada_quest_open(uint32_t quest_id);
int32_t div_ada_quest_advance(uint32_t quest_id, uint32_t stage);
int32_t div_ada_quest_complete(uint32_t quest_id);
int32_t div_ada_quest_digest(div_sha256_t *out_hash);

/* Rules IDs are 1 through 64. Nonzero flags select modern balance or high arc. */
void div_ada_rules_reset(uint32_t modern_balance);
/* Archetypes 0 through 2 are warrior, survivor, and mage. Spawns at level 1. */
int32_t div_ada_rules_spawn_actor(uint32_t id, uint32_t archetype, uint32_t team,
                                  int32_t x_q16, int32_t y_q16);
/* Applies stun and reports zero applied ticks if the target is immune. */
int32_t div_ada_rules_apply_cc(uint32_t target_id, uint32_t cc_ticks,
                               uint32_t *out_applied_ticks);
/* Advances the entire rules simulation by one tick and reads the target's CC. */
int32_t div_ada_rules_tick_cc(uint32_t target_id, uint32_t *out_remaining_ticks);
/* Kinds 1 through 6 are barrel, crate, haystack, portable bed, pyramid, and loot.
 * Objects spawn at the center of the given tile with weight 1 and 1 HP. */
int32_t div_ada_rules_spawn_object(uint32_t id, uint32_t kind, int32_t tile_x,
                                   int32_t tile_y);
int32_t div_ada_rules_put_in_container(uint32_t actor_id, uint32_t item_id,
                                       uint32_t container_id);
int32_t div_ada_rules_throw_object(uint32_t actor_id, uint32_t obj_id,
                                   int32_t dest_x_q16, int32_t dest_y_q16,
                                   uint32_t high_arc);
int32_t div_ada_rules_warp_to_pyramid(uint32_t actor_id, uint32_t pyramid_id,
                                      int32_t *out_x_q16, int32_t *out_y_q16);
int32_t div_ada_rules_destroy_container(uint32_t container_id);
int32_t div_ada_rules_digest(div_sha256_t *out_hash);
void div_ada_rules_set_nightmare(uint32_t enabled);
int32_t div_ada_rules_get_nightmare_scale(uint32_t *out_enemy_mult, uint32_t *out_hp_pct, uint32_t *out_dmg_pct);
int32_t div_ada_rules_get_modern_tuning(uint32_t *out_divine_unlocked, uint32_t *out_summon_pct, uint32_t *out_shield_pct);

void div_ada_coop_reset(void);
/* Joins at P1's current position and zone. */
int32_t div_ada_coop_join_p2(void);
int32_t div_ada_coop_leave_p2(void);
int32_t div_ada_coop_warp_p2_to_p1(void);
int32_t div_ada_coop_digest(div_sha256_t *out_hash);

void div_ada_replay_reset(void);
/* Commits in zone zero and reports the rotating slot index (0 through 4). */
int32_t div_ada_replay_commit_autosave(uint64_t tick, const div_sha256_t *hash,
                                      uint32_t *out_slot);
int32_t div_ada_replay_record_checkpoint(uint64_t tick, const div_sha256_t *hash);
/* Writes both outputs on DIV_OK and DIV_ERR_CHECKSUM. The first divergence
 * tick is zero before divergence. The paused flag is 0 or 1. */
int32_t div_ada_replay_compare_peer(uint64_t tick, const div_sha256_t *peer_hash,
                                    uint32_t *out_paused, uint64_t *out_first_div_tick);
int32_t div_ada_replay_digest(div_sha256_t *out_hash);

void div_ada_campaign_reset(uint32_t campaign_id);
int32_t div_ada_campaign_reset_to_act(uint32_t campaign_id, uint32_t target_act);
int32_t div_ada_campaign_stage_act(uint32_t target_act, uint32_t story_mask,
                                   uint32_t spawn_zone, int32_t x_q16, int32_t y_q16);
int32_t div_ada_campaign_validate_and_commit_act(uint32_t assets_ok, uint32_t story_ok,
                                                 uint32_t spawn_ok, uint32_t *out_active_act,
                                                 uint32_t *out_generation);
int32_t div_ada_campaign_soulforge_damage(uint32_t target_slot, uint32_t amount,
                                           uint32_t *out_lethal_both, uint32_t *out_shared_hp);
int32_t div_ada_campaign_soulforge_sync(uint32_t hp, uint32_t max_hp);
int32_t div_ada_campaign_digest(div_sha256_t *out_hash);

void div_ada_legacy_reset(void);
int32_t div_ada_legacy_deserialize_and_redeem(const uint8_t *buf, size_t len,
                                              uint32_t *out_migrated, uint32_t *out_awarded_gold,
                                              uint32_t *out_substituted_count,
                                              uint32_t *out_enemy_upscale_pct);
int32_t div_ada_legacy_has_receipt(uint64_t import_id, uint32_t *out_present);
int32_t div_ada_legacy_digest(div_sha256_t *out_hash);

void div_ada_rifts_reset(uint64_t seed);
int32_t div_ada_rifts_generate_floor(uint64_t seed, uint32_t floor,
                                     uint32_t *out_room_count, uint32_t *out_wave_count);
int32_t div_ada_rifts_digest(div_sha256_t *out_hash);

void div_ada_randomizer_reset(void);
int32_t div_ada_randomizer_commit_default(uint64_t seed, uint32_t *out_reachable);
int32_t div_ada_randomizer_digest(div_sha256_t *out_hash);

void div_ada_qol_reset(void);
int32_t div_ada_qol_add_map_note(uint32_t note_id, uint32_t map_id, uint32_t tile_x,
                                 uint32_t tile_y, uint32_t icon_id);
int32_t div_ada_qol_map_note_count(uint32_t *out_count);
int32_t div_ada_qol_digest(div_sha256_t *out_hash);
void div_ada_qol_set_controls(uint32_t esc_closes, uint32_t loot_all, uint32_t pan_speed_pct);
int32_t div_ada_qol_loot_all(uint32_t hero_slot, uint32_t item_count, uint32_t *out_looted, uint32_t *out_remaining);

#ifdef __cplusplus
}
#endif

#endif
