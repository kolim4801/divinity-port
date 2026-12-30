/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "div_world_sim.h"
#include "div_story_runtime.h"
#include "div_sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

static char path[1024];
static int temp_created;
static void cleanup_temp(void) { if (temp_created) (void)remove(path); }

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "check failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)

static uint32_t read32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void write32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4u; ++i) p[i] = (uint8_t)(value >> (i * 8u));
}

static int write_save(uint8_t *data, size_t size)
{
    div_sha256_t hash;
    div_sha256_bytes(data + 52u, size - 52u, &hash);
    memcpy(data + 20u, hash.bytes, sizeof hash.bytes);
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    size_t written = fwrite(data, 1u, size, f);
    int status = fclose(f);
    return written != size || status != 0;
}

static int same_dk(const div_world_sim_t *a, const div_world_sim_t *b)
{
    if (a->dk_item_count != b->dk_item_count || a->dk_skill_points != b->dk_skill_points ||
        a->dk_warcry_timer != b->dk_warcry_timer || a->dk_haste_timer != b->dk_haste_timer ||
        memcmp(a->dk_skill_levels, b->dk_skill_levels, sizeof a->dk_skill_levels) != 0 ||
        memcmp(a->dk_skill_cds, b->dk_skill_cds, sizeof a->dk_skill_cds) != 0) return 0;
    for (uint32_t i = 0; i < a->dk_item_count; ++i) {
        const div_sim_item_t *x = &a->dk_items[i], *y = &b->dk_items[i];
        if (x->id != y->id || x->kind != y->kind || strcmp(x->name, y->name) != 0 ||
            x->qty != y->qty || x->value != y->value || x->equipped != y->equipped ||
            x->slot != y->slot || x->charm_bonus != y->charm_bonus || x->power != y->power ||
            x->durability != y->durability || x->max_durability != y->max_durability ||
            x->weight != y->weight) return 0;
    }
    return 1;
}

static int test_v13(div_world_sim_t *sim, div_world_sim_t *loaded, const uint8_t *thumb)
{
    div_story_runtime_t story = {0}, loaded_story = {0};
    CHECK(div_story_runtime_init(&story, NULL, true) == DIV_OK);
    CHECK(div_story_runtime_init(&loaded_story, NULL, true) == DIV_OK);
    CHECK(div_osiris_rt_set_flag(&story.osiris_rt, "BD_TEST_FLAG", 7));
    int32_t flag_val = 0;
    float old_cd = sim->dk_skill_cds[0], old_warcry = sim->dk_warcry_timer;
    float old_haste = sim->dk_haste_timer;
    sim->dk_skill_cds[0] = 1.25f;
    sim->dk_warcry_timer = 2.0f;
    sim->dk_haste_timer = 3.0f;
    CHECK(div_world_sim_payload_size(13u) == div_world_sim_payload_size(6u));
    for (unsigned mode = 0; mode < 3u; ++mode) {
        div_story_runtime_t *save_story = mode == 2u ? &story : NULL;
        int status = mode == 0u ? div_world_sim_save_file(sim, save_story, path) :
            div_world_sim_save_file_with_thumb(sim, save_story, path, thumb, DIV_SIM_THUMB_BYTES);
        CHECK(status == DIV_OK);
        FILE *f = fopen(path, "rb");
        CHECK(f != NULL);
        uint8_t header[52];
        CHECK(fread(header, 1u, sizeof header, f) == sizeof header);
        CHECK(fclose(f) == 0);
        CHECK(header[8] == 13u && header[9] == 0u && header[10] == 0u && header[11] == 0u);
        bool has_thumb = false;
        CHECK(div_world_sim_probe_save_file(true, mode == 2u ? &loaded_story : NULL, path,
              false, NULL, 0u, NULL, NULL, &has_thumb, NULL) == DIV_OK);
        CHECK(has_thumb == (mode != 0u));
        CHECK(div_world_sim_load_file(loaded, mode == 2u ? &loaded_story : NULL, path) == DIV_OK);
        CHECK(same_dk(sim, loaded));
        if (mode == 2u) CHECK(div_osiris_rt_get_flag(&loaded_story.osiris_rt, "BD_TEST_FLAG", &flag_val) && flag_val == 7);
    }
    CHECK(div_world_sim_save_file(sim, NULL, path) == DIV_OK);
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL && fseek(f, 0, SEEK_END) == 0);
    long length = ftell(f);
    CHECK(length > 52 && fseek(f, 0, SEEK_SET) == 0);
    size_t size = (size_t)length;
    uint8_t *data = malloc(size + 1u);
    CHECK(data != NULL && fread(data, 1u, size, f) == size && fclose(f) == 0);
    size_t extra = 52u + read32(data + 12u);
    CHECK(extra + 28u <= size);
    size_t base = 4u + read32(data + extra) + 24u;
    CHECK(extra + base + 4u <= size);
    for (unsigned i = 0; i < 6u; ++i)
        base += (size_t)read32(data + extra + 4u + read32(data + extra) + i * 4u) * 8u;
    size_t dk = extra + base + 4u;
    CHECK(dk + 8u <= size && memcmp(data + dk, DIV_SIM_DK_MAGIC, 8u) == 0);
    data[dk] ^= 1u;
    CHECK(write_save(data, size) == 0);
    CHECK(div_world_sim_load_file(loaded, NULL, path) != DIV_OK);
    data[dk] ^= 1u;
    write32(data + 16u, read32(data + 16u) - 1u);
    CHECK(write_save(data, size - 1u) == 0);
    CHECK(div_world_sim_load_file(loaded, NULL, path) != DIV_OK);
    write32(data + 16u, read32(data + 16u) + 2u);
    data[size] = 0u;
    CHECK(write_save(data, size + 1u) == 0);
    CHECK(div_world_sim_load_file(loaded, NULL, path) != DIV_OK);
    write32(data + 8u, 6u);
    write32(data + 16u, (uint32_t)base);
    CHECK(write_save(data, extra + base) == 0);
    loaded->dk_item_count = 0u;
    loaded->dk_skill_points = 0;
    CHECK(div_world_sim_load_file(loaded, NULL, path) == DIV_OK);
    CHECK(loaded->dk_item_count == 2u && loaded->dk_skill_points == 3);
    free(data);
    sim->dk_skill_cds[0] = old_cd;
    sim->dk_warcry_timer = old_warcry;
    sim->dk_haste_timer = old_haste;
    div_story_runtime_free(&loaded_story);
    div_story_runtime_free(&story);
    return 0;
}

int main(void)
{
    divinity_init();
    CHECK(div_ada_init(DIV_CAMPAIGN_BD, DIV_RULE_CLASSIC, 1u) == DIV_OK);
    div_ada_osiris_reset();
    div_ada_quest_reset();
    const uint8_t cmp[32] = {1,0,0,0, 7,0,0,0, 1,0,0,0, 5,0,0,0, 2,0,0,0, 3,0,0,0, 4,0,0,0, 6,0,0,0};
    div_magic_table_t magic = {0};
    CHECK(div_magic_cmp_parse(cmp, sizeof cmp, &magic) == DIV_OK && magic.count == 1 && magic.entries[0].id == 7);
    div_magic_free(&magic);
    CHECK(div_magic_cmp_parse(cmp, 5, &magic) != DIV_OK);
    const char dat[] = "7 1 5 2 3 4 6\n";
    CHECK(div_magic_dat_parse(dat, sizeof dat - 1, &magic) == DIV_OK && magic.count == 1 && magic.entries[0].after_frames == 6);
    div_magic_free(&magic);
    CHECK(div_magic_dat_parse("1 2", 3, &magic) != DIV_OK);
    CHECK(div_magic_dat_parse("1\0 2", 4, &magic) == DIV_ERR_INVALID);
    const char skills[] = "new skill \"test\"\nname \"\\rUFire\\rB\"\nPassive\n";
    div_bd_skill_table_t bd = {0};
    CHECK(div_bd_skills_parse(skills, sizeof skills - 1, &bd) == DIV_OK && bd.count == 1);
    CHECK(bd.entries[0].passive && strcmp(bd.entries[0].name, "Fire") == 0);
    div_bd_skills_free(&bd);
    CHECK(div_bd_skills_parse("new skill bad", 13, &bd) != DIV_OK);
    CHECK(div_bd_skills_parse("a\0b", 3, &bd) == DIV_ERR_INVALID);
    const char long_id[] = "new skill \"0123456789012345678901234567890123456789012345678901234567890123\"\n";
    CHECK(div_bd_skills_parse(long_id, sizeof long_id - 1, &bd) == DIV_ERR_INVALID);
    char long_field[320];
    const char name_prefix[] = "new skill \"test\"\nname \"";
    memcpy(long_field, name_prefix, sizeof name_prefix - 1u);
    memset(long_field + sizeof name_prefix - 1u, 'a', 96u);
    memcpy(long_field + sizeof name_prefix - 1u + 96u, "\"\n", 3u);
    CHECK(div_bd_skills_parse(long_field, strlen(long_field), &bd) == DIV_ERR_INVALID);
    const char desc_prefix[] = "new skill \"test\"\ngeneral description \"";
    memcpy(long_field, desc_prefix, sizeof desc_prefix - 1u);
    memset(long_field + sizeof desc_prefix - 1u, 'a', 256u);
    memcpy(long_field + sizeof desc_prefix - 1u + 256u, "\"\n", 3u);
    CHECK(div_bd_skills_parse(long_field, strlen(long_field), &bd) == DIV_ERR_INVALID);
    const char bad_cost[] = "new skill \"test\"\nCost 100abc\n";
    const char bad_grouping[] = "new skill \"test\"\ngrouping 0,2xyz\n";
    CHECK(div_bd_skills_parse(bad_cost, sizeof bad_cost - 1, &bd) == DIV_ERR_INVALID);
    CHECK(div_bd_skills_parse("Cost", sizeof "Cost" - 1, &bd) == DIV_ERR_INVALID);
    CHECK(div_bd_skills_parse("Cost 10", sizeof "Cost 10" - 1, &bd) == DIV_ERR_INVALID);
    CHECK(div_bd_skills_parse(bad_grouping, sizeof bad_grouping - 1, &bd) == DIV_ERR_INVALID);
    div_skill_prop_table_t props = {0};
    const char prop[] = "SkillList \"test\" List 1, 2\n";
    CHECK(div_skillprops_parse(prop, sizeof prop - 1, &props) == DIV_OK && props.count == 1 && props.entries[0].value_count == 2);
    div_props_free(&props);
    CHECK(div_skillprops_parse("SkillList bad", 13, &props) != DIV_OK);
    CHECK(div_skillprops_parse("a\0b", 3, &props) == DIV_ERR_INVALID);
    const char too_many[] = "SkillList \"test\" List 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17\n";
    CHECK(div_skillprops_parse(too_many, sizeof too_many - 1, &props) == DIV_ERR_BOUNDS);
    div_alignment_table_t alignment = {0};
    const char align[] = "new alignment \"friend\"\ndefault 10\nnew entity \"hero\"\n";
    CHECK(div_alignment_parse(align, sizeof align - 1, &alignment) == DIV_OK && alignment.count == 1 && alignment.entries[0].default_rel == 10 && alignment.entries[0].entity_count == 1);
    div_alignment_free(&alignment);
    CHECK(div_alignment_parse("new alignment bad", 17, &alignment) != DIV_OK);
    CHECK(div_alignment_parse("a\0b", 3, &alignment) == DIV_ERR_INVALID);
    const char bad_default[] = "new alignment \"friend\"\ndefault 50xyz\n";
    CHECK(div_alignment_parse(bad_default, sizeof bad_default - 1, &alignment) == DIV_ERR_INVALID);
    const char bad_entity[] = "new alignment \"friend\"\nnew entity \"unterminated";
    CHECK(div_alignment_parse(bad_entity, sizeof bad_entity - 1, &alignment) == DIV_ERR_INVALID);
    CHECK(div_alignment_parse("default", sizeof "default" - 1, &alignment) == DIV_ERR_INVALID);
    CHECK(div_alignment_parse("default 50", sizeof "default 50" - 1, &alignment) == DIV_ERR_INVALID);
    CHECK(div_alignment_parse("new entity", sizeof "new entity" - 1, &alignment) == DIV_ERR_INVALID);

    div_world_sim_t sim, loaded;
    div_world_sim_init(&sim, true, true, 100, 100);
    div_world_sim_init(&loaded, true, true, 100, 100);
    loaded.party_active = 0; loaded.item_count = 1; loaded.extra_item_count = 0;
    loaded.items[0] = (div_sim_item_t){.kind = DIV_ITEM_POTION_HP, .qty = 0};
    div_world_sim_queue_cmd(&loaded, DIV_CMD_USE_ITEM, 0, 0, 0);
    CHECK(loaded.cmd_queue_len == 0);

    loaded.dk_joined = true; loaded.party_active = 1;
    loaded.x = 100; loaded.y = 100; loaded.dkx = 300; loaded.dky = 400;
    loaded.hero.gold = 31;
    loaded.dk_item_count = 2;
    loaded.dk_items[0] = (div_sim_item_t){.kind = DIV_ITEM_WEAPON, .qty = 1, .equipped = true,
                                         .durability = 9, .max_durability = 10};
    loaded.dk_items[1] = (div_sim_item_t){.kind = DIV_ITEM_MISC, .qty = 1, .name = "Charm Stone"};
    uint32_t fx = loaded.fx_head;
    CHECK(div_world_sim_socket_charm(&loaded, 0, 1, NULL, 0));
    CHECK(loaded.fx[fx].active && loaded.fx[fx].kind == DIV_FX_SPARK &&
          loaded.fx[fx].x == loaded.dkx && loaded.fx[fx].y == loaded.dky);
    fx = loaded.fx_head;
    CHECK(div_world_sim_enchant(&loaded, NULL, 0));
    CHECK(loaded.fx[fx].active && loaded.fx[fx].kind == DIV_FX_SPARK &&
          loaded.fx[fx].x == loaded.dkx && loaded.fx[fx].y == loaded.dky);
    fx = loaded.fx_head;
    CHECK(div_world_sim_repair_all(&loaded, NULL, 0));
    CHECK(loaded.fx[fx].active && loaded.fx[fx].kind == DIV_FX_SPARK &&
          loaded.fx[fx].x == loaded.dkx && loaded.fx[fx].y == loaded.dky);

    uint32_t hero_items = sim.item_count + sim.extra_item_count;
    sim.dk_joined = true;
    sim.party_active = 1;
    sim.dk_item_count = 2;
    div_world_sim_add_item(&sim, DIV_ITEM_POTION_HP, "DK Health Potion", 2, 25);
    CHECK(sim.dk_item_count == 3u);
    sim.dk_hero.hp = 1;
    sim.dk_hero.max_hp = 100;
    fx = sim.fx_head;
    CHECK(div_world_sim_use_item(&sim, 2, NULL, 0) && sim.dk_hero.hp > 1);
    CHECK(sim.item_count + sim.extra_item_count == hero_items);
    CHECK(sim.fx[fx].active && sim.fx[fx].x == sim.dkx && sim.fx[fx].y == sim.dky);
    CHECK(div_world_sim_sell_item(&sim, 2, NULL, 0));
    CHECK(div_world_sim_item_at_const(&sim, 2) == &sim.dk_items[2] && sim.dk_items[2].qty == 0);
    CHECK(sim.item_count + sim.extra_item_count == hero_items);
    sim.dk_item_count = 2;
    sim.dk_hero.hp = 1;
    int32_t hero_potions = sim.items[0].qty;
    fx = sim.fx_head;
    CHECK(div_world_sim_use_potion(&sim, DIV_ITEM_POTION_HP, NULL, 0));
    CHECK(sim.dk_hero.hp > 1 && sim.items[0].qty == hero_potions - 1);
    CHECK(sim.fx[fx].active && sim.fx[fx].kind == DIV_FX_HEAL && sim.fx[fx].x == sim.dkx && sim.fx[fx].y == sim.dky);
    div_world_sim_add_item(&sim, DIV_ITEM_POTION_MP, "DK Mana Potion", 1, 25);
    sim.dk_hero.mp = 1;
    int32_t hero_mp = sim.hero.mp;
    div_world_sim_queue_cmd(&sim, DIV_CMD_USE_POTION, DIV_ITEM_POTION_MP, 0, 0);
    div_world_sim_tick(&sim, NULL, NULL, 0.01f, 0, 0, NULL, NULL);
    CHECK(sim.dk_hero.mp > 1 && sim.hero.mp == hero_mp);
    sim.party_active = 1;
    sim.dk_hero.mp = 1;
    hero_mp = sim.hero.mp;
    div_world_sim_add_item(&sim, DIV_ITEM_POTION_MP, "DK Mana Potion", 1, 25);
    div_world_sim_queue_cmd(&sim, DIV_CMD_USE_ITEM, 2, 0, 0);
    div_world_sim_tick(&sim, NULL, NULL, 0.01f, 0, 0, NULL, NULL);
    CHECK(sim.dk_hero.mp > 1 && sim.hero.mp == hero_mp);
    sim.party_active = 1;
    sim.dk_skill_levels[3] = 1;
    sim.skill_levels[3] = 1;
    div_world_sim_recalc_stats(&sim);
    int32_t dk_atk = sim.dk_hero.atk;
    int32_t hero_atk = sim.hero.atk;
    CHECK(div_world_sim_use_skill(&sim, 3, NULL, NULL, 0) && sim.dk_hero.atk == dk_atk + 5);
    CHECK(sim.hero.atk == hero_atk);
    sim.party_active = 0;
    sim.dk_warcry_timer = 0.0f;
    div_world_sim_recalc_stats(&sim);
    dk_atk = sim.dk_hero.atk;
    CHECK(div_world_sim_use_skill(&sim, 3, NULL, NULL, 0) && sim.hero.atk == hero_atk + 5);
    CHECK(sim.dk_hero.atk == dk_atk);
    sim.party_active = 1;
    sim.entity_count = 0;
    sim.dk_skill_levels[32] = 1;
    sim.dk_skill_levels[35] = 1;
    CHECK(sim.dk_skill_levels[33] == 0 && !div_world_sim_use_skill(&sim, 33, NULL, NULL, 0));
    int32_t dk_mp = sim.dk_hero.mp;
    CHECK(!div_world_sim_use_skill(&sim, 32, NULL, NULL, 0) && sim.dk_hero.mp == dk_mp && sim.dk_skill_cds[32] == 0.0f);
    sim.dk_hero.hp = 1;
    sim.dk_hero.mp = sim.dk_hero.max_mp;
    CHECK(div_world_sim_use_skill(&sim, 35, NULL, NULL, 0) && sim.dk_skill_cds[35] > 0.0f);
    CHECK(!div_world_sim_use_skill(&sim, 35, NULL, NULL, 0));
    CHECK(atexit(cleanup_temp) == 0);
#ifdef _WIN32
    char dir[MAX_PATH];
    DWORD dir_len = GetTempPathA(MAX_PATH, dir);
    CHECK(dir_len > 0 && dir_len < MAX_PATH);
    CHECK(GetTempFileNameA(dir, "div", 0, path) != 0);
    temp_created = 1;
#else
    const char *dir = getenv("TMPDIR");
    if (!dir || !*dir) dir = ".";
    int path_len = snprintf(path, sizeof path, "%s/div-test-skills-dk-XXXXXX", dir);
    CHECK(path_len > 0 && (size_t)path_len < sizeof path);
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    temp_created = 1;
    CHECK(close(fd) == 0);
#endif
    div_world_sim_init(&loaded, true, true, 100, 100);
    int32_t saved_gold = sim.hero.gold;
    uint8_t saved_bonus = sim.dk_items[0].charm_bonus;
    sim.party_active = 1;
    sim.hero.gold = 30;
    sim.dk_items[0].charm_bonus = 19u;
    CHECK(sim.dk_items[0].equipped && sim.dk_items[0].kind == DIV_ITEM_WEAPON);
    CHECK(div_world_sim_enchant(&sim, NULL, 0) && sim.dk_items[0].charm_bonus == 20u);
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_OK);
    FILE *enchant_file = fopen(path, "rb");
    CHECK(enchant_file != NULL);
    uint8_t enchant_header[12];
    CHECK(fread(enchant_header, 1u, sizeof enchant_header, enchant_file) == sizeof enchant_header);
    CHECK(fclose(enchant_file) == 0);
    CHECK(memcmp(enchant_header, "DIVS1\0\0\0", 8u) == 0 && read32(enchant_header + 8u) == 13u);
    CHECK(div_world_sim_load_file(&loaded, NULL, path) == DIV_OK && loaded.dk_items[0].charm_bonus == 20u);
    sim.hero.gold = saved_gold;
    sim.dk_items[0].charm_bonus = saved_bonus;
    div_world_sim_recalc_stats(&sim);
    CHECK(div_world_sim_learn_skill(&sim, 0, NULL, 0));
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_OK);
    CHECK(div_world_sim_load_file(&loaded, NULL, path) == DIV_OK);
    CHECK(loaded.dk_skill_levels[0] == 1 && loaded.dk_item_count == sim.dk_item_count && loaded.dk_skill_points == sim.dk_skill_points);
    static uint8_t thumb[DIV_SIM_THUMB_BYTES];
    thumb[0] = 123;
    CHECK(test_v13(&sim, &loaded, thumb) == 0);
    CHECK(div_world_sim_save_file_with_thumb(&sim, NULL, path, thumb, sizeof thumb) == DIV_OK);
    bool has_thumb = false;
    CHECK(div_world_sim_probe_save_file(true, NULL, path, false, NULL, 0, NULL, NULL, &has_thumb, NULL) == DIV_OK && has_thumb);
    CHECK(div_world_sim_load_file(&loaded, NULL, path) == DIV_OK && loaded.dk_skill_levels[0] == 1);
    int32_t dk_points = sim.dk_skill_points, dk_level = sim.dk_hero.level, dk_stats = sim.dk_hero.stat_points;
    sim.hero.xp = sim.hero.xp_next - 1;
    div_sim_entity_t enemy = {.kind = DIV_ENT_ENEMY, .alive = true, .hp = 1, .xp_value = 1};
    div_world_sim_apply_enemy_damage(&sim, NULL, &enemy, 1);
    CHECK(!enemy.alive && sim.dk_skill_points == dk_points + 1 && sim.dk_hero.level == dk_level + 1);
    CHECK(sim.dk_hero.stat_points == dk_stats + 2);
    CHECK(sim.dk_hero.xp == sim.hero.xp && sim.dk_hero.xp_next == sim.hero.xp_next);
    const uint32_t xp_table[] = {0, 0, 450};
    div_world_sim_apply_xp_table(&sim, xp_table, 3);
    CHECK(sim.hero.xp_next == 450 && sim.dk_hero.xp_next == sim.hero.xp_next);
    loaded.item_count = loaded.extra_item_count = loaded.dk_item_count = 0;
    loaded.dk_joined = true;
    loaded.entity_count = 1;
    loaded.entities[0] = (div_sim_entity_t){.id = 123, .kind = DIV_ENT_DOOR, .lock_level = 5};
    loaded.party_active = 1;
    loaded.hero.lockpick_skill = 1; loaded.hero.agi = 0;
    loaded.dk_skill_levels[65] = 2;
    div_world_sim_recalc_stats(&loaded);
    loaded.dk_hero.agi = 0;
    CHECK(!div_world_sim_lockpick(&loaded, 123, NULL, 0));
    loaded.dk_hero.agi = 10;
    CHECK(div_world_sim_lockpick(&loaded, 123, NULL, 0));
    loaded.entities[0].lock_level = 5;
    loaded.dk_hero.lockpick_skill = 1;
    CHECK(!div_world_sim_lockpick(&loaded, 123, NULL, 0));
    loaded.dk_items[0] = (div_sim_item_t){.kind = DIV_ITEM_KEY, .qty = 1};
    loaded.dk_item_count = 1; loaded.party_active = 0;
    CHECK(div_world_sim_lockpick(&loaded, 123, NULL, 0));
    loaded.entities[0].lock_level = 5;
    loaded.dk_items[0].qty = 0;
    loaded.items[0] = (div_sim_item_t){.kind = DIV_ITEM_KEY, .qty = 1};
    loaded.item_count = 1; loaded.party_active = 1;
    CHECK(div_world_sim_lockpick(&loaded, 123, NULL, 0));
    loaded.items[0].qty = 0;
    loaded.dk_items[0] = (div_sim_item_t){.kind = DIV_ITEM_PYRAMID, .qty = 1};
    loaded.party_active = 0; loaded.x = 10; loaded.y = 20;
    loaded.dkx = 30; loaded.dky = 40; loaded.pyramid_placed = false;
    CHECK(div_world_sim_use_pyramid(&loaded, NULL, 0));
    CHECK(loaded.pyramid_x == 10 && loaded.pyramid_y == 20);
    loaded.party_active = 1;
    div_world_sim_queue_cmd(&loaded, DIV_CMD_USE_ITEM, 0, 0, 0);
    div_world_sim_tick(&loaded, NULL, NULL, 0.01f, 0, 0, NULL, NULL);
    CHECK(loaded.dkx == 10 && loaded.dky == 20 && loaded.x == 42 && loaded.y == 20);
    CHECK(remove(path) == 0);
    temp_created = 0;
    loaded.party_active = 1;
    loaded.hero.mp = 0; loaded.dk_hero.mp = 50;
    CHECK(div_world_sim_cast_fireball(&loaded, NULL, NULL, 0));
    CHECK(loaded.dk_hero.mp == 35 && loaded.hero.mp == 0);
    loaded.hero.hp = 1; loaded.dk_hero.hp = 1;
    CHECK(div_world_sim_cast_heal(&loaded, NULL, 0));
    CHECK(loaded.dk_hero.mp == 23 && loaded.hero.mp == 0 && loaded.dk_hero.hp > 1);
    CHECK(loaded.hero.hp == (loaded.dk_hero.hp < loaded.hero.max_hp ? loaded.dk_hero.hp : loaded.hero.max_hp));
    loaded.hero.stat_points = 0; loaded.dk_hero.stat_points = 1;
    int32_t capped_str = loaded.dk_hero.str; loaded.dk_hero.str = 100000;
    CHECK(!div_world_sim_allocate_stat(&loaded, 0) && loaded.dk_hero.stat_points == 1); loaded.dk_hero.str = capped_str;
    int32_t hero_str = loaded.hero.str, dk_str = loaded.dk_hero.str;
    CHECK(div_world_sim_allocate_stat(&loaded, 0));
    CHECK(loaded.dk_hero.str == dk_str + 1 && loaded.dk_hero.stat_points == 0 && loaded.hero.str == hero_str);
    loaded.entity_count = 0;
    memset(loaded.projs, 0, sizeof loaded.projs);
    loaded.party_active = 1; loaded.dkx = 300; loaded.dky = 400; loaded.dk_yaw = 0;
    loaded.hero.mp = 50; loaded.dk_hero.mp = 50;
    div_world_sim_queue_cmd(&loaded, DIV_CMD_FIREBALL, 0, 0, 0);
    div_world_sim_tick(&loaded, NULL, NULL, 0.01f, 0, 0, NULL, NULL);
    CHECK(loaded.dk_hero.mp == 35 && loaded.hero.mp == 50);
    CHECK(loaded.projs[0].active && loaded.projs[0].x > 300 && loaded.projs[0].x < 305 && loaded.projs[0].y == 400);
    loaded.party_active = 1; loaded.dk_hero.hp = 1;
    div_world_sim_queue_cmd(&loaded, DIV_CMD_HEAL, 0, 0, 0);
    div_world_sim_tick(&loaded, NULL, NULL, 0.01f, 0, 0, NULL, NULL);
    CHECK(loaded.dk_hero.mp == 23 && loaded.hero.mp == 50 && loaded.dk_hero.hp > 1);
    loaded.party_active = 1; loaded.dk_item_count = DIV_SIM_MAX_ITEMS;
    for (uint32_t i = 0; i < DIV_SIM_MAX_ITEMS; ++i)
        loaded.dk_items[i] = (div_sim_item_t){.kind = DIV_ITEM_WEAPON, .qty = 1};
    loaded.entity_count = 2;
    loaded.entities[0] = (div_sim_entity_t){.id = 201, .kind = DIV_ENT_CHEST, .gold_value = 10};
    loaded.entities[1] = (div_sim_entity_t){.id = 202, .kind = DIV_ENT_LOOT, .gold_value = 10};
    char loot_msg[32];
    int32_t gold = loaded.hero.gold;
    CHECK(!div_world_sim_interact_entity(&loaded, NULL, 201, NULL, NULL, loot_msg, sizeof loot_msg));
    CHECK(!loaded.entities[0].looted && !loaded.entities[0].open && !strcmp(loot_msg, "Inventory full") && loaded.hero.gold == gold);
    CHECK(!div_world_sim_interact_entity(&loaded, NULL, 202, NULL, NULL, loot_msg, sizeof loot_msg));
    CHECK(!loaded.entities[1].looted && !strcmp(loot_msg, "Inventory full") && loaded.hero.gold == gold);
    loaded.dk_hero.level = INT32_MAX; loaded.dk_hero.mp = 50; loaded.doll_active = false;
    CHECK(div_world_sim_toggle_doll(&loaded, NULL, 0) && loaded.doll_max_hp == 1000000);
    div_world_scene_render_hud_vitals_party(NULL, NULL, 0, 0, 0, true, 0, 0, 0, 0, 0, 0, 0);
    loaded.dk_joined = true; loaded.party_active = 1;
    loaded.item_count = 0; loaded.extra_item_count = 0; loaded.dk_item_count = 0;
    loaded.dk_items[loaded.dk_item_count++] = (div_sim_item_t){.kind = DIV_ITEM_POTION_HP, .qty = 1, .name = "Health Potion"};
    loaded.items[loaded.item_count++] = (div_sim_item_t){.kind = DIV_ITEM_POTION_HP, .qty = 1, .name = "Restoration Potion"};
    loaded.dk_hero.hp = loaded.dk_hero.max_hp;
    loaded.dk_hero.max_mp = 50; loaded.dk_hero.mp = 10;
    CHECK(!div_world_sim_use_potion(&loaded, DIV_ITEM_POTION_HP, NULL, 0));
    CHECK(loaded.items[0].qty == 1);
    CHECK(div_world_sim_has_potion(&loaded, DIV_ITEM_POTION_MP));
    CHECK(div_world_sim_use_potion(&loaded, DIV_ITEM_POTION_MP, NULL, 0));
    CHECK(loaded.dk_hero.mp == loaded.dk_hero.max_mp && loaded.items[0].qty == 0);
    loaded.dk_joined = true; loaded.party_active = 1u;
    loaded.cmd_queue_len = 1u; loaded.queued_cmd = DIV_CMD_ATTACK;
    loaded.path_len = 1u; loaded.target_entity_id = 42u;
    CHECK(div_world_sim_set_party_active(&loaded, 0u));
    CHECK(loaded.party_active == 0u && loaded.cmd_queue_len == 0u &&
          loaded.queued_cmd == DIV_CMD_NONE && loaded.path_len == 0u &&
          loaded.target_entity_id == 0u);
    CHECK(!div_world_sim_set_party_active(&loaded, 0u));
    div_world_sim_free(&sim);
    div_world_sim_free(&loaded);
    return 0;
}
