/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "div_world_sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static void test_skills_and_passives(void)
{
    div_world_sim_t sim;
    div_world_sim_init(&sim, false, false, 120 * 64.0, 304 * 64.0);
    int32_t atk0 = sim.hero.atk, mp0 = sim.hero.max_mp;
    char msg[96] = {0};
    CHECK(!div_world_sim_use_skill(&sim, 3u, NULL, msg, sizeof msg));
    sim.skill_points = 6;
    CHECK(div_world_sim_learn_skill(&sim, 0u, msg, sizeof msg));
    CHECK(sim.hero.atk == atk0 + 1);
    CHECK(div_world_sim_learn_skill(&sim, 48u, msg, sizeof msg));
    CHECK(sim.hero.max_mp == mp0 + 10);
    CHECK(div_world_sim_learn_skill(&sim, 64u, msg, sizeof msg));
    CHECK(sim.hero.trade_skill >= 2u);
    CHECK(div_world_sim_learn_skill(&sim, 3u, msg, sizeof msg));
    CHECK(div_world_sim_learn_skill(&sim, 32u, msg, sizeof msg));
    CHECK(div_world_sim_learn_skill(&sim, 65u, msg, sizeof msg));
    CHECK(!div_world_sim_learn_skill(&sim, 1u, msg, sizeof msg)); /* 0 skill pts left */

    /* Active skills across Warrior (3=War Cry), Mage (32=burn), Survivor (65=haste) */
    CHECK(div_world_sim_use_skill(&sim, 3u, NULL, msg, sizeof msg));
    CHECK(sim.warcry_timer > 0.0f && sim.hero.atk == atk0 + 7);
    CHECK(div_world_sim_use_skill(&sim, 32u, NULL, msg, sizeof msg));
    CHECK(sim.skill_cds[32u] > 0.0f);
    CHECK(!div_world_sim_use_skill(&sim, 32u, NULL, msg, sizeof msg)); /* cooldown blocks recast */
    CHECK(div_world_sim_use_skill(&sim, 65u, NULL, msg, sizeof msg));
    CHECK(sim.haste_timer > 0.0f);
    div_world_sim_tick(&sim, NULL, NULL, 1.0f, 0.0, 0.0, NULL, NULL);
    CHECK(sim.skill_cds[32u] < 2.0f);
    div_world_sim_tick(&sim, NULL, NULL, 2.0f, 0.0, 0.0, NULL, NULL);
    CHECK(sim.skill_cds[32u] == 0.0f);
    div_world_sim_free(&sim);
}

static void test_alchemy_sockets_encumbrance(void)
{
    div_world_sim_t sim;
    div_world_sim_init(&sim, false, false, 120 * 64.0, 304 * 64.0);
    char msg[96] = {0};
    CHECK(div_world_sim_alchemy_recipe(&sim, 0u, msg, sizeof msg));
    CHECK(div_world_sim_alchemy_recipe(&sim, 1u, msg, sizeof msg));
    div_world_sim_add_item(&sim, DIV_ITEM_POTION_MP, "Mana Potion", 1, 30);
    CHECK(div_world_sim_alchemy_recipe(&sim, 2u, msg, sizeof msg));
    int32_t atk_before = sim.hero.atk;
    CHECK(div_world_sim_alchemy_recipe(&sim, 3u, msg, sizeof msg));
    CHECK(sim.hero.atk == atk_before + 1);

    /* Charm socketing */
    div_sim_item_t charm_test = { .kind = DIV_ITEM_MISC, .qty = 1, .name = "Uncharmed Trinket" };
    CHECK(!div_world_sim_item_is_charm(&charm_test));
    strcpy(charm_test.name, "Charm Stone");
    CHECK(div_world_sim_item_is_charm(&charm_test));
    div_world_sim_add_item(&sim, DIV_ITEM_MISC, "Silver Trinket", 1, 25);
    uint32_t trinket_idx = UINT32_MAX;
    for (uint32_t i = 0; i < div_world_sim_total_items(&sim); ++i) {
        const div_sim_item_t *it = div_world_sim_item_at_const(&sim, i);
        if (it && strcmp(it->name, "Silver Trinket") == 0) trinket_idx = i;
    }
    CHECK(trinket_idx != UINT32_MAX);
    CHECK(!div_world_sim_socket_charm(&sim, 2u, trinket_idx, msg, sizeof msg));
    CHECK(strcmp(msg, "Select a charm") == 0 && div_world_sim_item_at_const(&sim, trinket_idx)->qty == 1);
    div_world_sim_add_item(&sim, DIV_ITEM_MISC, "Charm Stone", 1, 25);
    uint32_t charm_idx = UINT32_MAX, gear_idx = 2u;
    for (uint32_t i = 0; i < sim.item_count; ++i)
        if (div_world_sim_item_is_charm(&sim.items[i])) charm_idx = i;
    CHECK(charm_idx != UINT32_MAX);
    int32_t atk2 = sim.hero.atk;
    CHECK(div_world_sim_socket_charm(&sim, gear_idx, charm_idx, msg, sizeof msg));
    CHECK(sim.hero.atk == atk2 + 5);

    /* Carry weight & encumbrance */
    int32_t w0 = div_world_sim_carry_weight(&sim);
    int32_t max_w = div_world_sim_max_carry_weight(&sim);
    CHECK(w0 > 0 && max_w > w0);
    div_world_sim_free(&sim);
}

static void test_bd_doll_battlefield_soulforge(void)
{
    div_world_sim_t sim;
    div_world_sim_init(&sim, true, true, 172 * 64.0, 586 * 64.0);
    char msg[96] = {0};
    CHECK(div_world_sim_set_doll_class(&sim, DIV_DOLL_MAGE, msg, sizeof msg));
    CHECK(sim.doll_class == DIV_DOLL_MAGE);
    CHECK(div_world_sim_toggle_doll(&sim, msg, sizeof msg) && sim.doll_active);
    CHECK(div_world_sim_enter_battlefield(&sim, msg, sizeof msg));
    CHECK(sim.in_battlefield && sim.bf_floor == 1u);
    /* Clear all enemies on Floor 1 -> Next Floor Rift auto-spawns. */
    uint32_t snap = sim.entity_count;
    for (uint32_t i = 0; i < snap; ++i) {
        if (sim.entities[i].kind == DIV_ENT_ENEMY && sim.entities[i].alive)
            div_world_sim_apply_enemy_damage(&sim, NULL, &sim.entities[i], 999);
    }
    uint32_t next_rift = 0, exit_rift = 0;
    for (uint32_t i = 0; i < sim.entity_count; ++i) {
        if (sim.entities[i].kind == DIV_ENT_PORTAL && strcmp(sim.entities[i].name, "Next Floor Rift") == 0)
            next_rift = sim.entities[i].id;
        if (sim.entities[i].kind == DIV_ENT_PORTAL && strcmp(sim.entities[i].name, "BF Exit Rift") == 0)
            exit_rift = sim.entities[i].id;
    }
    CHECK(next_rift != 0 && exit_rift != 0);
    CHECK(div_world_sim_interact_entity(&sim, NULL, next_rift, NULL, NULL, msg, sizeof msg));
    CHECK(sim.in_battlefield && sim.bf_floor == 2u);
    exit_rift = 0;
    for (uint32_t i = 0; i < sim.entity_count; ++i)
        if (sim.entities[i].kind == DIV_ENT_PORTAL && strcmp(sim.entities[i].name, "BF Exit Rift") == 0)
            exit_rift = sim.entities[i].id;
    CHECK(exit_rift != 0);
    CHECK(div_world_sim_interact_entity(&sim, NULL, exit_rift, NULL, NULL, msg, sizeof msg));
    CHECK(!sim.in_battlefield && sim.bf_floor == 0u);

    /* Soul-Forge shared death -> game_over -> respawn */
    CHECK(div_ada_init(DIV_CAMPAIGN_BD, DIV_RULE_CLASSIC, 1u) == DIV_OK);
    div_ada_campaign_reset(DIV_CAMPAIGN_BD);
    sim.hero.max_hp = sim.hero.hp = 120;
    sim.dk_hero.max_hp = sim.dk_hero.hp = 115;
    sim.party_active = 1u;
    sim.entity_count = 0u;
    CHECK(div_ada_campaign_soulforge_sync(115u, 115u) == DIV_OK);
    sim.projs[0] = (div_sim_proj_t){ .active = true, .from_enemy = true, .x = sim.dkx, .y = sim.dky,
                                    .damage = 4 + sim.dk_hero.def / 2, .ttl = 1.0f };
    div_world_sim_tick(&sim, NULL, NULL, 0.05f, 0.0, 0.0, NULL, NULL);
    CHECK(sim.dk_hero.hp == 111 && sim.hero.hp == 116);
    sim.party_active = 0u;
    sim.hero.hp = 1;
    sim.dk_hero.hp = 1;
    CHECK(div_ada_campaign_soulforge_sync(1u, (uint32_t)sim.hero.max_hp) == DIV_OK);
    sim.projs[0] = (div_sim_proj_t){ .active = true, .from_enemy = true, .x = sim.x, .y = sim.y,
                                    .damage = 50, .ttl = 1.0f };
    div_world_sim_tick(&sim, NULL, NULL, 0.05f, 0.0, 0.0, NULL, NULL);
    CHECK(sim.game_over && sim.hero.hp == 0 && sim.dk_hero.hp == 0);
    div_world_sim_respawn(&sim);
    CHECK(!sim.game_over && sim.hero.hp > 0 && sim.dk_hero.hp > 0);
    div_world_sim_free(&sim);

    /* BD Act 1 Imp Jailer drops Cell Escape Key */
    div_world_sim_init(&sim, true, false, 172 * 64.0, 586 * 64.0);
    for (uint32_t i = 0; i < sim.entity_count; ++i) {
        if (strcmp(sim.entities[i].name, "Imp Jailer") == 0) {
            div_world_sim_apply_enemy_damage(&sim, NULL, &sim.entities[i], 999);
            break;
        }
    }
    bool has_cell_key = false;
    for (uint32_t i = 0; i < sim.item_count; ++i)
        if (sim.items[i].kind == DIV_ITEM_KEY && strcmp(sim.items[i].name, "Cell Escape Key") == 0) has_cell_key = true;
    CHECK(has_cell_key);
    div_world_sim_free(&sim);
}

static void test_traps_levers_and_v4_save(void)
{
    div_world_sim_t sim, loaded = {0};
    div_world_sim_init(&sim, false, false, 120 * 64.0, 304 * 64.0);
    char msg[96] = {0};
    uint32_t lever_id = 0, trap_id = 0, switch_id = 0;
    for (uint32_t i = 0; i < sim.entity_count; ++i) {
        if (sim.entities[i].kind == DIV_ENT_LEVER) lever_id = sim.entities[i].id;
        if (sim.entities[i].kind == DIV_ENT_TRAP) trap_id = sim.entities[i].id;
        if (sim.entities[i].kind == DIV_ENT_SWITCH) switch_id = sim.entities[i].id;
    }
    CHECK(lever_id != 0 && trap_id != 0 && switch_id != 0);
    CHECK(div_world_sim_interact_entity(&sim, NULL, lever_id, NULL, NULL, msg, sizeof msg));
    for (uint32_t i = 0; i < sim.entity_count; ++i)
        if (sim.entities[i].kind == DIV_ENT_DOOR) CHECK(sim.entities[i].open);
    CHECK(div_world_sim_interact_entity(&sim, NULL, trap_id, NULL, NULL, msg, sizeof msg));
    /* Secret switch spawns Secret Stash once and rejects duplicate pulls. */
    CHECK(div_world_sim_interact_entity(&sim, NULL, switch_id, NULL, NULL, msg, sizeof msg));
    uint32_t stash_count = 0;
    for (uint32_t i = 0; i < sim.entity_count; ++i)
        if (sim.entities[i].kind == DIV_ENT_CHEST && strcmp(sim.entities[i].name, "Secret Stash") == 0) ++stash_count;
    CHECK(stash_count == 1u);
    CHECK(!div_world_sim_interact_entity(&sim, NULL, switch_id, NULL, NULL, msg, sizeof msg));
    stash_count = 0;
    for (uint32_t i = 0; i < sim.entity_count; ++i)
        if (sim.entities[i].kind == DIV_ENT_CHEST && strcmp(sim.entities[i].name, "Secret Stash") == 0) ++stash_count;
    CHECK(stash_count == 1u);

    /* v5 save/load round-trip preserves skills, battlefield state, day_phase & shroud count. */
    CHECK(div_world_sim_learn_skill(&sim, 5u, msg, sizeof msg));
    sim.day_phase = 0.625f;
    sim.shroud_explored_count = 42u;
    const char *tmp_dir = getenv("TMPDIR");
    char save_path[512];
    snprintf(save_path, sizeof save_path, "%s/div_test_a4_v4.divs1", (tmp_dir && tmp_dir[0]) ? tmp_dir : ".");
    CHECK(div_world_sim_save_file(&sim, NULL, save_path) == DIV_OK);
    loaded.is_bd = false;
    CHECK(div_world_sim_load_file(&loaded, NULL, save_path) == DIV_OK);
    CHECK(loaded.skill_levels[5u] == 1u);
    CHECK(loaded.day_phase > 0.62f && loaded.day_phase < 0.63f);
    CHECK(loaded.shroud_explored_count == 42u);
    remove(save_path);
    div_world_sim_free(&loaded);
    div_world_sim_free(&sim);

    div_world_sim_init(&sim, true, true, 0.0, 0.0);
    sim.hero.max_hp = 120; sim.hero.hp = 100;
    sim.dk_hero.max_hp = 100; sim.dk_hero.hp = 60;
    memset(&loaded, 0, sizeof loaded);
    loaded.is_bd = true;
    CHECK(div_world_sim_save_file(&sim, NULL, save_path) == DIV_OK);
    CHECK(div_world_sim_load_file(&loaded, NULL, save_path) == DIV_OK);
    CHECK(loaded.hero.hp == 100 && loaded.dk_hero.hp == 60);
    remove(save_path);
    div_world_sim_free(&loaded);
    div_world_sim_free(&sim);

    div_world_sim_init(&sim, true, true, 0.0, 0.0); sim.dk_joined = true;
    sim.hero.max_hp = 120; sim.hero.hp = 80; sim.dk_hero.max_hp = 100; sim.dk_hero.hp = 80;
    sim.hero.stat_points = 1;
    CHECK(div_world_sim_allocate_stat(&sim, 3u));
    CHECK(sim.hero.hp == 92 && sim.dk_hero.hp == 92); div_world_sim_free(&sim);
}

int main(void)
{
    divinity_init();
    CHECK(div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_CLASSIC, 12345u) == DIV_OK);
    test_skills_and_passives();
    test_alchemy_sockets_encumbrance();
    test_bd_doll_battlefield_soulforge();
    test_traps_levers_and_v4_save();
    puts("test_retail_rpg_systems: PASS");
    return 0;
}
