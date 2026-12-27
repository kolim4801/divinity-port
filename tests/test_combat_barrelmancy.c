#include "divinity/abi.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "%s:%d: %s failed\n",                              \
                    __FILE__, __LINE__, #condition);                            \
            exit(EXIT_FAILURE);                                                \
        }                                                                      \
    } while (0)

static void check_abi_contract(void)
{
    CHECK(DIV_RULE_CLASSIC == 0u);
    CHECK(DIV_RULE_MODERN_BALANCE == UINT32_C(1));
    CHECK(DIV_RULE_NIGHTMARE == (UINT32_C(1) << 3));
    CHECK((DIV_RULE_NIGHTMARE & (DIV_RULE_MODERN_BALANCE | DIV_RULE_RANDOMIZER |
                                 DIV_RULE_ENDLESS_RIFT)) == 0u);
    CHECK((DIV_RULE_MODERN_BALANCE & (DIV_RULE_RANDOMIZER | DIV_RULE_ENDLESS_RIFT)) == 0u);
    CHECK((DIV_RULE_RANDOMIZER & DIV_RULE_ENDLESS_RIFT) == 0u);
    CHECK(DIV_MAX_PLAYERS >= 2u);
    CHECK(sizeof(div_sha256_t) == 32u);
    CHECK(offsetof(div_sha256_t, bytes) == 0u);
    CHECK(sizeof(div_tick_input_batch_t) == 112u);
    CHECK(offsetof(div_tick_input_batch_t, players) == 16u);
    CHECK(sizeof(((div_tick_input_batch_t *)0)->players) /
              sizeof(div_input_frame_t) == DIV_MAX_PLAYERS);
    CHECK(sizeof(div_render_snapshot_t) == 160u);
    CHECK(offsetof(div_render_snapshot_t, rules_flags) == 12u);
    CHECK(offsetof(div_render_snapshot_t, players) == 32u);
    CHECK(sizeof(((div_render_snapshot_t *)0)->players) /
              sizeof(div_player_snapshot_t) == DIV_MAX_PLAYERS);
}

static void check_nightmare_and_modern_tuning(void)
{
    uint32_t mult, hp_pct, dmg_pct, divine, summon, shield;
    div_sha256_t classic_digest, nightmare_digest, digest;

    div_ada_rules_reset(0);
    CHECK(div_ada_rules_get_nightmare_scale(&mult, &hp_pct, &dmg_pct) == DIV_OK);
    CHECK(mult == 1 && hp_pct == 100 && dmg_pct == 100);
    CHECK(div_ada_rules_digest(&classic_digest) == DIV_OK);
    div_ada_rules_set_nightmare(1);
    CHECK(div_ada_rules_get_nightmare_scale(&mult, &hp_pct, &dmg_pct) == DIV_OK);
    CHECK(mult == 3 && hp_pct == 150 && dmg_pct == 135);
    CHECK(div_ada_rules_digest(&nightmare_digest) == DIV_OK);
    CHECK(memcmp(&classic_digest, &nightmare_digest, sizeof classic_digest) != 0);
    div_ada_rules_set_nightmare(0);
    CHECK(div_ada_rules_get_nightmare_scale(&mult, &hp_pct, &dmg_pct) == DIV_OK);
    CHECK(mult == 1 && hp_pct == 100 && dmg_pct == 100);
    CHECK(div_ada_rules_digest(&digest) == DIV_OK);
    CHECK(memcmp(&classic_digest, &digest, sizeof classic_digest) == 0);
    div_ada_rules_set_nightmare(1);
    div_ada_rules_reset(0);
    CHECK(div_ada_rules_get_nightmare_scale(&mult, &hp_pct, &dmg_pct) == DIV_OK);
    CHECK(mult == 1 && hp_pct == 100 && dmg_pct == 100);
    CHECK(div_ada_rules_digest(&digest) == DIV_OK);
    CHECK(memcmp(&classic_digest, &digest, sizeof classic_digest) == 0);
    CHECK(div_ada_rules_get_nightmare_scale(NULL, &hp_pct, &dmg_pct) == DIV_ERR_INVALID);

    div_ada_rules_reset(0);
    CHECK(div_ada_rules_get_modern_tuning(&divine, &summon, &shield) == DIV_OK);
    CHECK(divine == 0 && summon == 100 && shield == 100);
    div_ada_rules_reset(1);
    CHECK(div_ada_rules_get_modern_tuning(&divine, &summon, &shield) == DIV_OK);
    CHECK(divine == 1 && summon == 145 && shield == 135);
    CHECK(div_ada_rules_get_modern_tuning(NULL, &summon, &shield) == DIV_ERR_INVALID);
}

static void check_c_struct_values(void)
{
    div_tick_input_batch_t input = {0};
    div_render_snapshot_t render = {0};
    div_sha256_t digest = {0};
    div_sha256_t copy = {0};

    input.tick = UINT64_C(42);
    input.active_mask = UINT32_C(3);
    input.players[0].active = 1u;
    input.players[1].active = 1u;
    render.tick = input.tick;
    render.rules_flags = DIV_RULE_MODERN_BALANCE;
    render.players[0].active = input.players[0].active;
    render.players[1].active = input.players[1].active;
    CHECK(render.tick == 42u && input.active_mask == 3u);
    CHECK(render.rules_flags == DIV_RULE_MODERN_BALANCE);
    CHECK(render.players[0].active && render.players[1].active);
    digest.bytes[0] = 0x12u;
    digest.bytes[31] = 0x34u;
    memcpy(&copy, &digest, sizeof(copy));
    CHECK(memcmp(digest.bytes, copy.bytes, sizeof(digest.bytes)) == 0);
    copy.bytes[31] ^= 1u;
    CHECK(memcmp(digest.bytes, copy.bytes, sizeof(digest.bytes)) != 0);
}

static void check_cc(void)
{
    uint32_t applied = 0, remaining = 0;

    div_ada_rules_reset(0);
    CHECK(div_ada_rules_spawn_actor(1, 0, 0, 32768, 32768) == DIV_OK);
    for (unsigned i = 0; i < 40; ++i) {
        CHECK(div_ada_rules_apply_cc(1, 8, &applied) == DIV_OK);
        CHECK(applied == 8);
        CHECK(div_ada_rules_tick_cc(1, &remaining) == DIV_OK);
        CHECK(remaining == 7);
    }

    div_ada_rules_reset(1);
    CHECK(div_ada_rules_spawn_actor(1, 0, 0, 32768, 32768) == DIV_OK);
    CHECK(div_ada_rules_apply_cc(1, 8, &applied) == DIV_OK && applied == 8);
    CHECK(div_ada_rules_tick_cc(1, &remaining) == DIV_OK && remaining == 7);
    CHECK(div_ada_rules_apply_cc(1, 8, &applied) == DIV_OK && applied == 4);
    CHECK(div_ada_rules_apply_cc(1, 8, &applied) == DIV_OK && applied == 0);
    CHECK(div_ada_rules_tick_cc(1, &remaining) == DIV_OK && remaining == 0);
    CHECK(div_ada_rules_apply_cc(1, 8, &applied) == DIV_OK && applied == 0);
}

static void check_barrel(void)
{
    const int32_t start = 32768, destination = 3 * 65536 + 32768;
    int32_t x = 0, y = 0;
    uint32_t remaining = 0;
    div_sha256_t before, after;

    div_ada_rules_reset(0);
    CHECK(div_ada_rules_digest(&before) == DIV_OK);
    CHECK(div_ada_rules_spawn_actor(1, 0, 0, start, start) == DIV_OK);
    CHECK(div_ada_rules_spawn_object(1, 1, 0, 0) == DIV_OK);
    CHECK(div_ada_rules_spawn_object(2, 5, 0, 0) == DIV_OK);
    CHECK(div_ada_rules_put_in_container(1, 2, 1) == DIV_OK);
    /* Release object locks before the throw. */
    CHECK(div_ada_rules_tick_cc(1, &remaining) == DIV_OK);
    CHECK(div_ada_rules_throw_object(1, 1, destination, start, 1) == DIV_OK);
    CHECK(div_ada_rules_warp_to_pyramid(1, 2, &x, &y) == DIV_OK);
    CHECK(x == destination && y == start);
    CHECK(div_ada_rules_destroy_container(1) == DIV_OK);
    CHECK(div_ada_rules_destroy_container(1) != DIV_OK);
    x = y = 0;
    CHECK(div_ada_rules_warp_to_pyramid(1, 2, &x, &y) == DIV_OK);
    CHECK(x == destination && y == start);
    CHECK(div_ada_rules_digest(&after) == DIV_OK);
    CHECK(memcmp(&before, &after, sizeof before) != 0);
    div_ada_rules_reset(0);
    CHECK(div_ada_rules_digest(&after) == DIV_OK);
    CHECK(memcmp(&before, &after, sizeof before) == 0);
}

static void check_coop(void)
{
    div_sha256_t initial, joined, left, reset;

    div_ada_coop_reset();
    CHECK(div_ada_coop_digest(&initial) == DIV_OK);
    CHECK(div_ada_coop_join_p2() == DIV_OK);
    CHECK(div_ada_coop_digest(&joined) == DIV_OK);
    CHECK(memcmp(&initial, &joined, sizeof initial) != 0);
    CHECK(div_ada_coop_warp_p2_to_p1() == DIV_OK);
    CHECK(div_ada_coop_leave_p2() == DIV_OK);
    CHECK(div_ada_coop_digest(&left) == DIV_OK);
    CHECK(memcmp(&joined, &left, sizeof left) != 0);
    div_ada_coop_reset();
    CHECK(div_ada_coop_digest(&reset) == DIV_OK);
    CHECK(memcmp(&initial, &reset, sizeof initial) == 0);
    CHECK(div_ada_coop_join_p2() == DIV_OK);
    CHECK(div_ada_coop_digest(&reset) == DIV_OK);
    CHECK(memcmp(&joined, &reset, sizeof joined) == 0);
}

static void check_replay(void)
{
    div_sha256_t hash = {{0}}, other, initial, changed, reset;
    uint32_t slot = 99, paused = 99;
    uint64_t first = 99;

    hash.bytes[0] = 0x12;
    hash.bytes[31] = 0x34;
    other = hash;
    other.bytes[31] ^= 1;
    div_ada_replay_reset();
    CHECK(div_ada_replay_digest(&initial) == DIV_OK);
    for (uint32_t i = 0; i < 6; ++i) {
        CHECK(div_ada_replay_commit_autosave(i + 1, &hash, &slot) == DIV_OK);
        CHECK(slot == i % 5);
    }
    CHECK(div_ada_replay_record_checkpoint(100, &hash) == DIV_OK);
    CHECK(div_ada_replay_compare_peer(100, &hash, &paused, &first) == DIV_OK);
    CHECK(paused == 0 && first == 0);
    CHECK(div_ada_replay_compare_peer(100, &other, &paused, &first) == DIV_ERR_CHECKSUM);
    CHECK(paused == 1 && first == 100);
    CHECK(div_ada_replay_record_checkpoint(101, &hash) == DIV_OK);
    CHECK(div_ada_replay_compare_peer(101, &other, &paused, &first) == DIV_ERR_CHECKSUM);
    CHECK(paused == 1 && first == 100);
    CHECK(div_ada_replay_digest(&changed) == DIV_OK);
    CHECK(memcmp(&initial, &changed, sizeof initial) != 0);
    div_ada_replay_reset();
    CHECK(div_ada_replay_digest(&reset) == DIV_OK);
    CHECK(memcmp(&initial, &reset, sizeof initial) == 0);
    const uint64_t high_tick = UINT64_C(0x100000001);
    CHECK(div_ada_replay_record_checkpoint(high_tick, &hash) == DIV_OK);
    CHECK(div_ada_replay_compare_peer(high_tick, &hash, &paused, &first) == DIV_OK);
    CHECK(paused == 0 && first == 0);
    CHECK(div_ada_replay_compare_peer(high_tick, &other, &paused, &first) == DIV_ERR_CHECKSUM);
    CHECK(paused == 1 && first == high_tick);
    CHECK(div_ada_replay_commit_autosave(high_tick, &hash, &slot) == DIV_OK);
    div_ada_replay_reset();
}

int main(void)
{
    divinity_init();
    check_abi_contract();
    check_nightmare_and_modern_tuning();
    check_c_struct_values();
    check_cc();
    check_barrel();
    check_coop();
    check_replay();
    divinity_final();
    puts("PASS: ABI, CC, barrelmancy, co-op and replay");
    return 0;
}
