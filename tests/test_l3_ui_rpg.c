/* SPDX-License-Identifier: GPL-3.0-or-later */
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "divinity/ui.h"
#include "divinity/platform.h"
#include "div_story_runtime.h"
#include "div_world_sim.h"
#include "../setup/div_sha256.h"
#include "../src_c/platform/text_input.h"

#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <direct.h>
#include <process.h>
#include <windows.h>
#define make_dir(path) _mkdir(path)
#define remove_dir(path) _rmdir(path)
#else
#include <sys/stat.h>
#include <unistd.h>
#define make_dir(path) mkdir(path, 0700)
#define remove_dir(path) rmdir(path)
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

typedef struct { uint32_t id, kind; char name[32]; int32_t qty, value; bool equipped; } test_item_v2_t;
typedef struct { int32_t hp, max_hp, mp, max_mp, stamina, level, xp, xp_next; int32_t str, agi, intel, con, stat_points, gold, atk, def; } test_hero_v2_t;
typedef struct { uint32_t id, kind; uint64_t world_instance_id; char name[40]; double x, y, home_x, home_y; uint32_t sprite_id; int32_t hp, max_hp, atk, xp_value, gold_value; bool alive, looted, open, aggro; float attack_cd; uint32_t npc_index; uint8_t dir8, anim_state, ai_role, status_mask; float anim_timer, status_timer; char creature_dir[32]; uint32_t portal_target_map; int32_t portal_tx, portal_ty; bool is_merchant; uint8_t lock_level; } test_entity_v2_t;
typedef struct { bool active; uint32_t kind; double x, y, vx, vy, tx, ty; int32_t damage; float ttl; uint32_t target_id; } test_proj_v2_t;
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
    test_hero_v2_t hero; test_item_v2_t items[DIV_SIM_MAX_ITEMS]; uint32_t item_count;
    test_entity_v2_t entities[DIV_SIM_MAX_ENTITIES]; uint32_t entity_count, next_entity_id;
    test_proj_v2_t projs[DIV_SIM_MAX_PROJ]; div_sim_popup_t popups[DIV_SIM_MAX_POPUPS];
} test_sim_v2_t;
typedef struct {
    test_sim_v2_t sim;
    uint32_t osiris_rules_executed, osiris_goals_completed, quest_count;
    uint32_t quest_ids[DIV_STORY_MAX_QUESTS];
    uint8_t quest_states[DIV_STORY_MAX_QUESTS];
} test_payload_v2_t;

static void put32(uint8_t *p, uint32_t n)
{
    p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8);
    p[2] = (uint8_t)(n >> 16); p[3] = (uint8_t)(n >> 24);
}

static void test_parsers_and_name_rules(void)
{
    static const char dd1_skills[] =
        "Sword Expertise (Passive)\n"
        "Boosts sword damage.\n"
        "Level 1\nLevel 2\nLevel 3\nLevel 4\nLevel 5\n"
        "Trader\n"
        "Improves merchant prices.\n"
        "T1\nT2\nT3\nT4\nT5\n";
    div_retail_skill_db_t sdb = {0};
    CHECK(div_retail_skills_parse_dd1(dd1_skills, sizeof dd1_skills - 1, &sdb) == DIV_OK);
    CHECK(sdb.count == 2u && !strcmp(sdb.skills[0].name, "Sword Expertise (Passive)"));
    CHECK(sdb.skills[0].level_cost[0] == 1 && !strcmp(sdb.skills[1].name, "Trader"));
    CHECK(div_retail_skills_parse_dd1("", 0, &sdb) != DIV_OK);

    static const char bd_skills[] =
        "Sword Mastery\n65\n1,2,3,4,5\n1,3,5,7,9\n"
        "Fireball\n72\n2,2,3,4,5\n2,4,6,8,10\n";
    div_retail_skill_db_t bsdb = {0};
    CHECK(div_retail_skills_parse_bd(bd_skills, sizeof bd_skills - 1, &bsdb) == DIV_OK);
    CHECK(bsdb.count == 2u && bsdb.has_costs && bsdb.skills[0].icon_id == 65u);
    CHECK(bsdb.skills[0].level_cost[2] == 3 && bsdb.skills[1].level_req[4] == 10);
    CHECK(div_retail_skills_parse_bd(NULL, 0, &bsdb) != DIV_OK);

    static const char stats_txt[] =
        "Begin Statsdefinition \"Warrior\"\nPointsLeft 10\nStrength 12\nConstitution 10\n"
        "Agility 8\nSpeed 7\nSurvival 5\nIntelligence 6\nEnd Statsdefinition\n";
    static const char looks_txt[] =
        "Begin Looksdefinition \"Knight\"\nGender 0\nBody 1\nHead 2\nHairstyle 3\nHair Colour 4\nEnd Looksdefinition\n";
    static const char misc_txt[] =
        "allowed name characters \"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ \"\n"
        "NOT allowed name characters \"<>?*\"\n";
    static const char headpics_txt[] = "Header\n10, 20, 30\n40 50\n";
    div_charsel_db_t cdb = {0};
    CHECK(div_retail_charsel_parse_stats(stats_txt, sizeof stats_txt - 1, &cdb) == DIV_OK);
    CHECK(cdb.stat_count == 1u && cdb.stat_presets[0].points_left == 10 && cdb.stat_presets[0].stats[0] == 12);
    CHECK(div_retail_charsel_parse_looks(looks_txt, sizeof looks_txt - 1, &cdb) == DIV_OK);
    CHECK(cdb.look_count == 1u && cdb.look_presets[0].hair_color == 4);
    CHECK(div_retail_charsel_parse_misc(misc_txt, sizeof misc_txt - 1, &cdb) == DIV_OK);
    CHECK(div_retail_charsel_parse_headpics(headpics_txt, sizeof headpics_txt - 1, &cdb) == DIV_OK);
    CHECK(cdb.headpic_count == 5u && cdb.headpic_ids[4] == 50u);
    CHECK(div_retail_name_allowed(&cdb, "Aldric"));
    CHECK(!div_retail_name_allowed(&cdb, "Bad*Name"));
    CHECK(!div_retail_name_allowed(&cdb, ""));
}

static void test_text_input(void)
{
    div_platform_t platform = {0};
    const div_platform_config_t config = { .width = 320, .height = 200, .headless = true };
    CHECK(div_platform_init(&platform, &config) == DIV_OK);
    CHECK(!platform.text_input_active);
    div_platform_set_text_input(&platform, true);
    div_platform_set_text_input(&platform, true);
    CHECK(platform.text_input_active);
    div_platform_set_text_input(&platform, false);
    CHECK(!platform.text_input_active);
    div_platform_set_text_input(&platform, true);

    div_platform_event_t in = { .kind = DIV_EVENT_TEXT_INPUT, .text = "Kite Ian" }, out;
    memset(in.text + 9, 'x', sizeof in.text - 9u);
    CHECK(div_platform_inject_event(&platform, &in) == DIV_OK);
    CHECK(div_platform_poll_event(&platform, &out));
    CHECK(out.kind == DIV_EVENT_TEXT_INPUT && memcmp(out.text, "Kite Ian\0", 10u) == 0);
    CHECK(out.text[31] == '\0');
    in.text[0] = '\0';
    CHECK(div_platform_inject_event(&platform, &in) == DIV_OK);
    CHECK(!div_platform_poll_event(&platform, &out));

    memset(in.text, 'A', sizeof in.text);
    CHECK(div_platform_inject_event(&platform, &in) == DIV_OK);
    CHECK(div_platform_poll_event(&platform, &out));
    CHECK(memcmp(out.text, in.text, 31u) == 0 && out.text[31] == '\0');
    memcpy(in.text + 29, "\xE2\x82\xAC", 3u);
    CHECK(div_platform_inject_event(&platform, &in) == DIV_OK);
    CHECK(div_platform_poll_event(&platform, &out));
    CHECK(memcmp(out.text, in.text, 29u) == 0 && out.text[29] == '\0' && out.text[31] == '\0');
    memcpy(in.text + 28, "\xE2\x82\xAC", 3u);
    CHECK(div_platform_inject_event(&platform, &in) == DIV_OK);
    CHECK(div_platform_poll_event(&platform, &out));
    CHECK(memcmp(out.text, in.text, 31u) == 0 && out.text[31] == '\0');

    CHECK(div_platform_inject_event(&platform, &in) == DIV_OK);
    div_platform_event_t key = { .kind = DIV_EVENT_KEY_DOWN, .key = DIV_KEY_A };
    CHECK(div_platform_inject_event(&platform, &key) == DIV_OK);
    CHECK(div_platform_inject_event(&platform, &in) == DIV_OK);
    key.kind = DIV_EVENT_KEY_UP;
    CHECK(div_platform_inject_event(&platform, &key) == DIV_OK);
    div_platform_set_text_input(&platform, false);
    div_platform_set_text_input(&platform, true);
    CHECK(div_platform_poll_event(&platform, &out) && out.kind == DIV_EVENT_KEY_DOWN && out.key == DIV_KEY_A);
    CHECK(div_platform_poll_event(&platform, &out) && out.kind == DIV_EVENT_KEY_UP && out.key == DIV_KEY_A);
    CHECK(!div_platform_poll_event(&platform, &out));

    const char commit[] = "123456789012345678901234567890" "\xE2\x82\xAC" "tail";
    const size_t len = sizeof commit - 1u;
    size_t copied = div_text_input_copy(out.text, sizeof out.text, commit);
    CHECK(copied == 30u && copied < len);
    CHECK(memcmp(out.text, commit, copied) == 0 && out.text[copied] == '\0');
    CHECK(div_text_input_copy(out.text, sizeof out.text, commit + copied) == len - copied);
    CHECK(strcmp(out.text, commit + copied) == 0);

    div_platform_shutdown(&platform);
    CHECK(!platform.text_input_active);

    div_retail_ui_t ui = {0};
    ui.charsel.has_disallowed = true;
    strcpy(ui.charsel.disallowed_chars, "*");
    div_ui_text_append(ui.char_name, sizeof ui.char_name, "K*it\ne\xC3\xA9", &ui.charsel);
    CHECK(strcmp(ui.char_name, "Kite") == 0);
    div_ui_text_backspace(ui.char_name, sizeof ui.char_name);
    CHECK(strcmp(ui.char_name, "Kit") == 0);

    char *slot = ui.save_slots[ui.selected_idx];
    div_ui_text_append(slot, sizeof ui.save_slots[0], "Save 1!", NULL);
    div_ui_text_backspace(slot, sizeof ui.save_slots[0]);
    CHECK(strcmp(slot, "Save 1") == 0);
    char note[8] = "";
    div_ui_text_backspace(note, sizeof note);
    div_ui_text_append(note, sizeof note, "Map #1! extra", NULL);
    CHECK(strcmp(note, "Map #1!") == 0);
    div_ui_text_backspace(note, sizeof note);
    CHECK(strcmp(note, "Map #1") == 0);
    div_retail_ui_free(&ui);
}

static void test_ui_draw_and_hit_test(void)
{
    div_retail_ui_t ui;
    div_retail_ui_init(&ui, true);
    static const char dd1_skills[] = "Slash\nHit hard.\n1\n2\n3\n4\n5\n";
    CHECK(div_retail_skills_parse_dd1(dd1_skills, sizeof dd1_skills - 1, &ui.skills) == DIV_OK);
    ui.charsel.stat_count = 1u;
    snprintf(ui.charsel.stat_presets[0].name, sizeof ui.charsel.stat_presets[0].name, "Hero");
    ui.save_slot_count = 1u;
    snprintf(ui.save_slots[0], sizeof ui.save_slots[0], "Slot 1");

    div_retail_ui_view_t view = {0};
    view.level = 2; view.hp = 80; view.max_hp = 100; view.mp = 40; view.max_mp = 60;
    view.gold = 200; view.barter_buy_pct = 110; view.barter_sell_pct = 45;
    view.repair_all_cost = 12; view.doll_max_hp = 70;
    view.item_count = 2u;
    snprintf(view.items[0].name, sizeof view.items[0].name, "Health Potion");
    view.items[0].qty = 2; view.items[0].value = 25;
    snprintf(view.items[1].name, sizeof view.items[1].name, "Short Sword");
    view.items[1].qty = 1; view.items[1].value = 45; view.items[1].equipped = true; view.items[1].slot = 8u;
    snprintf(view.equip_names[8], sizeof view.equip_names[8], "Short Sword");
    view.equip_dur[8] = 28; view.equip_max_dur[8] = 40;
    view.merchant_count = 1u;
    snprintf(view.merchant_items[0].name, sizeof view.merchant_items[0].name, "Broad Sword");
    view.merchant_items[0].qty = 1; view.merchant_items[0].value = 90;

    div_framebuffer_t fb = {0};
    div_ui_layout_t layout;
    CHECK(div_fb_init(&fb, 960, 600) == DIV_OK);
    CHECK(div_ui_layout_init(&layout, 960, 600, 1.0f) == DIV_OK);

    const div_ui_screen_t screens[] = {
        DIV_UI_SCREEN_TITLE, DIV_UI_SCREEN_CHARGEN, DIV_UI_SCREEN_LOAD,
        DIV_UI_SCREEN_OPTIONS, DIV_UI_SCREEN_INVENTORY, DIV_UI_SCREEN_SKILLS,
        DIV_UI_SCREEN_TRADE
    };
    for (size_t i = 0; i < sizeof screens / sizeof screens[0]; ++i) {
        memset(fb.rgba, 0, fb.stride_bytes * fb.height);
        div_retail_ui_set_screen(&ui, screens[i]);
        CHECK(div_retail_ui_draw(&ui, &view, &fb, &layout) == DIV_OK);
        bool drew = false;
        for (size_t j = 0; j < fb.stride_bytes * fb.height; ++j) if (fb.rgba[j]) { drew = true; break; }
        CHECK(drew);
    }

    int32_t w = 720, h = 480, l = (960 - w) / 2, t = (600 - h) / 2, idx = -1;
    div_retail_ui_set_screen(&ui, DIV_UI_SCREEN_TITLE);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + w - 20, t + 14, &idx) == DIV_UI_ACT_CLOSE);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + w / 2, t + 140, &idx) == DIV_UI_ACT_NEW_GAME);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + w / 2, t + 184, &idx) == DIV_UI_ACT_OPEN_CHARGEN);

    div_retail_ui_set_screen(&ui, DIV_UI_SCREEN_INVENTORY);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 20, t + 228, &idx) == DIV_UI_ACT_INV_UNEQUIP && idx == 8);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 164, t + 228, &idx) == DIV_UI_ACT_INV_UNEQUIP && idx == 9);
    view.item_count = 64u;
    for (uint32_t i = 0; i < view.item_count; ++i) {
        snprintf(view.items[i].name, sizeof view.items[i].name, "Item %u", (unsigned)i);
        view.items[i].qty = 1;
    }
    ui.selected_idx = UINT32_MAX;
    ui.inv_page = 0u;
    memset(fb.rgba, 0, fb.stride_bytes * fb.height);
    CHECK(div_retail_ui_draw(&ui, &view, &fb, &layout) == DIV_OK);
    static uint8_t page_zero[960u * 600u * 4u];
    CHECK(fb.stride_bytes * fb.height <= sizeof page_zero);
    memcpy(page_zero, fb.rgba, fb.stride_bytes * fb.height);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + w - 60, t + 42, &idx) == DIV_UI_ACT_INV_PAGE && idx == -1);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + w - 34, t + 42, &idx) == DIV_UI_ACT_INV_PAGE && idx == 1);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 50, t + 320, &idx) == DIV_UI_ACT_INV_REPAIR_ALL);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 150, t + 320, &idx) == DIV_UI_ACT_SOCKET_CHARM);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 240, t + 320, &idx) == DIV_UI_ACT_ENCHANT);
    for (int32_t r = 0; r < 4; ++r)
        CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 20 + r * 72, t + 350, &idx) == DIV_UI_ACT_ALCHEMY_RECIPE && idx == r);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 340, t + 65, &idx) == DIV_UI_ACT_INV_USE_OR_EQUIP && idx == 0);
    ui.inv_page = 3u;
    memset(fb.rgba, 0, fb.stride_bytes * fb.height);
    CHECK(div_retail_ui_draw(&ui, &view, &fb, &layout) == DIV_OK);
    bool last_row_changed = false;
    for (int32_t y = t + 60 + 15 * 18; y < t + 60 + 15 * 18 + 17; ++y) {
        size_t offset = (size_t)y * fb.stride_bytes + (size_t)(l + 324) * 4u;
        if (memcmp(page_zero + offset, fb.rgba + offset, (size_t)(w - 340) * 4u) != 0) last_row_changed = true;
    }
    CHECK(last_row_changed);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 340, t + 60 + 15 * 18 + 5, &idx) == DIV_UI_ACT_INV_USE_OR_EQUIP && idx == 63);

    div_retail_ui_set_screen(&ui, DIV_UI_SCREEN_SKILLS);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 16 + 3 * 116 + 20, t + 50, &idx) == DIV_UI_ACT_SKILL_CATEGORY && idx == 3);
    ui.skill_category = 3u;
    for (int32_t c = 0; c < 4; ++c)
        CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 40 + c * 104, t + 148, &idx) == DIV_UI_ACT_DOLL_CLASS && idx == c);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 60, t + 180, &idx) == DIV_UI_ACT_SKILL_SUMMON_DOLL);

    div_retail_ui_set_screen(&ui, DIV_UI_SCREEN_TRADE);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 40, t + 70, &idx) == DIV_UI_ACT_TRADE_SELL && idx == 0);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, l + 400, t + 70, &idx) == DIV_UI_ACT_TRADE_BUY && idx == 0);

    div_fb_free(&fb);
    div_retail_ui_free(&ui);
}

static void test_sprite_fit(void)
{
    uint8_t src[] = {255, 0, 0, 255, 200, 100, 50, 128};
    uint8_t pixels[80] = {0};
    div_sprite_rgba_t sp = {.width = 2, .height = 1, .rgba = src, .rgba_size = sizeof src};
    div_framebuffer_t fb = {.width = 4, .height = 4, .stride_bytes = 20, .rgba = pixels,
                            .capacity_bytes = sizeof pixels};
    sp.rgba_size = 7u;
    div_ui_blit_sprite_fit(&sp, &fb, 0, 0, 4, 4);
    CHECK(memcmp(pixels, (uint8_t[4][20]){{0}}, sizeof pixels) == 0);
    sp.rgba_size = sizeof src;
    fb.stride_bytes = SIZE_MAX;
    div_ui_blit_sprite_fit(&sp, &fb, 0, 0, 4, 4);
    CHECK(memcmp(pixels, (uint8_t[4][20]){{0}}, sizeof pixels) == 0);
    fb.stride_bytes = 20;
    memcpy(pixels + 1u * 20u + 4, (uint8_t[]){40, 20, 10, 128}, 4);
    div_ui_blit_sprite_fit(&sp, &fb, -1, -1, 4, 4);
    CHECK(memcmp(pixels + 0u * 20u, src, 8) == 0);
    CHECK(memcmp(pixels + 1u * 20u + 4, (uint8_t[]){147, 73, 37, 192}, 4) == 0);
    CHECK(memcmp(pixels + 0u * 20u + 12, (uint8_t[8]){0}, 8) == 0);
    CHECK(memcmp(pixels + 2u * 20u, (uint8_t[20]){0}, 20) == 0);
    div_ui_blit_sprite_fit(&sp, &fb, 3, 3, 4, 2);
    CHECK(memcmp(pixels + 3u * 20u + 12, src, 4) == 0 && *(pixels + 3u * 20u + 16) == 0);
    div_ui_blit_sprite_fit(&sp, &fb, INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX);
}

static void test_ui_assets_reload(void)
{
    const char *base = getenv("TMPDIR");
    if (!base || !*base) base = ".";
    char root[512], assets[524], path[536];
#ifdef _WIN32
    int n = snprintf(root, sizeof root, "%s/div-ui-%d", base, _getpid());
    CHECK(n > 0 && (size_t)n < sizeof root && make_dir(root) == 0);
#else
    int n = snprintf(root, sizeof root, "%s/div-ui-XXXXXX", base);
    CHECK(n > 0 && (size_t)n < sizeof root && mkdtemp(root));
#endif
    snprintf(assets, sizeof assets, "%s/static", root);
    snprintf(path, sizeof path, "%s/back.tga", assets);
    CHECK(make_dir(assets) == 0);
    static const uint8_t tga[] = {
        0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 32, 0x28,
        0, 0, 255, 255, 0, 255, 0, 128, 255, 0, 0, 255, 255, 255, 255, 0
    };
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(tga, 1, sizeof tga, f) == sizeof tga && fclose(f) == 0);

    char portraits[536], idx[560], blob[560];
    snprintf(portraits, sizeof portraits, "%s/imagelists", assets);
    CHECK(make_dir(portraits) == 0);
    snprintf(idx, sizeof idx, "%s/CPackedi.3c", portraits);
    snprintf(blob, sizeof blob, "%s/CPackedb.3c", portraits);
    const uint8_t record[56] = {[4] = 2, [8] = 1};
    /* A four-byte LZO literal containing two RGB565 pixels. */
    const uint8_t frame[] = {4, 0, 0, 0, 21, 0, 0xf8, 0xe0, 0x07, 17, 0, 0};
    f = fopen(idx, "wb");
    CHECK(f && fwrite(record, 1, sizeof record, f) == sizeof record && fclose(f) == 0);
    f = fopen(blob, "wb");
    CHECK(f && fwrite(frame, 1, sizeof frame, f) == sizeof frame && fclose(f) == 0);

    div_retail_ui_t ui;
    div_retail_ui_init(&ui, false);
    ui.charsel.headpic_ids[0] = 0u; /* The synthetic bank contains only sprite 0. */
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(div_retail_ui_load_dir(&ui, root, false) == DIV_OK && ui.has_bg_menu && ui.has_portrait_bank);
        CHECK(div_cpacked_bank_get(&ui.portrait_bank, 0) != NULL);
    }
    div_framebuffer_t fb = {0};
    div_ui_layout_t layout;
    CHECK(div_fb_init(&fb, 384, 256) == DIV_OK);
    CHECK(div_ui_layout_init(&layout, fb.width, fb.height, 1.0f) == DIV_OK);
    div_fb_clear(&fb, 0, 0, 0, 255);
    div_retail_ui_set_screen(&ui, DIV_UI_SCREEN_TITLE);
    CHECK(div_retail_ui_draw(&ui, NULL, &fb, &layout) == DIV_OK);
    const uint8_t red[] = {255, 0, 0, 255}, green[] = {0, 128, 0, 255};
    CHECK(memcmp(fb.rgba, red, sizeof red) == 0);
    CHECK(memcmp(fb.rgba + (fb.width - 1u) * 4u, green, sizeof green) == 0);
    div_retail_ui_set_screen(&ui, DIV_UI_SCREEN_CHARGEN);
    CHECK(div_retail_ui_draw(&ui, NULL, &fb, &layout) == DIV_OK);
    CHECK(memcmp(fb.rgba + 120u * fb.stride_bytes + 40u * 4u, red, sizeof red) == 0);
    div_fb_clear(&fb, 40, 80, 120, 255);
    div_retail_ui_set_screen(&ui, DIV_UI_SCREEN_INVENTORY);
    CHECK(div_retail_ui_draw(&ui, NULL, &fb, &layout) == DIV_OK);
    CHECK(memcmp(fb.rgba, (const uint8_t[]){21, 36, 51, 255}, 4) == 0);
    div_fb_free(&fb);
    div_retail_ui_free(&ui);
    CHECK(!ui.has_bg_menu && !ui.bg_menu.rgba && !ui.has_portrait_bank && !ui.portrait_bank.state);
    div_retail_ui_free(&ui);
    CHECK(remove(idx) == 0 && remove(blob) == 0 && remove_dir(portraits) == 0);
    CHECK(remove(path) == 0 && remove_dir(assets) == 0 && remove_dir(root) == 0);
}

static void test_rpg_mechanics_and_ai(void)
{
    div_world_sim_t sim;
    char msg[128] = {0};
    div_world_sim_init(&sim, false, false, 118 * 64.0, 304 * 64.0);
    int32_t base_atk = sim.hero.atk;
    CHECK(div_world_sim_unequip_slot(&sim, 8u, msg, sizeof msg));
    CHECK(sim.hero.atk < base_atk);
    CHECK(div_world_sim_use_item(&sim, 2u, msg, sizeof msg));
    CHECK(sim.hero.atk == base_atk);

    sim.items[2].durability = 30;
    CHECK(div_world_sim_repair_all_cost(&sim) == 10);
    int32_t gold_before = sim.hero.gold;
    CHECK(div_world_sim_repair_all(&sim, msg, sizeof msg));
    CHECK(sim.items[2].durability == sim.items[2].max_durability && sim.hero.gold == gold_before - 10);

    /* Alchemy success + full-inventory safety */
    CHECK(div_world_sim_alchemy(&sim, msg, sizeof msg));
    CHECK(sim.items[0].qty == 1);
    sim.items[0].qty = 2;
    for (uint32_t i = sim.item_count; i < DIV_SIM_TOTAL_ITEMS; ++i) {
        char nm[24]; snprintf(nm, sizeof nm, "Junk %u", i);
        div_world_sim_add_item(&sim, DIV_ITEM_MISC, nm, 1, 1);
    }
    uint32_t super_idx = UINT32_MAX;
    for (uint32_t i = 0; i < sim.item_count; ++i)
        if (!strcmp(sim.items[i].name, "Super Health Potion")) super_idx = i;
    if (super_idx != UINT32_MAX) snprintf(sim.items[super_idx].name, sizeof sim.items[super_idx].name, "Filled");
    int32_t hp_qty = sim.items[0].qty;
    CHECK(!div_world_sim_alchemy(&sim, msg, sizeof msg));
    CHECK(sim.items[0].qty == hp_qty);

    /* Buy full-inventory safety */
    int32_t gold_buy = sim.hero.gold, stock_buy = sim.merchant_items[2].qty;
    CHECK(!div_world_sim_buy_item(&sim, 2u, msg, sizeof msg));
    CHECK(sim.hero.gold == gold_buy && sim.merchant_items[2].qty == stock_buy);

    /* Enchant success + 20u cap safety */
    sim.hero.gold = 200;
    CHECK(div_world_sim_enchant(&sim, msg, sizeof msg));
    CHECK(sim.items[2].charm_bonus == 2u);
    sim.items[2].charm_bonus = 20u;
    int32_t gold_enc = sim.hero.gold;
    CHECK(!div_world_sim_enchant(&sim, msg, sizeof msg));
    CHECK(sim.items[2].charm_bonus == 20u && sim.hero.gold == gold_enc);

    /* Lockpick & interact gating on locked chest/door */
    uint32_t chest_id = 0, door_id = 0, npc_id = 0;
    for (uint32_t i = 0; i < sim.entity_count; ++i) {
        if (sim.entities[i].kind == DIV_ENT_CHEST) chest_id = sim.entities[i].id;
        if (sim.entities[i].kind == DIV_ENT_DOOR) door_id = sim.entities[i].id;
        if (sim.entities[i].kind == DIV_ENT_NPC) npc_id = sim.entities[i].id;
    }
    CHECK(chest_id != 0 && door_id != 0 && npc_id != 0);
    for (uint32_t i = 0; i < sim.entity_count; ++i)
        if (sim.entities[i].id == door_id) { sim.entities[i].open = false; sim.entities[i].lock_level = 1u; }
    for (uint32_t i = 0; i < sim.item_count; ++i)
        if (sim.items[i].kind == DIV_ITEM_KEY) sim.items[i].qty = 0;
    sim.hero.lockpick_skill = 0; sim.hero.agi = 0;
    CHECK(!div_world_sim_interact_entity(&sim, NULL, chest_id, NULL, NULL, msg, sizeof msg));
    CHECK(!div_world_sim_interact_entity(&sim, NULL, door_id, NULL, NULL, msg, sizeof msg));
    sim.hero.lockpick_skill = 2;
    CHECK(div_world_sim_interact_entity(&sim, NULL, chest_id, NULL, NULL, msg, sizeof msg));
    CHECK(div_world_sim_interact_entity(&sim, NULL, door_id, NULL, NULL, msg, sizeof msg));

    /* Pickpocket failure alerts guards */
    sim.hero.pickpocket_skill = 0; sim.hero.agi = 0;
    bool caught = false;
    for (int tries = 0; tries < 40; ++tries) {
        if (!div_world_sim_pickpocket(&sim, npc_id, msg, sizeof msg)) { caught = true; break; }
    }
    CHECK(caught);
    bool guard_aggro = false;
    for (uint32_t i = 0; i < sim.entity_count; ++i)
        if (sim.entities[i].ai_role == DIV_AI_GUARD && sim.entities[i].aggro && sim.entities[i].kind == DIV_ENT_ENEMY)
            guard_aggro = true;
    CHECK(guard_aggro);

    /* Barter buy/sell */
    sim.item_count = 7u;
    sim.extra_item_count = 0u;
    CHECK(div_world_sim_barter_buy_pct(&sim) > 0 && div_world_sim_barter_sell_pct(&sim) > 0);
    sim.hero.gold = 300;
    CHECK(div_world_sim_buy_item(&sim, 2u, msg, sizeof msg));
    CHECK(div_world_sim_sell_item(&sim, 6u, msg, sizeof msg));

    /* Status FX ticking + FX ring wraparound */
    sim.hero.hp = 50;
    sim.hero_status_mask = DIV_STATUS_POISON | DIV_STATUS_FREEZE;
    sim.hero_status_timer = 3.0f;
    div_world_sim_tick(&sim, NULL, NULL, 1.05f, 0, 0, NULL, NULL);
    CHECK(sim.hero.hp < 50);
    for (uint32_t i = 0; i < DIV_SIM_MAX_FX + 5u; ++i)
        div_world_sim_spawn_fx(&sim, DIV_FX_SPARK, sim.x, sim.y, 0xffffffu, 1.0f);
    CHECK(sim.fx_head < DIV_SIM_MAX_FX);
    div_world_sim_free(&sim);

    /* BD Summoning Doll AI + ranged/caster enemy AI */
    div_world_sim_init(&sim, true, false, 172 * 64.0, 586 * 64.0);
    CHECK(div_world_sim_toggle_doll(&sim, msg, sizeof msg) && sim.doll_active);
    int32_t enemy_hp_before = 0;
    for (uint32_t i = 0; i < sim.entity_count; ++i) {
        if (sim.entities[i].kind == DIV_ENT_ENEMY) {
            sim.entities[i].x = sim.x + 80; sim.entities[i].y = sim.y;
            enemy_hp_before = sim.entities[i].hp;
        }
    }
    div_world_sim_tick(&sim, NULL, NULL, 0.2f, 0, 0, NULL, NULL);
    bool proj_or_dmg = false;
    for (unsigned i = 0; i < DIV_SIM_MAX_PROJ; ++i) if (sim.projs[i].active && sim.projs[i].from_enemy) proj_or_dmg = true;
    for (uint32_t i = 0; i < sim.entity_count; ++i)
        if (sim.entities[i].kind == DIV_ENT_ENEMY && sim.entities[i].hp < enemy_hp_before) proj_or_dmg = true;
    CHECK(proj_or_dmg);
    div_world_sim_free(&sim);
}

static void test_save_v2_and_v3_roundtrip(void)
{
    const char *tmp_dir = getenv("TMPDIR");
    char path_v2[512], path_v3[512];
    snprintf(path_v2, sizeof path_v2, "%s/div_test_l3c_v2.divs1", (tmp_dir && tmp_dir[0]) ? tmp_dir : ".");
    snprintf(path_v3, sizeof path_v3, "%s/div_test_l3c_v3.divs1", (tmp_dir && tmp_dir[0]) ? tmp_dir : ".");

    /* v3 -> v3 round-trip */
    div_world_sim_t sim, loaded = {0};
    div_world_sim_init(&sim, false, false, 100.0, 200.0);
    sim.hero.gold = 777;
    sim.items[2].charm_bonus = 4u;
    sim.hero.trade_skill = 3u;
    CHECK(div_world_sim_save_file(&sim, NULL, path_v3) == DIV_OK);
    loaded.is_bd = false;
    CHECK(div_world_sim_load_file(&loaded, NULL, path_v3) == DIV_OK);
    CHECK(loaded.hero.gold == 777 && loaded.items[2].charm_bonus == 4u && loaded.hero.trade_skill == 3u);
    div_world_sim_free(&loaded);
    div_world_sim_free(&sim);

    /* Corrupted-checksum rejection on flipped byte in v3 save */
    {
        FILE *cf = fopen(path_v3, "r+b");
        CHECK(cf != NULL);
        CHECK(fseek(cf, 60, SEEK_SET) == 0);
        int byte = fgetc(cf);
        CHECK(byte != EOF);
        CHECK(fseek(cf, 60, SEEK_SET) == 0);
        CHECK(fputc(byte ^ 0xFF, cf) != EOF);
        CHECK(fclose(cf) == 0);
        memset(&loaded, 0, sizeof loaded);
        loaded.is_bd = false;
        CHECK(div_world_sim_load_file(&loaded, NULL, path_v3) == DIV_ERR_CHECKSUM);
    }

    /* Synthetic v2 -> v3 migration */
    test_payload_v2_t p2 = {0};
    p2.sim.is_bd = false; p2.sim.current_map_or_act = 0u;
    p2.sim.x = 128.0; p2.sim.y = 256.0; p2.sim.spawn_x = 128.0; p2.sim.spawn_y = 256.0;
    p2.sim.hero.hp = 90; p2.sim.hero.max_hp = 100; p2.sim.hero.mp = 50; p2.sim.hero.max_mp = 60;
    p2.sim.hero.level = 3; p2.sim.hero.xp_next = 300; p2.sim.hero.atk = 18; p2.sim.hero.def = 7;
    p2.sim.hero.gold = 321;
    p2.sim.item_count = 1u;
    p2.sim.items[0].id = 1u; p2.sim.items[0].kind = DIV_ITEM_WEAPON;
    snprintf(p2.sim.items[0].name, sizeof p2.sim.items[0].name, "Legacy Blade");
    p2.sim.items[0].qty = 1; p2.sim.items[0].value = 50; p2.sim.items[0].equipped = true;
    uint8_t extra[28] = {0};
    uint8_t h[52] = {0};
    memcpy(h, "DIVS1\0\0\0", 8);
    put32(h + 8, 2u);
    put32(h + 12, (uint32_t)sizeof p2);
    put32(h + 16, (uint32_t)sizeof extra);
    div_sha256_ctx_t ctx; div_sha256_t hash;
    div_sha256_init(&ctx);
    div_sha256_update(&ctx, (const uint8_t *)&p2, sizeof p2);
    div_sha256_update(&ctx, extra, sizeof extra);
    div_sha256_final(&ctx, &hash);
    memcpy(h + 20, hash.bytes, 32);
    FILE *f = fopen(path_v2, "wb");
    CHECK(f && fwrite(h, 1, sizeof h, f) == sizeof h && fwrite(&p2, 1, sizeof p2, f) == sizeof p2 && fwrite(extra, 1, sizeof extra, f) == sizeof extra);
    CHECK(fclose(f) == 0);
    memset(&loaded, 0, sizeof loaded);
    loaded.is_bd = false;
    CHECK(div_world_sim_load_file(&loaded, NULL, path_v2) == DIV_OK);
    CHECK(loaded.hero.gold == 321 && loaded.hero.base_atk == 18 && loaded.hero.base_def == 7);
    CHECK(loaded.doll_max_hp == 60 && loaded.hero.trade_skill == 1u);
    CHECK(loaded.item_count == 1u && loaded.items[0].slot == 8u);
    div_world_sim_free(&loaded);

    remove(path_v2);
    remove(path_v3);
}

static void test_inventory_64_and_v6_save(void)
{
    const char *tmp_dir = getenv("TMPDIR");
    char path[512], message[128], name[32];
#ifdef _WIN32
    CHECK(GetTempFileNameA((tmp_dir && tmp_dir[0]) ? tmp_dir : ".", "div", 0, path) != 0);
#else
    int path_len = snprintf(path, sizeof path, "%s/div_test_inventory_v6_XXXXXX", (tmp_dir && tmp_dir[0]) ? tmp_dir : ".");
    CHECK(path_len > 0 && (size_t)path_len < sizeof path);
    int fd = mkstemp(path);
    CHECK(fd >= 0 && close(fd) == 0);
#endif
    div_world_sim_t sim, loaded = {0};
    div_world_sim_init(&sim, false, false, 100.0, 200.0);
    div_world_sim_add_item(&sim, DIV_ITEM_POTION_HP, "Health Potion", 3, 25);
    div_world_sim_add_item(&sim, DIV_ITEM_POTION_MP, "Mana Potion", 3, 25);
    div_world_sim_add_item(&sim, DIV_ITEM_FOOD, "Bread", 1, 1);
    div_world_sim_add_item(&sim, DIV_ITEM_MISC, "Charm Stone", 3, 1);
    for (uint32_t i = 0; i < 4u; ++i) CHECK(div_world_sim_alchemy_recipe(&sim, i, message, sizeof message));
    for (uint32_t step = 0; div_world_sim_total_items(&sim) < 64u && step < 128u; ++step) {
        snprintf(name, sizeof name, "Fill_%u", step);
        bool depleted = false;
        for (uint32_t i = 0; i < div_world_sim_total_items(&sim); ++i)
            if (div_world_sim_item_at(&sim, i)->qty <= 0) depleted = true;
        if (div_world_sim_total_items(&sim) == 63u && !depleted)
            div_world_sim_add_item(&sim, DIV_ITEM_WEAPON, "Final Blade", 1, 100);
        else
            div_world_sim_add_item(&sim, DIV_ITEM_MISC, name, 1, 1);
    }
    CHECK(div_world_sim_total_items(&sim) == 64u);
    CHECK(div_world_sim_item_at(&sim, 0u) == &sim.items[0]);
    CHECK(div_world_sim_item_at(&sim, 15u) == &sim.items[15]);
    CHECK(div_world_sim_item_at_const(&sim, 63u) == &sim.extra_items[47]);
    CHECK(div_world_sim_item_at(&sim, 64u) == NULL);
    div_world_sim_add_item(&sim, DIV_ITEM_MISC, "Overflow", 1, 1);
    CHECK(div_world_sim_total_items(&sim) == 64u);
    uint32_t charm = 0u;
    while (charm < 64u && strcmp(div_world_sim_item_at(&sim, charm)->name, "Charm Stone")) ++charm;
    CHECK(charm < 64u); int32_t charm_qty = div_world_sim_item_at(&sim, charm)->qty; div_world_sim_item_at(&sim, 63u)->qty = 0;
    CHECK(!div_world_sim_socket_charm(&sim, 63u, charm, message, sizeof message) && div_world_sim_item_at(&sim, charm)->qty == charm_qty); div_world_sim_item_at(&sim, 63u)->qty = 1;
    CHECK(charm < 64u && div_world_sim_socket_charm(&sim, 63u, charm, message, sizeof message));
    CHECK(div_world_sim_use_item(&sim, 63u, message, sizeof message));
    CHECK(div_world_sim_unequip_slot(&sim, 8u, message, sizeof message));
    div_sim_item_t saved_extra = sim.extra_items[0];
    sim.extra_items[0].equipped = true; sim.extra_items[0].qty = 0; sim.extra_items[0].kind = DIV_ITEM_WEAPON;
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_ERR_INVALID);
    sim.extra_items[0] = saved_extra;
    div_sim_item_t saved_item = sim.items[0];
    sim.items[0].equipped = true; sim.items[0].qty = 1; sim.items[0].kind = DIV_ITEM_WEAPON; sim.items[0].slot = 8u;
    sim.extra_items[0].equipped = true; sim.extra_items[0].qty = 1; sim.extra_items[0].kind = DIV_ITEM_WEAPON; sim.extra_items[0].slot = 8u;
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_ERR_INVALID);
    sim.items[0] = saved_item; sim.extra_items[0] = saved_extra;
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_OK);
    FILE *f = fopen(path, "rb");
    uint8_t header[52];
    CHECK(f && fread(header, 1, sizeof header, f) == sizeof header);
    CHECK(header[8] == 6u && header[9] == 0u && header[10] == 0u && header[11] == 0u);
    CHECK(fclose(f) == 0);
    CHECK(div_world_sim_load_file(&loaded, NULL, path) == DIV_OK);
    CHECK(div_world_sim_total_items(&loaded) == 64u);
    const uint32_t slots[] = {0u, 15u, 63u};
    for (size_t i = 0; i < sizeof slots / sizeof slots[0]; ++i)
        CHECK(memcmp(div_world_sim_item_at(&sim, slots[i]), div_world_sim_item_at(&loaded, slots[i]), sizeof(div_sim_item_t)) == 0);
    CHECK(div_world_sim_item_at(&loaded, 63u)->charm_bonus == 5u);
    int32_t loaded_charm_qty = div_world_sim_item_at(&loaded, charm)->qty;
    div_world_sim_item_at(&loaded, 63u)->charm_bonus = 19u;
    CHECK(loaded_charm_qty >= 1);
    CHECK(div_world_sim_socket_charm(&loaded, 63u, charm, message, sizeof message) && div_world_sim_item_at(&loaded, 63u)->charm_bonus == 20u);
    div_world_sim_item_at(&loaded, charm)->qty = loaded_charm_qty;
    CHECK(div_world_sim_sell_item(&loaded, 63u, message, sizeof message));
    CHECK(div_world_sim_item_at(&loaded, 63u)->qty == 0);
    div_world_sim_item_at(&loaded, 63u)->durability = 0;
    int32_t repair_cost = div_world_sim_repair_all_cost(&loaded);
    div_world_sim_item_at(&loaded, 63u)->qty = 1;
    CHECK(div_world_sim_repair_all_cost(&loaded) == repair_cost + div_world_sim_item_at(&loaded, 63u)->max_durability);
    div_world_sim_item_at(&loaded, 63u)->qty = 0;
    uint32_t reused_id = div_world_sim_item_at(&loaded, 63u)->id;
    div_world_sim_add_item(&loaded, DIV_ITEM_MISC, "Replacement", 1, 1);
    CHECK(div_world_sim_total_items(&loaded) == 64u && div_world_sim_item_at(&loaded, 63u)->id == reused_id &&
          div_world_sim_item_at(&loaded, 63u)->qty == 1 && !strcmp(div_world_sim_item_at(&loaded, 63u)->name, "Replacement"));
    div_world_sim_free(&loaded);
    sim.extra_items[0].weight = -1;
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_ERR_INVALID);
    f = fopen(path, "r+b");
    CHECK(f != NULL);
    int32_t invalid_weight = -1;
    CHECK(fseek(f, (long)(sizeof header + offsetof(div_world_sim_t, extra_items) +
                          offsetof(div_sim_item_t, weight)), SEEK_SET) == 0);
    CHECK(fwrite(&invalid_weight, 1, sizeof invalid_weight, f) == sizeof invalid_weight);
    CHECK(fseek(f, (long)sizeof header, SEEK_SET) == 0);
    div_sha256_ctx_t ctx; div_sha256_t hash;
    uint8_t buffer[4096]; size_t n;
    div_sha256_init(&ctx);
    while ((n = fread(buffer, 1, sizeof buffer, f)) != 0u)
        div_sha256_update(&ctx, buffer, n);
    CHECK(!ferror(f));
    div_sha256_final(&ctx, &hash);
    CHECK(fseek(f, 20, SEEK_SET) == 0);
    CHECK(fwrite(hash.bytes, 1, sizeof hash.bytes, f) == sizeof hash.bytes);
    CHECK(fclose(f) == 0);
    CHECK(div_world_sim_load_file(&loaded, NULL, path) == DIV_ERR_INVALID);
    for (uint32_t i = 0; i < 3u; ++i) {
        sim.extra_items[i].weight = INT32_MAX;
        sim.extra_items[i].qty = INT32_MAX;
    }
    CHECK(div_world_sim_carry_weight(&sim) == 1000000);
    sim.extra_item_count = DIV_SIM_EXTRA_ITEMS + 1u;
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_ERR_INVALID);
    sim.extra_item_count = 1u; sim.item_count = DIV_SIM_MAX_ITEMS - 1u;
    CHECK(div_world_sim_save_file(&sim, NULL, path) == DIV_ERR_INVALID);
    div_world_sim_free(&sim);
    CHECK(remove(path) == 0);
    div_world_sim_init(&sim, true, false, 100.0, 200.0);
    for (uint8_t i = 0; i < 4u; ++i) {
        CHECK(div_world_sim_set_doll_class(&sim, i, message, sizeof message));
        CHECK(sim.doll_class == i);
    }
    div_world_sim_free(&sim);
}

static void test_save_names_and_thumbs(void)
{
    const char *bad[] = {"", "../evil", "a/b", "a\\b", ".hidden", "foo..bar", "bad:name", "end.", "end ", ("\x01" "bad")};
    CHECK(!div_ui_valid_save_name(NULL));
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) CHECK(!div_ui_valid_save_name(bad[i]));
    CHECK(!div_ui_valid_save_name("NUL.divs1"));
    CHECK(!div_ui_valid_save_name("con"));
    CHECK(!div_ui_valid_save_name("COM1.sav"));
    CHECK(!div_ui_valid_save_name("lpt9.div"));
    CHECK(!div_ui_valid_save_name("NUL .divs1"));
    CHECK(div_ui_valid_save_name("console.divs1"));
    CHECK(div_ui_valid_save_name("slot1.div"));
    CHECK(div_ui_valid_save_name("quicksave.sav"));
    static uint8_t rgba[DIV_SAVE_THUMB_W * DIV_SAVE_THUMB_H * 4u];
    static uint8_t rgb[DIV_SAVE_THUMB_BYTES];
    for (size_t i = 0; i < DIV_SAVE_THUMB_W * DIV_SAVE_THUMB_H; ++i) {
        rgba[i * 4u] = (uint8_t)i; rgba[i * 4u + 1u] = (uint8_t)(i >> 3);
        rgba[i * 4u + 2u] = 123u; rgba[i * 4u + 3u] = 255u;
    }
    div_framebuffer_t fb = {.width = DIV_SAVE_THUMB_W, .height = DIV_SAVE_THUMB_H,
        .stride_bytes = DIV_SAVE_THUMB_W * 4u, .rgba = rgba, .capacity_bytes = sizeof rgba};
    CHECK(div_ui_capture_thumb_rgb(&fb, rgb));
    for (size_t i = 0; i < DIV_SAVE_THUMB_W * DIV_SAVE_THUMB_H; ++i)
        CHECK(memcmp(rgb + i * 3u, rgba + i * 4u, 3u) == 0);
    CHECK(!div_ui_capture_thumb_rgb(NULL, rgb));
    CHECK(!div_ui_capture_thumb_rgb(&fb, NULL));
    div_framebuffer_t invalid = fb;
    invalid.rgba = NULL; CHECK(!div_ui_capture_thumb_rgb(&invalid, rgb));
    invalid = fb; invalid.width = 0; CHECK(!div_ui_capture_thumb_rgb(&invalid, rgb));
    invalid = fb; invalid.height = 0; CHECK(!div_ui_capture_thumb_rgb(&invalid, rgb));
    invalid = fb; invalid.stride_bytes = fb.stride_bytes - 1u; CHECK(!div_ui_capture_thumb_rgb(&invalid, rgb));
    invalid = fb; invalid.capacity_bytes = sizeof rgba - 1u; CHECK(!div_ui_capture_thumb_rgb(&invalid, rgb));
    invalid = fb; invalid.height = 3u;
    invalid.stride_bytes = SIZE_MAX; invalid.capacity_bytes = SIZE_MAX;
    CHECK(!div_ui_capture_thumb_rgb(&invalid, rgb));
    static uint8_t screen[960u * 600u * 4u];
    div_framebuffer_t target = {.width = 960, .height = 600, .stride_bytes = 960u * 4u,
        .rgba = screen, .capacity_bytes = sizeof screen};
    div_retail_ui_t ui; div_retail_ui_init(&ui, false); div_retail_ui_set_screen(&ui, DIV_UI_SCREEN_LOAD);
    ui.save_slot_count = 8u;
    div_retail_ui_view_t view = {.load_thumb_rgb = rgb, .has_load_thumb = true};
    div_ui_layout_t layout; CHECK(div_ui_layout_init(&layout, 960, 600, 1.0f) == DIV_OK);
    CHECK(div_retail_ui_draw(&ui, &view, &target, &layout) == DIV_OK);
    CHECK(memcmp(screen + ((60u + 58u) * 960u + (120u + 720u - 182u)) * 4u, rgb, 3u) == 0);
    int32_t idx = -1;
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, 141, 117, &idx) == DIV_UI_ACT_LOAD_SLOT && idx == 0);
    CHECK(div_retail_ui_hit_test(&ui, &view, 960, 600, 141, 117 + 7 * 38, &idx) == DIV_UI_ACT_LOAD_SLOT && idx == 7);
    div_retail_ui_free(&ui);
}

int main(void)
{
    test_save_names_and_thumbs();
    test_parsers_and_name_rules();
    test_text_input();
    test_ui_draw_and_hit_test();
    test_sprite_fit();
    test_ui_assets_reload();
    test_rpg_mechanics_and_ai();
    test_save_v2_and_v3_roundtrip();
    test_inventory_64_and_v6_save();
    puts("test_l3_ui_rpg: PASS");
    return 0;
}
