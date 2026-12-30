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

static void rewrite_save_hash(FILE *f)
{
    div_sha256_ctx_t ctx;
    div_sha256_t hash;
    uint8_t buf[4096];
    size_t n;
    CHECK(fseek(f, 52L, SEEK_SET) == 0);
    div_sha256_init(&ctx);
    while ((n = fread(buf, 1, sizeof buf, f)) != 0) div_sha256_update(&ctx, buf, n);
    CHECK(!ferror(f));
    div_sha256_final(&ctx, &hash);
    CHECK(fseek(f, 20L, SEEK_SET) == 0);
    CHECK(fwrite(hash.bytes, 1, sizeof hash.bytes, f) == sizeof hash.bytes && fflush(f) == 0);
}

static uint32_t save_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void write_base_only_save(FILE *source, size_t osi_magic_off, const char *path)
{
    CHECK(fseek(source, 0L, SEEK_END) == 0);
    long end = ftell(source);
    CHECK(end >= 52L && fseek(source, 0L, SEEK_SET) == 0);
    size_t size = (size_t)end;
    uint8_t *save = malloc(size);
    CHECK(save != NULL && fread(save, 1u, size, source) == size);
    uint32_t extra_len = save_u32(save + 16u);
    uint32_t version = save_u32(save + 8u);
    CHECK(version == 9u || version == 10u);
    CHECK(save_u32(save + 12u) == div_world_sim_payload_size(version));
    CHECK(size == 52u + div_world_sim_payload_size(version) + extra_len);

    /* Osiris magic and 32 DD1 flag words precede the Osiris length. */
    size_t len_off = osi_magic_off + 8u + 32u * 8u;
    size_t osi_start = len_off + 4u;
    const char *magic = version == 9u ? "DVOS1\0\0\0" : "DVOS2\0\0\0";
    CHECK(osi_start <= size && memcmp(save + osi_magic_off, magic, 8u) == 0);
    uint32_t osi_len = save_u32(save + len_off);
    const uint32_t tail_len = 12u + 8u + 3u; /* DVFS1 header, one entry and "arg". */
    CHECK(osi_len >= tail_len && osi_len <= size - osi_start && extra_len >= osi_len);
    uint32_t base_size = osi_len - tail_len;
    size_t aliases = osi_start + osi_len;
    CHECK(memcmp(save + osi_start + base_size, "DVFS1\0\0\0", 8u) == 0);
    if (version == 9u) CHECK(div_osiris_rt_deserialize_v1(NULL, save + osi_start, base_size) == DIV_OK);
    else CHECK(div_osiris_rt_deserialize_v2(NULL, save + osi_start, base_size) == DIV_OK);
    CHECK(size - aliases >= 8u && memcmp(save + aliases, "DVAL1\0\0\0", 8u) == 0);
    memmove(save + osi_start + base_size, save + aliases, size - aliases);
    size -= tail_len;
    extra_len -= tail_len;
    for (unsigned i = 0u; i < 4u; ++i) {
        save[len_off + i] = (uint8_t)(base_size >> (i * 8u));
        save[16u + i] = (uint8_t)(extra_len >> (i * 8u));
    }
    FILE *legacy = fopen(path, "w+b");
    CHECK(legacy != NULL && fwrite(save, 1u, size, legacy) == size);
    free(save);
    rewrite_save_hash(legacy);
    CHECK(fclose(legacy) == 0);
}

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
npc->x = sim.x + 40.0; npc->y = sim.y;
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
    sim.entities[0] = (div_sim_entity_t){ .id = 1, .kind = DIV_ENT_DOOR, .x = 520.0, .y = 500.0, .alive = true };
    CHECK(div_world_sim_find_path(&sim, NULL, 500.0, 500.0, 520.0, 500.0) == 0);
    div_world_sim_tick(&sim, NULL, NULL, 0.1f, 1, 0, NULL, NULL);
    CHECK(sim.x == 500.0);
    CHECK(div_world_sim_interact_entity(&sim, NULL, 1, NULL, NULL, NULL, 0));
    CHECK(div_world_sim_find_path(&sim, NULL, 500.0, 500.0, 520.0, 500.0) == 1);
    div_world_sim_tick(&sim, NULL, NULL, 0.1f, 1, 0, NULL, NULL);
    CHECK(sim.x > 500.0);
}

static void test_embedded_thumb(void)
{
    char dir[4096], path[4096];
    temp_dir(dir, sizeof dir);
    path_join(path, sizeof path, dir, "thumb.divs1");
    div_world_sim_t sim = {0}, loaded = {0};
    div_world_sim_init(&sim, false, false, 100.0, 100.0);
    div_world_sim_init(&loaded, false, false, 100.0, 100.0);
    uint8_t thumb[DIV_SIM_THUMB_BYTES];
    for (size_t i = 0; i < sizeof thumb; ++i) thumb[i] = (uint8_t)i;
    CHECK(memcmp(DIV_SIM_THUMB_MAGIC, "DVTH1\x00\x00\x00", 8u) == 0);
    CHECK(div_world_sim_payload_size(6u) == div_world_sim_payload_size(7u) &&
          div_world_sim_payload_size(7u) == div_world_sim_payload_size(8u) &&
          div_world_sim_payload_size(8u) == div_world_sim_payload_size(9u) &&
          div_world_sim_payload_size(9u) == div_world_sim_payload_size(10u) &&
          div_world_sim_payload_size(6u) > 0u && div_world_sim_payload_size(0u) == 0u &&
          div_world_sim_payload_size(11u) == div_world_sim_payload_size(10u) && div_world_sim_payload_size(12u) == div_world_sim_payload_size(11u) && div_world_sim_payload_size(13u) == div_world_sim_payload_size(12u) && div_world_sim_payload_size(14u) == 0u);
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_OK);
    bool has_thumb = true;
    CHECK(div_world_sim_probe_save_file(false, NULL, path, false, NULL, 0u, NULL, NULL, &has_thumb, NULL) == DIV_OK);
    CHECK(!has_thumb);
    FILE *f = fopen(path, "r+b");
    CHECK(f != NULL);
    uint8_t header[52];
    CHECK(fread(header, 1, sizeof header, f) == sizeof header);
    CHECK(header[8] == 6u && header[9] == 0u && header[10] == 0u && header[11] == 0u);
    header[8] = 7u;
    CHECK(fseek(f, 0, SEEK_SET) == 0);
    CHECK(fwrite(header, 1, sizeof header, f) == sizeof header && fclose(f) == 0);
    CHECK(div_world_sim_load_file_ex(&loaded, NULL, path, false, NULL) == DIV_ERR_INVALID);
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    header[8] = 6u;
    uint32_t extra_len = (uint32_t)header[16] | (uint32_t)header[17] << 8 |
                         (uint32_t)header[18] << 16 | (uint32_t)header[19] << 24;
    extra_len += 8u + DIV_SIM_THUMB_BYTES;
    for (unsigned i = 0; i < 4u; ++i) header[16u + i] = (uint8_t)(extra_len >> (i * 8u));
    CHECK(fseek(f, 0, SEEK_END) == 0);
    CHECK(fwrite(DIV_SIM_THUMB_MAGIC, 1, 8u, f) == 8u);
    CHECK(fwrite(thumb, 1, sizeof thumb, f) == sizeof thumb);
    CHECK(fseek(f, 52, SEEK_SET) == 0);
    div_sha256_ctx_t ctx;
    div_sha256_t hash;
    uint8_t buf[4096];
    size_t n;
    div_sha256_init(&ctx);
    while ((n = fread(buf, 1, sizeof buf, f)) != 0) div_sha256_update(&ctx, buf, n);
    CHECK(!ferror(f));
    div_sha256_final(&ctx, &hash);
    memcpy(header + 20, hash.bytes, sizeof hash.bytes);
    CHECK(fseek(f, 0, SEEK_SET) == 0);
    CHECK(fwrite(header, 1, sizeof header, f) == sizeof header && fclose(f) == 0);
    CHECK(div_world_sim_load_file_ex(&loaded, NULL, path, false, NULL) == DIV_ERR_INVALID);
    CHECK(div_world_sim_save_file_with_thumb(&sim, NULL, path, thumb, sizeof thumb - 1u) == DIV_ERR_INVALID);
    CHECK(div_world_sim_save_file_with_thumb(&sim, NULL, path, NULL, 1u) == DIV_ERR_INVALID);
    CHECK(div_world_sim_save_file_with_thumb(&sim, NULL, path, thumb, sizeof thumb) == DIV_OK);
    CHECK(div_world_sim_load_file_ex(&loaded, NULL, path, false, NULL) == DIV_OK);
    uint8_t preview[DIV_SIM_THUMB_BYTES];
    has_thumb = false;
    uint8_t sha256[32] = {0};
    div_save_file_id_t fid = {0};
    CHECK(div_world_sim_probe_save_file(false, NULL, path, false, NULL, 0u, &fid, preview, &has_thumb, sha256) == DIV_OK);
    CHECK(fid.a != 0u || fid.b != 0u || fid.c != 0u);
    CHECK(div_world_sim_probe_save_file(false, NULL, path, false, &fid, 1u, NULL, NULL, NULL, NULL) == DIV_ERR_INVALID);
    CHECK(div_world_sim_load_file_ex(&loaded, NULL, path, false, sha256) == DIV_OK);
    sha256[0] ^= 1u;
    CHECK(div_world_sim_load_file_ex(&loaded, NULL, path, false, sha256) == DIV_ERR_CHECKSUM);
    CHECK(has_thumb && memcmp(preview, thumb, sizeof thumb) == 0);
    has_thumb = false;
    CHECK(div_world_sim_probe_save_file(false, NULL, path, false, NULL, 0u, NULL, NULL, &has_thumb, NULL) == DIV_OK);
    CHECK(has_thumb);
    CHECK(div_world_sim_probe_save_file(true, NULL, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    div_story_runtime_t story = {0};
    CHECK(div_story_runtime_init(&story, NULL, false) == DIV_OK);
    uint8_t *automap = malloc(DIV_SIM_AUTOMAP_SHROUD_BYTES);
    uint8_t *scene_shroud = malloc(DIV_SIM_SCENE_SHROUD_BYTES);
    div_world_sim_shroud_t *loaded_shroud = calloc(1u, sizeof *loaded_shroud);
    CHECK(automap && scene_shroud && loaded_shroud);
    for (size_t i = 0u; i < DIV_SIM_AUTOMAP_SHROUD_BYTES; ++i) automap[i] = (uint8_t)(i % 3u == 0u);
    for (size_t i = 0u; i < DIV_SIM_SCENE_SHROUD_BYTES; ++i) scene_shroud[i] = (uint8_t)i;
    scene_shroud[0] = 1u;
    CHECK(div_world_sim_save_file_ex(&sim, NULL, path, NULL, 0u, automap, DIV_SIM_AUTOMAP_SHROUD_BYTES, scene_shroud, DIV_SIM_SCENE_SHROUD_BYTES) == DIV_ERR_INVALID);
    automap[0] = 2u;
    CHECK(div_world_sim_save_file_ex(&sim, &story, path, NULL, 0u, automap, DIV_SIM_AUTOMAP_SHROUD_BYTES, scene_shroud, DIV_SIM_SCENE_SHROUD_BYTES) == DIV_ERR_INVALID);
    automap[0] = 1u;
    scene_shroud[0] = 0u;
    CHECK(div_world_sim_save_file_ex(&sim, &story, path, NULL, 0u, automap, DIV_SIM_AUTOMAP_SHROUD_BYTES, scene_shroud, DIV_SIM_SCENE_SHROUD_BYTES) == DIV_ERR_INVALID);
    scene_shroud[0] = 1u;
    CHECK(div_world_sim_save_file_ex(&sim, &story, path, NULL, 0u, automap, DIV_SIM_AUTOMAP_SHROUD_BYTES, scene_shroud, DIV_SIM_SCENE_SHROUD_BYTES) == DIV_OK);
    f = fopen(path, "rb");
    CHECK(f && fread(header, 1, sizeof header, f) == sizeof header && fclose(f) == 0 && header[8] == 11u);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_OK);
    CHECK(div_world_sim_load_file_with_shroud(&loaded, &story, path, false, NULL, loaded_shroud) == DIV_OK);
    CHECK(loaded_shroud->has_automap && memcmp(loaded_shroud->automap, automap, DIV_SIM_AUTOMAP_SHROUD_BYTES) == 0);
    CHECK(loaded_shroud->scene_shroud_len == DIV_SIM_SCENE_SHROUD_BYTES && loaded_shroud->scene_shroud &&
          memcmp(loaded_shroud->scene_shroud, scene_shroud, DIV_SIM_SCENE_SHROUD_BYTES) == 0);
    free(loaded_shroud->scene_shroud);
    free(loaded_shroud);
    /* Effect records survive v12 and older saves clear the queue. */
    CHECK(div_story_runtime_push_pending_effect(&story, 0u, DIV_STORY_EFFECT_SET_HP, 101u, 42));
    CHECK(div_story_runtime_push_pending_effect(&story, 2u, DIV_STORY_EFFECT_RESURRECT, 202u, 0));
    CHECK(div_world_sim_save_file_ex(&sim, &story, path, NULL, 0u, NULL, 0u, NULL, 0u) == DIV_OK);
    f = fopen(path, "rb");
    CHECK(f && fread(header, 1, sizeof header, f) == sizeof header && fclose(f) == 0 && header[8] == 12u);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_OK);
    div_story_runtime_clear_pending_effects(&story);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) == DIV_OK);
    CHECK(story.pending_effect_count == 2u && story.pending_effects[0].map_id == 0u && story.pending_effects[0].kind == DIV_STORY_EFFECT_SET_HP &&
          story.pending_effects[0].value == 42 && story.pending_effects[0].world_instance_id == 101u &&
          story.pending_effects[1].map_id == 2u && story.pending_effects[1].kind == DIV_STORY_EFFECT_RESURRECT && story.pending_effects[1].value == 0 &&
          story.pending_effects[1].world_instance_id == 202u);
    /* The effect block is the final 12 + 2 * 17 bytes. */
    f = fopen(path, "r+b");
    CHECK(f && fseek(f, -(long)(12u + 2u * 17u), SEEK_END) == 0);
    long effect_off = ftell(f);
    CHECK(effect_off >= 0 && fputc('X', f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    CHECK(fseek(f, effect_off, SEEK_SET) == 0 && fputc('D', f) != EOF);
    CHECK(fseek(f, effect_off + 12, SEEK_SET) == 0 && fputc(0, f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) != DIV_OK);
    CHECK(fseek(f, effect_off + 12, SEEK_SET) == 0 && fputc(DIV_STORY_EFFECT_SET_HP, f) != EOF);
    CHECK(fputc(DIV_STORY_EFFECT_ANY_MAP + 1u, f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) != DIV_OK);
    CHECK(fseek(f, effect_off + 13, SEEK_SET) == 0 && fputc(DIV_STORY_EFFECT_ANY_MAP, f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) == DIV_OK);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_OK);
    CHECK(fseek(f, effect_off + 12, SEEK_SET) == 0 && fputc(DIV_STORY_EFFECT_OPEN_DOOR, f) != EOF);
    CHECK(fseek(f, effect_off + 25, SEEK_SET) == 0 && fputc(0, f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) == DIV_OK);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_OK);
    CHECK(fseek(f, effect_off + 12, SEEK_SET) == 0 && fputc(DIV_STORY_EFFECT_SET_HP, f) != EOF);
    CHECK(fseek(f, effect_off + 25, SEEK_SET) == 0 && fputc(42, f) != EOF);
    CHECK(fseek(f, effect_off + 17, SEEK_SET) == 0 && fputc(0, f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) != DIV_OK);
    CHECK(fseek(f, effect_off + 17, SEEK_SET) == 0 && fputc(101, f) != EOF);
    CHECK(fseek(f, effect_off + 13, SEEK_SET) == 0 && fputc(0, f) != EOF);
    CHECK(fseek(f, effect_off + 12 + 17, SEEK_SET) == 0 && fputc(DIV_STORY_EFFECT_SET_HP, f) != EOF);
    CHECK(fputc(0, f) != EOF && fputc(0, f) != EOF && fputc(0, f) != EOF && fputc(0, f) != EOF);
    CHECK(fputc(101, f) != EOF);
    CHECK(fseek(f, effect_off + 42, SEEK_SET) == 0 && fputc(42, f) != EOF);
    rewrite_save_hash(f);
    CHECK(fclose(f) == 0);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    div_story_runtime_clear_pending_effects(&story);
    CHECK(div_world_sim_save_file(&sim, &story, path) == DIV_OK);
    CHECK(div_story_runtime_push_pending_effect(&story, 0u, DIV_STORY_EFFECT_OPEN_DOOR, 303u, 0));
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) == DIV_OK && story.pending_effect_count == 0u);
    CHECK(div_world_sim_save_file_ex(&sim, &story, path, NULL, 0u, automap, DIV_SIM_AUTOMAP_SHROUD_BYTES, scene_shroud, DIV_SIM_SCENE_SHROUD_BYTES) == DIV_OK);
    CHECK(div_story_runtime_push_pending_effect(&story, 0u, DIV_STORY_EFFECT_OPEN_DOOR, 303u, 0));
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) == DIV_OK && story.pending_effect_count == 0u);
    f = fopen(path, "r+b");
    CHECK(f && fseek(f, -(long)(DIV_SIM_SCENE_SHROUD_BYTES + 4u + DIV_SIM_AUTOMAP_SHROUD_BYTES / 8u + 1u + 8u), SEEK_END) == 0);
    long shroud_off = ftell(f);
    CHECK(shroud_off >= 0 && fputc('X', f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) != DIV_OK);
    CHECK(fseek(f, shroud_off, SEEK_SET) == 0 && fputc('D', f) != EOF);
    CHECK(fseek(f, -(long)DIV_SIM_SCENE_SHROUD_BYTES, SEEK_END) == 0 && fputc(0, f) != EOF);
    rewrite_save_hash(f);
    CHECK(fclose(f) == 0);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) != DIV_OK);
    free(scene_shroud);
    free(automap);
    CHECK(div_world_sim_save_file_with_thumb(&sim, &story, path, thumb, sizeof thumb) == DIV_OK);
    uint8_t *before = malloc(1024u * 1024u), *after = malloc(1024u * 1024u);
    CHECK(before != NULL && after != NULL);
    size_t before_len = 0, after_len = 0;
    CHECK(div_ada_serialize_snapshot(before, 1024u * 1024u, &before_len) == DIV_OK && before_len > 0);
    CHECK(div_world_sim_probe_save_file(false, NULL, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_ERR_INVALID);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_OK);
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    CHECK(fseek(f, 52L + (long)div_world_sim_payload_size(7u) + 4L, SEEK_SET) == 0);
    int ada_byte = fgetc(f);
    CHECK(ada_byte != EOF && fseek(f, -1L, SEEK_CUR) == 0);
    CHECK(fputc(ada_byte ^ 0xff, f) != EOF && fseek(f, 52L, SEEK_SET) == 0);
    div_sha256_init(&ctx);
    while ((n = fread(buf, 1, sizeof buf, f)) != 0) div_sha256_update(&ctx, buf, n);
    CHECK(!ferror(f));
    div_sha256_final(&ctx, &hash);
    CHECK(fseek(f, 20L, SEEK_SET) == 0);
    CHECK(fwrite(hash.bytes, 1, sizeof hash.bytes, f) == sizeof hash.bytes && fclose(f) == 0);
    memset(preview, 0, sizeof preview);
    has_thumb = true;
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, preview, &has_thumb, NULL) == DIV_ERR_INVALID);
    CHECK(!has_thumb && preview[0] == 0 && preview[1] == 0);
    CHECK(div_ada_serialize_snapshot(after, 1024u * 1024u, &after_len) == DIV_OK);
    CHECK(after_len == before_len && memcmp(before, after, before_len) == 0);
    const char *long_flag = "123456789012345678901234567890123456789012345678901234567890";
    CHECK(div_osiris_rt_assert_fact(&story.osiris_rt, "SavedFact", "arg", 7));
    div_osiris_rt_set_flag(&story.osiris_rt, "ShortFlag", 12);
    div_osiris_rt_set_flag(&story.osiris_rt, long_flag, 99);
    div_osiris_rt_set_default_dialog(&story.osiris_rt, "Elder", "DLG_PreSave");
    div_story_runtime_set_dd1_flag(&story, 5u, true);
    CHECK(div_story_runtime_set_alias(&story, 0u, 10u, 0u, 1u, "NPC_Lanilor"));
    CHECK(div_story_runtime_set_alias(&story, 0u, 11u, 0u, 1u, "NPC_Second"));
    div_story_pending_dialog_t pending = {
        .map_id = 2u, .entity_id = 42u, .world_instance_id = 7u, .npc_index = 1u,
        .npc_name = "NPC_Lanilor", .dialog_name = "DLG_PreSave"
    };
    uint64_t pending_gen = story.pending_dialog_gen;
    CHECK(div_story_runtime_push_pending_dialog(&story, &pending));
    CHECK(story.pending_dialog_gen == ++pending_gen);
    CHECK(div_world_sim_save_file_with_thumb(&sim, &story, path, thumb, sizeof thumb) == DIV_OK);
    f = fopen(path, "rb");
    CHECK(f != NULL && fread(header, 1, sizeof header, f) == sizeof header && fclose(f) == 0);
    CHECK(header[8] == 10u);
    has_thumb = false;
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, preview, &has_thumb, NULL) == DIV_OK);
    CHECK(has_thumb && memcmp(preview, thumb, sizeof thumb) == 0);
    CHECK(div_world_sim_probe_save_file(false, NULL, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_ERR_INVALID);
    CHECK(div_world_sim_save_file(&sim, &story, path) == DIV_OK);
    f = fopen(path, "rb");
    CHECK(f != NULL && fread(header, 1, sizeof header, f) == sizeof header && fclose(f) == 0);
    CHECK(header[8] == 10u);
    has_thumb = true;
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, &has_thumb, NULL) == DIV_OK);
    CHECK(!has_thumb);
    div_story_runtime_clear_pending_dialogs(&story);
    CHECK(story.pending_dialog_gen == ++pending_gen);
    div_story_pending_dialog_t post_save = {
        .entity_id = 99u, .npc_name = "NPC_Other", .dialog_name = "DLG_PostSave"
    };
    CHECK(div_story_runtime_push_pending_dialog(&story, &post_save));
    CHECK(story.pending_dialog_gen == ++pending_gen);
    CHECK(div_osiris_rt_assert_fact(&story.osiris_rt, "PostSaveFact", "arg", 7));
    div_osiris_rt_set_flag(&story.osiris_rt, "ShortFlag", 555);
    div_osiris_rt_set_flag(&story.osiris_rt, long_flag, 888);
    div_osiris_rt_set_default_dialog(&story.osiris_rt, "Elder", "DLG_PostSave");
    div_story_runtime_set_dd1_flag(&story, 5u, false);
    div_story_runtime_set_dd1_flag(&story, 6u, true);
    CHECK(div_story_runtime_set_alias(&story, 0u, 10u, 0u, 1u, "NPC_Other"));
    CHECK(div_story_runtime_set_alias(&story, 0u, 0u, (UINT64_C(0x52455400) << 32) | 1u, 1u, "NPC_Streamed"));
    const char *a = div_story_runtime_find_alias(&story, 0u, 10u, 0u, 1u);
    CHECK(a && strcmp(a, "NPC_Other") == 0);
    a = div_story_runtime_find_alias(&story, 0u, 11u, 0u, 1u);
    CHECK(a && strcmp(a, "NPC_Second") == 0);
    a = div_story_runtime_find_alias(&story, 0u, 0u, (UINT64_C(0x52455400) << 32) | 1u, 1u);
    CHECK(a && strcmp(a, "NPC_Streamed") == 0);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) == DIV_OK);
    CHECK(story.pending_dialog_gen == ++pending_gen);
    CHECK(story.pending_dialog_count == 1u);
    div_story_pending_dialog_t popped = {0};
    CHECK(div_story_runtime_pop_pending_dialog(&story, &popped));
    CHECK(story.pending_dialog_gen == ++pending_gen);
    CHECK(popped.map_id == 2u && popped.entity_id == 42u && popped.world_instance_id == 7u && popped.npc_index == 1u &&
          strcmp(popped.npc_name, "NPC_Lanilor") == 0 && strcmp(popped.dialog_name, "DLG_PreSave") == 0);
    a = div_story_runtime_find_alias(&story, 0u, 10u, 0u, 1u);
    CHECK(a && strcmp(a, "NPC_Lanilor") == 0);
    a = div_story_runtime_find_alias(&story, 0u, 11u, 0u, 1u);
    CHECK(a && strcmp(a, "NPC_Second") == 0);
    CHECK(div_story_runtime_find_alias(&story, 0u, 0u, (UINT64_C(0x52455400) << 32) | 1u, 1u) == NULL);
    CHECK(!div_osiris_rt_assert_fact(&story.osiris_rt, "SavedFact", "arg", 7));
    CHECK(!div_osiris_rt_has_fact(&story.osiris_rt, "PostSaveFact"));
    int32_t flag_value = 0;
    CHECK(div_osiris_rt_get_flag(&story.osiris_rt, "ShortFlag", &flag_value) && flag_value == 12);
    CHECK(div_osiris_rt_get_flag(&story.osiris_rt, long_flag, &flag_value) && flag_value == 99);
    const char *dialog = div_osiris_rt_get_default_dialog(&story.osiris_rt, "Elder");
    CHECK(dialog != NULL && strcmp(dialog, "DLG_PreSave") == 0);
    CHECK(div_story_runtime_get_dd1_flag(&story, 5u) && !div_story_runtime_get_dd1_flag(&story, 6u));
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    long osi_magic_off = 52L + (long)div_world_sim_payload_size(10u) + 4L + (long)before_len + 24L + 1L;
    uint8_t osi_magic[8];
    CHECK(fseek(f, osi_magic_off, SEEK_SET) == 0);
    CHECK(fread(osi_magic, 1, sizeof osi_magic, f) == sizeof osi_magic && memcmp(osi_magic, "DVOS3\0\0\0", 8u) == 0);
    CHECK(fseek(f, osi_magic_off + 292L, SEEK_SET) == 0 && fgetc(f) == 3);
    CHECK(fseek(f, osi_magic_off + 4L, SEEK_SET) == 0 && fputc('2', f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_ERR_INVALID);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) == DIV_ERR_INVALID);

    char base_path[4096];
    path_join(base_path, sizeof base_path, dir, "base-v10.divs1");
    write_base_only_save(f, (size_t)osi_magic_off, base_path);
    CHECK(div_world_sim_probe_save_file(false, &story, base_path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_OK);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, base_path, false, NULL) == DIV_OK);
    CHECK(div_osiris_rt_has_fact(&story.osiris_rt, "SavedFact"));
    CHECK(!div_osiris_rt_has_stored_strings(&story.osiris_rt));
    FILE *base_file = fopen(base_path, "r+b");
    CHECK(base_file != NULL && fseek(base_file, osi_magic_off + 4L, SEEK_SET) == 0);
    CHECK(fputc('3', base_file) != EOF);
    rewrite_save_hash(base_file);
    CHECK(fclose(base_file) == 0);
    CHECK(div_world_sim_probe_save_file(false, &story, base_path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_ERR_INVALID);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, base_path, false, NULL) == DIV_ERR_INVALID);
    CHECK(remove(base_path) == 0);

    CHECK(fseek(f, 8L, SEEK_SET) == 0 && fputc(9, f) != EOF);
    CHECK(fseek(f, osi_magic_off + 4L, SEEK_SET) == 0 && fputc('1', f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) != DIV_OK);
    CHECK(fseek(f, osi_magic_off + 292L, SEEK_SET) == 0 && fputc(1, f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) != DIV_OK);

    char legacy_path[4096];
    path_join(legacy_path, sizeof legacy_path, dir, "legacy-v9.divs1");
    write_base_only_save(f, (size_t)osi_magic_off, legacy_path);
    CHECK(div_world_sim_probe_save_file(false, &story, legacy_path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_OK);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, legacy_path, false, NULL) == DIV_OK);
    CHECK(div_osiris_rt_has_fact(&story.osiris_rt, "SavedFact"));
    CHECK(story.osiris_rt.facts[0].sarg0_off == 0u);
    CHECK(story.alias_count == 2u && story.pending_dialog_count == 1u);
    CHECK(remove(legacy_path) == 0);

    CHECK(fseek(f, 8L, SEEK_SET) == 0 && fputc(10, f) != EOF);
    rewrite_save_hash(f);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) != DIV_OK);
    CHECK(fseek(f, osi_magic_off + 4L, SEEK_SET) == 0 && fputc('3', f) != EOF);
    CHECK(fseek(f, osi_magic_off, SEEK_SET) == 0);
    CHECK(fgetc(f) == 'D' && fseek(f, -1L, SEEK_CUR) == 0 && fputc('X', f) != EOF);
    rewrite_save_hash(f);
    CHECK(fclose(f) == 0);
    CHECK(div_world_sim_probe_save_file(false, &story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) != DIV_OK);
    /* The legacy load retained SavedFact's digest without its string. */
    CHECK(!div_osiris_rt_has_stored_strings(&story.osiris_rt));
    CHECK(div_world_sim_save_file(&sim, &story, path) == DIV_OK);
    f = fopen(path, "rb");
    CHECK(f != NULL && fseek(f, osi_magic_off, SEEK_SET) == 0);
    CHECK(fread(osi_magic, 1, sizeof osi_magic, f) == sizeof osi_magic && fclose(f) == 0);
    CHECK(memcmp(osi_magic, "DVOS2\0\0\0", 8u) == 0);
    div_osiris_rt_init(&story.osiris_rt);
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) == DIV_OK);
    CHECK(div_osiris_rt_has_fact(&story.osiris_rt, "SavedFact"));
    CHECK(!div_osiris_rt_has_stored_strings(&story.osiris_rt));
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_OK);
    CHECK(div_story_runtime_push_pending_dialog(&story, &post_save));
    CHECK(div_world_sim_load_file_ex(&loaded, &story, path, false, NULL) == DIV_OK);
    CHECK(story.pending_dialog_count == 0u);
    CHECK(story.alias_count == 0u);
    CHECK(story.osiris_rt.fact_count == 0 && story.osiris_rt.flag_count == 0 && story.osiris_rt.defdlg_count == 0);
    CHECK(!div_story_runtime_get_dd1_flag(&story, 5u));
    free(before);
    free(after);
    div_story_runtime_free(&story);
    CHECK(div_world_sim_save_file_with_thumb(&sim, NULL, path, thumb, sizeof thumb) == DIV_OK);
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    CHECK(fseek(f, 52L + (long)offsetof(div_world_sim_t, cleared_instance_count), SEEK_SET) == 0);
    uint32_t bad_count = 1u;
    CHECK(fwrite(&bad_count, 1, sizeof bad_count, f) == sizeof bad_count);
    CHECK(fseek(f, 52L, SEEK_SET) == 0);
    div_sha256_init(&ctx);
    while ((n = fread(buf, 1, sizeof buf, f)) != 0) div_sha256_update(&ctx, buf, n);
    CHECK(!ferror(f));
    div_sha256_final(&ctx, &hash);
    CHECK(fseek(f, 20L, SEEK_SET) == 0);
    CHECK(fwrite(hash.bytes, 1, sizeof hash.bytes, f) == sizeof hash.bytes && fclose(f) == 0);
    CHECK(div_world_sim_probe_save_file(false, NULL, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_ERR_INVALID);
    CHECK(div_world_sim_save_file_with_thumb(&sim, NULL, path, thumb, sizeof thumb) == DIV_OK);

#ifndef _WIN32
    char link_path[4096];
    path_join(link_path, sizeof link_path, dir, "link.divs1");
    CHECK(symlink(path, link_path) == 0);
    CHECK(div_world_sim_load_file_ex(&loaded, NULL, link_path, false, NULL) == DIV_ERR_INVALID);
    CHECK(div_world_sim_load_file_ex(&loaded, NULL, link_path, true, NULL) == DIV_OK);
    CHECK(unlink(link_path) == 0);
#endif
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    CHECK(fread(header, 1, sizeof header, f) == sizeof header);
    CHECK(header[8] == 7u && header[9] == 0u && header[10] == 0u && header[11] == 0u);
    CHECK(fseek(f, -(long)DIV_SIM_THUMB_BYTES, SEEK_END) == 0);
    uint8_t saved_thumb[DIV_SIM_THUMB_BYTES];
    CHECK(fread(saved_thumb, 1, sizeof saved_thumb, f) == sizeof saved_thumb);
    CHECK(memcmp(saved_thumb, thumb, sizeof thumb) == 0);
    CHECK(fseek(f, -(long)DIV_SIM_THUMB_BYTES - 8L, SEEK_END) == 0);
    int byte = fgetc(f);
    CHECK(byte != EOF && fseek(f, -1L, SEEK_CUR) == 0);
    CHECK(fputc(byte ^ 1, f) != EOF && fclose(f) == 0);
    CHECK(div_world_sim_load_file_ex(&loaded, NULL, path, false, NULL) == DIV_ERR_CHECKSUM);
    div_world_sim_free(&sim);
    div_world_sim_free(&loaded);
    CHECK(remove(path) == 0);
    remove_dir(dir);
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

static void test_bd_save_catalog_independence(void)
{
    char dir[512], path[1024];
    temp_dir(dir, sizeof dir);
    path_join(path, sizeof path, dir, "bd-v9.sav");
    div_world_sim_t bd_sim;
    div_world_sim_init(&bd_sim, true, true, 100.0, 100.0);
    div_story_runtime_t bd_story = {0};
    bd_story.is_bd = true;
    div_story_pending_dialog_t pending = {
        .map_id = 1u, .entity_id = 1u, .world_instance_id = 55u, .npc_index = 2u,
        .npc_name = "NPC_Alias", .dialog_name = "SpeakerAlias"
    };
    CHECK(bd_story.all_bd_dialog_count == 0u);
    CHECK(div_story_runtime_push_pending_dialog(&bd_story, &pending));
    strcpy(pending.dialog_name, "dlg_canon.dlg");
    CHECK(div_story_runtime_push_pending_dialog(&bd_story, &pending));
    CHECK(bd_story.pending_dialog_count == 2u);
    CHECK(div_world_sim_save_file(&bd_sim, &bd_story, path) == DIV_OK);
    unsigned char header[9];
    FILE *save = fopen(path, "rb");
    CHECK(save != NULL && fread(header, 1u, sizeof header, save) == sizeof header && fclose(save) == 0);
    CHECK(header[8] == 13u);
    bd_story.all_bd_dialogs = calloc(1u, sizeof(*bd_story.all_bd_dialogs));
    CHECK(bd_story.all_bd_dialogs != NULL);
    bd_story.all_bd_dialog_count = bd_story.all_bd_dialog_cap = 1u;
    strcpy(bd_story.all_bd_dialogs[0].speaker, "SpeakerAlias");
    strcpy(bd_story.all_bd_dialogs[0].filename, "dlg_canon.dlg");
    bd_story.all_bd_dialogs[0].npc_lines = calloc(1u, sizeof(*bd_story.all_bd_dialogs[0].npc_lines)); CHECK(bd_story.all_bd_dialogs[0].npc_lines != NULL); bd_story.all_bd_dialogs[0].npc_line_count = 1u; bd_story.all_bd_dialogs[0].npc_line_cap = 1u; strcpy(bd_story.all_bd_dialogs[0].npc_lines[0], "Hello");
    div_story_runtime_clear_pending_dialogs(&bd_story);
    CHECK(div_world_sim_probe_save_file(true, &bd_story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) == DIV_OK);
    CHECK(div_world_sim_load_file_ex(&bd_sim, &bd_story, path, false, NULL) == DIV_OK);
    CHECK(bd_story.pending_dialog_count == 1u);
    CHECK(strcmp(bd_story.pending_dialogs[0].dialog_name, "dlg_canon.dlg") == 0);
    CHECK(div_story_runtime_push_pending_effect(&bd_story, 1u, DIV_STORY_EFFECT_SET_HP, 101u, 42));
    CHECK(div_world_sim_save_file(&bd_sim, &bd_story, path) == DIV_OK);
    save = fopen(path, "r+b");
    CHECK(save && fseek(save, -(long)(12u + 17u + 504u + (size_t)bd_sim.dk_item_count * 68u), SEEK_END) == 0);
    long effect_off = ftell(save);
    CHECK(effect_off >= 0 && fseek(save, effect_off + 13, SEEK_SET) == 0 &&
          fputc(DIV_STORY_EFFECT_ANY_MAP, save) != EOF);
    rewrite_save_hash(save);
    CHECK(div_world_sim_probe_save_file(true, &bd_story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    CHECK(div_world_sim_load_file_ex(&bd_sim, &bd_story, path, false, NULL) != DIV_OK);
    CHECK(fseek(save, effect_off + 12, SEEK_SET) == 0 && fputc(DIV_STORY_EFFECT_OPEN_DOOR, save) != EOF);
    CHECK(fseek(save, effect_off + 25, SEEK_SET) == 0 && fputc(0, save) != EOF);
    rewrite_save_hash(save);
    CHECK(fclose(save) == 0);
    CHECK(div_world_sim_probe_save_file(true, &bd_story, path, false, NULL, 0u, NULL, NULL, NULL, NULL) != DIV_OK);
    CHECK(div_world_sim_load_file_ex(&bd_sim, &bd_story, path, false, NULL) != DIV_OK);
    CHECK(remove(path) == 0);
    remove_dir(dir);
    div_story_runtime_free(&bd_story);
    div_world_sim_free(&bd_sim);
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
    test_bd_save_catalog_independence();
    test_embedded_thumb();
    test_bd_dlg_gsm();
    test_video();
    printf("test_gameplay_m2: PASS\n");
    return 0;
}
