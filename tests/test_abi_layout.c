#include "divinity/abi.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "%s:%d: %s failed\n",                             \
                    __FILE__, __LINE__, #condition);                            \
            exit(EXIT_FAILURE);                                                \
        }                                                                      \
    } while (0)

#define CHECK_SIZE(type, size) CHECK(sizeof(type) == (size))
#define CHECK_OFFSET(type, member, offset) CHECK(offsetof(type, member) == (offset))

static void check_layout(void)
{
    CHECK_SIZE(div_sha256_t, 32);
    CHECK_OFFSET(div_sha256_t, bytes, 0);

    CHECK_SIZE(div_input_frame_t, 24);
    CHECK_OFFSET(div_input_frame_t, move_x, 0);
    CHECK_OFFSET(div_input_frame_t, move_y, 2);
    CHECK_OFFSET(div_input_frame_t, buttons, 4);
    CHECK_OFFSET(div_input_frame_t, target_x, 8);
    CHECK_OFFSET(div_input_frame_t, target_y, 12);
    CHECK_OFFSET(div_input_frame_t, target_id, 16);
    CHECK_OFFSET(div_input_frame_t, action_kind, 20);
    CHECK_OFFSET(div_input_frame_t, active, 21);
    CHECK_OFFSET(div_input_frame_t, reserved, 22);

    CHECK_SIZE(div_tick_input_batch_t, 112);
    CHECK_OFFSET(div_tick_input_batch_t, tick, 0);
    CHECK_OFFSET(div_tick_input_batch_t, active_mask, 8);
    CHECK_OFFSET(div_tick_input_batch_t, reserved, 12);
    CHECK_OFFSET(div_tick_input_batch_t, players, 16);

    CHECK_SIZE(div_player_snapshot_t, 32);
    CHECK_OFFSET(div_player_snapshot_t, entity_id, 0);
    CHECK_OFFSET(div_player_snapshot_t, pos_x_q16, 4);
    CHECK_OFFSET(div_player_snapshot_t, pos_y_q16, 8);
    CHECK_OFFSET(div_player_snapshot_t, hp, 12);
    CHECK_OFFSET(div_player_snapshot_t, max_hp, 16);
    CHECK_OFFSET(div_player_snapshot_t, mana, 20);
    CHECK_OFFSET(div_player_snapshot_t, max_mana, 22);
    CHECK_OFFSET(div_player_snapshot_t, status_flags, 24);
    CHECK_OFFSET(div_player_snapshot_t, active, 25);
    CHECK_OFFSET(div_player_snapshot_t, cc_ticks, 26);
    CHECK_OFFSET(div_player_snapshot_t, level, 27);
    CHECK_OFFSET(div_player_snapshot_t, reserved, 28);

    CHECK_SIZE(div_render_snapshot_t, 160);
    CHECK_OFFSET(div_render_snapshot_t, tick, 0);
    CHECK_OFFSET(div_render_snapshot_t, campaign_id, 8);
    CHECK_OFFSET(div_render_snapshot_t, rules_flags, 12);
    CHECK_OFFSET(div_render_snapshot_t, entity_count, 16);
    CHECK_OFFSET(div_render_snapshot_t, door_open_mask, 20);
    CHECK_OFFSET(div_render_snapshot_t, light_version, 24);
    CHECK_OFFSET(div_render_snapshot_t, reserved, 28);
    CHECK_OFFSET(div_render_snapshot_t, players, 32);

    CHECK_SIZE(div_audio_event_t, 16);
    CHECK_OFFSET(div_audio_event_t, event_kind, 0);
    CHECK_OFFSET(div_audio_event_t, cue_id, 2);
    CHECK_OFFSET(div_audio_event_t, world_x, 4);
    CHECK_OFFSET(div_audio_event_t, world_y, 8);
    CHECK_OFFSET(div_audio_event_t, gain_q12, 12);
    CHECK_OFFSET(div_audio_event_t, flags, 14);

    CHECK_SIZE(div_audio_event_batch_t, 144);
    CHECK_OFFSET(div_audio_event_batch_t, tick, 0);
    CHECK_OFFSET(div_audio_event_batch_t, count, 8);
    CHECK_OFFSET(div_audio_event_batch_t, eax_preset, 12);
    CHECK_OFFSET(div_audio_event_batch_t, events, 16);

    CHECK_SIZE(div_osiris_ir_header_t, 32);
    CHECK_OFFSET(div_osiris_ir_header_t, magic, 0);
    CHECK_OFFSET(div_osiris_ir_header_t, version, 4);
    CHECK_OFFSET(div_osiris_ir_header_t, fact_count, 8);
    CHECK_OFFSET(div_osiris_ir_header_t, rule_count, 12);
    CHECK_OFFSET(div_osiris_ir_header_t, goal_count, 16);
    CHECK_OFFSET(div_osiris_ir_header_t, string_count, 20);
    CHECK_OFFSET(div_osiris_ir_header_t, event_count, 24);
    CHECK_OFFSET(div_osiris_ir_header_t, reserved, 28);

    CHECK_SIZE(div_legacy_record_t, 96);
    CHECK_OFFSET(div_legacy_record_t, magic, 0);
    CHECK_OFFSET(div_legacy_record_t, schema_version, 4);
    CHECK_OFFSET(div_legacy_record_t, mode, 8);
    CHECK_OFFSET(div_legacy_record_t, source_build, 12);
    CHECK_OFFSET(div_legacy_record_t, import_id, 16);
    CHECK_OFFSET(div_legacy_record_t, hero_archetype, 24);
    CHECK_OFFSET(div_legacy_record_t, gold_share, 28);
    CHECK_OFFSET(div_legacy_record_t, item_ids, 32);
    CHECK_OFFSET(div_legacy_record_t, skill_mask, 44);
    CHECK_OFFSET(div_legacy_record_t, hero_name, 48);
    CHECK_OFFSET(div_legacy_record_t, digest, 64);

    CHECK_SIZE(div_coop_state_t, 32);
    CHECK_OFFSET(div_coop_state_t, connected_mask, 0);
    CHECK_OFFSET(div_coop_state_t, soul_forge_active, 4);
    CHECK_OFFSET(div_coop_state_t, active_act, 8);
    CHECK_OFFSET(div_coop_state_t, paused, 12);
    CHECK_OFFSET(div_coop_state_t, shared_hp, 16);
    CHECK_OFFSET(div_coop_state_t, shared_max_hp, 20);
    CHECK_OFFSET(div_coop_state_t, vote_mask, 24);
    CHECK_OFFSET(div_coop_state_t, reserved, 28);
}

static void step_ticks(uint64_t first_tick, uint64_t count)
{
    for (uint64_t tick = first_tick; tick < first_tick + count; ++tick) {
        div_tick_input_batch_t inputs = {
            .tick = tick,
            .active_mask = UINT32_C(1) | ((uint32_t)(tick % 8) << 1),
        };
        for (uint32_t player = 0; player < DIV_MAX_PLAYERS; ++player) {
            div_input_frame_t *frame = &inputs.players[player];
            frame->move_x = (int16_t)((int)((tick + 3u * player) % 17) - 8);
            frame->move_y = (int16_t)((int)((3 * tick + player) % 13) - 6);
            frame->buttons = (tick + 7u * player) % 31 == 0 ? 1u : 0u;
            frame->active = (tick + player) % 11 == 0 ? 1u : 0u;
        }

        div_render_snapshot_t render;
        div_audio_event_batch_t audio;
        CHECK(div_ada_step_tick(&inputs, &render, &audio) == DIV_OK);
        CHECK(render.tick == tick);
        CHECK(audio.tick == tick);
        CHECK(audio.count <= DIV_MAX_AUDIO_EVENTS);
    }
}

int main(void)
{
    const uint64_t seed = UINT64_C(0x123456789ABCDEF0);
    div_tick_input_batch_t inputs = {0};
    div_render_snapshot_t render = {.tick = UINT64_MAX};
    div_audio_event_batch_t audio = {.tick = UINT64_MAX};
    div_sha256_t hash_a;
    div_sha256_t hash_b;
    div_sha256_t hash_after_restore;
    div_sha256_t hash_fresh;
    uint8_t snap[512];
    uint8_t corrupt[sizeof(snap)];
    size_t snap_len = 0;

    check_layout();
    divinity_init();
    CHECK(div_ada_abi_version() == DIV_ABI_VERSION);
    CHECK(div_ada_step_tick(&inputs, &render, &audio) == DIV_ERR_INVALID);
    CHECK(render.tick == UINT64_MAX);
    CHECK(audio.tick == UINT64_MAX);
    CHECK(div_ada_reset(seed) == DIV_ERR_INVALID);
    CHECK(div_ada_state_sha256(&hash_a) == DIV_ERR_INVALID);
    CHECK(div_ada_serialize_snapshot(snap, sizeof(snap), &snap_len) == DIV_ERR_INVALID);

    CHECK(div_ada_init(0, DIV_RULE_CLASSIC, seed) == DIV_ERR_INVALID);
    CHECK(div_ada_init(99, DIV_RULE_CLASSIC, seed) == DIV_ERR_INVALID);
    CHECK(div_ada_init(DIV_CAMPAIGN_DD1, 0x10u, seed) == DIV_ERR_INVALID);
    CHECK(div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_NIGHTMARE, seed) == DIV_OK);
    CHECK(div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_MODERN_BALANCE, seed) == DIV_OK);

    CHECK(div_ada_step_tick(NULL, &render, &audio) == DIV_ERR_INVALID);
    CHECK(div_ada_step_tick(&inputs, NULL, &audio) == DIV_ERR_INVALID);
    CHECK(div_ada_step_tick(&inputs, &render, NULL) == DIV_ERR_INVALID);
    CHECK(div_ada_state_sha256(NULL) == DIV_ERR_INVALID);
    CHECK(div_ada_serialize_snapshot(NULL, sizeof(snap), &snap_len) == DIV_ERR_INVALID);
    CHECK(div_ada_serialize_snapshot(snap, sizeof(snap), NULL) == DIV_ERR_INVALID);

    step_ticks(1, 1000);
    CHECK(div_ada_state_sha256(&hash_a) == DIV_OK);
    size_t required_len = 0;
    CHECK(div_ada_serialize_snapshot(snap, 1, &required_len) == DIV_ERR_BOUNDS);
    CHECK(required_len > 1 && required_len <= sizeof(snap));
    CHECK(div_ada_serialize_snapshot(snap, sizeof(snap), &snap_len) == DIV_OK);
    CHECK(snap_len == required_len);

    CHECK(div_ada_restore_snapshot(NULL, snap_len) == DIV_ERR_INVALID);
    CHECK(div_ada_restore_snapshot(snap, snap_len - 1) == DIV_ERR_BOUNDS);
    CHECK(div_ada_restore_snapshot(snap, snap_len + 1) == DIV_ERR_BOUNDS);
    enum { snapshot_payload_offset = 12 };
    CHECK(snap_len > snapshot_payload_offset);
    memcpy(corrupt, snap, snap_len);
    corrupt[snapshot_payload_offset] ^= 1u;
    CHECK(div_ada_restore_snapshot(corrupt, snap_len) == DIV_ERR_CHECKSUM);
    memcpy(corrupt, snap, snap_len);
    corrupt[0] ^= 1u;
    CHECK(div_ada_restore_snapshot(corrupt, snap_len) == DIV_ERR_INVALID);

    CHECK(div_ada_reset(UINT64_C(0xDEADBEEFCAFEBABE)) == DIV_OK);
    step_ticks(1, 50);
    CHECK(div_ada_restore_snapshot(snap, snap_len) == DIV_OK);
    CHECK(div_ada_state_sha256(&hash_b) == DIV_OK);
    CHECK(memcmp(hash_a.bytes, hash_b.bytes, 32) == 0);
    step_ticks(1001, 100);
    CHECK(div_ada_state_sha256(&hash_after_restore) == DIV_OK);

    CHECK(div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_MODERN_BALANCE, seed) == DIV_OK);
    step_ticks(1, 1100);
    CHECK(div_ada_state_sha256(&hash_fresh) == DIV_OK);
    CHECK(memcmp(hash_after_restore.bytes, hash_fresh.bytes, 32) == 0);

    fputs("state_sha256=", stdout);
    for (size_t i = 0; i < sizeof(hash_a.bytes); ++i) {
        printf("%02" PRIx8, hash_a.bytes[i]);
    }
    putchar('\n');
    divinity_final();
    return EXIT_SUCCESS;
}
