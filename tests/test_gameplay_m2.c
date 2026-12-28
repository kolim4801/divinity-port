/* SPDX-License-Identifier: GPL-3.0-or-later */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#elif !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif
#include "divinity/abi.h"
#include "divinity/media.h"
#include "div_story_runtime.h"
#include "div_world_sim.h"
#include "div_sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "test_gameplay_m2 FAIL line %d: %s\n", __LINE__, #cond); exit(1); } } while (0)

typedef struct { uint8_t bytes[128]; size_t bits; } bit_writer_t;

static void temp_dir(char *out, size_t cap)
{
#ifdef _WIN32
    char base[MAX_PATH];
    DWORD n = GetTempPathA(MAX_PATH, base);
    CHECK(n > 0 && n < MAX_PATH);
    for (unsigned i = 0; i < 1000u; ++i) {
        int len = snprintf(out, cap, "%sdiv-m2-%lu-%u", base, (unsigned long)GetCurrentProcessId(), i);
        CHECK(len > 0 && (size_t)len < cap);
        if (CreateDirectoryA(out, NULL)) return;
        CHECK(GetLastError() == ERROR_ALREADY_EXISTS);
    }
    CHECK(false);
#else
    const char *base = getenv("TMPDIR");
    if (!base || !*base) base = ".";
    int n = snprintf(out, cap, "%s/div-m2-XXXXXX", base);
    CHECK(n > 0 && (size_t)n < cap && mkdtemp(out) != NULL);
#endif
}

static void make_dir(const char *path)
{
#ifdef _WIN32
    CHECK(CreateDirectoryA(path, NULL));
#else
    CHECK(mkdir(path, 0700) == 0);
#endif
}

static void remove_dir(const char *path)
{
#ifdef _WIN32
    CHECK(RemoveDirectoryA(path));
#else
    CHECK(rmdir(path) == 0);
#endif
}

static void path_join(char *out, size_t cap, const char *base, const char *suffix)
{
    int n = snprintf(out, cap, "%s/%s", base, suffix);
    CHECK(n > 0 && (size_t)n < cap);
}

static void write_bits(bit_writer_t *w, uint32_t value, unsigned count)
{
    CHECK(count <= 32 && w->bits + count <= sizeof w->bytes * 8);
    while (count != 0) {
        --count;
        if ((value >> count) & 1u)
            w->bytes[w->bits / 8] |= (uint8_t)(1u << (7 - w->bits % 8));
        ++w->bits;
    }
}

static void align_bits(bit_writer_t *w)
{
    while (w->bits % 8 != 0) write_bits(w, 0, 1);
}

static void start_code(bit_writer_t *w, uint8_t code)
{
    align_bits(w);
    write_bits(w, 1, 24);
    write_bits(w, code, 8);
}

static void test_story(void)
{
    div_story_runtime_t story = {0};
    div_story_dialog_t dlg;
    char msg[128];
    CHECK(div_story_runtime_init(&story, NULL, false) == DIV_OK);
    CHECK(story.quest_count >= 4);
    div_story_runtime_build_dialog(&story, false, 0, 0, &dlg);
    CHECK(dlg.choice_count >= 2 && dlg.speaker[0] && dlg.body[0]);
    CHECK(dlg.choices[0].effect == DIV_DLG_EFF_COMPLETE_QUEST);
    CHECK(div_story_runtime_choose(&story, &dlg.choices[0], msg, sizeof msg) == DIV_OK);
    CHECK(story.osiris_rules_executed > 0);
    CHECK(div_story_runtime_completed_count(&story) >= 1);
    uint32_t completed = div_story_runtime_completed_count(&story);
    CHECK(div_story_runtime_choose(&story, &dlg.choices[0], msg, sizeof msg) == DIV_OK);
    CHECK(div_story_runtime_completed_count(&story) == completed);
    CHECK(strcmp(msg, "Quest already completed.") == 0);
    div_story_runtime_free(&story);
}

static void test_world(void)
{
    div_story_runtime_t story = {0};
    div_world_sim_t sim = {0}, bd_sim;
    char msg[128];
    bool fireball = false, barrel = false;
    CHECK(div_story_runtime_init(&story, NULL, false) == DIV_OK);
    div_world_sim_init(&sim, false, false, 100.0, 100.0);
    CHECK(sim.hero.hp == 100 && sim.hero.mp == 60 && sim.hero.level == 1);
    CHECK(sim.hero.gold == 120 && sim.item_count >= 6 && sim.entity_count >= 4);
    sim.hero.hp = 50;
    CHECK(div_world_sim_use_item(&sim, 0, msg, sizeof msg));
    CHECK(sim.hero.hp > 50);
    int32_t mp = sim.hero.mp;
    CHECK(div_world_sim_cast_fireball(&sim, &story, msg, sizeof msg));
    CHECK(sim.hero.mp < mp);
    div_sim_entity_t *barrel_entity = NULL;
    for (uint32_t i = 0; i < sim.entity_count; ++i)
        if (sim.entities[i].kind == DIV_ENT_BARREL) { barrel_entity = &sim.entities[i]; break; }
    CHECK(barrel_entity != NULL);
    barrel_entity->x = sim.x + 10; barrel_entity->y = sim.y;
    CHECK(div_world_sim_throw_barrel(&sim, msg, sizeof msg));
    CHECK(!barrel_entity->alive);
    CHECK(!div_world_sim_throw_barrel(&sim, msg, sizeof msg));
    for (unsigned i = 0; i < DIV_SIM_MAX_PROJ; ++i) {
        fireball |= sim.projs[i].active && sim.projs[i].kind == DIV_PROJ_FIREBALL;
        barrel |= sim.projs[i].active && sim.projs[i].kind == DIV_PROJ_BARREL;
    }
    CHECK(fireball && barrel);
    div_sim_entity_t *enemy = NULL;
    for (uint32_t i = 0; i < sim.entity_count; ++i)
        if (sim.entities[i].kind == DIV_ENT_ENEMY && sim.entities[i].alive) {
            enemy = &sim.entities[i];
            break;
        }
    CHECK(enemy != NULL);
    enemy->xp_value = sim.hero.xp_next + 1;
    int32_t xp = sim.hero.xp;
    uint32_t entities = sim.entity_count;
    div_world_sim_apply_enemy_damage(&sim, &story, enemy, enemy->hp);
    CHECK(sim.kills >= 1 && sim.hero.xp > xp);
    CHECK(sim.entity_count == entities + 1 && sim.entities[entities].kind == DIV_ENT_LOOT);
    CHECK(sim.hero.level >= 2 && sim.hero.stat_points >= 2);
    int32_t strength = sim.hero.str, points = sim.hero.stat_points, atk = sim.hero.atk;
    CHECK(div_world_sim_allocate_stat(&sim, 0));
    CHECK(sim.hero.str == strength + 1 && sim.hero.atk == atk + 2 && sim.hero.stat_points == points - 1);
    sim.hero.stat_points = 3;
    int32_t agi = sim.hero.agi, def = sim.hero.def;
    int32_t intel = sim.hero.intel, max_mp = sim.hero.max_mp, current_mp = sim.hero.mp;
    int32_t con = sim.hero.con, max_hp = sim.hero.max_hp, current_hp = sim.hero.hp;
    CHECK(div_world_sim_allocate_stat(&sim, 1));
    CHECK(sim.hero.agi == agi + 1 && sim.hero.def == def + 1);
    CHECK(div_world_sim_allocate_stat(&sim, 2));
    CHECK(sim.hero.intel == intel + 1 && sim.hero.max_mp == max_mp + 8 && sim.hero.mp == current_mp + 8);
    CHECK(div_world_sim_allocate_stat(&sim, 3));
    CHECK(sim.hero.con == con + 1 && sim.hero.max_hp == max_hp + 12 && sim.hero.hp == current_hp + 12);
    CHECK(sim.hero.stat_points == 0);
    sim.paused = true;
    div_world_sim_queue_cmd(&sim, DIV_CMD_MOVE, 0, 200.0, 200.0);
    div_world_sim_tick(&sim, NULL, &story, 0.1f, 0, 0, NULL, NULL);
    CHECK(sim.x == sim.spawn_x && sim.y == sim.spawn_y && sim.queued_cmd == DIV_CMD_MOVE);
    sim.paused = false;
    div_world_sim_tick(&sim, NULL, &story, 0.1f, 0, 0, NULL, NULL);
    CHECK(sim.queued_cmd == DIV_CMD_NONE);
    sim.path_len = sim.path_idx = 0;
    sim.hero.hp = 10; sim.hero.mp = 60;
    sim.paused = true;
    div_world_sim_queue_cmd(&sim, DIV_CMD_HEAL, 0, 0, 0);
    div_world_sim_tick(&sim, NULL, &story, 0.1f, 0, 0, NULL, NULL);
    CHECK(sim.hero.hp == 10 && sim.queued_cmd == DIV_CMD_HEAL);
    sim.paused = false;
    div_world_sim_tick(&sim, NULL, &story, 0.1f, 0, 0, NULL, NULL);
    CHECK(sim.hero.hp == 50 && sim.queued_cmd == DIV_CMD_NONE);
    sim.hero.hp = 10; sim.paused = true;
    int32_t qty = sim.items[0].qty;
    div_world_sim_queue_cmd(&sim, DIV_CMD_USE_ITEM, 0, 0, 0);
    div_world_sim_tick(&sim, NULL, &story, 0.1f, 0, 0, NULL, NULL);
    CHECK(sim.hero.hp == 10 && sim.items[0].qty == qty && sim.queued_cmd == DIV_CMD_USE_ITEM);
    sim.paused = false;
    div_world_sim_tick(&sim, NULL, &story, 0.1f, 0, 0, NULL, NULL);
    CHECK(sim.hero.hp == 60 && sim.items[0].qty == qty - 1 && sim.queued_cmd == DIV_CMD_NONE);
sim.hero.hp = 10; sim.hero.mp = 60; sim.paused = true;
qty = sim.items[0].qty;
div_sim_entity_t *npc = NULL;
for (uint32_t i = 0; i < sim.entity_count; ++i)
    if (sim.entities[i].kind == DIV_ENT_NPC) { npc = &sim.entities[i]; break; }
CHECK(npc != NULL);
div_world_sim_queue_cmd(&sim, DIV_CMD_USE_ITEM, 0, 0, 0);
div_world_sim_queue_cmd(&sim, DIV_CMD_HEAL, 0, 0, 0);
div_world_sim_queue_cmd(&sim, DIV_CMD_INTERACT, npc->id, 0, 0);
div_world_sim_tick(&sim, NULL, &story, 0.1f, 0, 0, NULL, NULL);
CHECK(sim.cmd_queue_len == 3 && sim.hero.hp == 10 && sim.items[0].qty == qty);
sim.paused = false;
div_world_sim_tick(&sim, NULL, &story, 0.1f, 0, 0, NULL, NULL);
CHECK(sim.cmd_queue_len == 0 && sim.queued_cmd == DIV_CMD_NONE);
CHECK(sim.hero.hp == 100 && sim.items[0].qty == qty - 1);
CHECK(sim.pending_dialog && sim.pending_dialog_npc == npc->npc_index);
    div_world_sim_init(&bd_sim, true, true, 100.0, 100.0);
    CHECK(bd_sim.dk_joined);
    bd_sim.party_active = 1;
    double dkx = bd_sim.dkx, hero_x = bd_sim.x;
    div_world_sim_tick(&bd_sim, NULL, &story, 0.1f, 1.0, 0.0, NULL, NULL);
    CHECK(bd_sim.dkx > dkx && bd_sim.x == hero_x);
    enemy = NULL;
    for (uint32_t i = 0; i < bd_sim.entity_count; ++i)
        if (bd_sim.entities[i].kind == DIV_ENT_ENEMY && bd_sim.entities[i].alive) {
            enemy = &bd_sim.entities[i];
            break;
        }
    CHECK(enemy != NULL);
    bd_sim.dkx = 500.0; bd_sim.dky = 500.0;
    enemy->x = bd_sim.dkx + 10.0; enemy->y = bd_sim.dky;
    bd_sim.target_entity_id = enemy->id;
    int32_t enemy_hp = enemy->hp;
    div_world_sim_tick(&bd_sim, NULL, &story, 0.01f, 0, 0, NULL, NULL);
    CHECK(enemy->hp < enemy_hp);
    div_story_runtime_free(&story);
}

static void test_queued_attack(void)
{
    div_world_sim_t sim = {0};
    div_world_sim_init(&sim, false, false, 500.0, 500.0);
    div_world_scene_t empty = {0};
    CHECK(!div_world_scene_is_walkable(&empty, 510, 510, false));
    CHECK(div_world_sim_find_path(&sim, &empty, 500.0, 500.0, 510.0, 510.0) == 0);
    CHECK(div_world_sim_find_path(&sim, NULL, 500.0, 500.0, 510.0, 510.0) == 1);
    CHECK(sim.path_x[0] == 510.0 && sim.path_y[0] == 510.0);
    sim.entity_count = 1;
    sim.entities[0] = (div_sim_entity_t){
        .id = 1, .kind = DIV_ENT_ENEMY, .alive = true, .hp = 50, .x = 900.0, .y = 500.0
    };
    CHECK(div_world_sim_find_path(&sim, NULL, sim.x, sim.y, 100.0, 500.0) == 1);
    sim.paused = true;
    div_world_sim_queue_cmd(&sim, DIV_CMD_ATTACK, sim.entities[0].id, 0, 0);
    div_world_sim_tick(&sim, NULL, NULL, 0.1f, 0, 0, NULL, NULL);
    CHECK(sim.queued_cmd == DIV_CMD_ATTACK && sim.target_entity_id == 0);
    CHECK(sim.x == 500.0 && sim.y == 500.0 && sim.path_x[0] == 100.0);

    sim.paused = false;
    div_world_sim_tick(&sim, NULL, NULL, 0.1f, 0, 0, NULL, NULL);
    CHECK(sim.queued_cmd == DIV_CMD_NONE && sim.target_entity_id == sim.entities[0].id);
    CHECK(sim.path_len == 1 && sim.path_idx == 0);
    CHECK(sim.path_x[0] == sim.entities[0].x && sim.path_y[0] == sim.entities[0].y);
    CHECK(sim.x > 500.0 && sim.y == 500.0);
}

static void test_closed_door(void)
{
    div_world_sim_t sim;
    div_world_sim_init(&sim, false, false, 500.0, 500.0);
    sim.entity_count = 1;
    sim.entities[0] = (div_sim_entity_t){ .id = 1, .kind = DIV_ENT_DOOR, .x = 520.0, .y = 500.0 };
    CHECK(div_world_sim_find_path(&sim, NULL, 500.0, 500.0, 520.0, 500.0) == 0);
    div_world_sim_tick(&sim, NULL, NULL, 0.1f, 1, 0, NULL, NULL);
    CHECK(sim.x == 500.0);
    CHECK(div_world_sim_interact_entity(&sim, NULL, 1, NULL, NULL, NULL, 0));
    CHECK(div_world_sim_find_path(&sim, NULL, 500.0, 500.0, 520.0, 500.0) == 1);
    div_world_sim_tick(&sim, NULL, NULL, 0.1f, 1, 0, NULL, NULL);
    CHECK(sim.x > 500.0);
}

static void test_save(void)
{
    char dir[4096], path[4096], tmp_path[4096];
    temp_dir(dir, sizeof dir);
    path_join(path, sizeof path, dir, "save.divs1");
    path_join(tmp_path, sizeof tmp_path, dir, "save.divs1.tmp");
    const char sentinel[] = "unrelated file";
    FILE *tmp = fopen(tmp_path, "wb");
    CHECK(tmp != NULL);
    CHECK(fwrite(sentinel, 1, sizeof sentinel, tmp) == sizeof sentinel);
    CHECK(fclose(tmp) == 0);

    div_world_sim_t sim = {0}, sim2 = {0};
    div_story_runtime_t story = {0}, story2 = {0};
    CHECK(div_story_runtime_init(&story, NULL, false) == DIV_OK);
    CHECK(div_story_runtime_init(&story2, NULL, false) == DIV_OK);
    CHECK(story.quest_count >= 2 && story2.quest_count >= 2);
    CHECK(story.quests[0].id != story.quests[1].id);
    story.quests[0].state = DIV_QUEST_COMPLETED;
    story.quests[1].state = DIV_QUEST_ACTIVE;
    div_story_quest_t reordered = story2.quests[0];
    story2.quests[0] = story2.quests[1];
    story2.quests[1] = reordered;
    story2.quests[1].state = DIV_QUEST_ACTIVE;
    div_world_sim_init(&sim, false, false, 100.0, 100.0);
    div_world_sim_init(&sim2, false, false, 100.0, 100.0);
    sim.hero.hp = 77; sim.hero.gold = 321;
    sim.x = 555.0; sim.y = 666.0; sim.kills = 2;
    story.osiris_rules_executed = 123;
    CHECK(div_world_sim_save_file(&sim, &story, path) == DIV_OK);
    story2.osiris_rules_executed = 0; story2.osiris_goals_completed = 99;
    div_world_sim_t bd_save = {0};
    bd_save.is_bd = true;
    CHECK(div_world_sim_load_file(&bd_save, &story2, path) != DIV_OK);
    CHECK(div_world_sim_load_file(&sim2, &story2, path) == DIV_OK);
    uint32_t goal_count = 0;
    for (uint32_t g = 1; g <= 4; ++g) { uint32_t state = 0; if (div_ada_osiris_goal_state(g, &state) == DIV_OK && state == DIV_OSIRIS_GOAL_COMPLETED) ++goal_count; }
    CHECK(story2.osiris_rules_executed == 123 && story2.osiris_goals_completed == goal_count);
    CHECK(story2.quests[0].id == story.quests[1].id && story2.quests[0].state == DIV_QUEST_ACTIVE);
    CHECK(story2.quests[1].id == story.quests[0].id && story2.quests[1].state == DIV_QUEST_COMPLETED);
    CHECK(sim2.hero.hp == 77 && sim2.hero.gold == 321);
    CHECK(fabs(sim2.x - 555.0) < 0.01 && fabs(sim2.y - 666.0) < 0.01 && sim2.kills == 2);
    sim.hero.hp = 42; sim.hero.gold = 654; sim.x = 777.0;
    CHECK(div_world_sim_save_file(&sim, &story, path) == DIV_OK);
    CHECK(div_world_sim_load_file(&sim2, &story2, path) == DIV_OK);
    CHECK(sim2.hero.hp == 42 && sim2.hero.gold == 654 && fabs(sim2.x - 777.0) < 0.01);
    tmp = fopen(tmp_path, "rb");
    CHECK(tmp != NULL);
    char contents[sizeof sentinel];
    CHECK(fread(contents, 1, sizeof contents, tmp) == sizeof contents);
    CHECK(memcmp(contents, sentinel, sizeof sentinel) == 0);
    CHECK(fgetc(tmp) == EOF && !ferror(tmp));
    CHECK(fclose(tmp) == 0);
    CHECK(remove(tmp_path) == 0);
    FILE *f = fopen(path, "r+b");
    CHECK(f != NULL && fseek(f, 52, SEEK_SET) == 0);
    int byte = fgetc(f);
    CHECK(byte != EOF && fseek(f, 52, SEEK_SET) == 0);
    CHECK(fputc(byte ^ 1, f) != EOF && fclose(f) == 0);
    CHECK(div_world_sim_load_file(&sim2, &story2, path) != DIV_OK);
    sim.hero.max_hp = INT32_MAX; sim.hero.hp = INT32_MAX - 1;
    CHECK(div_world_sim_save_file(&sim, &story, path) == DIV_OK);
    CHECK(div_world_sim_load_file(&sim2, &story2, path) != DIV_OK);
    sim.hero.max_hp = 100; sim.hero.hp = 42;
    sim.pyramid_x = 1e20;
    CHECK(div_world_sim_save_file(&sim, &story, path) == DIV_OK);
    CHECK(div_world_sim_load_file(&sim2, &story2, path) != DIV_OK);
    sim.pyramid_x = 0.0;
    sim.item_count = 1;
    memset(sim.items[0].name, 'A', sizeof sim.items[0].name);
    CHECK(div_world_sim_save_file(&sim, &story, path) == DIV_ERR_INVALID);
    sim.items[0].name[0] = 'A'; sim.items[0].name[1] = '\0';
    CHECK(div_world_sim_save_file(&sim, &story, path) == DIV_OK);
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    CHECK(fseek(f, 52 + (long)offsetof(div_world_sim_t, items) +
                     (long)offsetof(div_sim_item_t, name), SEEK_SET) == 0);
    memset(sim.items[0].name, 'A', sizeof sim.items[0].name);
    CHECK(fwrite(sim.items[0].name, 1, sizeof sim.items[0].name, f) == sizeof sim.items[0].name);
    CHECK(fseek(f, 52, SEEK_SET) == 0);
    div_sha256_ctx_t ctx;
    div_sha256_t hash;
    uint8_t buf[4096];
    size_t n;
    div_sha256_init(&ctx);
    while ((n = fread(buf, 1, sizeof buf, f)) != 0) div_sha256_update(&ctx, buf, n);
    CHECK(!ferror(f));
    div_sha256_final(&ctx, &hash);
    CHECK(fseek(f, 20, SEEK_SET) == 0);
    CHECK(fwrite(hash.bytes, 1, sizeof hash.bytes, f) == sizeof hash.bytes);
    CHECK(fclose(f) == 0);
    CHECK(div_world_sim_load_file(&sim2, &story2, path) != DIV_OK);
    div_story_runtime_free(&story2);
    div_story_runtime_free(&story);
    CHECK(remove(path) == 0);
    remove_dir(dir);
}

static void test_bd_dlg_gsm(void)
{
    char dir[4096], path[4096];
    static const char *const dirs[] = { "Acts", "Acts/Act1", "Acts/Act1/Dialogs", "Acts/Act1/Dialogs/01 Torture Level", "Acts/Act1/Quests" };
    temp_dir(dir, sizeof dir);
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; ++i) { path_join(path, sizeof path, dir, dirs[i]); make_dir(path); }
    path_join(path, sizeof path, dir, "Acts/Act1/Dialogs/01 Torture Level/TestNpc.dlg");
    FILE *f = fopen(path, "wb"); CHECK(f != NULL);
    CHECK(fputs("name \"Test Speaker\"\r\nnode TEXT_NPC 1,0,0,0\r\ntext 14,1,0,0\r\nnode TEXT_HERO 2,0,0,0\r\ntext 14,0,0,0\r\nconnected to 5,0,0,0\r\nnode TEXT_NPC 3,0,0,0\r\ntext 14,2,0,0\r\nnode TEXT_HERO 4,0,0,0\r\ntext 14,3,0,0\r\nconnected to 6,0,0,0\r\nnode TEXT_NPC 5,0,0,0\r\ntext 14,4,0,0\r\nnode BLOCK_LINK 6,0,0,0\r\nconnected to 3,0,0,0\r\n", f) >= 0); CHECK(fclose(f) == 0);
    path_join(path, sizeof path, dir, "Acts/Act1/Dialogs/01 Torture Level/TestNpc.gsm");
    f = fopen(path, "wb"); CHECK(f != NULL);
    CHECK(fputs("0,14,1,0,0,\"NPC line\"\r\n0,14,0,0,0,\"Hero choice\"\r\n0,14,2,0,0,\"First reply\"\r\n0,14,3,0,0,\"Second choice\"\r\n0,14,4,0,0,\"Second reply\"\r\n", f) >= 0); CHECK(fclose(f) == 0);
    path_join(path, sizeof path, dir, "Acts/Act1/Quests/Q1.qst");
    f = fopen(path, "wb"); CHECK(f != NULL);
    CHECK(fputs("quest id 1\n", f) >= 0); CHECK(fclose(f) == 0);
    path_join(path, sizeof path, dir, "Acts/Act1/Quests/Q2.qst");
    f = fopen(path, "wb"); CHECK(f != NULL);
    CHECK(fputs("quest id 2\n", f) >= 0); CHECK(fclose(f) == 0);
    div_story_runtime_t story;
    div_story_dialog_t dlg;
    CHECK(div_story_runtime_init(&story, dir, true) == DIV_OK);
    div_story_runtime_build_dialog(&story, true, 0, 0, &dlg);
    CHECK(strcmp(dlg.speaker, "Test Speaker") == 0);
    CHECK(strcmp(dlg.body, "NPC line") == 0);
    CHECK(strcmp(dlg.choices[0].text, "Hero choice") == 0);
    CHECK(dlg.choice_count == 4 && dlg.choices[0].effect == DIV_DLG_EFF_NEXT);
    CHECK(strcmp(dlg.choices[1].text, "Second choice") == 0 && dlg.choices[1].effect == DIV_DLG_EFF_NEXT);
    uint32_t first = dlg.choices[0].next_stage, second = dlg.choices[1].next_stage;
    CHECK(first != second);
    div_story_runtime_build_dialog(&story, true, 0, first, &dlg);
    CHECK(strcmp(dlg.body, "Second reply") == 0);
    div_story_runtime_build_dialog(&story, true, 0, second, &dlg);
    CHECK(strcmp(dlg.body, "First reply") == 0);
    bool unlock = false;
    for (uint32_t i = 0; i < dlg.choice_count; ++i)
        if (dlg.choices[i].effect == DIV_DLG_EFF_UNLOCK_DK) unlock = true;
    CHECK(unlock);
    CHECK(story.kill_quest_id != 0);
    uint32_t kill_index = story.quest_count;
    for (uint32_t i = 0; i < story.quest_count; ++i)
        if (story.quests[i].id == story.kill_quest_id) kill_index = i;
    CHECK(kill_index < story.quest_count && kill_index >= 2);
    CHECK(story.quests[kill_index].state == DIV_QUEST_ACTIVE);
    CHECK(strcmp(story.quests[kill_index].title, "Defeat the Imp Jailer") == 0);
    div_story_runtime_on_enemy_killed(&story, 20);
    CHECK(story.quests[kill_index].state == DIV_QUEST_ACTIVE);
    div_story_runtime_on_enemy_killed(&story, 10);
    CHECK(story.quests[kill_index].state == DIV_QUEST_COMPLETED);
    CHECK(story.quests[0].state == DIV_QUEST_ACTIVE && story.quests[1].state == DIV_QUEST_ACTIVE);
    for (uint32_t i = 0; i < story.quest_count; ++i) {
        CHECK(story.quests[i].id != 0);
        for (uint32_t j = 0; j < i; ++j) CHECK(story.quests[i].id != story.quests[j].id);
    }
    div_story_runtime_free(&story);
    CHECK(remove(path) == 0);
    path_join(path, sizeof path, dir, "Acts/Act1/Quests/Q1.qst"); CHECK(remove(path) == 0);
    path_join(path, sizeof path, dir, "Acts/Act1/Dialogs/01 Torture Level/TestNpc.gsm"); CHECK(remove(path) == 0);
    path_join(path, sizeof path, dir, "Acts/Act1/Dialogs/01 Torture Level/TestNpc.dlg"); CHECK(remove(path) == 0);
    for (size_t i = sizeof dirs / sizeof dirs[0]; i > 0; --i) { path_join(path, sizeof path, dir, dirs[i - 1]); remove_dir(path); }
    remove_dir(dir);
}

static void write_picture(bit_writer_t *w, bool dark, bool empty)
{
    start_code(w, 0x00);
    write_bits(w, 0, 10); write_bits(w, 1, 3);
    write_bits(w, 0xffff, 16); write_bits(w, 0, 1);
    start_code(w, 0x01);
    write_bits(w, 8, 5); write_bits(w, 0, 1);
    if (empty) return;
    write_bits(w, 1, 1); write_bits(w, 1, 1);
    for (unsigned i = 0; i < 6; ++i) {
        if (dark && i == 0) { write_bits(w, 126, 7); write_bits(w, 127, 8); }
        else if (dark && i < 4) write_bits(w, 4, 3);
        else if (i < 4) { write_bits(w, 6, 3); write_bits(w, 12, 4); }
        else write_bits(w, 0, 2);
        write_bits(w, 2, 2);
    }
}

static void write_sequence(bit_writer_t *w, uint32_t width)
{
    start_code(w, 0xb3);
    write_bits(w, width, 12); write_bits(w, 16, 12);
    write_bits(w, 1, 4); write_bits(w, 3, 4);
    write_bits(w, 0x1000, 18); write_bits(w, 1, 1);
    write_bits(w, 0x20, 10); write_bits(w, 0, 3);
}

static void test_video(void)
{
    bit_writer_t sequence = {0};
    div_mpeg1_video_frame_t frame = {0};
    write_sequence(&sequence, 16);
    bit_writer_t w = sequence;
    write_picture(&w, false, false);
    start_code(&w, 0xb7);
    CHECK(div_mpeg1_video_decode_es_iframe(w.bytes, w.bits / 8, &frame) == DIV_OK);
    CHECK(frame.width == 16 && frame.height == 16 && frame.rgba != NULL);
    CHECK(frame.rgba_size == 16u * 16u * 4u && frame.rgba[0] > 100 && frame.rgba[3] == 255);
    div_mpeg1_video_frame_free(&frame);
    w = sequence;
    write_picture(&w, false, true);
    start_code(&w, 0xb7);
    CHECK(div_mpeg1_video_decode_es_iframe(w.bytes, w.bits / 8, &frame) != DIV_OK);

    w = (bit_writer_t){0};
    write_sequence(&w, 32);
    write_picture(&w, false, false);
    start_code(&w, 0xb7);
    CHECK(div_mpeg1_video_decode_es_iframe(w.bytes, w.bits / 8, &frame) != DIV_OK);

    w = sequence;
    write_picture(&w, true, false);
    write_picture(&w, false, false);
    start_code(&w, 0xb7);
    const uint8_t pack[] = {0, 0, 1, 0xba, 0x21, 0, 1, 0, 1, 0x80, 0, 3,
                            0, 0, 1, 0xe0};
    uint8_t ps[256] = {0};
    size_t es_size = w.bits / 8;
    size_t packet_size = es_size + 1;
    memcpy(ps, pack, sizeof pack);
    ps[16] = (uint8_t)(packet_size >> 8); ps[17] = (uint8_t)packet_size;
    ps[18] = 0x0f;
    memcpy(ps + 19, w.bytes, es_size);
    size_t ps_size = 19 + es_size;
    CHECK(div_mpeg1_video_decode_first_iframe(ps, ps_size, &frame) == DIV_OK);
    CHECK(frame.frame_index == 0 && frame.rgba != NULL && frame.rgba[0] < 16);
    div_mpeg1_video_frame_free(&frame);
    CHECK(div_mpeg1_video_decode_preview_iframe(ps, ps_size, &frame) == DIV_OK);
    CHECK(frame.frame_index == 1 && frame.rgba != NULL && frame.rgba[0] > 100);
    div_mpeg1_video_frame_free(&frame);
    const uint8_t garbage[] = {0, 0, 1, 0xb3};
    CHECK(div_mpeg1_video_decode_es_iframe(garbage, sizeof garbage, &frame) != DIV_OK);
}

int main(void)
{
    divinity_init();
    CHECK(div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_CLASSIC, 12345) == DIV_OK);
    div_ada_osiris_reset();
    div_ada_quest_reset();
    test_story();
    test_world();
    test_queued_attack();
    test_closed_door();
    test_save();
    test_bd_dlg_gsm();
    test_video();
    printf("test_gameplay_m2: PASS\n");
    return 0;
}
