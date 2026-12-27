/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/bd3d.h"
#include "divinity/formats.h"
#include "div_world_sim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static void test_classlist_parse(void)
{
    static const char text[] =
        "new class \"Friend\"\r\ncomposition class \"Samuel\"\r\n"
        "set walk speed 120\r\nset alignment \"friendly\"\r\nend class\r\n"
        "new class \"Enemy\"\ncomposition class \"Imp\"\n"
        "set walk speed 240\nset alignment \"monster\"\nend class\n"
        "new class \"Enemy\"\ncomposition class \"Gargoyle\"\nend class\n";
    div_bd_classlist_t list;
    CHECK(div_bd_classlist_parse(text, sizeof text - 1, &list) == DIV_OK);
    CHECK(list.count == 3);
    const div_bd_class_entry_t *friendly = div_bd_classlist_find(&list, "Friend");
    const div_bd_class_entry_t *hostile = div_bd_classlist_find(&list, "Enemy");
    CHECK(friendly && !strcmp(friendly->creature_dir, "Samuel") && friendly->walk_speed == 120 && !friendly->is_hostile);
    CHECK(hostile && !strcmp(hostile->creature_dir, "Imp") && hostile->walk_speed == 240 && hostile->is_hostile);
    CHECK(div_bd_classlist_find(&list, "missing") == NULL);
    CHECK(div_bd_classlist_find(NULL, "Enemy") == NULL);
    static const char bad[] = "new class \"Bad\"\nset walk speed -1\n";
    CHECK(div_bd_classlist_parse(bad, sizeof bad - 1, &list) != DIV_OK);
    static const char embedded[] = "new class \"Bad\"\0junk\n";
    CHECK(div_bd_classlist_parse(embedded, sizeof embedded - 1, &list) != DIV_OK);
    CHECK(div_bd_classlist_parse(NULL, 0, &list) != DIV_OK);
}

static void test_bd_creature_fallback(void)
{
    static const char *const names[] = {"Imp", "HumanSkeleton", "Gargoyle"};
    uint8_t pixels[128 * 128 * 4];
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        memset(pixels, 0, sizeof pixels);
        CHECK(div_bd_render_creature_actor("l3a-nonexistent-data-dir", pixels, 128, 128, 128 * 4,
              64, 100, 1, 0, names[i], 0, 0, 0, false) == DIV_OK);
        bool rendered = false;
        for (size_t j = 0; j < sizeof pixels; ++j) if (pixels[j]) { rendered = true; break; }
        CHECK(rendered);
    }
    CHECK(div_bd_render_creature_actor("l3a-nonexistent-data-dir", pixels, 128, 128, 128 * 4,
          64, 100, 1, 0, "../Imp", 0, 0, 0, false) != DIV_OK);
}

static void test_dd1_anim_and_los(void)
{
    div_world_scene_t scene = {0};
    CHECK(div_world_scene_dd1_anim_sprite(NULL, 12345, 7, DIV_ANIM_WALK, 1) == 12345);
    CHECK(div_world_scene_dd1_anim_sprite(&scene, 12345, 7, DIV_ANIM_WALK, 1) == 12345);
    CHECK(!div_world_scene_has_los(NULL, 0, 0, 10, 10, false));
}

static void test_retail_save_invalid(void)
{
    div_world_retail_save_info_t info = {0};
    CHECK(div_world_retail_save_load(NULL, false, &info) != DIV_OK);
    CHECK(div_world_retail_save_load("l3a-nonexistent-save-dir", false, &info) != DIV_OK);
    CHECK(div_world_retail_save_load("l3a-nonexistent-save-dir", true, &info) != DIV_OK);
}

static void test_sim_stream_and_dir8(void)
{
    div_world_sim_t sim;
    static const double vectors[8][2] = {{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1}};
    for (unsigned i = 0; i < 8; ++i) CHECK(div_world_sim_dir8_from_vec(vectors[i][0], vectors[i][1]) == i);
    div_world_sim_init(&sim, false, false, 100, 100);
    CHECK(sim.entity_count > 0 && sim.entity_count <= DIV_SIM_MAX_ENTITIES);
    div_world_sim_tick(&sim, NULL, NULL, 0.1f, 1, 0, NULL, NULL);
    CHECK(sim.hero_dir8 == 0 && sim.hero_anim_state == DIV_ANIM_WALK);
    div_world_sim_tick(&sim, NULL, NULL, 0.1f, 0, 0, NULL, NULL);
    CHECK(sim.hero_anim_state == DIV_ANIM_IDLE);
    for (unsigned joined = 0; joined < 2; ++joined) {
        div_world_sim_free(&sim);
        div_world_sim_init(&sim, true, joined != 0, 100, 100);
        CHECK(sim.entity_count > 0 && sim.entity_count <= DIV_SIM_MAX_ENTITIES);
        unsigned actors = 0;
        for (uint32_t i = 0; i < sim.entity_count; ++i) {
            if (sim.entities[i].kind == DIV_ENT_NPC || sim.entities[i].kind == DIV_ENT_ENEMY) {
                CHECK(sim.entities[i].creature_dir[0] != '\0');
                ++actors;
            }
        }
        CHECK(actors > 0);
        CHECK(div_world_sim_stream_dynamic_entities(&sim, NULL, 100) == 0);
    }
    div_world_sim_free(&sim);
}

static void test_save_roundtrip_l3a(void)
{
    char path[80];
    FILE *f = NULL;
    for (unsigned i = 0; i < 1000 && !f; ++i) {
        CHECK(snprintf(path, sizeof path, "test-l3a-save-%u.dat", i) > 0);
        f = fopen(path, "wx");
    }
    CHECK(f != NULL);
    CHECK(fclose(f) == 0);
    div_world_sim_t original, loaded;
    div_world_sim_init(&original, true, false, 100, 100);
    div_world_sim_init(&loaded, true, false, 100, 100);
    original.current_map_or_act = 3; original.dk_joined = true;
    original.hero_dir8 = 7;
    CHECK(original.entity_count > 0);
    original.entities[0].dir8 = 5;
    div_status_t saved = div_world_sim_save_file(&original, NULL, path);
    div_status_t read = saved == DIV_OK ? div_world_sim_load_file(&loaded, NULL, path) : saved;
    int removed = remove(path);
    CHECK(saved == DIV_OK && read == DIV_OK && removed == 0);
    CHECK(loaded.current_map_or_act == original.current_map_or_act);
    CHECK(loaded.hero_dir8 == original.hero_dir8 && loaded.entity_count == original.entity_count);
    for (uint32_t i = 0; i < original.entity_count; ++i) {
        CHECK(!strcmp(loaded.entities[i].creature_dir, original.entities[i].creature_dir));
        CHECK(loaded.entities[i].dir8 == original.entities[i].dir8);
    }
    div_world_sim_free(&original);
    div_world_sim_free(&loaded);
}

int main(void)
{
    test_classlist_parse();
    test_bd_creature_fallback();
    test_dd1_anim_and_los();
    test_retail_save_invalid();
    test_sim_stream_and_dir8();
    test_save_roundtrip_l3a();
    return 0;
}
