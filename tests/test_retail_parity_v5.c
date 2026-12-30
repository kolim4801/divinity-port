/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdbool.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "divinity/formats.h"
#include "divinity/bd3d.h"
#include "divinity/audio.h"
#include "divinity/osiris.h"
#include "div_world_sim.h"
#include "div_story_runtime.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static bool present(const char *path)
{
    struct stat st;
    return path && *path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int simulation(void)
{
    div_world_sim_t s = {0};
    char msg[128];
    div_world_sim_init(&s, false, false, 0, 0);
    div_world_sim_set_retail_mode(&s, true);
    for (uint32_t i = 0; i < s.entity_count; ++i) {
        CHECK(strcmp(s.entities[i].name, "Elora the Barmaid") != 0);
        CHECK(strcmp(s.entities[i].name, "Imp Jailer") != 0);
        CHECK(strcmp(s.entities[i].name, "Rift Fiend") != 0);
    }
    CHECK(!div_world_sim_use_skill(&s, 0, NULL, msg, sizeof msg));
    CHECK(strcmp(msg, "Skill not learned") == 0);
    s.hero_status_mask = DIV_STATUS_POISON | DIV_STATUS_FREEZE | DIV_STATUS_STUN | DIV_STATUS_BURN;
    for (unsigned i = 0; i < 4; ++i) s.hero_status_timers[i] = (float)(i + 1);
    div_world_sim_tick(&s, NULL, NULL, 0.5f, 0, 0, NULL, NULL);
    for (unsigned i = 0; i < 4; ++i) CHECK(s.hero_status_timers[i] == (float)i + 0.5f);
    div_world_sim_tick(&s, NULL, NULL, 0.5f, 0, 0, NULL, NULL);
    CHECK(s.hero_status_timers[0] == 0.0f && !(s.hero_status_mask & DIV_STATUS_POISON));
    CHECK(s.hero_status_timers[1] == 1.0f && s.hero_status_timers[2] == 2.0f && s.hero_status_timers[3] == 3.0f);
    CHECK((s.hero_status_mask & (DIV_STATUS_FREEZE | DIV_STATUS_STUN | DIV_STATUS_BURN)) == (DIV_STATUS_FREEZE | DIV_STATUS_STUN | DIV_STATUS_BURN));
    s.hero.hp = 1; s.hero_status_mask = DIV_STATUS_BURN; s.hero_status_timers[3] = 3.0f;
    s.hero_status_timers[1] = s.hero_status_timers[2] = 0.0f;
    div_world_sim_tick(&s, NULL, NULL, 1.0f, 0, 0, NULL, NULL);
    CHECK(s.dd1_game_over_enabled && s.game_over && s.hero.hp == 0);
    div_world_sim_free(&s);

    div_world_sim_init(&s, false, false, 0, 0);
    div_treasure_item_t item = {"Test sword", DIV_ITEM_WEAPON};
    div_treasure_table_t tr = {1, &item};
    div_itemgen_entry_t entry = {0};
    strcpy(entry.stat_name, "Test modifier"); entry.max_val = 8; entry.min_val = 2; entry.gold = 30;
    div_itemgen_table_t ig = {1, &entry};
    char first[128]; uint32_t kind, kind2; int32_t value, value2, power, power2; uint8_t slot, slot2;
    s.rng_state = 123;
    CHECK(div_world_sim_generate_loot(&s, &tr, &ig, 1, first, sizeof first, &kind, &value, &power, &slot));
    s.rng_state = 123;
    CHECK(div_world_sim_generate_loot(&s, &tr, &ig, 1, msg, sizeof msg, &kind2, &value2, &power2, &slot2));
    CHECK(strcmp(first, msg) == 0 && kind == kind2 && value == value2 && power == power2 && slot == slot2);
    CHECK(kind == DIV_ITEM_WEAPON && value == 30 && power >= 2 && power <= 8);
    div_world_sim_add_item(&s, DIV_ITEM_PYRAMID, "Pyramid", 1, 0);
    CHECK(div_world_sim_drop_pyramid_at(&s, 0, 10, 20, msg, sizeof msg));
    CHECK(div_world_sim_drop_pyramid_at(&s, 1, 30, 40, msg, sizeof msg));
    CHECK(s.pyr_placed[0] && s.pyr_placed[1]);
    CHECK(div_world_sim_pickup_pyramid(&s, 1, msg, sizeof msg));
    CHECK(s.pyr_placed[0] && !s.pyr_placed[1]);
    CHECK(div_world_sim_use_pyramid(&s, msg, sizeof msg) && s.x == 10 && s.y == 20);
    div_world_sim_set_dk_stance(&s, DIV_DK_STANCE_DEFENSIVE);
    CHECK(s.dk_stance == DIV_DK_STANCE_DEFENSIVE);
    div_world_sim_log(&s, "parity");
    CHECK(s.combat_log_count > 0 && strcmp(s.combat_log[0], "parity") == 0);
    div_world_sim_free(&s);
    const char *names[] = {"merchant", "wizard", "guard", "skeleton", "zombie", "orc", "spider", "boar", "demon", "villager"};
    const uint32_t bases[] = {21500, 16000, 12000, 4019, 6000, 10000, 8000, 60000, 50000, 24000};
    for (unsigned i = 0; i < 10; ++i) CHECK(div_dd1_sprite_for_agent(names[i], false, false) == bases[i]);
    return 0;
}

static int story_events(void)
{
    div_story_runtime_t rt = {0};
    CHECK(div_story_runtime_start_timer(&rt, "parity_timer", 1.0f));
    CHECK(div_story_runtime_tick_timers(&rt, 0.5f, NULL, NULL) == 0);
    uint32_t before = rt.events_dispatched;
    CHECK(div_story_runtime_tick_timers(&rt, 0.5f, NULL, NULL) == 1);
    CHECK(rt.events_dispatched == before + 1);
    before = rt.events_dispatched;
    CHECK(div_story_runtime_fire_event(&rt, DIV_OSI_EV_REGION_LEFT, "test", 0, 0, NULL, NULL) != DIV_OSI_RT_FIRE_OOM);
    CHECK(rt.events_dispatched == before + 1);
    div_story_runtime_free(&rt);
    return 0;
}

static void draw_actor(void *user, int64_t actor, uint8_t *fb, uint32_t w, uint32_t h, size_t stride, int64_t x, int64_t y)
{
    (void)actor; (void)fb; (void)w; (void)h; (void)stride; (void)x; (void)y;
    ++*(unsigned *)user;
}

static int dd1_roofs(const char *path)
{
    char rpath[4096];
    int n = snprintf(rpath, sizeof rpath, "%s/static/imagelists/roofs.000", path);
    CHECK(n >= 0 && (size_t)n < sizeof rpath);
    div_roof_stream_t st = {0};
    CHECK(div_roof_stream_open(&st, rpath, false) == DIV_OK);
    uint32_t count = st.count, i = 0;
    uint8_t fb[16 * 16 * 4] = {0};
    for (; count == 131 && i < count; ++i) {
        uint32_t rw = 0, rh = 0;
        if (div_roof_stream_blit(&st, st.dir[i].id, fb, 16, 16, 64, 100000, 100000, 0, 0, 255, 8192, 8192) != DIV_OK ||
            !div_roof_stream_get_dims(&st, st.dir[i].id, &rw, &rh) || rw == 0 || rh == 0) {
            fprintf(stderr, "DD1 roof entry %u (id=%u) failed stream index\n", (unsigned)i, (unsigned)st.dir[i].id);
            break;
        }
    }
    div_roof_stream_close(&st);
    CHECK(count == 131 && i == count);
    return 0;
}

typedef struct {
    uint8_t state;
    bool running;
    float yaw;
} dd1_pose_t;

static int dd1_distinct_poses(div_world_scene_t *scene, const dd1_pose_t *poses, size_t count)
{
    div_sprite_rgba_t snapshots[5] = {0};
    CHECK(count <= sizeof snapshots / sizeof snapshots[0]);
    bool distinct = true;
    size_t i = 0;
    for (; i < count && distinct; ++i) {
        const div_sprite_rgba_t *sp = div_world_scene_dd1_hero_sprite_ex(scene, 0, false,
            poses[i].state, poses[i].running, poses[i].yaw, 1, 1, true, 0.25f);
        if (!sp || !sp->rgba || !sp->rgba_size) break;
        uint8_t *rgba = malloc(sp->rgba_size);
        if (!rgba) break;
        memcpy(rgba, sp->rgba, sp->rgba_size);
        snapshots[i] = *sp;
        snapshots[i].rgba = rgba;
        for (size_t j = 0; j < i; ++j) {
            const div_sprite_rgba_t *prev = &snapshots[j];
            if (sp->width == prev->width && sp->height == prev->height &&
                sp->rgba_size == prev->rgba_size && memcmp(rgba, prev->rgba, sp->rgba_size) == 0) {
                distinct = false;
                break;
            }
        }
    }
    for (size_t j = 0; j < count; ++j) free(snapshots[j].rgba);
    CHECK(i == count && distinct);
    return 0;
}

static int dd1_heroes(div_world_scene_t *scene)
{
    for (uint8_t cls = 0; cls < 3; ++cls) for (unsigned fem = 0; fem < 2; ++fem) {
        const div_sprite_rgba_t *sp = div_world_scene_dd1_hero_sprite_ex(scene, cls, fem != 0,
            0, false, 1.5707963f, 1, 1, true, 0.25f);
        CHECK(sp && sp->rgba && sp->width > 0 && sp->height > 70);
        CHECK(sp->pivot_x > 0 && sp->pivot_y > 0);
        size_t opaque = 0;
        for (size_t i = 3; i < sp->rgba_size; i += 4) if (sp->rgba[i]) ++opaque;
        CHECK(opaque > 0);
    }
    const dd1_pose_t animations[] = {
        {0, false, 1.5707963f}, {1, false, 1.5707963f}, {1, true, 1.5707963f},
        {2, false, 1.5707963f}, {3, false, 1.5707963f},
    };
    const dd1_pose_t directions[] = {
        {1, false, -1.5707963f}, {1, false, 0.0f},
        {1, false, 1.5707963f}, {1, false, 3.1415926f},
    };
    CHECK(dd1_distinct_poses(scene, animations, sizeof animations / sizeof animations[0]) == 0);
    CHECK(dd1_distinct_poses(scene, directions, sizeof directions / sizeof directions[0]) == 0);
    return 0;
}

static int bd_heroes(const char *path)
{
    enum { width = 256, height = 256, stride = width * 4, frame_size = height * stride };
    const float yaws[] = {3.1415926f, 1.5707963f, 0.0f, -1.5707963f};
    uint8_t *frames = malloc(4u * frame_size);
    CHECK(frames != NULL);
    unsigned i = 0;
    bool distinct = true;
    for (; i < 6 && distinct; ++i) {
        bool is_dk = i == 5, is_female = i == 4;
        uint8_t *fb = frames + (i < 4 ? i : 0) * frame_size;
        memset(fb, 0, frame_size);
        if (div_bd_render_real_actor_ex(path, fb, width, height, stride, 128.0f, 200.0f,
                0.65f, i < 4 ? yaws[i] : 0.0f, NULL, 0.0f,
                is_dk, is_female, is_dk ? 2 : 1, 1, 0u, false) != DIV_OK) break;
        size_t opaque = 0;
        size_t first = is_dk ? 132 * stride : 0;
        size_t end = is_dk ? 166 * stride : frame_size;
        for (size_t p = first + 3; p < end; p += 4) if (fb[p] == 255) ++opaque;
        if (opaque <= (is_dk ? 100u : 500u)) break;
        for (unsigned j = 0; i < 4 && j < i; ++j) {
            if (memcmp(fb, frames + j * frame_size, frame_size) == 0) {
                distinct = false;
                break;
            }
        }
    }
    free(frames);
    if (i < 6) fprintf(stderr, "BD actor render check failed at case %u\n", distinct ? i : i - 1);
    CHECK(i == 6 && distinct);
    return 0;
}

static int retail(const char *path, bool bd)
{
    if (!present(path)) { printf("SKIP retail data: %s\n", path && *path ? path : "(unset)"); return 0; }
    div_retail_data_t d = {0};
    CHECK(div_retail_data_load(&d, path, bd, bd ? 1u : 0u) == DIV_OK);
    if (bd) CHECK(d.locations.count > 0 && d.regions.count > 0 && d.modifiers.count > 0 && d.bf_config.dungeon_count > 0);
    else CHECK(d.locations.count >= 2000 && d.regions.count >= 400 && d.treasure.count > 0);
    div_retail_data_free(&d);
    if (bd) CHECK(bd_heroes(path) == 0);
    else CHECK(dd1_roofs(path) == 0);
    div_world_scene_t scene = {0};
    CHECK(div_world_scene_open_map(&scene, path, bd, bd ? 1u : 0u, NULL) == DIV_OK);
    if (!bd) {
        int result = dd1_heroes(&scene);
        div_world_scene_close(&scene);
        CHECK(result == 0);
    } else {
        uint8_t fb[128 * 128 * 4]; unsigned calls = 0;
        div_world_actor_overlay_t actor = {0};
        CHECK(div_world_scene_render_px_ex(&scene, fb, 128, 128, 128 * 4, 0, 0, false, false, true, &actor, 1, draw_actor, &calls) == DIV_OK);
        CHECK(calls > 0);
        div_world_scene_close(&scene);
    }
    if (bd) {
        const char *files[] = {"nvidialogo.GR2", "Artwork/Raan/Raan_Child_Armed.gr2"};
        for (unsigned i = 0; i < 2; ++i) {
            char file[4096];
            int n = snprintf(file, sizeof file, "%s/%s", path, files[i]);
            CHECK(n >= 0 && (size_t)n < sizeof file);
            div_bd_mesh_t mesh = {0};
            CHECK(div_bd_gr2_load_mesh_file(file, NULL, &mesh) == DIV_OK);
            CHECK(mesh.vertex_count > 0 && mesh.index_count > 0);
            div_bd_gr2_free_mesh(&mesh);
        }
        div_story_runtime_t rt = {0}; div_story_dialog_t dlg = {0};
        CHECK(div_story_runtime_load(&rt, path, true) == DIV_OK && rt.has_story_db);
        div_story_runtime_build_dialog_for_npc(&rt, true, "Guard", 0, 0, &dlg);
        for (uint32_t i = 0; i < dlg.choice_count; ++i) CHECK(strstr(dlg.choices[i].text, "Bind the Death Knight ally") == NULL);
        div_story_runtime_build_dialog_for_npc(&rt, true, "Arena Guard 1", 0, 0, &dlg);
        CHECK(strcmp(dlg.voice_cue_name, "voice_1_0_208_1_0_0.ogg") == 0);
        div_story_runtime_build_dialog_for_npc(&rt, true, "DeathKnight Cell", 0, 0, &dlg);
        CHECK(dlg.body[0] != '\0' && strcmp(dlg.voice_cue_name, "voice_1_4_81_2_0_0.ogg") == 0);
        for (uint32_t i = 0; i < rt.all_bd_dialog_count; ++i) {
            const div_story_bd_dialog_t *entry = &rt.all_bd_dialogs[i];
            if (entry->act_id == 1u && strcmp(entry->filename, "Damian_Before") == 0 &&
                entry->hero_choice_count == 0u && entry->npc_line_count > 1u) {
                CHECK(div_story_runtime_build_dialog_by_name(&rt, true, entry->filename, 0u, &dlg));
                bool found = false;
                for (uint32_t j = 0; j < dlg.choice_count; ++j)
                    if (strcmp(dlg.choices[j].text, "Continue") == 0 &&
                        dlg.choices[j].effect == DIV_DLG_EFF_NEXT && dlg.choices[j].next_stage == 1u) found = true;
                CHECK(found);
                break;
            }
        }
        div_story_runtime_free(&rt);
    }
    div_live_audio_t a = {0};
    CHECK(div_live_audio_init(&a, path, bd, true) == DIV_OK);
    if (bd) {
        CHECK(div_live_audio_bd_voice_count(&a) > 4000u);
        CHECK(div_cmp_find_by_name(&a.voice_archive, "voice_1_0_208_1_0_0.ogg") >= 0);
        CHECK(div_cmp_find_by_name(&a.voice_archive, "voice_1_4_81_2_0_0.ogg") >= 0);
        CHECK(div_cmp_find_by_name(&a.voice_archive, "voice_1_999_999_0_0_0.ogg") < 0);
        div_status_t status = div_live_audio_play_voice_name(&a, "voice_1_0_208_1_0_0.ogg");
        CHECK(status == DIV_OK || status == DIV_ERR_UNSUPPORTED);
        if (status == DIV_OK) {
            CHECK(a.voice_pcm != NULL && a.voice_frames > 0u && a.active_voice_id != 0u);
            div_live_audio_tick(&a, 800u);
            double energy = 0.0;
            for (uint32_t i = 0; i < a.voice_frames && i < 800u; ++i) energy += (double)a.voice_pcm[i] * a.voice_pcm[i];
            CHECK(energy > 0.0);
        }
        CHECK(div_live_audio_play_voice_name(&a, "voice_1_999_999_0_0_0.ogg") == DIV_ERR_BOUNDS);
        CHECK(div_live_audio_play_voice_cue(&a, 999999u) == DIV_ERR_BOUNDS);
    } else {
        CHECK(a.sfx_event_indices[0] >= 0);
        int32_t level_up = div_cmp_find_by_name(&a.sound_archive, "wav\\Hero\\LevelUp.wav");
        CHECK(level_up >= 0 && a.sfx_event_indices[DIV_SFX_LEVEL_UP] == level_up);
        CHECK(div_cmp_find_by_name(&a.voice_archive, "voice\\mv_1027.ogg") >= 0);
        CHECK(div_live_audio_play_voice_name(&a, "voice\\nonexistent.ogg") == DIV_ERR_BOUNDS);
        div_status_t voice_status = div_live_audio_play_voice_name(&a, "voice\\mv_1027.ogg");
        CHECK(voice_status == DIV_OK || voice_status == DIV_ERR_UNSUPPORTED);
        if (voice_status == DIV_OK) {
            CHECK(a.voice_pcm != NULL && a.voice_frames > 0u && a.active_voice_id != 0u);
            div_live_audio_tick(&a, 800u);
            double energy = 0.0;
            for (uint32_t i = 0; i < a.voice_frames && i < 800u; ++i) energy += (double)a.voice_pcm[i] * a.voice_pcm[i];
            CHECK(energy > 0.0);
        }
        voice_status = div_live_audio_play_voice_cue(&a, 1027u);
        CHECK(voice_status == DIV_OK || voice_status == DIV_ERR_UNSUPPORTED);
        CHECK(div_live_audio_play_voice_cue(&a, 999999u) == DIV_ERR_BOUNDS);
        CHECK(a.voice_archive.count > 0u);
        char decoded[256];
        CHECK(div_cmp_decode_name_default(a.voice_archive.entries[0].raw_name,
              a.voice_archive.entries[0].name_len, decoded, sizeof decoded, NULL) == DIV_OK);
        const char prefix[] = "voice\\";
        for (size_t i = 0; i < sizeof prefix - 1; ++i)
            CHECK(decoded[i] != '\0' && tolower((unsigned char)decoded[i]) == prefix[i]);
        div_live_audio_update_spatial(&a, 0, 0, false);
        div_eax_preset_t preset = a.active_reverb_preset;
        div_live_audio_update_spatial(&a, 1, 0, false);
        CHECK(a.active_reverb_preset == preset);
        CHECK(div_live_audio_play_voice_cue(&a, a.voice_archive.count) == DIV_ERR_BOUNDS);
        for (int ev = 0; ev < DIV_SFX_COUNT; ++ev) div_live_audio_play_event(&a, (div_sfx_event_t)ev, 0.2f);
        div_live_audio_tick(&a, 800u);
        CHECK(a.rms_samples > 0u && a.rms_accum > 0.0);
        div_status_t status = div_live_audio_select_track(&a, 0);
        CHECK(status == DIV_OK || status == DIV_ERR_INVALID || status == DIV_ERR_UNSUPPORTED);
    }
    div_live_audio_shutdown(&a);
    return 0;
}

int main(void)
{
    divinity_init();
    CHECK(div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_CLASSIC, 1u) == DIV_OK);
    CHECK(simulation() == 0);
    CHECK(story_events() == 0);
    CHECK(retail(getenv("DIVINITY_TEST_DD1_DIR"), false) == 0);
    CHECK(retail(getenv("DIVINITY_TEST_BD_DIR"), true) == 0);
    return 0;
}
