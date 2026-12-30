#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Original clean-room implementation. */
#include "div_play_loop.h"
#include "div_story_runtime.h"
#include "div_world_sim.h"
#include "divinity/audio.h"
#include "divinity/bd3d.h"
#include "divinity/media.h"
#include "divinity/net.h"
#include "divinity/platform.h"
#include "divinity/ui.h"
#include "../platform/text_input.h"
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

size_t div_play_dd1_showcase_actors(int64_t x, int64_t y,
                                    div_world_actor_overlay_t *out, size_t cap)
{
    const div_world_actor_overlay_t actors[] = {
        {.world_x=x, .world_y=y, .foot_sort_y=y, .bank=1, .sprite_id=24000, .draw_ring=true, .ring_rgb=0x3048e8u},
        {.world_x=118*64+24, .world_y=302*64+48, .foot_sort_y=302*64+48, .bank=1, .sprite_id=21500},
        {.world_x=121*64+24, .world_y=303*64+16, .foot_sort_y=303*64+16, .bank=1, .sprite_id=7000},
        {.world_x=116*64+32, .world_y=303*64+16, .foot_sort_y=303*64+16, .bank=1, .sprite_id=17500}
    };
    if (!out) return 0;
    size_t n = cap < 4 ? cap : 4;
    memcpy(out, actors, n * sizeof(*out));
    return n;
}

typedef struct {
    div_display_layout_t layout;
    div_side_borders_t sb;
    div_ui_window_stack_t windows;
    div_retail_ui_t retail_ui;
    div_retail_data_t retail_data;
    div_retail_gfx_t retail_gfx;
    div_retail_world_pop_t retail_pop;
    uint8_t *door_bits[6];
    uint32_t door_bit_count[6];
    div_retail_world_pop_t bd_act_pops[6];
    uint8_t shroud[128 * 256];
    float day_phase;
    float hero_anim_clock, dk_anim_clock;
    uint8_t prev_hero_anim, prev_dk_anim;
    div_framebuffer_t full, game;
    div_live_audio_t audio;
    div_platform_t platform;
    bool *keys;
    const char *data_dir;
    bool headless;
    uint32_t modal, opened, border, aspect, toast_frames;
    uint32_t journal_scroll, journal_sel, book_scroll;
    uint32_t book_cached_idx;
    int book_cached_limit;
    uint32_t book_total_lines, book_cached_scroll;
    size_t book_scroll_offset;
    char active_dialog_npc_name[512];
    char active_dialog_name[64];
    char active_dialog_request_name[64];
    char active_dialog_speaker[64];
    bool active_dialog_open;
    uint32_t active_dialog_entity_id;
    uint32_t active_dialog_map_id;
    uint64_t active_dialog_world_instance_id;
    uint32_t active_dialog_npc_index;
    char dlg_history[32][128];
    char last_region_name[64];
    int last_game_hour;
    int32_t reputation;
    uint32_t dlg_history_count;
    bool paused, hd2d, screenshot, show_combat_log, show_minimap;
    char toast[96];
    char active_merchant[40];
    char *save_slot_paths[DIV_RETAIL_MAX_SAVES];
    bool save_slot_allow_symlink[DIV_RETAIL_MAX_SAVES];
    bool save_slot_is_retail_dir[DIV_RETAIL_MAX_SAVES];
    bool retail_saves_scanned;
    char active_retail_save_dir[512];
    uint8_t save_slot_hashes[DIV_RETAIL_MAX_SAVES][32];
    uint32_t scan_slot_next;
    uint32_t scan_dir_idx;
    uint32_t scan_dir_count;
    char *scan_dir_paths[2];
    char *scan_quicksave_path;
    div_save_file_id_t save_slot_ids[DIV_RETAIL_MAX_SAVES];
    uint8_t *save_slot_thumbs[DIV_RETAIL_MAX_SAVES];
    bool need_refresh_saves;
    uint32_t pending_validate_slot;
} play_t;

static bool cutscene_path(const char *base, const char *rel, char *out, size_t cap)
{
    if (*rel == '/' || *rel == '\\' || strchr(rel, ':')) return false;
    int n = snprintf(out, cap, "%s", base);
    if (n < 0 || (size_t)n >= cap) return false;
    while (*rel) {
        const char *end = rel;
        while (*end && *end != '/' && *end != '\\') ++end;
        size_t len = (size_t)(end - rel);
        if (!len || (len == 1u && rel[0] == '.') ||
            (len == 2u && rel[0] == '.' && rel[1] == '.')) return false;
        size_t used = strlen(out), remaining = cap - used;
#ifndef _WIN32
        DIR *dir = opendir(out);
        if (!dir) return false;
        struct dirent *entry;
        char name[512] = {0};
        while ((entry = readdir(dir)) != NULL) {
            if (strlen(entry->d_name) != len) continue;
            size_t i = 0;
            while (i < len && tolower((unsigned char)entry->d_name[i]) ==
                              tolower((unsigned char)rel[i])) ++i;
            if (i == len && len < sizeof name) { memcpy(name, entry->d_name, len); break; }
        }
        closedir(dir);
        if (!name[0]) return false;
        n = snprintf(out + used, remaining, "/%s", name);
#else
        if (len > INT_MAX) return false;
        n = snprintf(out + used, remaining, "/%.*s", (int)len, rel);
#endif
        if (n < 0 || (size_t)n >= remaining) return false;
        rel = *end ? end + 1 : end;
        if (*end && !*rel) return false;
    }
#ifdef _WIN32
    DWORD attrs = GetFileAttributesA(out);
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(out, &st) == 0 && S_ISREG(st.st_mode);
#endif
}

static bool cutscene_skip(play_t *p)
{
    div_platform_event_t ev;
    while (div_platform_poll_event(&p->platform, &ev)) {
        if (ev.kind == DIV_EVENT_QUIT) { p->platform.should_quit = true; return true; }
        if (ev.kind == DIV_EVENT_KEY_UP && ev.key < DIV_KEY_COUNT && p->keys) p->keys[ev.key] = false;
        if (ev.kind == DIV_EVENT_MOUSE_BUTTON_DOWN ||
            (ev.kind == DIV_EVENT_KEY_DOWN && (ev.key == DIV_KEY_ESCAPE ||
             ev.key == DIV_KEY_SPACE || ev.key == DIV_KEY_RETURN))) return true;
    }
    return false;
}

static bool play_cutscene_in_game(play_t *p, const char *data_dir, const char *rel_path, bool headless)
{
    if (!p || !data_dir || !rel_path || !rel_path[0] || headless) return false;
    char path[2048];
    if (!cutscene_path(data_dir, rel_path, path, sizeof path)) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long length = ftell(f);
    if (length <= 0 || length > 128L * 1024L * 1024L || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f); return false;
    }
    size_t sz = (size_t)length;
    uint8_t *buf = malloc(sz);
    if (!buf) { fclose(f); return false; }
    size_t got = fread(buf, 1u, sz, f);
    fclose(f);
    if (got != sz) { free(buf); return false; }
    const char *ext = strrchr(rel_path, '.');
    bool bink = (sz >= 3u && memcmp(buf, "BIK", 3u) == 0) ||
        (ext && strlen(ext) == 4u && tolower((unsigned char)ext[1]) == 'b' &&
         tolower((unsigned char)ext[2]) == 'i' && tolower((unsigned char)ext[3]) == 'k');
    int16_t *pcm = NULL;
    size_t aframes = 0;
    size_t pcm_pos = 0;
    uint32_t sr = 0, ch = 0, played = 0;
    if (bink) {
        div_bink_stream_t stream;
        if (div_bink_open_memory(&stream, buf, sz) == DIV_OK) {
            div_bink_video_decoder_t dec;
            div_bink_video_decoder_init(&dec);
            if (div_bink_video_decoder_configure(&dec, &stream.header) == DIV_OK) {
                div_bink_audio_decoder_t adec;
                bool has_audio = stream.header.audio_track_count > 0u &&
                    div_bink_audio_decoder_configure(&adec, &stream.header, 0u) == DIV_OK;
                uint64_t ms = stream.header.fps_num ? 1000u * (uint64_t)stream.header.fps_den / stream.header.fps_num : 40u;
                if (ms < 16u) ms = 16u;
                if (ms > 100u) ms = 100u;
                uint64_t deadline_ms = div_platform_ticks_ms();
                bool stop = false;
                while (!stop && stream.next_frame_index < stream.header.frame_count && div_bink_enqueue_next(&stream) == DIV_OK) {
                    div_bink_packet_t pkt;
                    while (div_bink_dequeue_packet(&stream, &pkt)) {
                        if (pkt.is_audio) {
                            if (has_audio && pkt.audio_track_index == 0u && !pkt.skipped_unsupported) {
                                int16_t *chunk = NULL; size_t nf = 0u;
                                if (div_bink_audio_decode_packet(&adec, buf + pkt.offset, pkt.size, &chunk, &nf) == DIV_OK && nf)
                                    div_live_audio_push_pcm_s16(&p->audio, chunk, nf, adec.sample_rate, adec.channels);
                                free(chunk);
                            }
                            continue;
                        }
                        if (pkt.skipped_unsupported) continue;
                        div_bink_video_frame_t vf = {0};
                        if (div_bink_video_decode_packet(&dec, buf + pkt.offset, pkt.size, pkt.frame_index, &vf) == DIV_OK) {
                            if (cutscene_skip(p)) stop = true;
                            else {
                                (void)div_platform_present_rgba(&p->platform, vf.rgba, vf.width, vf.height, (size_t)vf.width * 4u);
                                ++played;
                            }
                            div_bink_video_frame_free(&vf);
                            if (!stop) {
                                deadline_ms += ms;
                                uint64_t now_ms = div_platform_ticks_ms();
                                if (deadline_ms > now_ms) div_platform_sleep_ms((uint32_t)(deadline_ms - now_ms));
                            }
                        }
                        if (stop) break;
                    }
                }
            }
            div_bink_video_decoder_free(&dec);
        }
    } else {
        (void)div_mp2_decode_ps_audio(buf, sz, 48000u * 600u, &pcm, &aframes, &sr, &ch);
        bool stop = false;
        div_mpeg1_stream_t stream = {0};
        if (div_mpeg1_stream_init(&stream, buf, sz) == DIV_OK) {
            div_mpeg1_video_frame_t vf = {0};
            double next_pcm = 0.0;
            int64_t start_ms = (int64_t)div_platform_ticks_ms();
            while (div_mpeg1_stream_next_frame(&stream, &vf) == DIV_OK) {
                double fps = stream.dec.fps_num && stream.dec.fps_den ?
                    (double)stream.dec.fps_num / stream.dec.fps_den : 1000.0 / 33.0;
                double frame_ms = 1000.0 / fps;
                next_pcm += 1.0 / fps;
                size_t target_pcm = (size_t)llround(next_pcm * sr);
                stop = cutscene_skip(p);
                if (!stop) {
                    (void)div_platform_present_rgba(&p->platform, vf.rgba, vf.width, vf.height, (size_t)vf.width * 4u);
                    size_t chunk = target_pcm > pcm_pos ? target_pcm - pcm_pos : 0u;
                    if (chunk > aframes - pcm_pos) chunk = aframes - pcm_pos;
                    if (chunk) div_live_audio_push_pcm_s16(&p->audio, pcm + pcm_pos * ch, chunk, sr, ch);
                    pcm_pos += chunk;
                    ++played;
                }
                div_mpeg1_video_frame_free(&vf);
                if (stop) break;
                int64_t deadline_ms = start_ms + (int64_t)llround((double)played * frame_ms);
                int64_t now_ms = (int64_t)div_platform_ticks_ms();
                if (deadline_ms > now_ms) div_platform_sleep_ms((uint32_t)(deadline_ms - now_ms));
            }
            if (!stop && pcm_pos < aframes)
                div_live_audio_push_pcm_s16(&p->audio, pcm + pcm_pos * ch, aframes - pcm_pos, sr, ch);
        }
        div_mpeg1_stream_free(&stream);
    }
    free(pcm);
    free(buf);
    return played > 0u;
}

enum {
    DIV_SCRIPT_MAX_CMDS = 256,
    DIV_SCRIPT_MAX_EV = 64,
    DIV_COOP_TAG_HELLO = 1,
    DIV_COOP_TAG_HELLO_ACK = 2,
    DIV_COOP_TAG_INPUT = 3,
    DIV_COOP_TAG_HASH_CHECK = 4,
    DIV_COOP_CHECKPOINT_INTERVAL = 60,
    DIV_COOP_INPUT_RING = 128
};

typedef enum {
    SCR_WAIT = 1, SCR_KEY, SCR_KEY_DOWN, SCR_KEY_UP,
    SCR_CLICK, SCR_MOVE, SCR_UI, SCR_SCREENSHOT, SCR_QUIT, SCR_TEXT
} script_kind_t;

typedef struct {
    script_kind_t kind;
    int32_t a, b;
    div_key_code_t key;
    div_ui_screen_t ui_screen;
    char path[256];
} script_cmd_t;

typedef struct {
    script_cmd_t cmds[DIV_SCRIPT_MAX_CMDS];
    uint32_t count;
    uint32_t cursor;
    uint32_t wait_frames;
    uint32_t executed;
    bool move_active;
    double move_dx, move_dy;
    div_platform_event_t ev_q[DIV_SCRIPT_MAX_EV];
    uint32_t ev_head, ev_count;
    bool pending_shot;
    char shot_path[256];
} input_script_t;

static void script_push_ev(input_script_t *sc, const div_platform_event_t *ev)
{
    if (!sc || !ev || sc->ev_count >= DIV_SCRIPT_MAX_EV) return;
    sc->ev_q[(sc->ev_head + sc->ev_count) % DIV_SCRIPT_MAX_EV] = *ev;
    sc->ev_count++;
}

static bool script_pop_ev(input_script_t *sc, div_platform_event_t *ev)
{
    if (!sc || !ev || sc->ev_count == 0u) return false;
    *ev = sc->ev_q[sc->ev_head];
    sc->ev_head = (sc->ev_head + 1u) % DIV_SCRIPT_MAX_EV;
    sc->ev_count--;
    return true;
}

static div_key_code_t script_parse_key(const char *s)
{
    char lo[32]; size_t i = 0;
    for (; s[i] && i + 1 < sizeof(lo); ++i) lo[i] = (char)tolower((unsigned char)s[i]);
    lo[i] = '\0';
    if (!strcmp(lo, "w")) return DIV_KEY_W;
    if (!strcmp(lo, "a")) return DIV_KEY_A;
    if (!strcmp(lo, "s")) return DIV_KEY_S;
    if (!strcmp(lo, "d")) return DIV_KEY_D;
    if (!strcmp(lo, "up")) return DIV_KEY_UP;
    if (!strcmp(lo, "down")) return DIV_KEY_DOWN;
    if (!strcmp(lo, "left")) return DIV_KEY_LEFT;
    if (!strcmp(lo, "right")) return DIV_KEY_RIGHT;
    if (!strcmp(lo, "b")) return DIV_KEY_B;
    if (!strcmp(lo, "i")) return DIV_KEY_I;
    if (!strcmp(lo, "j")) return DIV_KEY_J;
    if (!strcmp(lo, "k")) return DIV_KEY_K;
    if (!strcmp(lo, "t")) return DIV_KEY_T;
    if (!strcmp(lo, "p")) return DIV_KEY_P;
    if (!strcmp(lo, "e")) return DIV_KEY_E;
    if (!strcmp(lo, "m")) return DIV_KEY_M;
    if (!strcmp(lo, "l")) return DIV_KEY_L;
    if (!strcmp(lo, "n")) return DIV_KEY_N;
    if (!strcmp(lo, "lshift") || !strcmp(lo, "shift")) return DIV_KEY_LSHIFT;
    if (!strcmp(lo, "rshift")) return DIV_KEY_RSHIFT;
    if (!strcmp(lo, "c")) return DIV_KEY_C;
    if (!strcmp(lo, "tab")) return DIV_KEY_TAB;
    if (!strcmp(lo, "space")) return DIV_KEY_SPACE;
    if (!strcmp(lo, "minus")) return DIV_KEY_MINUS;
    if (!strcmp(lo, "enter") || !strcmp(lo, "return")) return DIV_KEY_RETURN;
    if (!strcmp(lo, "esc") || !strcmp(lo, "escape")) return DIV_KEY_ESCAPE;
    if (!strcmp(lo, "backspace") || !strcmp(lo, "bs")) return DIV_KEY_BACKSPACE;
    if (!strcmp(lo, "f5")) return DIV_KEY_F5;
    if (!strcmp(lo, "f9")) return DIV_KEY_F9;
    if (!strcmp(lo, "f11")) return DIV_KEY_F11;
    if (!strcmp(lo, "f12")) return DIV_KEY_F12;
    if (!strcmp(lo, "1")) return DIV_KEY_1;
    if (!strcmp(lo, "2")) return DIV_KEY_2;
    if (!strcmp(lo, "3")) return DIV_KEY_3;
    if (!strcmp(lo, "4")) return DIV_KEY_4;
    if (!strcmp(lo, "5")) return DIV_KEY_5;
    if (!strcmp(lo, "6")) return DIV_KEY_6;
    return DIV_KEY_UNKNOWN;
}

static bool script_parse_ui(const char *s, div_ui_screen_t *out)
{
    if (!strcmp(s, "title")) *out = DIV_UI_SCREEN_TITLE;
    else if (!strcmp(s, "chargen")) *out = DIV_UI_SCREEN_CHARGEN;
    else if (!strcmp(s, "load")) *out = DIV_UI_SCREEN_LOAD;
    else if (!strcmp(s, "options")) *out = DIV_UI_SCREEN_OPTIONS;
    else if (!strcmp(s, "inventory")) *out = DIV_UI_SCREEN_INVENTORY;
    else if (!strcmp(s, "skills")) *out = DIV_UI_SCREEN_SKILLS;
    else if (!strcmp(s, "trade")) *out = DIV_UI_SCREEN_TRADE;
    else if (!strcmp(s, "gameplay")) *out = DIV_UI_SCREEN_GAMEPLAY;
    else return false;
    return true;
}

static bool script_load(input_script_t *sc, const char *path)
{
    memset(sc, 0, sizeof(*sc));
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[512];
    while (sc->count < DIV_SCRIPT_MAX_CMDS) {
        line[sizeof line - 1u] = 1; // Only a full fgets overwrites this with its terminator.
        if (!fgets(line, (int)sizeof line, f)) break;
        char *p = line;
        while (*p && isspace((unsigned char)*p)) ++p;
        if (*p == '\0' || *p == '#') continue;
        if (!strncmp(p, "text ", 5u)) {
            bool more = line[sizeof line - 1u] == '\0' && line[sizeof line - 2u] != '\n';
            p += 5;
            script_cmd_t c = { .kind = SCR_TEXT };
            char chunk[sizeof c.path];
            size_t used = 0;
            while (sc->count < DIV_SCRIPT_MAX_CMDS) {
                int ch = *p ? (unsigned char)*p++ : (more ? fgetc(f) : EOF);
                bool end = ch == '\n' || ch == EOF;
                if (end && used && chunk[used - 1u] == '\r') --used;
                if (end || used == sizeof chunk - 1u) {
                    chunk[used] = '\0';
                    size_t copied = div_text_input_copy(c.path, sizeof c.path, chunk);
                    if (copied) sc->cmds[sc->count++] = c;
                    if (end) break;
                    if (!copied) { // Invalid UTF-8: consume the rest of this line.
                        if (more) while ((ch = fgetc(f)) != '\n' && ch != EOF) {}
                        break;
                    }
                    // Carry an unfinished UTF-8 sequence into the next command.
                    used -= copied;
                    memmove(chunk, chunk + copied, used);
                }
                chunk[used++] = (char)ch;
            }
            continue;
        }
        char *end = p + strlen(p);
        while (end > p && isspace((unsigned char)end[-1])) *--end = '\0';
        char cmd[32] = {0}, arg1[256] = {0}, arg2[64] = {0};
        int n = sscanf(p, "%31s %255s %63s", cmd, arg1, arg2);
        if (n < 1) continue;
        script_cmd_t c = {0};
        if (!strcmp(cmd, "wait") && n >= 2) {
            c.kind = SCR_WAIT;
            c.a = atoi(arg1);
            if (c.a < 0) c.a = 0;
        } else if ((!strcmp(cmd, "key") || !strcmp(cmd, "keydown") || !strcmp(cmd, "keyup")) && n >= 2) {
            c.key = script_parse_key(arg1);
            if (c.key == DIV_KEY_UNKNOWN) continue;
            c.kind = !strcmp(cmd, "key") ? SCR_KEY : (!strcmp(cmd, "keydown") ? SCR_KEY_DOWN : SCR_KEY_UP);
        } else if (!strcmp(cmd, "click") && n >= 3) {
            c.kind = SCR_CLICK;
            c.a = atoi(arg1);
            c.b = atoi(arg2);
        } else if (!strcmp(cmd, "move") && n >= 3) {
            c.kind = SCR_MOVE;
            c.a = atoi(arg1);
            c.b = atoi(arg2);
        } else if (!strcmp(cmd, "ui") && n >= 2) {
            if (!script_parse_ui(arg1, &c.ui_screen)) continue;
            c.kind = SCR_UI;
        } else if (!strcmp(cmd, "screenshot") && n >= 2) {
            c.kind = SCR_SCREENSHOT;
            snprintf(c.path, sizeof(c.path), "%s", arg1);
        } else if (!strcmp(cmd, "quit")) {
            c.kind = SCR_QUIT;
        } else {
            continue;
        }
        sc->cmds[sc->count++] = c;
    }
    fclose(f);
    return true;
}

static char script_chargen_char(div_key_code_t k)
{
    switch (k) {
    case DIV_KEY_W: return 'W'; case DIV_KEY_A: return 'A'; case DIV_KEY_S: return 'S';
    case DIV_KEY_D: return 'D'; case DIV_KEY_E: return 'E'; case DIV_KEY_C: return 'C';
    case DIV_KEY_M: return 'M'; case DIV_KEY_J: return 'J'; case DIV_KEY_P: return 'P';
    case DIV_KEY_L: return 'L'; case DIV_KEY_N: return 'N';
    case DIV_KEY_I: return 'I'; case DIV_KEY_K: return 'K'; case DIV_KEY_T: return 'T';
    case DIV_KEY_SPACE: return ' '; case DIV_KEY_1: return '1'; case DIV_KEY_2: return '2';
    case DIV_KEY_3: return '3'; case DIV_KEY_4: return '4'; case DIV_KEY_5: return '5';
    case DIV_KEY_6: return '6'; default: return '\0';
    }
}

static void script_push_key(input_script_t *sc, const script_cmd_t *c)
{
    if (c->kind != SCR_KEY_UP) {
        div_platform_event_t dn = { .kind = DIV_EVENT_KEY_DOWN, .key = c->key };
        script_push_ev(sc, &dn);
    }
    if (c->kind != SCR_KEY_DOWN) {
        div_platform_event_t up = { .kind = DIV_EVENT_KEY_UP, .key = c->key };
        script_push_ev(sc, &up);
    }
}

static void script_step_frame(input_script_t *sc, play_t *p)
{
    if (sc->wait_frames > 0u) {
        sc->wait_frames--;
        return;
    }
    while (sc->cursor < sc->count) {
        const script_cmd_t *c = &sc->cmds[sc->cursor];
        if (c->kind == SCR_TEXT && sc->ev_count) return;
        sc->cursor++;
        sc->executed++;
        switch (c->kind) {
        case SCR_WAIT:
            sc->wait_frames = c->a > 0 ? (uint32_t)(c->a - 1) : 0u;
            return;
        case SCR_KEY:
        case SCR_KEY_DOWN:
        case SCR_KEY_UP:
            script_push_key(sc, c);
            if (c->kind == SCR_KEY) return;
            break;
        case SCR_TEXT: {
            for (const char *text = c->path; *text;) {
                div_platform_event_t ev = { .kind = DIV_EVENT_TEXT_INPUT };
                size_t len = div_text_input_copy(ev.text, sizeof ev.text, text);
                if (!len) break;
                script_push_ev(sc, &ev);
                text += len;
            }
            return;
        }
        case SCR_CLICK: {
            div_platform_event_t dn = { .kind = DIV_EVENT_MOUSE_BUTTON_DOWN, .mouse_button = 1u, .mouse_x = (float)c->a, .mouse_y = (float)c->b };
            div_platform_event_t up = { .kind = DIV_EVENT_MOUSE_BUTTON_UP, .mouse_button = 1u, .mouse_x = (float)c->a, .mouse_y = (float)c->b };
            script_push_ev(sc, &dn);
            script_push_ev(sc, &up);
            return;
        }
        case SCR_MOVE:
            sc->move_active = (c->a != 0 || c->b != 0);
            sc->move_dx = (double)(c->a < -1 ? -1 : (c->a > 1 ? 1 : c->a));
            sc->move_dy = (double)(c->b < -1 ? -1 : (c->b > 1 ? 1 : c->b));
            break;
        case SCR_UI:
            div_retail_ui_set_screen(&p->retail_ui, c->ui_screen);
            if (c->ui_screen == DIV_UI_SCREEN_LOAD) { p->need_refresh_saves = true; }
            if (c->ui_screen != DIV_UI_SCREEN_GAMEPLAY) ++p->opened;
            break;
        case SCR_SCREENSHOT:
            sc->pending_shot = true;
            snprintf(sc->shot_path, sizeof(sc->shot_path), "%s", c->path);
            return;
        case SCR_QUIT:
            p->platform.should_quit = true;
            return;
        }
    }
}

typedef struct {
    bool active;
    bool is_host;
    bool net_inited;
    bool peer_ready;
    div_net_socket_t sock;
    char peer_ip[64];
    uint16_t peer_port;
    uint8_t local_slot;
    uint8_t remote_slot;
    div_net_lockstep_t lockstep;
    uint32_t seq;
    uint32_t ticks;
    uint32_t checkpoints_ok;
    bool diverged;
    bool has_remote_in[DIV_COOP_INPUT_RING];
    uint64_t remote_in_tick[DIV_COOP_INPUT_RING];
    div_input_frame_t remote_in[DIV_COOP_INPUT_RING];
    bool has_remote_hash[16];
    uint64_t remote_hash_tick[16];
    div_sha256_t remote_hash[16];
    div_input_frame_t last_remote_in;
    bool p2_visual_active;
    bool p2_moving;
    double p2_x, p2_y;
    uint8_t p2_dir8;
} coop_state_t;

static void coop_put_u64_le(uint8_t *b, uint64_t v)
{
    for (int i = 0; i < 8; ++i) b[i] = (uint8_t)((v >> (i * 8)) & 0xFFu);
}

static uint64_t coop_get_u64_le(const uint8_t *b)
{
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= ((uint64_t)b[i] << (i * 8));
    return v;
}

static void coop_send_hash(coop_state_t *co, uint64_t tick, const div_sha256_t *digest)
{
    uint8_t pkt[1 + 8 + 32];
    pkt[0] = DIV_COOP_TAG_HASH_CHECK;
    coop_put_u64_le(pkt + 1, tick);
    memcpy(pkt + 9, digest->bytes, 32);
    (void)div_net_udp_send_to(&co->sock, co->peer_ip, co->peer_port, pkt, sizeof(pkt));
}

static void coop_poll_rx(coop_state_t *co)
{
    uint8_t buf[128];
    for (int iter = 0; iter < 32; ++iter) {
        size_t len = 0; char ip[64] = {0}; uint16_t port = 0;
        if (div_net_udp_recv_from(&co->sock, buf, sizeof(buf), &len, ip, sizeof(ip), &port) != DIV_NET_OK || len < 1)
            break;
        if (buf[0] == DIV_COOP_TAG_INPUT && len == 1 + DIV_NET_INPUT_BYTES) {
            div_net_input_pkt_t ipkt = {0};
            if (div_net_input_decode(buf + 1, DIV_NET_INPUT_BYTES, &ipkt) == DIV_NET_OK &&
                ipkt.player_slot == co->remote_slot) {
                uint32_t s = (uint32_t)(ipkt.tick % DIV_COOP_INPUT_RING);
                co->has_remote_in[s] = true;
                co->remote_in_tick[s] = ipkt.tick;
                co->remote_in[s] = ipkt.frame;
            }
        } else if (buf[0] == DIV_COOP_TAG_HASH_CHECK && len == 1 + 8 + 32) {
            uint64_t htick = coop_get_u64_le(buf + 1);
            div_sha256_t hd = {0};
            memcpy(hd.bytes, buf + 9, 32);
            bool matched = false;
            div_net_status_t st = div_net_lockstep_compare(&co->lockstep, htick, &hd, &matched);
            if (st == DIV_NET_OK && matched) {
                co->checkpoints_ok++;
            } else if (st == DIV_NET_ERR_DIVERGED) {
                co->diverged = true;
            } else if (st == DIV_NET_ERR_EMPTY) {
                uint32_t hs = (uint32_t)((htick / DIV_COOP_CHECKPOINT_INTERVAL) % 16u);
                co->has_remote_hash[hs] = true;
                co->remote_hash_tick[hs] = htick;
                co->remote_hash[hs] = hd;
            }
        }
    }
}

static bool coop_start(coop_state_t *co, const div_play_config_t *cfg)
{
    memset(co, 0, sizeof(*co));
    if (!cfg->coop_host && !cfg->coop_join) return true;
    if (div_net_platform_init() != DIV_NET_OK) return false;
    co->net_inited = true;
    co->is_host = cfg->coop_host;
    co->local_slot = cfg->coop_host ? 0u : 1u;
    co->remote_slot = cfg->coop_host ? 1u : 0u;
    uint16_t bind_port = cfg->coop_host ? cfg->coop_port : 0u;
    if (div_net_udp_open(&co->sock, NULL, bind_port, true) != DIV_NET_OK) return false;
    (void)div_net_lockstep_init(&co->lockstep, DIV_COOP_CHECKPOINT_INTERVAL);

    div_sha256_t vfs_digest = {0};
    const char *tag = "divinity-port-coop-v1";
    (void)div_net_sha256((const uint8_t *)tag, strlen(tag), &vfs_digest);
    div_net_handshake_t local_hs = {0};
    (void)div_net_handshake_init(&local_hs, DIV_ABI_VERSION, cfg->campaign,
                                 &vfs_digest, cfg->rules, UINT64_C(0xD171417400000001), 1u);
    uint8_t hs_pkt[1 + DIV_NET_HANDSHAKE_BYTES];
    hs_pkt[0] = cfg->coop_host ? DIV_COOP_TAG_HELLO_ACK : DIV_COOP_TAG_HELLO;
    if (div_net_handshake_encode(&local_hs, hs_pkt + 1, DIV_NET_HANDSHAKE_BYTES) != DIV_NET_OK) return false;

    if (cfg->coop_join) {
        snprintf(co->peer_ip, sizeof(co->peer_ip), "%s", cfg->coop_ip);
        co->peer_port = cfg->coop_port;
    }

    uint64_t deadline = div_platform_ticks_ms() + 5000u;
    uint64_t last_tx = 0u;
    while (div_platform_ticks_ms() < deadline) {
        uint64_t now = div_platform_ticks_ms();
        if (cfg->coop_join && now >= last_tx + 50u) {
            (void)div_net_udp_send_to(&co->sock, co->peer_ip, co->peer_port, hs_pkt, sizeof(hs_pkt));
            last_tx = now;
        }
        uint8_t rx[128]; size_t rlen = 0; char rip[64] = {0}; uint16_t rport = 0;
        if (div_net_udp_recv_from(&co->sock, rx, sizeof(rx), &rlen, rip, sizeof(rip), &rport) == DIV_NET_OK &&
            rlen == 1 + DIV_NET_HANDSHAKE_BYTES) {
            div_net_handshake_t remote_hs = {0};
            if (cfg->coop_host && rx[0] == DIV_COOP_TAG_HELLO &&
                div_net_handshake_decode(rx + 1, DIV_NET_HANDSHAKE_BYTES, &remote_hs) == DIV_NET_OK &&
                div_net_handshake_validate(&local_hs, &remote_hs) == DIV_NET_OK) {
                snprintf(co->peer_ip, sizeof(co->peer_ip), "%s", rip);
                co->peer_port = rport;
                (void)div_net_udp_send_to(&co->sock, co->peer_ip, co->peer_port, hs_pkt, sizeof(hs_pkt));
                co->peer_ready = true;
                co->active = true;
                return true;
            }
            if (cfg->coop_join && rx[0] == DIV_COOP_TAG_HELLO_ACK &&
                div_net_handshake_decode(rx + 1, DIV_NET_HANDSHAKE_BYTES, &remote_hs) == DIV_NET_OK &&
                div_net_handshake_validate(&local_hs, &remote_hs) == DIV_NET_OK) {
                co->peer_ready = true;
                co->active = true;
                return true;
            }
        }
        div_platform_sleep_ms(5u);
    }
    fprintf(stderr, "coop handshake timeout\n");
    return false;
}

static bool coop_step_lockstep(coop_state_t *co, uint64_t tick, const div_input_frame_t *local_in)
{
    uint8_t tx[1 + DIV_NET_INPUT_BYTES];
    tx[0] = DIV_COOP_TAG_INPUT;
    div_net_input_pkt_t ipkt = {
        .seq = ++co->seq, .tick = tick, .player_slot = co->local_slot, .frame = *local_in
    };
    (void)div_net_input_encode(&ipkt, tx + 1, DIV_NET_INPUT_BYTES);
    (void)div_net_udp_send_to(&co->sock, co->peer_ip, co->peer_port, tx, sizeof(tx));

    uint32_t slot = (uint32_t)(tick % DIV_COOP_INPUT_RING);
    uint64_t deadline = div_platform_ticks_ms() + 1000u;
    uint64_t last_tx = div_platform_ticks_ms();
    while (!(co->has_remote_in[slot] && co->remote_in_tick[slot] == tick)) {
        coop_poll_rx(co);
        if (co->has_remote_in[slot] && co->remote_in_tick[slot] == tick) break;
        uint64_t now = div_platform_ticks_ms();
        if (now >= deadline) return false;
        if (now >= last_tx + 20u) {
            (void)div_net_udp_send_to(&co->sock, co->peer_ip, co->peer_port, tx, sizeof(tx));
            last_tx = now;
        }
        div_platform_sleep_ms(1u);
    }

    div_tick_input_batch_t batch = { .tick = tick, .active_mask = 0x3u };
    batch.players[co->local_slot] = *local_in;
    batch.players[co->remote_slot] = co->remote_in[slot];
    co->last_remote_in = co->remote_in[slot];
    co->has_remote_in[slot] = false;

    div_render_snapshot_t snap = {0};
    div_audio_event_batch_t abatch = {0};
    if (div_ada_step_tick(&batch, &snap, &abatch) != DIV_OK) return false;
    co->ticks++;

    if (tick % DIV_COOP_CHECKPOINT_INTERVAL == 0u) {
        div_sha256_t digest = {0};
        if (div_ada_state_sha256(&digest) == DIV_OK) {
            (void)div_net_lockstep_record(&co->lockstep, tick, &digest);
            coop_send_hash(co, tick, &digest);
            uint32_t hs = (uint32_t)((tick / DIV_COOP_CHECKPOINT_INTERVAL) % 16u);
            if (co->has_remote_hash[hs] && co->remote_hash_tick[hs] == tick) {
                bool matched = false;
                div_net_status_t st = div_net_lockstep_compare(&co->lockstep, tick, &co->remote_hash[hs], &matched);
                if (st == DIV_NET_OK && matched) co->checkpoints_ok++;
                else if (st == DIV_NET_ERR_DIVERGED) co->diverged = true;
                co->has_remote_hash[hs] = false;
            }
        }
    }
    coop_poll_rx(co);
    return !co->diverged;
}

static void coop_stop(coop_state_t *co)
{
    if (co->sock.open) div_net_socket_close(&co->sock);
    if (co->net_inited) div_net_platform_cleanup();
    co->active = false;
}

static void fill_ui_view(const div_world_sim_t *sim, const char *hero_name,
                         const char *merchant_name, const char *status_line,
                         div_retail_ui_view_t *out)
{
    memset(out, 0, sizeof *out);
    if (!sim) return;
    snprintf(out->hero_name, sizeof out->hero_name, "%s",
             (hero_name && hero_name[0]) ? hero_name : (sim->is_bd ? "Marked One" : "Hero"));
    out->hp = sim->hero.hp; out->max_hp = sim->hero.max_hp;
    out->mp = sim->hero.mp; out->max_mp = sim->hero.max_mp;
    out->level = sim->hero.level; out->xp = sim->hero.xp; out->xp_next = sim->hero.xp_next;
    out->gold = sim->hero.gold;
    out->str = sim->hero.str; out->con = sim->hero.con;
    out->agi = sim->hero.agi; out->spd = sim->hero.agi;
    out->surv = 1; out->intel = sim->hero.intel;
    out->atk = sim->hero.atk; out->def = sim->hero.def;
    out->stat_points = sim->hero.stat_points;
    out->max_weight = div_world_sim_max_carry_weight(sim);
    out->barter_buy_pct = div_world_sim_barter_buy_pct(sim);
    out->barter_sell_pct = div_world_sim_barter_sell_pct(sim);
    out->repair_all_cost = div_world_sim_repair_all_cost(sim);
    out->doll_active = sim->doll_active;
    out->doll_class = sim->doll_class;
    out->doll_hp = sim->doll_hp; out->doll_max_hp = sim->doll_max_hp;
    out->dk_stance = sim->dk_stance;
    out->doll_atk = sim->doll_atk; out->doll_def = sim->doll_def;
    if (sim->active_merchant_slot < sim->merchant_count && sim->active_merchant_slot < DIV_SIM_MAX_MERCHANTS) {
        out->merchant_gold = sim->merchants[sim->active_merchant_slot].gold;
        out->merchant_attitude = sim->merchants[sim->active_merchant_slot].attitude;
    }
    out->in_battlefield = sim->in_battlefield;
    out->bf_floor = sim->bf_floor;
    out->active_book_id = sim->active_book_idx;
    uint32_t total = div_world_sim_total_items(sim);
    uint32_t ic = total <= DIV_RETAIL_MAX_ITEMS ? total : DIV_RETAIL_MAX_ITEMS;
    out->item_count = ic;
    for (uint32_t i = 0; i < total; ++i) {
        const div_sim_item_t *it = div_world_sim_item_at_const(sim, i);
        if (!it) continue;
        if (it->equipped && it->slot < DIV_RETAIL_EQUIP_SLOTS) {
            snprintf(out->equip_names[it->slot], sizeof out->equip_names[it->slot], "%s", it->name);
            out->equip_dur[it->slot] = it->durability;
            out->equip_max_dur[it->slot] = it->max_durability;
        }
        if (i < ic) {
            const div_sim_item_ext_t *ext = (sim->is_bd && sim->dk_joined && sim->party_active)
                ? &sim->dk_item_ext[i] : &sim->item_ext[i];
            out->item_unidentified[i] = ext->unidentified;
            out->item_rarity[i] = ext->rarity;
            div_retail_ui_item_t *dst = &out->items[i];
            snprintf(dst->name, sizeof dst->name, "%s", it->name);
            dst->kind = (uint8_t)it->kind; dst->qty = it->qty; dst->value = it->value;
            dst->durability = it->durability; dst->max_durability = it->max_durability;
            dst->power = it->power; dst->weight = it->weight; dst->charm_bonus = it->charm_bonus;
            dst->equipped = it->equipped; dst->slot = it->slot;
        }
    }
    out->weight = div_world_sim_carry_weight(sim);
    snprintf(out->merchant_name, sizeof out->merchant_name, "%s",
             (merchant_name && merchant_name[0]) ? merchant_name : (sim->is_bd ? "Quartermaster" : "Elora the Barmaid"));
    uint32_t mc = sim->merchant_item_count <= DIV_RETAIL_MAX_ITEMS ? sim->merchant_item_count : DIV_RETAIL_MAX_ITEMS;
    out->merchant_count = mc;
    for (uint32_t i = 0; i < mc; ++i) {
        const div_sim_item_t *it = &sim->merchant_items[i];
        div_retail_ui_item_t *dst = &out->merchant_items[i];
        snprintf(dst->name, sizeof dst->name, "%s", it->name);
        dst->kind = (uint8_t)it->kind; dst->qty = it->qty; dst->value = it->value;
        dst->durability = it->durability; dst->max_durability = it->max_durability;
        dst->power = it->power; dst->equipped = it->equipped; dst->slot = it->slot;
    }
    if (status_line && status_line[0])
        snprintf(out->status_line, sizeof out->status_line, "%s", status_line);
}

static void set_retail_skill_names(const play_t *p, div_world_sim_t *sim)
{
    const char *names[DIV_SIM_MAX_SKILLS];
    uint32_t count = sim->is_bd && p->retail_data.bd_skills.count
        ? p->retail_data.bd_skills.count : p->retail_ui.skills.count;
    if (count > DIV_SIM_MAX_SKILLS) count = DIV_SIM_MAX_SKILLS;
    for (uint32_t i = 0; i < count; ++i)
        names[i] = sim->is_bd && p->retail_data.bd_skills.count
            ? p->retail_data.bd_skills.entries[i].name : p->retail_ui.skills.skills[i].name;
    div_world_sim_set_skill_names(sim, names, count);
}

div_status_t div_play_render_ui_overlay(const char *data_dir, bool is_bd, div_ui_screen_t screen,
                                        div_framebuffer_t *fb)
{
    if (!fb || !fb->rgba || !fb->width || !fb->height) return DIV_ERR_INVALID;
    if (screen == DIV_UI_SCREEN_GAMEPLAY) return DIV_OK;
    div_retail_ui_t ui;
    div_retail_ui_init(&ui, is_bd);
    if (data_dir && data_dir[0]) (void)div_retail_ui_load_dir(&ui, data_dir, is_bd);
    div_retail_ui_set_screen(&ui, screen);
    if (screen == DIV_UI_SCREEN_LOAD && ui.save_slot_count == 0u) {
        ui.save_slot_count = 1u;
        snprintf(ui.save_slots[0], sizeof ui.save_slots[0], "%s",
                 is_bd ? "Slot 1: Beyond Divinity Quicksave" : "Slot 1: Divine Divinity Quicksave");
    }
    div_world_sim_t sim;
    div_world_sim_init(&sim, is_bd, is_bd, 0.0, 0.0);
    if (sim.item_count > 2u && sim.items[2].max_durability > 32)
        sim.items[2].durability = 32;
    div_retail_ui_view_t view;
    fill_ui_view(&sim, ui.char_name, NULL,
                 screen == DIV_UI_SCREEN_INVENTORY ? "Press I/ESC to close" : "", &view);
    div_ui_layout_t layout;
    div_status_t st = div_ui_layout_init(&layout, fb->width, fb->height, ui.opt_ui_scale);
    if (st == DIV_OK) st = div_retail_ui_draw(&ui, &view, fb, &layout);
    div_retail_ui_free(&ui);
    div_world_sim_free(&sim);
    return st;
}

static bool resize_play(play_t *p, uint32_t w, uint32_t h)
{
    div_display_layout_t l;
    div_framebuffer_t full = {0}, game = {0};
    if (!w || !h || w > INT32_MAX || h > INT32_MAX ||
        div_display_layout_compute(w, h, p->aspect, p->border, &l) != DIV_OK ||
        l.game.w <= 0 || l.game.h <= 0 ||
        div_fb_init(&full, w, h) != DIV_OK ||
        div_fb_init(&game, (uint32_t)l.game.w, (uint32_t)l.game.h) != DIV_OK) {
        div_fb_free(&full); div_fb_free(&game); return false;
    }
    div_fb_free(&p->full); div_fb_free(&p->game);
    p->full = full; p->game = game; p->layout = l;
    return div_side_borders_update(&p->sb, &p->layout,
        p->modal ? DIV_BORDER_CTX_MODAL : DIV_BORDER_CTX_GAMEPLAY) == DIV_OK;
}

static void open_modal(play_t *p, uint32_t id)
{
    if (p->modal == id) return;
    if (div_ui_window_push(&p->windows, id) == DIV_OK) {
        p->modal = id; ++p->opened;
        if (id == 6u) p->book_scroll = 0u;
    }
}
static void fire_dialog_ended(play_t *p, div_world_sim_t *sim, div_story_runtime_t *story,
                              const char *speaker, uint32_t npc);
static void close_modal(play_t *p, div_world_sim_t *sim, div_story_runtime_t *story)
{
    uint32_t id;
    if (div_ui_window_handle_esc(&p->windows, true, &id)) {
        bool was_dialog = (p->modal == 5 && p->active_dialog_open);
        char speaker[64];
        snprintf(speaker, sizeof(speaker), "%s", p->active_dialog_speaker);
        uint32_t nidx = p->active_dialog_npc_index;
        if (p->modal == 5) {
            p->active_dialog_open = false;
            p->active_dialog_name[0] = '\0';
            p->active_dialog_request_name[0] = '\0';
            p->active_dialog_speaker[0] = '\0';
        }
        p->modal = p->windows.depth ? p->windows.ids[p->windows.depth-1] : 0;
        if (was_dialog && speaker[0]) fire_dialog_ended(p, sim, story, speaker, nidx);
    } else p->platform.should_quit = true;
}
static void set_toast(play_t *p, const char *msg);
static void queue_cmd_toast(play_t *p, div_world_sim_t *sim, uint32_t cmd, uint32_t id, double x, double y)
{
    if (cmd == DIV_CMD_USE_ITEM) {
        const div_sim_item_t *it = div_world_sim_item_at(sim, id);
        if (!it || it->qty <= 0) { set_toast(p, "EMPTY SLOT"); return; }
    }
    uint32_t before = sim->cmd_queue_len;
    div_world_sim_queue_cmd(sim, cmd, id, x, y);
    if (sim->cmd_queue_len > before) set_toast(p, "PAUSED - COMMAND QUEUED");
    else if (sim->cmd_queue_len >= DIV_SIM_MAX_CMD_QUEUE) set_toast(p, "COMMAND QUEUE FULL");
}
static void action(play_t *p, div_world_sim_t *sim, div_story_runtime_t *story, div_border_action_t a)
{
    div_sha256_t hash;
    switch (a) {
    case DIV_BORDER_ACT_TOGGLE_PAUSE: sim->paused = !sim->paused; p->paused = sim->paused; break;
    case DIV_BORDER_ACT_TOGGLE_HD2D: p->hd2d = !p->hd2d; break;
    case DIV_BORDER_ACT_OPEN_INVENTORY:
        while (p->modal) close_modal(p, sim, story);
        div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_INVENTORY);
        ++p->opened;
        break;
    case DIV_BORDER_ACT_OPEN_JOURNAL: open_modal(p, 2); break;
    case DIV_BORDER_ACT_QUICKSAVE:
        snprintf(p->toast, sizeof p->toast, "%s", div_ada_state_sha256(&hash) == DIV_OK ? "Quicksave state captured" : "Quicksave failed"); p->toast_frames=120; break;
    case DIV_BORDER_ACT_LOOT_ALL: {
        if (sim->paused) { queue_cmd_toast(p,sim,DIV_CMD_LOOT_ALL,0,0,0); break; }
        double ax = (sim->dk_joined && sim->party_active) ? sim->dkx : sim->x;
        double ay = (sim->dk_joined && sim->party_active) ? sim->dky : sim->y;
        uint32_t collected = 0;
        for (uint32_t i = 0; i < sim->entity_count; ++i) {
            div_sim_entity_t *e = &sim->entities[i];
            if ((e->kind == DIV_ENT_LOOT || e->kind == DIV_ENT_CHEST) && !e->looted &&
                hypot(e->x - ax, e->y - ay) <= 200.0) {
                div_world_sim_interact_entity(sim, story, e->id, NULL, NULL, NULL, 0);
                ++collected;
            }
        }
        if (collected > 0) {
            div_live_audio_play_event(&p->audio, DIV_SFX_PICKUP, 0.4f);
            snprintf(p->toast, sizeof p->toast, "Looted %u nearby", collected);
        } else snprintf(p->toast, sizeof p->toast, "No loot nearby");
        p->toast_frames = 120;
        break;
    }
    case DIV_BORDER_ACT_PYRAMID_WARP: break;
    case DIV_BORDER_ACT_TOGGLE_MUTE: div_live_audio_set_muted(&p->audio, !p->audio.muted); break;
    case DIV_BORDER_ACT_CYCLE_BORDERS: p->border=(p->border+1)%4; (void)resize_play(p,p->layout.win_w,p->layout.win_h); break;
    case DIV_BORDER_ACT_CYCLE_ASPECT: p->aspect=(p->aspect+1)%2; (void)resize_play(p,p->layout.win_w,p->layout.win_h); break;
    case DIV_BORDER_ACT_ESC_CLOSE: close_modal(p, sim, story); break;
    default: break;
    }
    p->sb.paused=p->paused; p->sb.hd2d_active=p->hd2d; p->sb.muted=p->audio.muted;
}

static void fill(div_framebuffer_t *fb, int x, int y, int w, int h, uint32_t rgb, unsigned alpha)
{
    for (int64_t yy = y; yy < (int64_t)y+h; ++yy) {
        if (yy < 0 || yy >= fb->height) continue;
        for (int64_t xx = x; xx < (int64_t)x+w; ++xx) {
            if (xx < 0 || xx >= fb->width) continue;
            uint8_t *q = fb->rgba+(size_t)yy*fb->stride_bytes+(size_t)xx*4;
            for (unsigned c=0;c<3;c++) q[c]=(uint8_t)((q[c]*(255-alpha)+((rgb >> (16-8*c)) & 255u)*alpha)/255);
            q[3]=255;
        }
    }
}
static void draw_radial_glow(div_framebuffer_t *fb, int cx, int cy, int radius, uint32_t rgb, unsigned peak_alpha)
{
    if (!fb || !fb->rgba || radius <= 0 || peak_alpha == 0u) return;
    int r2 = radius * radius;
    for (int dy = -radius; dy <= radius; ++dy) {
        int yy = cy + dy;
        if (yy < 0 || (uint32_t)yy >= fb->height) continue;
        for (int dx = -radius; dx <= radius; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 >= r2) continue;
            int xx = cx + dx;
            if (xx < 0 || (uint32_t)xx >= fb->width) continue;
            float fall = 1.0f - (float)d2 / (float)r2;
            unsigned alpha = (unsigned)((float)peak_alpha * fall * fall);
            if (!alpha) continue;
            uint8_t *q = fb->rgba + (size_t)yy * fb->stride_bytes + (size_t)xx * 4u;
            for (unsigned c = 0; c < 3u; ++c)
                q[c] = (uint8_t)((q[c] * (255u - alpha) + ((rgb >> (16u - 8u * c)) & 255u) * alpha) / 255u);
            q[3] = 255u;
        }
    }
}
static void draw_box(div_framebuffer_t *fb, int x, int y, int w, int h, uint32_t bg_rgb, uint32_t border_rgb)
{
    fill(fb,x,y,w,h,border_rgb,255); fill(fb,x+1,y+1,w-2,h-2,bg_rgb,255);
}
static void draw_panel(div_framebuffer_t *fb, int x, int y, int w, int h, uint32_t bg_rgb, uint32_t border_rgb, unsigned alpha)
{
    fill(fb,x,y,w,h,border_rgb,alpha); fill(fb,x+2,y+2,w-4,h-4,0x463822u,alpha);
    fill(fb,x+3,y+3,w-6,h-6,bg_rgb,alpha); fill(fb,x+3,y+3,w-6,25,0x2b2319u,alpha);
}
static int retail_dialog_line_height(const div_framebuffer_t *fb, const div_ml_font_t *font,
                                     int w, int h, const char *text)
{
    if (!font || !font->raw || fb->stride_bytes > UINT32_MAX) return 0;
    int height = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p == ' ') continue;
        if (*p < 32u || *p >= 127u) return 0;
        const div_ml_glyph_t *g = &font->glyphs[*p];
        if (!g->width || !g->height || !g->file_offset || g->height > h) return 0;
        if (g->height > height) height = g->height;
    }
    if (!height || div_ml_font_measure(font, text) > w) return 0;
    return height;
}

static int draw_retail_dialog_line(div_framebuffer_t *fb, const div_ml_font_t *font,
                                   int x, int y, int w, int h, const char *text, uint32_t rgb)
{
    int height = retail_dialog_line_height(fb, font, w, h, text);
    if (height)
        (void)div_ml_font_draw_rgba(font, fb->rgba, fb->width, fb->height,
                                   (uint32_t)fb->stride_bytes, x, y, text, rgb);
    return height;
}

static int draw_wrapped_text(div_framebuffer_t *fb, const div_ui_layout_t *ui, int x, int y,
                             int width, int bottom, const char *s, const div_ml_font_t *font)
{
    int limit=width/8; char line[256];
    if (limit<1) return y;
    if (limit>(int)sizeof line-1) limit=(int)sizeof line-1;
    const char *rem = s;
    int total_y = y;
    bool use_retail = font != NULL;
    while (use_retail && *rem && total_y+8<=bottom) {
        while (*rem==' ' || *rem=='\n' || *rem=='\r') ++rem;
        if (!*rem) break;
        int n=0, last=-1;
        while (rem[n] && rem[n]!='\n' && rem[n]!='\r' && n<limit) { if (rem[n]==' ') last=n; ++n; }
        if (n==limit && rem[n] && rem[n]!=' ' && last>0) n=last;
        memcpy(line,rem,(size_t)n); line[n]='\0';
        int height = retail_dialog_line_height(fb, font, width, bottom-total_y, line);
        if (!height) { use_retail = false; break; }
        total_y += height > 12 ? height + 2 : 14;
        rem += n;
    }
    while (*rem==' ' || *rem=='\n' || *rem=='\r') ++rem;
    if (*rem || total_y > bottom) use_retail = false;
    while (*s && y+8<=bottom) {
        while (*s==' ' || *s=='\n' || *s=='\r') ++s;
        if (!*s) break;
        int n=0, last=-1;
        while (s[n] && s[n]!='\n' && s[n]!='\r' && n<limit) { if (s[n]==' ') last=n; ++n; }
        if (n==limit && s[n] && s[n]!=' ' && last>0) n=last;
        memcpy(line,s,(size_t)n); line[n]='\0';
        int height = use_retail ? retail_dialog_line_height(fb, font, width, bottom-y, line) : 0;
        if (use_retail)
            (void)div_ml_font_draw_rgba(font, fb->rgba, fb->width, fb->height,
                                       (uint32_t)fb->stride_bytes, x, y, line, 0xffffffu);
        else (void)div_ui_draw_text(fb,ui,x,y,line,0xffffffffu,1);
        y += height > 12 ? height + 2 : 14;
        s += n;
    }
    return y;
}

/* Count and draw with identical wrapping, so the scroll limit matches the page. */
static uint32_t book_lines(div_framebuffer_t *fb, const div_ui_layout_t *ui,
                           int x, int y, int limit, const char *s,
                           uint32_t max_lines, size_t *offset)
{
    char line[256];
    uint32_t count = 0u;
    const char *start = s;
    if (offset) *offset = 0u;
    if (limit < 1) return 0u;
    if (limit > (int)sizeof line - 1) limit = (int)sizeof line - 1;
    while (*s && count < max_lines) {
        while (*s == ' ') ++s;
        if (!*s) break;
        int n = 0, last = -1;
        while (n < limit && s[n] && s[n] != '\n' && s[n] != '\r') {
            if (s[n] == ' ') last = n;
            ++n;
        }
        if (n == limit && s[n] && s[n] != ' ' && s[n] != '\n' && s[n] != '\r' && last > 0) n = last;
        if (fb) {
            memcpy(line, s, (size_t)n); line[n] = '\0';
            (void)div_ui_draw_text(fb, ui, x, y, line, 0xffffffffu, 1);
            y += 14;
        }
        ++count;
        s += n;
        while (*s == ' ') ++s;
        if (*s == '\r') ++s;
        if (*s == '\n') ++s;
    }
    if (offset) *offset = (size_t)(s - start);
    return count;
}
static size_t collect_text_lines(const div_text_cmp_t *t, const char **out, size_t max_out)
{
    size_t count=0;
    for (uint32_t i=0;i<t->section_count;i++)
        for (uint32_t j=0;j<t->sections[i].count && count<max_out;j++) {
            const char *s=t->sections[i].entries[j].text; bool duplicate=false;
            if (!s || strlen(s)<=16 || !strchr(s,' ') || !strcmp(s,"name")) continue;
            for (size_t k=0;k<count;k++) if (!strcmp(out[k],s)) { duplicate=true; break; }
            if (!duplicate) out[count++]=s;
        }
    return count;
}

static void set_toast(play_t *p, const char *msg)
{
    snprintf(p->toast, sizeof p->toast, "%s", msg ? msg : "");
    p->toast_frames=150;
}
static void set_party_active(play_t *p, div_world_sim_t *sim, uint32_t next)
{
    bool had_queued = sim->cmd_queue_len > 0u;
    if (div_world_sim_set_party_active(sim, next) && sim->paused && had_queued) {
        set_toast(p, sim->party_active ? "DEATH KNIGHT ACTIVE - QUEUED ORDERS CLEARED"
                                       : "HERO ACTIVE - QUEUED ORDERS CLEARED");
    }
}

typedef struct {
    play_t *p;
    div_world_sim_t *sim;
    div_story_runtime_t *story;
    uint32_t callbacks_fired;
} story_cb_ctx_t;

static bool play_ci_eq(const char *a, const char *b)
{
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
    return *a == *b;
}

static bool dialog_override_resolves(const div_story_runtime_t *story, bool bd, const char *npc_name)
{
    if (!story || !npc_name || !npc_name[0]) return false;
    const char *dlg = div_osiris_rt_get_default_dialog(&story->osiris_rt, npc_name);
    return dlg && dlg[0] && div_story_runtime_dialog_exists(story, bd, dlg);
}

static bool play_ci_boundary_match(const char *haystack, const char *needle)
{
    if (!haystack || !needle || !needle[0]) return false;
    for (const char *p = haystack; *p; ++p) {
        if (p != haystack && isalnum((unsigned char)p[-1])) continue;
        const char *a = p, *b = needle;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
        if (!*b && (!*a || !isalnum((unsigned char)*a))) return true;
    }
    return false;
}

static const char *story_entity_osiris_name(const play_t *p, const div_sim_entity_t *e)
{
    if (!p || !e) return NULL;
    if ((e->world_instance_id >> 32) == UINT64_C(0x52455400)) {
        uint32_t idx = (uint32_t)(e->world_instance_id & 0xFFFFFFFFu);
        return (p->retail_pop.agents && idx < p->retail_pop.agent_count && p->retail_pop.agents[idx].unique_name[0])
            ? p->retail_pop.agents[idx].unique_name : NULL;
    }
    if (e->world_instance_id != 0u && e->world_instance_id <= UINT32_MAX)
        return div_retail_world_pop_find_osiris_name(&p->retail_pop, (uint32_t)(e->world_instance_id & 0xFFFFFFFFu));
    return NULL;
}

static void resolve_npc_dialog_name(const play_t *p, const div_world_sim_t *sim,
                                    const div_story_runtime_t *story, bool bd,
                                    const div_sim_entity_t *e, char *out, size_t cap)
{
    if (!out || cap == 0u) return;
    out[0] = '\0';
    if (!e) return;
    const char *oname = story_entity_osiris_name(p, e);
    if (!oname || !oname[0]) {
        const char *alias = div_story_runtime_find_alias(story, sim->current_map_or_act,
                                                         e->id, e->world_instance_id, e->npc_index);
        if (alias && alias[0]) oname = alias;
    }
    const char *name = e->name;
    if (dialog_override_resolves(story, bd, oname))
        name = oname;
    else if (dialog_override_resolves(story, bd, e->name))
        name = e->name;
    else if (oname && oname[0]) {
        const div_osiris_npc_dialog_bind_t *bind = div_story_runtime_find_npc_dialog(story, oname);
        if (bind) {
            const char *alias_dyn = bind->npc_name[0] ? div_osiris_rt_get_default_dialog(&story->osiris_rt, bind->npc_name) : NULL;
            if ((alias_dyn && alias_dyn[0] && div_story_runtime_dialog_exists(story, bd, alias_dyn)) ||
                (bind->dialog_name[0] && div_story_runtime_dialog_exists(story, bd, bind->dialog_name)) ||
                (!bd && bind->dialog_name[0] && div_story_runtime_dialog_defined(story, false, bind->dialog_name)))
                name = oname;
        }
    }
    snprintf(out, cap, "%s", name);
}

static bool is_qualified_osiris_id(const char *s) { return s && strchr(s, '_') != NULL; }

static const char *ctx_entity_osiris_name(const story_cb_ctx_t *ctx, const div_sim_entity_t *e)
{
    const char *name = story_entity_osiris_name(ctx->p, e);
    if ((!name || !name[0]) && e && (e->kind == DIV_ENT_NPC || e->kind == DIV_ENT_ENEMY) && ctx->story && ctx->sim)
        name = div_story_runtime_find_alias(ctx->story, ctx->sim->current_map_or_act,
                                            e->id, e->world_instance_id, e->npc_index);
    if ((!name || !name[0]) && e && ctx->sim && !ctx->sim->is_bd &&
        (e->world_instance_id >> 32) == UINT64_C(0x52455400) &&
        (e->kind == DIV_ENT_NPC || e->kind == DIV_ENT_ENEMY) && ctx->story) {
        for (uint32_t i = 0u; i < ctx->story->alias_count; ++i) {
            const div_story_alias_t *a = &ctx->story->aliases[i];
            if (a->world_instance_id == e->world_instance_id && a->osiris_name[0]) return a->osiris_name;
        }
    }
    return name;
}

static bool same_pending_entity(uint32_t a_map, uint32_t a_eid, uint64_t a_wid, uint32_t a_nidx,
                                uint32_t b_map, uint32_t b_eid, uint64_t b_wid, uint32_t b_nidx);

static bool entity_matches_osiris_name(const story_cb_ctx_t *ctx, const div_sim_entity_t *e, const char *target_name)
{
    const char *on = ctx_entity_osiris_name(ctx, e);
    if (on && play_ci_eq(on, target_name)) return true;
    if ((e->kind == DIV_ENT_NPC || e->kind == DIV_ENT_ENEMY) && ctx->story && ctx->sim) {
        bool dd1_retail = !ctx->sim->is_bd && (e->world_instance_id >> 32) == UINT64_C(0x52455400);
        for (uint32_t i = 0u; i < ctx->story->alias_count; ++i) {
            const div_story_alias_t *a = &ctx->story->aliases[i];
            if (!play_ci_eq(a->osiris_name, target_name)) continue;
            if ((dd1_retail && a->world_instance_id == e->world_instance_id) ||
                (a->map_id == ctx->sim->current_map_or_act &&
                 same_pending_entity(ctx->sim->current_map_or_act, e->id, e->world_instance_id, e->npc_index,
                                     a->map_id, a->entity_id, a->world_instance_id, a->npc_index)))
                return true;
        }
    }
    return false;
}

static uint32_t match_story_entities(const story_cb_ctx_t *ctx, const char *target_name,
                                     uint32_t kind_mask, const char *generic_skip, size_t min_boundary_len,
                                     bool reject_conflicting_osiris, uint32_t *out_indices, uint32_t max_out)
{
    if (!ctx || !ctx->sim || !target_name || !target_name[0] || !out_indices || max_out == 0u) return 0u;
    uint32_t count = 0u, exact_count = 0u, exact_idx = 0u, unique_count = 0u, unique_idx = 0u;
    for (uint32_t i = 0; i < ctx->sim->entity_count; ++i) {
        const div_sim_entity_t *e = &ctx->sim->entities[i];
        if (e->kind >= 32u || !((1u << e->kind) & kind_mask)) continue;
        if (entity_matches_osiris_name(ctx, e, target_name)) {
            if (count < max_out) out_indices[count] = i;
            ++count;
        }
    }
    if (count > 0u) return count;
    for (uint32_t i = 0; i < ctx->sim->entity_count; ++i) {
        const div_sim_entity_t *e = &ctx->sim->entities[i];
        if (e->kind >= 32u || !((1u << e->kind) & kind_mask)) continue;
        if (e->name[0] && play_ci_eq(target_name, e->name)) {
            if (reject_conflicting_osiris && is_qualified_osiris_id(target_name)) {
                const char *on = ctx_entity_osiris_name(ctx, e);
                if (on && on[0]) continue;
            }
            ++exact_count; exact_idx = i;
        }
    }
    if (exact_count == 1u) { out_indices[0] = exact_idx; return 1u; }
    if (exact_count > 1u) return 0u;
    for (uint32_t i = 0; i < ctx->sim->entity_count; ++i) {
        const div_sim_entity_t *e = &ctx->sim->entities[i];
        if (e->kind >= 32u || !((1u << e->kind) & kind_mask)) continue;
        if (reject_conflicting_osiris) {
            const char *oname = ctx_entity_osiris_name(ctx, e);
            if (oname && oname[0]) continue;
        }
        if (strlen(e->name) < min_boundary_len || (generic_skip && play_ci_eq(e->name, generic_skip))) continue;
        if (play_ci_boundary_match(target_name, e->name)) { ++unique_count; unique_idx = i; }
    }
    if (unique_count == 1u) { out_indices[0] = unique_idx; return 1u; }
    return 0u;
}


static bool sim_has_cleared_instance(const div_world_sim_t *sim, uint32_t map_id, uint64_t key)
{
    if (!sim || map_id >= 6u) return false;
    for (uint32_t i = 0u; i < sim->cleared_instance_count[map_id]; ++i)
        if (sim->cleared_instances[map_id][i] == key) return true;
    return false;
}

static bool sim_remove_cleared_instance(div_world_sim_t *sim, uint32_t map_id, uint64_t key)
{
    if (!sim || map_id >= 6u) return false;
    for (uint32_t i = 0u; i < sim->cleared_instance_count[map_id]; ++i) {
        if (sim->cleared_instances[map_id][i] != key) continue;
        --sim->cleared_instance_count[map_id];
        memmove(&sim->cleared_instances[map_id][i], &sim->cleared_instances[map_id][i + 1u],
                (size_t)(sim->cleared_instance_count[map_id] - i) * sizeof sim->cleared_instances[map_id][0]);
        return true;
    }
    return false;
}

static bool unclear_pending_resurrections(div_world_sim_t *sim, const div_story_runtime_t *story)
{
    if (!sim || !story || sim->current_map_or_act >= 6u) return false;
    bool removed = false;
    for (uint32_t i = 0u; i < story->pending_effect_count; ++i) {
        const div_story_pending_effect_t *e = &story->pending_effects[i];
        if (e->kind != DIV_STORY_EFFECT_RESURRECT) continue;
        if (e->map_id == sim->current_map_or_act || (!sim->is_bd && e->map_id == DIV_STORY_EFFECT_ANY_MAP))
            if (sim_remove_cleared_instance(sim, sim->current_map_or_act, e->world_instance_id))
                removed = true;
    }
    return removed;
}

static bool sim_has_cleared_instance_any_map(const div_world_sim_t *sim, uint64_t key)
{
    for (uint32_t m = 0u; m < 6u; ++m)
        if (sim_has_cleared_instance(sim, m, key)) return true;
    return false;
}

static bool map_object_is_door(const play_t *p, uint32_t map_id, uint64_t wid)
{
    return p && map_id < 6u && p->door_bits[map_id] && wid > 0u && wid < p->door_bit_count[map_id] &&
           ((p->door_bits[map_id][wid >> 3] & (1u << (wid & 7u))) != 0u);
}

static bool is_retail_actor_loaded(const div_world_sim_t *sim, uint64_t wid)
{
    for (uint32_t i = 0u; i < sim->entity_count; ++i) {
        const div_sim_entity_t *e = &sim->entities[i];
        if ((e->kind == DIV_ENT_NPC || e->kind == DIV_ENT_ENEMY) && e->world_instance_id == wid) return true;
    }
    return false;
}

static bool is_alias_loaded(const div_world_sim_t *sim, const div_story_alias_t *a)
{
    if (!sim->is_bd && (a->world_instance_id >> 32) == UINT64_C(0x52455400))
        return is_retail_actor_loaded(sim, a->world_instance_id);
    if (sim->current_map_or_act != a->map_id) return false;
    for (uint32_t i = 0u; i < sim->entity_count; ++i) {
        const div_sim_entity_t *e = &sim->entities[i];
        if ((e->kind == DIV_ENT_NPC || e->kind == DIV_ENT_ENEMY) &&
            same_pending_entity(sim->current_map_or_act, e->id, e->world_instance_id, e->npc_index,
                                a->map_id, a->entity_id, a->world_instance_id, a->npc_index)) return true;
    }
    return false;
}

static void add_loaded_index(uint32_t *out, uint32_t max_out, uint32_t *count, uint32_t idx)
{
    if (!out || !count) return;
    for (uint32_t i = 0u; i < *count; ++i) if (out[i] == idx) return;
    if (*count < max_out) out[(*count)++] = idx;
}

static bool agent_has_story_alias(const div_story_runtime_t *story, bool is_bd, uint32_t map_id, uint64_t wid)
{
    for (uint32_t i = 0u; i < story->alias_count; ++i) {
        const div_story_alias_t *a = &story->aliases[i];
        if (a->world_instance_id == wid && (a->map_id == map_id || (!is_bd && map_id == DIV_STORY_EFFECT_ANY_MAP))) return true;
    }
    return false;
}

static void emit_effect_target(bool is_bd, div_story_effect_target_t *out, uint32_t max_out,
                               uint32_t *total, uint32_t map_id, uint64_t wid)
{
    if (!wid || map_id > DIV_STORY_EFFECT_ANY_MAP || (is_bd && map_id == DIV_STORY_EFFECT_ANY_MAP)) return;
    for (uint32_t i = 0u; i < *total && i < max_out; ++i)
        if (out[i].map_id == map_id && out[i].world_instance_id == wid) return;
    if (*total < max_out) out[*total] = (div_story_effect_target_t){map_id, wid};
    ++*total;
}

static bool effect_instance_cleared(const div_world_sim_t *sim, uint32_t map_id, uint64_t wid)
{
    return map_id == DIV_STORY_EFFECT_ANY_MAP ? sim_has_cleared_instance_any_map(sim, wid) :
        sim_has_cleared_instance(sim, map_id, wid);
}

static bool alias_matches_effect_kind(const story_cb_ctx_t *ctx, const div_story_alias_t *a, uint8_t kind)
{
    if (kind == DIV_STORY_EFFECT_SET_ENEMY && (a->world_instance_id >> 32) == UINT64_C(0x52455400)) {
        const div_retail_world_pop_t *pop = (!ctx->sim->is_bd || a->map_id == ctx->sim->current_map_or_act)
            ? &ctx->p->retail_pop : (a->map_id >= 1u && a->map_id <= 5u ? &ctx->p->bd_act_pops[a->map_id] : NULL);
        uint32_t idx = (uint32_t)(a->world_instance_id & 0xFFFFFFFFu);
        if (pop && pop->agents && idx < pop->agent_count && pop->agents[idx].is_hostile) return false;
    }
    return true;
}

typedef struct {
    uint32_t count;
    bool is_unloaded;
    bool eligible;
    uint32_t loaded_idx, map_id;
    uint64_t wid;
} display_match_acc_t;

static void collect_pop_named_targets(const story_cb_ctx_t *ctx, const div_retail_world_pop_t *pop,
                                      uint32_t map_id, bool current, uint8_t kind, const char *name,
                                      div_story_effect_target_t *out, uint32_t max_out, uint32_t *total, bool *tier1_any)
{
    if (kind == DIV_STORY_EFFECT_OPEN_DOOR) {
        for (uint32_t i = 0u; i < pop->osiris_obj_count; ++i) {
            uint32_t id = pop->osiris_objs[i].object_id;
            const char *on = div_retail_world_pop_find_osiris_name(pop, id);
            if (!id || !on || !play_ci_eq(on, name)) continue;
            if (ctx->sim->is_bd) {
                if (!map_object_is_door(ctx->p, map_id, id)) continue;
                *tier1_any = true;
                bool loaded = false;
                if (current)
                    for (uint32_t j = 0u; j < ctx->sim->entity_count; ++j)
                        if (ctx->sim->entities[j].world_instance_id == id) { loaded = true; break; }
                if (loaded || sim_has_cleared_instance(ctx->sim, map_id, id)) continue;
                emit_effect_target(true, out, max_out, total, map_id, id);
            } else {
                uint32_t cur = ctx->sim->current_map_or_act;
                if (cur <= 4u && map_object_is_door(ctx->p, cur, id)) {
                    *tier1_any = true;
                    bool loaded = false;
                    for (uint32_t j = 0u; j < ctx->sim->entity_count; ++j)
                        if (ctx->sim->entities[j].world_instance_id == id) { loaded = true; break; }
                    if (!loaded && !sim_has_cleared_instance(ctx->sim, cur, id))
                        emit_effect_target(false, out, max_out, total, cur, id);
                } else {
                    uint32_t door_maps = 0u, target_m = 0u;
                    bool missing_bitset = (cur <= 4u && !ctx->p->door_bits[cur]);
                    for (uint32_t m = 0u; m <= 4u; ++m)
                        if (m != cur) {
                            if (!ctx->p->door_bits[m]) missing_bitset = true;
                            else if (map_object_is_door(ctx->p, m, id)) { ++door_maps; target_m = m; }
                        }
                    if (door_maps > 0u) *tier1_any = true;
                    if (!missing_bitset && door_maps == 1u && !sim_has_cleared_instance(ctx->sim, target_m, id))
                        emit_effect_target(false, out, max_out, total, target_m, id);
                }
            }
        }
        return;
    }
    for (uint32_t i = 0u; i < pop->agent_count; ++i) {
        const div_retail_agent_t *ag = &pop->agents[i];
        const char *disp = ag->display_name[0] ? ag->display_name : ag->unique_name;
        if (ag->is_hero || ag->is_dk || !disp[0] || strstr(disp, "Dummy") ||
            !ag->unique_name[0] || !play_ci_eq(ag->unique_name, name)) continue;
        uint64_t wid = (UINT64_C(0x52455400) << 32) | i;
        if (current && is_retail_actor_loaded(ctx->sim, wid)) continue;
        *tier1_any = true;
        if ((kind == DIV_STORY_EFFECT_RESURRECT || !effect_instance_cleared(ctx->sim, map_id, wid)) &&
            (kind != DIV_STORY_EFFECT_SET_ENEMY || !ag->is_hostile))
            emit_effect_target(ctx->sim->is_bd, out, max_out, total, map_id, wid);
    }
}

static void collect_pop_display_matches(const story_cb_ctx_t *ctx, const div_retail_world_pop_t *pop,
                                        uint32_t map_id, bool current, uint8_t kind, const char *name,
                                        display_match_acc_t *exact, display_match_acc_t *unique)
{
    for (uint32_t i = 0u; i < pop->agent_count; ++i) {
        const div_retail_agent_t *ag = &pop->agents[i];
        const char *disp = ag->display_name[0] ? ag->display_name : ag->unique_name;
        if (ag->is_hero || ag->is_dk || !disp[0] || strstr(disp, "Dummy")) continue;
        bool exact_name = play_ci_eq(disp, name);
        bool bound_name = strlen(disp) >= 3u && !play_ci_eq(disp, "NPC") && play_ci_boundary_match(name, disp);
        if (!exact_name && !bound_name) continue;
        uint64_t wid = (UINT64_C(0x52455400) << 32) | i;
        if ((current && is_retail_actor_loaded(ctx->sim, wid)) || (kind != DIV_STORY_EFFECT_RESURRECT && effect_instance_cleared(ctx->sim, map_id, wid))) continue;
        bool has_osiris = ag->unique_name[0] || agent_has_story_alias(ctx->story, ctx->sim->is_bd, map_id, wid);
        if (exact_name && !(is_qualified_osiris_id(name) && has_osiris)) {
            ++exact->count; exact->is_unloaded = true; exact->map_id = map_id; exact->wid = wid;
            exact->eligible = kind != DIV_STORY_EFFECT_SET_ENEMY || !ag->is_hostile;
        }
        if (!has_osiris && bound_name) {
            ++unique->count; unique->is_unloaded = true; unique->map_id = map_id; unique->wid = wid;
            unique->eligible = kind != DIV_STORY_EFFECT_SET_ENEMY || !ag->is_hostile;
        }
    }
}

/* Dynamic scene streaming names every door "Door", which the boundary pass skips;
 * generic unnamed doors are not queued out of range, so deferred streamed doors
 * match through retail_pop.osiris_objs verified against per-map door bitsets. */
/* For SetEnemy, all actors (friendly NPCs and already-hostile enemies) participate
 * in name resolution so addressing an already-hostile actor is a no-op rather than
 * falling through to an unrelated NPC; only friendly NPCs are mutated or queued. */
static uint32_t resolve_effect_targets(const story_cb_ctx_t *ctx, uint8_t kind, const char *target_name,
                                       uint32_t *out_loaded, uint32_t max_loaded, uint32_t *out_loaded_count,
                                       div_story_effect_target_t *out_unloaded, uint32_t max_unloaded)
{
    if (out_loaded_count) *out_loaded_count = 0u;
    if (!ctx || !ctx->p || !ctx->sim || !ctx->story || !target_name || !target_name[0] ||
        (!out_unloaded && max_unloaded)) return 0u;
    const div_world_sim_t *sim = ctx->sim;
    uint32_t total = 0u, cur = sim->current_map_or_act;
    bool tier1_any = false;
    for (uint32_t i = 0u; i < sim->entity_count; ++i) {
        const div_sim_entity_t *e = &sim->entities[i];
        if (kind == DIV_STORY_EFFECT_OPEN_DOOR ? e->kind != DIV_ENT_DOOR :
            (e->kind != DIV_ENT_NPC && e->kind != DIV_ENT_ENEMY)) continue;
        if (entity_matches_osiris_name(ctx, e, target_name)) {
            tier1_any = true;
            if (kind != DIV_STORY_EFFECT_SET_ENEMY || e->kind == DIV_ENT_NPC)
                add_loaded_index(out_loaded, max_loaded, out_loaded_count, i);
        }
    }
    if (!sim->is_bd || cur < 6u)
        collect_pop_named_targets(ctx, &ctx->p->retail_pop, sim->is_bd ? cur : DIV_STORY_EFFECT_ANY_MAP,
                                  true, kind, target_name, out_unloaded, max_unloaded, &total, &tier1_any);
    if (sim->is_bd) for (uint32_t m = 1u; m < 6u; ++m) if (m != cur)
        collect_pop_named_targets(ctx, &ctx->p->bd_act_pops[m], m, false, kind, target_name,
                                  out_unloaded, max_unloaded, &total, &tier1_any);
    if (kind != DIV_STORY_EFFECT_OPEN_DOOR) for (uint32_t i = 0u; i < ctx->story->alias_count; ++i) {
        const div_story_alias_t *a = &ctx->story->aliases[i];
        if (a->map_id >= 6u || !a->world_instance_id || !play_ci_eq(a->osiris_name, target_name)) continue;
        if (is_alias_loaded(sim, a)) continue;
        uint32_t emap = !sim->is_bd && (a->world_instance_id >> 32) == UINT64_C(0x52455400)
            ? DIV_STORY_EFFECT_ANY_MAP : a->map_id;
        tier1_any = true;
        if ((kind == DIV_STORY_EFFECT_RESURRECT || !effect_instance_cleared(sim, emap, a->world_instance_id)) && alias_matches_effect_kind(ctx, a, kind))
            emit_effect_target(sim->is_bd, out_unloaded, max_unloaded, &total, emap, a->world_instance_id);
    }
    if (tier1_any) return total;
    if (kind == DIV_STORY_EFFECT_OPEN_DOOR) {
        if (out_loaded && max_loaded > 0u && out_loaded_count)
            *out_loaded_count = match_story_entities(ctx, target_name, 1u << DIV_ENT_DOOR, "Door", 1u, false, out_loaded, max_loaded);
        return total;
    }
    display_match_acc_t cur_exact = {0}, cur_unique = {0}, other_exact = {0}, other_unique = {0};
    for (uint32_t i = 0u; i < sim->entity_count; ++i) {
        const div_sim_entity_t *e = &sim->entities[i];
        if (e->kind != DIV_ENT_NPC && e->kind != DIV_ENT_ENEMY) continue;
        const char *on = ctx_entity_osiris_name(ctx, e);
        bool has_osiris = on && on[0];
        if (e->name[0] && play_ci_eq(e->name, target_name) && !(is_qualified_osiris_id(target_name) && has_osiris)) {
            ++cur_exact.count; cur_exact.is_unloaded = false; cur_exact.loaded_idx = i;
            cur_exact.eligible = kind != DIV_STORY_EFFECT_SET_ENEMY || e->kind == DIV_ENT_NPC;
        }
        if (!has_osiris && strlen(e->name) >= 3u && !play_ci_eq(e->name, "NPC") && play_ci_boundary_match(target_name, e->name)) {
            ++cur_unique.count; cur_unique.is_unloaded = false; cur_unique.loaded_idx = i;
            cur_unique.eligible = kind != DIV_STORY_EFFECT_SET_ENEMY || e->kind == DIV_ENT_NPC;
        }
    }
    if (!sim->is_bd || cur < 6u)
        collect_pop_display_matches(ctx, &ctx->p->retail_pop, sim->is_bd ? cur : DIV_STORY_EFFECT_ANY_MAP,
                                    true, kind, target_name, &cur_exact, &cur_unique);
    if (sim->is_bd && cur_exact.count == 0u)
        for (uint32_t m = 1u; m < 6u; ++m) if (m != cur)
            collect_pop_display_matches(ctx, &ctx->p->bd_act_pops[m], m, false, kind, target_name, &other_exact, &other_unique);
    /* Match match_story_entities uniqueness semantics: ambiguous display names (count > 1) are intentionally skipped. */
    const display_match_acc_t *match = cur_exact.count > 0u ? (cur_exact.count == 1u ? &cur_exact : NULL) :
        other_exact.count > 0u ? (other_exact.count == 1u ? &other_exact : NULL) :
        cur_unique.count > 0u ? (cur_unique.count == 1u ? &cur_unique : NULL) :
        (other_unique.count == 1u ? &other_unique : NULL);
    if (match && match->eligible) {
        if (match->is_unloaded) emit_effect_target(sim->is_bd, out_unloaded, max_unloaded, &total, match->map_id, match->wid);
        else if (out_loaded && max_loaded > 0u && out_loaded_count) { out_loaded[0] = match->loaded_idx; *out_loaded_count = 1u; }
    }
    return total;
}

static uint32_t cb_story_collect_effect_targets(void *user, uint8_t kind, const char *name,
                                                 uint32_t *out_loaded_ids, uint32_t max_loaded_ids,
                                                 uint32_t *out_loaded_count,
                                                 div_story_effect_target_t *out_unloaded, uint32_t max_unloaded)
{
    story_cb_ctx_t *ctx = user;
    if (out_loaded_count) *out_loaded_count = 0u;
    if (!ctx || !ctx->sim) return 0u;
    uint32_t matched[DIV_SIM_MAX_ENTITIES], count = 0u;
    uint32_t total = resolve_effect_targets(ctx, kind, name, matched, DIV_SIM_MAX_ENTITIES, &count,
                                            out_unloaded, max_unloaded);
    if (out_loaded_count) *out_loaded_count = count;
    if (out_loaded_ids) {
        uint32_t copy = count < max_loaded_ids ? count : max_loaded_ids;
        for (uint32_t i = 0u; i < copy; ++i) out_loaded_ids[i] = ctx->sim->entities[matched[i]].id;
    }
    return total;
}

static void apply_effect_to_entity(div_sim_entity_t *e, uint8_t kind, int32_t value)
{
    switch (kind) {
    case DIV_STORY_EFFECT_SET_HP: e->max_hp = value; e->hp = value; break;
    case DIV_STORY_EFFECT_SET_ENEMY:
        if (e->kind == DIV_ENT_NPC) { e->kind = DIV_ENT_ENEMY; if (e->atk <= 0) e->atk = 8; e->aggro = true; } break;
    case DIV_STORY_EFFECT_OPEN_DOOR: e->open = true; e->lock_level = 0u; break;
    case DIV_STORY_EFFECT_SET_TRADER: e->is_merchant = true; break;
    case DIV_STORY_EFFECT_RESURRECT: if (!e->alive) { e->alive = true; e->hp = e->max_hp > 0 ? e->max_hp : 50; e->anim_state = DIV_ANIM_IDLE; e->anim_timer = 0.0f; } break;
    default: break;
    }
}

static void cb_story_open_loaded_door(void *user, const char *name)
{
    story_cb_ctx_t *ctx = user;
    uint32_t matched[DIV_SIM_MAX_ENTITIES];
    uint32_t count = match_story_entities(ctx, name, 1u << DIV_ENT_DOOR, "Door", 1u, false, matched, DIV_SIM_MAX_ENTITIES);
    for (uint32_t i = 0u; i < count; ++i) apply_effect_to_entity(&ctx->sim->entities[matched[i]], DIV_STORY_EFFECT_OPEN_DOOR, 0);
    if (count) ++ctx->callbacks_fired;
}

static void cb_story_apply_loaded_effect(void *user, uint8_t kind, const uint32_t *loaded_ids,
                                         uint32_t loaded_count, int32_t value)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !ctx->sim || !ctx->story || !loaded_ids || loaded_count == 0u ||
        kind < DIV_STORY_EFFECT_SET_HP || kind > DIV_STORY_EFFECT_RESURRECT ||
        (kind == DIV_STORY_EFFECT_SET_HP && value <= 0)) return;
    uint32_t applied = 0u;
    for (uint32_t i = 0u; i < loaded_count; ++i) {
        for (uint32_t j = 0u; j < ctx->sim->entity_count; ++j) {
            div_sim_entity_t *e = &ctx->sim->entities[j];
            if (e->id != loaded_ids[i]) continue;
            apply_effect_to_entity(e, kind, value);
            if (e->world_instance_id) {
                if (kind == DIV_STORY_EFFECT_RESURRECT)
                    (void)sim_remove_cleared_instance(ctx->sim, ctx->sim->current_map_or_act, e->world_instance_id);
                div_story_runtime_remove_pending_effect(ctx->story, ctx->sim->current_map_or_act, kind, e->world_instance_id);
                if (!ctx->sim->is_bd)
                    div_story_runtime_remove_pending_effect(ctx->story, DIV_STORY_EFFECT_ANY_MAP, kind, e->world_instance_id);
            }
            ++applied;
            break;
        }
    }
    if (applied) ++ctx->callbacks_fired;
}

static void apply_pending_story_effects(const play_t *p, div_world_sim_t *sim, div_story_runtime_t *story)
{
    uint32_t dst = 0u;
    for (uint32_t i = 0u; i < story->pending_effect_count; ++i) {
        div_story_pending_effect_t *e = &story->pending_effects[i];
        if (e->map_id == DIV_STORY_EFFECT_ANY_MAP && sim->is_bd) continue;
        if (e->map_id != DIV_STORY_EFFECT_ANY_MAP && e->map_id != sim->current_map_or_act) {
            story->pending_effects[dst++] = *e; continue;
        }
        bool found = false;
        if (e->kind == DIV_STORY_EFFECT_OPEN_DOOR) {
            for (uint32_t j = 0u; j < sim->entity_count; ++j) {
                div_sim_entity_t *ent = &sim->entities[j];
                if (ent->world_instance_id != e->world_instance_id) continue;
                if (ent->kind == DIV_ENT_DOOR) {
                    apply_effect_to_entity(ent, e->kind, e->value);
                    found = true; break;
                }
                if (e->map_id != DIV_STORY_EFFECT_ANY_MAP) {
                    found = true; break;
                }
            }
            if (!found && e->map_id == sim->current_map_or_act && e->map_id < 6u &&
                p->door_bits[e->map_id] && !map_object_is_door(p, e->map_id, e->world_instance_id)) continue;
            if (!found && e->map_id == DIV_STORY_EFFECT_ANY_MAP) {
                bool keep = false;
                for (uint32_t m = 0u; m <= 4u; ++m) {
                    if ((!p->door_bits[m] || map_object_is_door(p, m, e->world_instance_id)) &&
                        !sim_has_cleared_instance(sim, m, e->world_instance_id)) {
                        keep = true; break;
                    }
                }
                if (keep) story->pending_effects[dst++] = *e;
                continue;
            }
        } else {
            for (uint32_t j = 0u; j < sim->entity_count; ++j) {
                div_sim_entity_t *ent = &sim->entities[j];
                if ((ent->kind == DIV_ENT_NPC || ent->kind == DIV_ENT_ENEMY) && ent->world_instance_id == e->world_instance_id) {
                    apply_effect_to_entity(ent, e->kind, e->value); found = true; break;
                }
            }
        }
        if (found && e->kind == DIV_STORY_EFFECT_RESURRECT)
            (void)sim_remove_cleared_instance(sim, sim->current_map_or_act, e->world_instance_id);
        if (!found && (e->kind == DIV_STORY_EFFECT_RESURRECT || !effect_instance_cleared(sim, e->map_id, e->world_instance_id))) story->pending_effects[dst++] = *e;
    }
    story->pending_effect_count = dst;
}

static void cb_story_quest_update(void *user, const char *quest_name, int32_t status)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !quest_name || !quest_name[0]) return;
    uint8_t st = status >= 2 ? DIV_QUEST_COMPLETED : (status == 1 ? DIV_QUEST_ACTIVE : DIV_QUEST_INACTIVE);
    uint32_t exact_count = 0u, matched_id = 0u;
    for (uint32_t i = 0; i < ctx->story->all_quest_count; ++i) {
        if (!play_ci_eq(quest_name, ctx->story->all_quests[i].title)) continue;
        uint32_t id = ctx->story->all_quests[i].id;
        if (exact_count == 0u) { matched_id = id; exact_count = 1u; }
        else if (matched_id != id) { exact_count = 2u; }
    }
    for (uint32_t i = 0; i < ctx->story->quest_count; ++i) {
        if (!play_ci_eq(quest_name, ctx->story->quests[i].title)) continue;
        uint32_t id = ctx->story->quests[i].id;
        if (exact_count == 0u) { matched_id = id; exact_count = 1u; }
        else if (matched_id != id) { exact_count = 2u; }
    }
    if (exact_count == 1u) {
        for (uint32_t i = 0; i < ctx->story->all_quest_count; ++i)
            if (ctx->story->all_quests[i].id == matched_id) ctx->story->all_quests[i].state = st;
        for (uint32_t i = 0; i < ctx->story->quest_count; ++i)
            if (ctx->story->quests[i].id == matched_id) ctx->story->quests[i].state = st;
    } else if (exact_count == 0u) {
        uint32_t unique_count = 0u, matched_id = 0u;
        for (uint32_t i = 0; i < ctx->story->all_quest_count; ++i) {
            if (strlen(ctx->story->all_quests[i].title) < 3u ||
                !play_ci_boundary_match(quest_name, ctx->story->all_quests[i].title)) continue;
            uint32_t id = ctx->story->all_quests[i].id;
            if (unique_count == 0u) { matched_id = id; unique_count = 1u; }
            else if (matched_id != id) { unique_count = 2u; }
        }
        for (uint32_t i = 0; i < ctx->story->quest_count; ++i) {
            if (strlen(ctx->story->quests[i].title) < 3u ||
                !play_ci_boundary_match(quest_name, ctx->story->quests[i].title)) continue;
            uint32_t id = ctx->story->quests[i].id;
            if (unique_count == 0u) { matched_id = id; unique_count = 1u; }
            else if (matched_id != id) { unique_count = 2u; }
        }
        if (unique_count == 1u) {
            for (uint32_t i = 0; i < ctx->story->all_quest_count; ++i)
                if (ctx->story->all_quests[i].id == matched_id) ctx->story->all_quests[i].state = st;
            for (uint32_t i = 0; i < ctx->story->quest_count; ++i)
                if (ctx->story->quests[i].id == matched_id) ctx->story->quests[i].state = st;
        }
    }
    ++ctx->callbacks_fired;
}

static void cb_story_add_xp(void *user, int32_t xp)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !ctx->sim || xp <= 0) return;
    div_world_sim_add_xp(ctx->sim, xp);
    ++ctx->callbacks_fired;
}

static bool same_pending_entity(uint32_t a_map, uint32_t a_eid, uint64_t a_wid, uint32_t a_nidx,
                                uint32_t b_map, uint32_t b_eid, uint64_t b_wid, uint32_t b_nidx)
{
    return a_map == b_map &&
           (a_wid == 0u ? a_eid : 0u) == (b_wid == 0u ? b_eid : 0u) &&
           a_wid == b_wid && a_nidx == b_nidx;
}

static bool is_active_dialog_match(const play_t *p, const div_story_runtime_t *story, bool is_bd,
                                   uint32_t map_id, uint32_t eid, uint64_t wid,
                                   uint32_t nidx, const char *dlg_name)
{
    return p && p->active_dialog_open && dlg_name && dlg_name[0] &&
           p->active_dialog_request_name[0] &&
           play_ci_eq(div_story_runtime_canonical_dialog_name(story, is_bd, p->active_dialog_request_name),
                      div_story_runtime_canonical_dialog_name(story, is_bd, dlg_name)) &&
           same_pending_entity(p->active_dialog_map_id, p->active_dialog_entity_id,
                               p->active_dialog_world_instance_id, p->active_dialog_npc_index,
                               map_id, eid, wid, nidx);
}

static bool resolve_story_dialog_target(const story_cb_ctx_t *ctx,
                                        const char *npc_name,
                                        uint32_t *out_eid, uint64_t *out_wid, uint32_t *out_nidx,
                                        uint32_t *out_live_idx, const char **out_disp,
                                        bool *out_dead_or_hostile)
{
    if (out_dead_or_hostile) *out_dead_or_hostile = false;
    if (!ctx || !ctx->sim || !ctx->p || !npc_name || !npc_name[0]) return false;
    for (uint32_t pass = 0u; pass < 3u; ++pass) {
        uint32_t total_matches = 0u;
        uint32_t live_matches = 0u;
        for (uint32_t i = 0u; i < ctx->sim->entity_count; ++i) {
            const div_sim_entity_t *e = &ctx->sim->entities[i];
            if (pass > 0u && e->kind != DIV_ENT_NPC && e->kind != DIV_ENT_ENEMY) continue;
            const char *oname = ctx_entity_osiris_name(ctx, e);
            bool match = pass == 0u ? entity_matches_osiris_name(ctx, e, npc_name) :
                pass == 1u ? (e->name[0] && play_ci_eq(npc_name, e->name) &&
                              !(is_qualified_osiris_id(npc_name) && oname && oname[0])) :
                ((!oname || !oname[0]) && strlen(e->name) >= 3u && !play_ci_eq(e->name, "NPC") &&
                 play_ci_boundary_match(npc_name, e->name));
            if (!match) continue;
            ++total_matches;
            if (e->kind == DIV_ENT_NPC && e->alive) {
                ++live_matches;
                *out_eid = e->id; *out_wid = e->world_instance_id; *out_nidx = e->npc_index;
                *out_live_idx = i; *out_disp = e->name;
            }
        }
        if (total_matches > 0u) {
            if (live_matches == 0u && out_dead_or_hostile) *out_dead_or_hostile = true;
            return total_matches == 1u && live_matches == 1u;
        }
        if (pass == 0u) {
            for (uint32_t i = 0u; i < ctx->p->retail_pop.agent_count; ++i) {
                const div_retail_agent_t *ag = &ctx->p->retail_pop.agents[i];
                if (ag->unique_name[0] && play_ci_eq(npc_name, ag->unique_name)) {
                    uint32_t cur_map = ctx->sim->current_map_or_act;
                    uint64_t inst_id = (UINT64_C(0x52455400) << 32) | (uint64_t)i;
                    bool cleared = false;
                    if (cur_map < 6u) {
                        for (uint32_t j = 0u; j < ctx->sim->cleared_instance_count[cur_map]; ++j) {
                            if (ctx->sim->cleared_instances[cur_map][j] == inst_id) {
                                cleared = true;
                                break;
                            }
                        }
                    }
                    if ((ag->is_hostile || cleared) && out_dead_or_hostile) *out_dead_or_hostile = true;
                    return false;
                }
            }
            if (ctx->story) {
                for (uint32_t i = 0u; i < ctx->story->alias_count; ++i) {
                    if (play_ci_eq(npc_name, ctx->story->aliases[i].osiris_name))
                        return false;
                }
            }
        }
    }
    return false;
}

static void sync_default_dialog_alias(story_cb_ctx_t *ctx, const char *npc_name)
{
    uint32_t eid, nidx, live_idx;
    uint64_t wid;
    const char *disp;
    if (resolve_story_dialog_target(ctx, npc_name, &eid, &wid, &nidx, &live_idx, &disp, NULL)) {
        const char *on = live_idx < ctx->sim->entity_count ? ctx_entity_osiris_name(ctx, &ctx->sim->entities[live_idx]) : NULL;
        if ((!on || !on[0]) && (!disp || !disp[0] || !play_ci_eq(npc_name, disp))) {
            if (!div_story_runtime_set_alias(ctx->story, ctx->sim->current_map_or_act, eid, wid, nidx, npc_name))
                fprintf(stderr, "story alias storage failed for %s\n", npc_name);
        }
    }
}

static void cb_story_set_default_dialog(void *user, const char *npc_name, const char *dlg_name)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !npc_name || !npc_name[0] || !dlg_name || !dlg_name[0]) return;
    if (strlen(dlg_name) >= sizeof(((div_story_pending_dialog_t *)0)->dialog_name)) return;
    if (ctx->story && ctx->sim && (ctx->story->has_dd1_dialogs || ctx->story->all_bd_dialog_count > 0u) &&
        !div_story_runtime_dialog_defined(ctx->story, ctx->sim->is_bd, dlg_name))
        return;
    if (!div_osiris_rt_set_default_dialog(&ctx->story->osiris_rt, npc_name, dlg_name)) {
        fprintf(stderr, "osiris rt: failed to set default dialog for %s\n", npc_name);
        return;
    }
    sync_default_dialog_alias(ctx, npc_name);
    ++ctx->callbacks_fired;
}

static bool cb_story_resolve_dialog_target(void *user, const char *npc_name, const char *dlg_name,
                                           uint32_t *out_map_id, uint32_t *out_entity_id, uint64_t *out_world_instance_id,
                                           uint32_t *out_npc_index, bool *out_active, bool *out_needs_alias)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !npc_name || !npc_name[0] || !dlg_name || !dlg_name[0]) return false;
    if (strlen(npc_name) >= sizeof(((div_story_pending_dialog_t *)0)->npc_name) ||
        strlen(dlg_name) >= sizeof(((div_story_pending_dialog_t *)0)->dialog_name)) return false;
    if (ctx->story && ctx->sim && (ctx->story->has_dd1_dialogs || ctx->story->all_bd_dialog_count > 0u) &&
        !div_story_runtime_dialog_defined(ctx->story, ctx->sim->is_bd, dlg_name))
        return false;
    uint32_t eid = 0u, nidx = 0u, live_idx = UINT32_MAX;
    uint64_t wid = 0u;
    const char *disp = NULL;
    bool dead_or_hostile = false;
    if (!resolve_story_dialog_target(ctx, npc_name, &eid, &wid, &nidx, &live_idx, &disp, &dead_or_hostile)) {
        if (dead_or_hostile) {
            if (out_active) *out_active = true;
            if (out_needs_alias) *out_needs_alias = false;
            return true;
        }
        return false;
    }
    if (out_map_id) *out_map_id = ctx->sim->current_map_or_act;
    if (out_entity_id) *out_entity_id = eid;
    if (out_world_instance_id) *out_world_instance_id = wid;
    if (out_npc_index) *out_npc_index = nidx;
    if (out_active) *out_active = is_active_dialog_match(ctx->p, ctx->story,
                                                        ctx->sim ? ctx->sim->is_bd : false,
                                                        ctx->sim->current_map_or_act, eid, wid, nidx, dlg_name);
    if (out_needs_alias) {
        const char *on = live_idx < ctx->sim->entity_count ? ctx_entity_osiris_name(ctx, &ctx->sim->entities[live_idx]) : NULL;
        *out_needs_alias = ((!on || !on[0]) && (!disp || !disp[0] || !play_ci_eq(npc_name, disp)));
    }
    return true;
}

static void cb_story_start_dialog(void *user, const char *npc_name, const char *dlg_name)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !ctx->story || !ctx->sim || !npc_name || !npc_name[0] || !dlg_name || !dlg_name[0]) return;
    if (strlen(npc_name) >= sizeof(((div_story_pending_dialog_t *)0)->npc_name) ||
        strlen(dlg_name) >= sizeof(((div_story_pending_dialog_t *)0)->dialog_name)) return;
    if ((ctx->story->has_dd1_dialogs || ctx->story->all_bd_dialog_count > 0u) &&
        !div_story_runtime_dialog_defined(ctx->story, ctx->sim->is_bd, dlg_name))
        return;
    ++ctx->callbacks_fired;
}

static void cb_story_set_flag(void *user, const char *flag_name, int32_t val)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !flag_name || !flag_name[0]) return;
    if (!div_osiris_rt_set_flag(&ctx->story->osiris_rt, flag_name, val)) {
        fprintf(stderr, "osiris rt: failed to set flag %s\n", flag_name);
        return;
    }
    ++ctx->callbacks_fired;
}

static void cb_story_teleport(void *user, const char *target_name)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !target_name || !target_name[0] || !ctx->p) return;
    const div_location_entry_t *loc = div_locations_find(&ctx->p->retail_data.locations, target_name);
    if (loc && loc->x > 0 && loc->y > 0) {
        ctx->sim->x = (double)loc->x;
        ctx->sim->y = (double)loc->y;
        ctx->sim->dkx = ctx->sim->x - 32.0;
        ctx->sim->dky = ctx->sim->y;
        ctx->sim->path_len = ctx->sim->path_idx = 0u;
    }
    ++ctx->callbacks_fired;
}

static void cb_story_rete_action(void *user, const char *action_name)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !ctx->story || !ctx->story->has_story_db || !action_name || !action_name[0]) return;
    const div_osiris_story_db_t *db = &ctx->story->story_db;
    for (uint32_t i = 0; i < db->quest_event_count; ++i) {
        const div_osiris_quest_event_bind_t *q = &db->quest_events[i];
        if (q->event_name[0] && play_ci_eq(q->event_name, action_name))
            cb_story_quest_update(user, q->quest_name, q->status);
    }
}

static div_sim_entity_t *story_find_entity(story_cb_ctx_t *ctx, const char *name)
{
    if (!ctx || !ctx->sim || !name) return NULL;
    for (uint32_t i = 0; i < ctx->sim->entity_count; ++i) {
        div_sim_entity_t *e = &ctx->sim->entities[i];
        const char *on = ctx_entity_osiris_name(ctx, e);
        const char *alias = div_story_runtime_find_alias(ctx->story, ctx->sim->current_map_or_act, e->id, e->world_instance_id, e->npc_index);
        if (play_ci_eq(e->name, name) || (on && play_ci_eq(on, name)) || (alias && play_ci_eq(alias, name))) return e;
    }
    return NULL;
}

static int64_t story_item_quantity(const div_world_sim_t *sim, bool dk, const char *name)
{
    int64_t total = 0;
    uint32_t count = dk ? DIV_SIM_MAX_ITEMS : DIV_SIM_MAX_ITEMS + DIV_SIM_EXTRA_ITEMS;
    for (uint32_t i = 0; i < count; ++i) {
        const div_sim_item_t *it = dk ? &sim->dk_items[i] : i < DIV_SIM_MAX_ITEMS ? &sim->items[i] : &sim->extra_items[i - DIV_SIM_MAX_ITEMS];
        if (it->qty > 0 && !strcmp(it->name, name)) total += it->qty;
    }
    return total;
}

static void cb_give_item(void *user, const char *actor, const char *name, int32_t qty)
{
    story_cb_ctx_t *c = user;
    if (!c || !c->sim || !name || qty <= 0) return;
    bool dk = actor && (play_ci_eq(actor, "Death Knight") || play_ci_eq(actor, "DeathKnight") || play_ci_eq(actor, "DK"));
    bool hero = !actor || !actor[0] || play_ci_eq(actor, "Hero") || play_ci_eq(actor, "Player");
    if ((!hero && !dk) || (dk && (!c->sim->is_bd || !c->sim->dk_joined))) return;
    uint32_t kind = DIV_ITEM_MISC;
    if (play_ci_boundary_match(name, "key")) kind = DIV_ITEM_KEY;
    else if (play_ci_boundary_match(name, "pyramid")) kind = DIV_ITEM_PYRAMID;
    else if (play_ci_boundary_match(name, "potion")) kind = DIV_ITEM_POTION_HP;
    char stored_name[sizeof c->sim->items[0].name];
    snprintf(stored_name, sizeof stored_name, "%s", name);
    int64_t before = story_item_quantity(c->sim, dk, stored_name);
    uint32_t active = c->sim->party_active;
    c->sim->party_active = dk ? 1u : 0u;
    uint32_t saved_q = c->sim->item_queue_len;
    div_world_sim_add_item(c->sim, kind, name, qty, 20);
    c->sim->item_queue_len = saved_q;
    c->sim->party_active = active;
    if (story_item_quantity(c->sim, dk, stored_name) == before && c->p) {
        char toast[sizeof c->p->toast];
        snprintf(toast, sizeof toast, "Inventory full: %s", name);
        set_toast(c->p, toast);
    }
}
static void cb_take_item(void *user, const char *actor, const char *name, int32_t qty)
{
    story_cb_ctx_t *c = user;
    if (!c || !c->sim || !name || qty <= 0) return;
    bool dk = actor && (play_ci_eq(actor, "Death Knight") || play_ci_eq(actor, "DeathKnight") || play_ci_eq(actor, "DK"));
    bool hero = !actor || !actor[0] || play_ci_eq(actor, "Hero") || play_ci_eq(actor, "Player");
    if (!hero && !dk) return;
    uint32_t count = dk ? DIV_SIM_MAX_ITEMS : DIV_SIM_MAX_ITEMS + DIV_SIM_EXTRA_ITEMS;
    bool changed = false;
    for (uint32_t i = 0; i < count && qty > 0; ++i) {
        div_sim_item_t *it = dk ? &c->sim->dk_items[i] : i < DIV_SIM_MAX_ITEMS ? &c->sim->items[i] : &c->sim->extra_items[i - DIV_SIM_MAX_ITEMS];
        if (it->qty > 0 && play_ci_eq(it->name, name)) { int32_t n = it->qty < qty ? it->qty : qty; it->qty -= n; qty -= n; if (it->qty == 0) { drop_queued_item_slot(c->sim, dk, i); if (it->equipped) { it->equipped = false; changed = true; } } }
    }
    if (changed) div_world_sim_recalc_stats(c->sim);
}
static void cb_add_gold(void *user, int32_t amount)
{
    story_cb_ctx_t *c = user; if (!c || !c->sim) return;
    int64_t n = (int64_t)c->sim->hero.gold + amount;
    c->sim->hero.gold = (int32_t)(n < 0 ? 0 : n > 100000000 ? 100000000 : n);
}
static void cb_lock(void *user, const char *name, bool locked)
{ div_sim_entity_t *e = story_find_entity(user, name); if (e && (e->kind == DIV_ENT_DOOR || e->kind == DIV_ENT_CHEST)) e->lock_level = locked ? 1u : 0u; }
static void cb_close(void *user, const char *name)
{ div_sim_entity_t *e = story_find_entity(user, name); if (e && e->kind == DIV_ENT_DOOR) e->open = false; }
static div_story_callbacks_t make_story_cbs(void);
static void cb_kill(void *user, const char *name)
{
    story_cb_ctx_t *c = user; div_sim_entity_t *e = story_find_entity(c, name);
    if (!e || !e->alive) return;
    if (e->kind == DIV_ENT_ENEMY) div_world_sim_apply_enemy_damage(c->sim, c->story, e, e->hp > 0 ? e->hp : 1);
    else {
        e->hp = 0; e->alive = false; e->aggro = false;
        if (c->story) {
            const char *n = NULL;
            if (c->p && c->p->retail_pop.agents && e->npc_index < c->p->retail_pop.agent_count && c->p->retail_pop.agents[e->npc_index].unique_name[0]) n = c->p->retail_pop.agents[e->npc_index].unique_name;
            if (!n) n = div_story_runtime_find_alias(c->story, c->sim->current_map_or_act, 0, e->world_instance_id, e->npc_index);
            if (!n || !n[0]) n = e->name;
            div_story_runtime_on_enemy_killed(c->story, e->npc_index);
            div_story_callbacks_t cbs = make_story_cbs();
            (void)div_story_runtime_fire_event(c->story, DIV_OSI_EV_CHAR_DIED, n, (int32_t)e->npc_index, 0, &cbs, c);
        }
    }
}
static void cb_move(void *user, const char *name, const char *location)
{ story_cb_ctx_t *c = user; div_sim_entity_t *e = story_find_entity(c, name); if (!e || !c->p) return; const div_location_entry_t *l = div_locations_find(&c->p->retail_data.locations, location); if (l) { e->x = l->x; e->y = l->y; } }
static void cb_destroy(void *user, const char *name)
{
    div_sim_entity_t *e = story_find_entity(user, name);
    if (!e) return;
    e->alive = false;
    e->looted = true;
    if (e->kind == DIV_ENT_DOOR) { e->open = true; e->lock_level = 0u; }
}
static void cb_party(void *user, const char *name, bool joined)
{ story_cb_ctx_t *c = user; if (!c || !c->sim || !name) return; if (play_ci_eq(name, "Death Knight") || play_ci_eq(name, "DeathKnight") || play_ci_eq(name, "DK")) { if (joined && !c->sim->dk_joined) { c->sim->dkx = c->sim->x - 32.0; c->sim->dky = c->sim->y; } if (!joined && c->sim->party_active) div_world_sim_set_party_active(c->sim, 0u); c->sim->dk_joined = joined; } }
static void cb_reputation(void *user, int32_t amount, bool delta)
{ story_cb_ctx_t *c = user; if (!c || !c->p) return; int64_t n = (delta ? (int64_t)c->p->reputation : 0) + amount; c->p->reputation = (int32_t)(n < -100 ? -100 : n > 100 ? 100 : n); }
static void cb_trade(void *user, const char *name)
{ story_cb_ctx_t *c = user; div_sim_entity_t *e = story_find_entity(c, name); if (e && e->is_merchant && c->p && div_world_sim_select_merchant(c->sim, (uint64_t)(e->world_instance_id ? e->world_instance_id : e->id), e->name)) { snprintf(c->p->active_merchant, sizeof c->p->active_merchant, "%s", e->name); div_retail_ui_set_screen(&c->p->retail_ui, DIV_UI_SCREEN_TRADE); } }
static void cb_map(void *user, uint32_t map)
{ story_cb_ctx_t *c = user; if (c && c->sim) { c->sim->map_transition_pending = true; c->sim->pending_target_map = map; c->sim->pending_target_tx = 0; c->sim->pending_target_ty = 0; } }
static void cb_hp(void *user, const char *name, int32_t hp)
{ div_sim_entity_t *e = story_find_entity(user, name); if (e) { e->hp = hp < 0 ? 0 : hp > e->max_hp ? e->max_hp : hp; e->alive = e->hp > 0; } }
static void cb_enemy(void *user, const char *name, const char *alignment)
{
    div_sim_entity_t *e = story_find_entity(user, name);
    if (!e) return;
    if (alignment && (play_ci_eq(alignment, "friendly") || play_ci_eq(alignment, "ally") ||
                      play_ci_eq(alignment, "neutral") || play_ci_eq(alignment, "good") ||
                      play_ci_eq(alignment, "peaceful"))) { e->kind = DIV_ENT_NPC; e->aggro = false; }
    else if (!alignment || !alignment[0] || play_ci_eq(alignment, "enemy") ||
             play_ci_eq(alignment, "hostile") || play_ci_eq(alignment, "evil") ||
             play_ci_eq(alignment, "aggressive") || play_ci_eq(alignment, "bad")) {
        e->kind = DIV_ENT_ENEMY; e->aggro = true;
    }
}


static div_osi_query_res_t cb_story_builtin_query(void *user, const char *name,
                                                  const div_osi_rt_val_t *args, uint8_t argc,
                                                  div_osi_rt_val_t *out_args, uint8_t *out_argc)
{
    const story_cb_ctx_t *ctx = (const story_cb_ctx_t *)user;
    if (!ctx || !name || !out_args || !out_argc || (argc && !args)) return DIV_OSI_Q_UNKNOWN;
    uint8_t cap = *out_argc; *out_argc = 0u;
    if (ctx->sim && (play_ci_eq(name, "GetGold") || play_ci_eq(name, "CharacterGetGold"))) {
        if (!cap) return DIV_OSI_Q_UNKNOWN;
        out_args[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = ctx->sim->hero.gold }; *out_argc = 1u; return DIV_OSI_Q_TRUE;
    }
    if (ctx->sim && argc && args[argc-1u].kind == DIV_OSI_VAL_STR) {
        const char *target = args[argc-1u].str;
        if (play_ci_eq(name, "ItemInInventory") || play_ci_eq(name, "HasItem") || play_ci_eq(name, "CharacterHasItem")) {
            bool hero = true, dk = ctx->sim->is_bd && ctx->sim->dk_joined;
            if (argc >= 2u && args[0].kind == DIV_OSI_VAL_STR) {
                const char *actor = args[0].str;
                hero = play_ci_eq(actor, "Hero") || play_ci_eq(actor, "Player");
                dk = dk && (play_ci_eq(actor, "Death Knight") || play_ci_eq(actor, "DeathKnight") || play_ci_eq(actor, "DK"));
            }
            for (uint32_t i = 0; i < DIV_SIM_MAX_ITEMS + DIV_SIM_EXTRA_ITEMS + DIV_SIM_MAX_ITEMS; ++i) {
                if (i < DIV_SIM_MAX_ITEMS + DIV_SIM_EXTRA_ITEMS ? !hero : !dk) continue;
                const div_sim_item_t *it = i < DIV_SIM_MAX_ITEMS ? &ctx->sim->items[i] : i < DIV_SIM_MAX_ITEMS + DIV_SIM_EXTRA_ITEMS ? &ctx->sim->extra_items[i-DIV_SIM_MAX_ITEMS] : &ctx->sim->dk_items[i-DIV_SIM_MAX_ITEMS-DIV_SIM_EXTRA_ITEMS];
                if (it->qty > 0 && play_ci_eq(it->name, target)) return DIV_OSI_Q_TRUE;
            }
            return DIV_OSI_Q_FALSE;
        }
        if (play_ci_eq(name, "GetQuestStatus") && ctx->story) {
            for (uint32_t i = 0; i < div_story_runtime_journal_count(ctx->story); ++i) {
                const div_story_quest_t *q = div_story_runtime_journal_get(ctx->story, i);
                if (q && play_ci_eq(q->title, target)) { if (!cap) return DIV_OSI_Q_UNKNOWN; out_args[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = q->state }; *out_argc = 1u; return DIV_OSI_Q_TRUE; }
            }
            return DIV_OSI_Q_FALSE;
        }
        if ((play_ci_eq(name, "GetRegion") || play_ci_eq(name, "CharacterInRegion")) && ctx->p) {
            double x = ctx->sim->x, y = ctx->sim->y;
            if (argc >= 2u && args[0].kind == DIV_OSI_VAL_STR) {
                const char *actor = args[0].str;
                if (play_ci_eq(actor, "Death Knight") || play_ci_eq(actor, "DeathKnight") || play_ci_eq(actor, "DK")) {
                    if (!ctx->sim->is_bd || !ctx->sim->dk_joined) return DIV_OSI_Q_FALSE;
                    x = ctx->sim->dkx; y = ctx->sim->dky;
                } else if (!play_ci_eq(actor, "Hero") && !play_ci_eq(actor, "Player")) {
                    div_sim_entity_t *e = story_find_entity((story_cb_ctx_t *)ctx, actor);
                    if (!e) return DIV_OSI_Q_FALSE;
                    x = e->x; y = e->y;
                }
            }
            const div_region_entry_t *r = div_regions_find_at(&ctx->p->retail_data.regions, (int32_t)x, (int32_t)y);
            return r && play_ci_eq(r->name, target) ? DIV_OSI_Q_TRUE : DIV_OSI_Q_FALSE;
        }
        div_sim_entity_t *e = story_find_entity((story_cb_ctx_t *)ctx, target);
        if (play_ci_eq(name, "CharacterIsDead") || play_ci_eq(name, "IsDead")) {
            if (e) return !e->alive ? DIV_OSI_Q_TRUE : DIV_OSI_Q_FALSE;
            uint32_t map = ctx->sim->current_map_or_act;
            if (ctx->p && ctx->p->retail_pop.agents && map < 6u) {
                for (uint32_t i = 0; i < ctx->p->retail_pop.agent_count; ++i) {
                    const div_retail_agent_t *a = &ctx->p->retail_pop.agents[i];
                    if (!play_ci_eq(a->unique_name, target) && !play_ci_eq(a->display_name, target)) continue;
                    uint64_t id = (UINT64_C(0x52455400) << 32) | i;
                    for (uint32_t j = 0; j < ctx->sim->cleared_instance_count[map]; ++j)
                        if (ctx->sim->cleared_instances[map][j] == id) return DIV_OSI_Q_TRUE;
                }
            }
            return DIV_OSI_Q_FALSE;
        }
        if (play_ci_eq(name, "CharacterIsEnemy")) return e && e->kind == DIV_ENT_ENEMY ? DIV_OSI_Q_TRUE : DIV_OSI_Q_FALSE;
        if (play_ci_eq(name, "ObjectIsOpen") || play_ci_eq(name, "IsOpen")) return e && (e->kind == DIV_ENT_DOOR || e->kind == DIV_ENT_CHEST || e->kind == DIV_ENT_LEVER) && e->open ? DIV_OSI_Q_TRUE : DIV_OSI_Q_FALSE;
        if (play_ci_eq(name, "GetDistance") || play_ci_eq(name, "CharacterDistance")) {
            if (!e || !cap) return DIV_OSI_Q_UNKNOWN;
            double d = hypot(e->x - ctx->sim->x, e->y - ctx->sim->y);
            out_args[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = d > INT32_MAX ? INT32_MAX : (int32_t)d }; *out_argc = 1u; return DIV_OSI_Q_TRUE;
        }
    }
    if (play_ci_eq(name, "Time")) {
        if (!ctx->sim || cap < 3u) return DIV_OSI_Q_UNKNOWN;
        double seconds = isfinite(ctx->sim->anim_time) ? fmod((double)ctx->sim->anim_time, 86400.0) : 0.0;
        if (seconds < 0.0) seconds += 86400.0;
        int32_t t = (int32_t)seconds;
        out_args[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = t / 3600 };
        out_args[1] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = (t / 60) % 60 };
        out_args[2] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = t % 60 };
        *out_argc = 3u;
        return DIV_OSI_Q_TRUE;
    }
    if (play_ci_eq(name, "GlobalGetFlag") || play_ci_eq(name, "GetFlag")) {
        int32_t val;
        if (!ctx->story || argc < 1u || cap < 1u) return DIV_OSI_Q_UNKNOWN;
        bool found;
        if (args[0].kind == DIV_OSI_VAL_STR)
            found = div_osiris_rt_get_flag(&ctx->story->osiris_rt, args[0].str, &val);
        else if (args[0].kind == DIV_OSI_RT_VAL_DIGEST)
            found = div_osiris_rt_get_flag_digest(&ctx->story->osiris_rt, args[0].digest, args[0].digest_len, &val);
        else return DIV_OSI_Q_UNKNOWN;
        if (!found) return DIV_OSI_Q_FALSE;
        out_args[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = val };
        *out_argc = 1u;
        return DIV_OSI_Q_TRUE;
    }
    if (play_ci_eq(name, "CharacterGetLevel") || play_ci_eq(name, "CharacterLevel") ||
        play_ci_eq(name, "CharacterGetHitpointsPercentage") || play_ci_eq(name, "IsPlayer") ||
        play_ci_eq(name, "IsPartyMember")) {
        if (!ctx->sim || argc < 1u || args[0].kind != DIV_OSI_VAL_STR) return DIV_OSI_Q_UNKNOWN;
        bool dk = play_ci_eq(args[0].str, "Death Knight") || play_ci_eq(args[0].str, "DeathKnight") ||
                  play_ci_eq(args[0].str, "DK");
        bool hero = play_ci_eq(args[0].str, "Hero") || play_ci_eq(args[0].str, "Player") ||
                    play_ci_eq(args[0].str, "Marked One");
        bool member = hero || (dk && ctx->sim->dk_joined);
        if (play_ci_eq(name, "IsPlayer") || play_ci_eq(name, "IsPartyMember"))
            return member ? DIV_OSI_Q_TRUE : DIV_OSI_Q_FALSE;
        if (cap < 1u || !member) return DIV_OSI_Q_UNKNOWN;
        int32_t value = dk ? ctx->sim->dk_hero.level : ctx->sim->hero.level;
        if (play_ci_eq(name, "CharacterGetHitpointsPercentage")) {
            int32_t hp = dk ? ctx->sim->dk_hero.hp : ctx->sim->hero.hp;
            int32_t max_hp = dk ? ctx->sim->dk_hero.max_hp : ctx->sim->hero.max_hp;
            value = max_hp > 0 ? (int32_t)(((int64_t)hp * 100) / max_hp) : 0;
        }
        out_args[0] = (div_osi_rt_val_t){ .kind = DIV_OSI_VAL_INT, .i32 = value };
        *out_argc = 1u;
        return DIV_OSI_Q_TRUE;
    }
    return DIV_OSI_Q_UNKNOWN;
}

static void cb_story_play_movie(void *user, const char *movie_name)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !ctx->p || !movie_name || ctx->p->headless) return;
    char resolved[2048];
    if (cutscene_path(ctx->p->data_dir, movie_name, resolved, sizeof resolved)) {
        (void)play_cutscene_in_game(ctx->p, ctx->p->data_dir, movie_name, ctx->p->headless);
        return;
    }
    char path[1024];
    int n = snprintf(path, sizeof path, "static/%s", movie_name);
    if (n >= 0 && (size_t)n < sizeof path)
        (void)play_cutscene_in_game(ctx->p, ctx->p->data_dir, path, ctx->p->headless);
}

static void cb_story_play_sound(void *user, const char *sound_name)
{
    story_cb_ctx_t *ctx = user;
    if (!ctx || !ctx->p || !sound_name) return;
    int32_t index = div_cmp_find_by_name(&ctx->p->audio.sound_archive, sound_name);
    if (index >= 0) (void)div_live_audio_play_sound_cue(&ctx->p->audio, (uint32_t)index, 0.4f);
}

static div_story_callbacks_t make_story_cbs(void)
{
    return (div_story_callbacks_t){
        .on_play_movie = cb_story_play_movie,
        .on_play_sound = cb_story_play_sound,
        .on_apply_loaded_effect = cb_story_apply_loaded_effect,
        .on_quest_update = cb_story_quest_update,
        .on_add_xp = cb_story_add_xp,
        .on_teleport = cb_story_teleport,
        .on_resolve_dialog_target = cb_story_resolve_dialog_target,
        .on_start_dialog = cb_story_start_dialog,
        .on_set_default_dialog = cb_story_set_default_dialog,
        .on_collect_effect_targets = cb_story_collect_effect_targets,
        .on_open_loaded_door = cb_story_open_loaded_door,
        .on_set_flag = cb_story_set_flag,
        .on_rete_action = cb_story_rete_action,
        .on_give_item = cb_give_item, .on_take_item = cb_take_item, .on_add_gold = cb_add_gold,
        .on_lock_door = cb_lock, .on_close_door = cb_close, .on_kill_actor = cb_kill,
        .on_move_actor = cb_move, .on_destroy_object = cb_destroy, .on_party_change = cb_party,
        .on_set_reputation = cb_reputation, .on_open_trade = cb_trade, .on_change_map = cb_map,
        .on_set_hp = cb_hp, .on_set_enemy = cb_enemy,
        .on_builtin_query = cb_story_builtin_query
    };
}

static void fire_dialog_ended(play_t *p, div_world_sim_t *sim, div_story_runtime_t *story,
                              const char *speaker, uint32_t npc)
{
    if (!p || !sim || !story || !speaker || !speaker[0]) return;
    story_cb_ctx_t sctx = {p, sim, story, 0};
    div_story_callbacks_t cbs = make_story_cbs();
    (void)div_story_runtime_fire_event(story, DIV_OSI_EV_DIALOG_ENDED, speaker, (int32_t)npc, 0, &cbs, &sctx);
}

static void sync_paused(play_t *p, div_world_sim_t *sim)
{
    p->paused=sim->paused;
    p->sb.paused=sim->paused;
}
static void choose_dialog(play_t *p, div_world_sim_t *sim, div_story_runtime_t *story,
                          bool bd, uint32_t npc, uint32_t *stage,
                          div_story_dialog_t *dlg, uint32_t choice)
{
    if (choice>=dlg->choice_count) return;
    const div_story_dialog_choice_t *ch=&dlg->choices[choice];
    uint8_t effect=ch->effect; char msg[128]={0};
    uint32_t before_done = div_story_runtime_completed_count(story);
    if (div_story_runtime_choose(story,ch,msg,sizeof msg)!=DIV_OK) return;
    if (msg[0]) set_toast(p,msg);
    switch (effect) {
    case DIV_DLG_EFF_HEAL: sim->hero.hp=sim->hero.max_hp; sim->hero.mp=sim->hero.max_mp; break;
    case DIV_DLG_EFF_GIVE_POTION: div_world_sim_add_item(sim,DIV_ITEM_POTION_HP,"Health Potion",1,45); break;
    case DIV_DLG_EFF_UNLOCK_DK:
        if (!sim->dk_joined) {
            sim->dk_joined = true;
            sim->dkx = sim->x + 72;
            sim->dky = sim->y + 8;
        }
        break;
    case DIV_DLG_EFF_COMPLETE_QUEST:
        if (div_story_runtime_completed_count(story) > before_done) {
            div_world_sim_add_xp(sim, 60);
            div_world_sim_add_popup(sim, sim->x, sim->y - 36, 0xffe060u, "+60 XP");
        }
        break;
    case DIV_DLG_EFF_NEXT:
        if (!ch->is_page_turn) {
            if (p->dlg_history_count < 32u) snprintf(p->dlg_history[p->dlg_history_count++], 128, "%.40s: %.80s", dlg->speaker, dlg->body);
            else {
                for (uint32_t h = 1; h < 32u; ++h) memcpy(p->dlg_history[h - 1], p->dlg_history[h], 128);
                snprintf(p->dlg_history[31], 128, "%.40s: %.80s", dlg->speaker, dlg->body);
            }
        }
        *stage=ch->next_stage;
        if (!p->active_dialog_name[0] ||
            !div_story_runtime_build_dialog_by_name(story, bd, p->active_dialog_name, *stage, dlg))
            div_story_runtime_build_dialog_for_npc(story, bd, p->active_dialog_npc_name, npc, *stage, dlg);
        snprintf(p->active_dialog_speaker, sizeof(p->active_dialog_speaker), "%s", dlg->speaker);
        return;
    default: break;
    }
    close_modal(p, sim, story);
}
static float sfx_gain(const play_t *p, float base);
static void prune_active_dialog_from_pending(play_t *p, div_world_sim_t *sim, div_story_runtime_t *story, bool bd)
{
    if (!p || !sim || !story || !p->active_dialog_open || story->pending_dialog_count == 0u) return;
    bool has_catalog = (story->has_dd1_dialogs || story->all_bd_dialog_count > 0u);
    story_cb_ctx_t rctx = {p, sim, story, 0};
    uint32_t w = 0u;
    for (uint32_t i = 0u; i < story->pending_dialog_count; ++i) {
        const div_story_pending_dialog_t *e = &story->pending_dialogs[i];
        uint32_t emap = e->map_id, enidx = e->npc_index;
        uint32_t eeid = e->entity_id;
        uint64_t ewid = e->world_instance_id;
        bool was_unres = (ewid == 0u && enidx == DIV_STORY_PENDING_UNRESOLVED_NPC);
        bool resolved = !was_unres;
        if (!resolved) {
            uint32_t reid = 0u, rlive = UINT32_MAX;
            const char *rdisp = NULL;
            if (resolve_story_dialog_target(&rctx, e->npc_name, &reid, &ewid, &enidx, &rlive, &rdisp, NULL)) {
                emap = sim->current_map_or_act;
                eeid = reid;
                resolved = true;
            }
        }
        bool match = false;
        if (resolved && same_pending_entity(p->active_dialog_map_id, p->active_dialog_entity_id,
                                            p->active_dialog_world_instance_id, p->active_dialog_npc_index,
                                            emap, eeid, ewid, enidx)) {
            if (!has_catalog) {
                if (e->dialog_name[0])
                    match = is_active_dialog_match(p, story, bd, emap, eeid, ewid, enidx, e->dialog_name);
                else
                    match = !p->active_dialog_request_name[0];
            } else {
                char resolved_def[64] = {0};
                const char *ec = NULL;
                if (e->dialog_name[0]) {
                    ec = div_story_runtime_canonical_dialog_name(story, bd, e->dialog_name);
                } else if (div_story_runtime_resolve_npc_dialog_name(story, bd, e->npc_name, enidx,
                                                                     resolved_def, sizeof(resolved_def))) {
                    ec = div_story_runtime_canonical_dialog_name(story, bd, resolved_def);
                }
                if (ec && ec[0]) {
                    match = is_active_dialog_match(p, story, bd, emap, eeid, ewid, enidx, ec) ||
                            (p->active_dialog_name[0] &&
                             play_ci_eq(div_story_runtime_canonical_dialog_name(story, bd, p->active_dialog_name), ec));
                } else {
                    match = !p->active_dialog_name[0] && !p->active_dialog_request_name[0];
                }
            }
        }
        if (match) {
            if (was_unres) sync_default_dialog_alias(&rctx, e->npc_name);
            continue;
        }
        if (w != i) story->pending_dialogs[w] = *e;
        ++w;
    }
    if (w != story->pending_dialog_count) {
        story->pending_dialog_count = w;
        ++story->pending_dialog_gen;
    }
}

static void interact(play_t *p, div_world_sim_t *sim, div_story_runtime_t *story,
                     bool bd, uint32_t id, uint32_t *npc, uint32_t *stage, div_story_dialog_t *dlg)
{
    bool dialog=false; char msg[128]={0};
    if (div_world_sim_interact_entity(sim,story,id,&dialog,npc,msg,sizeof msg)) {
        if (msg[0]) set_toast(p,msg);
        div_sfx_event_t ev = DIV_SFX_UI_CLICK;
        for (uint32_t i = 0; i < sim->entity_count; ++i) if (sim->entities[i].id == id) {
            uint32_t kind = sim->entities[i].kind;
            if (kind == DIV_ENT_DOOR) ev = DIV_SFX_DOOR;
            else if (kind == DIV_ENT_CHEST) ev = DIV_SFX_CHEST;
            else if (kind == DIV_ENT_LOOT) ev = DIV_SFX_PICKUP;
            break;
        }
        div_live_audio_play_event(&p->audio, ev, sfx_gain(p,0.4f));

        if (dialog) {
            uint32_t eid = 0u, nidx = 0u;
            uint64_t wid = 0u;
            p->active_dialog_open = false;
            p->active_dialog_request_name[0] = '\0';
            *stage=0;
            story->bd_choice_page=0;
            p->dlg_history_count=0;
            p->active_dialog_npc_name[0]='\0';
            p->active_dialog_name[0]='\0';
            for (uint32_t i=0;i<sim->entity_count;i++) {
                if (sim->entities[i].id==id) {
                    eid = sim->entities[i].id;
                    wid = sim->entities[i].world_instance_id;
                    nidx = sim->entities[i].npc_index;
                    resolve_npc_dialog_name(p, sim, story, bd, &sim->entities[i],
                                            p->active_dialog_npc_name, sizeof(p->active_dialog_npc_name));
                    break;
                }
            }
            div_story_runtime_build_dialog_for_npc(story,bd,p->active_dialog_npc_name,*npc,*stage,dlg);
            if (story->current_dialog_name[0]) {
                snprintf(p->active_dialog_name, sizeof(p->active_dialog_name), "%s", story->current_dialog_name);
                snprintf(p->active_dialog_request_name, sizeof(p->active_dialog_request_name), "%s", story->current_dialog_name);
            }
            p->active_dialog_open = true;
            p->active_dialog_map_id = sim->current_map_or_act;
            snprintf(p->active_dialog_speaker, sizeof(p->active_dialog_speaker), "%s", dlg->speaker);
            p->active_dialog_entity_id = eid;
            p->active_dialog_world_instance_id = wid;
            p->active_dialog_npc_index = nidx;
            story_cb_ctx_t sctx = {p, sim, story, 0};
            div_story_callbacks_t cbs = make_story_cbs();
            (void)div_story_runtime_fire_event(story, DIV_OSI_EV_DIALOG_STARTED, dlg->speaker, (int32_t)*npc, 0, &cbs, &sctx);
            open_modal(p,5);
            if (p->modal == 5 && p->active_dialog_open) prune_active_dialog_from_pending(p, sim, story, bd);
            if (p->modal != 5) { p->active_dialog_open = false; p->active_dialog_speaker[0] = '\0'; }
        } else {
            story_cb_ctx_t sctx = {p, sim, story, 0};
            div_story_callbacks_t cbs = make_story_cbs();
            const char *object_name = "object";
            for (uint32_t i = 0; i < sim->entity_count; ++i) if (sim->entities[i].id == id) { const char *n = ctx_entity_osiris_name(&sctx, &sim->entities[i]); if (!n || !n[0]) n = div_story_runtime_find_alias(story, sim->current_map_or_act, id, sim->entities[i].world_instance_id, sim->entities[i].npc_index); object_name = n && n[0] ? n : sim->entities[i].name; break; }
            (void)div_story_runtime_fire_event(story, DIV_OSI_EV_OBJECT_USED, object_name, (int32_t)id, 0, &cbs, &sctx);
        }
    }
}

typedef struct { double x, y; int kind; uint32_t entity_idx; } bd_draw_item_t;
typedef struct {
    play_t *p; const div_world_sim_t *sim; const coop_state_t *coop;
    const char *data_dir; bd_draw_item_t *items; size_t item_count;
} bd_actor_draw_ctx_t;

static void scan_hero_gear(const div_world_sim_t *s, uint8_t *out_weapon, uint8_t *out_armor, bool *out_shield)
{
    uint8_t weapon = 0, armor = 0;
    bool shield = false;
    for (uint32_t i = 0; i < s->item_count && i < DIV_SIM_MAX_ITEMS; ++i) {
        const div_sim_item_t *v = &s->items[i];
        if (!v->equipped) continue;
        char name[sizeof v->name]; size_t j = 0;
        for (; j + 1 < sizeof name && v->name[j]; ++j) name[j] = (char)tolower((unsigned char)v->name[j]);
        name[j] = '\0';
        if (v->kind == DIV_ITEM_WEAPON) {
            weapon = s->item_ext[i].weapon_class;
            if (weapon == DIV_WPN_UNARMED) {
                if (strstr(name,"crossbow")) weapon = DIV_WPN_CROSSBOW;
                else if (strstr(name,"bow")) weapon = DIV_WPN_BOW;
                else if (strstr(name,"staff") || strstr(name,"wand")) weapon = DIV_WPN_STAFF;
                else if (strstr(name,"spear") || strstr(name,"halberd")) weapon = DIV_WPN_SPEAR;
                else if (strstr(name,"axe")) weapon = DIV_WPN_AXE;
                else if (strstr(name,"dagger")) weapon = DIV_WPN_DAGGER;
                else if (strstr(name,"club") || strstr(name,"hammer")) weapon = DIV_WPN_CLUB;
                else if (strstr(name,"sword")) weapon = DIV_WPN_SWORD;
            }
        }
        if (strstr(name,"plate") || strstr(name,"mail") || strstr(name,"chain")) armor = 2;
        else if (armor < 1 && (strstr(name,"armor") || strstr(name,"leather") || strstr(name,"tunic"))) armor = 1;
        if (strstr(name,"shield") || strstr(name,"buckler")) shield = true;
    }
    *out_weapon = weapon;
    *out_armor = armor;
    *out_shield = shield;
}

static void bd_actor_draw_cb(void *user, int64_t actor_idx, uint8_t *fb, uint32_t w, uint32_t h, size_t stride, int64_t camx, int64_t camy)
{
    bd_actor_draw_ctx_t *c = user;
    if (actor_idx < 0 || (uint64_t)actor_idx >= c->item_count) return;
    const bd_draw_item_t *it = &c->items[actor_idx];
    const div_world_sim_t *s = c->sim;
    float x = (float)(it->x-camx), y = (float)(it->y-camy);
    const div_height_map_t *hm = &c->p->retail_gfx.heightmap;
    int64_t tx = (int64_t)floor(it->x/64.0), ty = (int64_t)floor(it->y/64.0);
    if (c->p->retail_gfx.has_heightmap && hm->elev && tx >= 0 && ty >= 0 && (uint64_t)tx < hm->width && (uint64_t)ty < hm->height)
        y += fmaxf(-24.0f, fminf(24.0f, -(float)hm->elev[(size_t)ty*hm->width+(size_t)tx]*0.5f));
    if (it->kind == 5) {
        (void)div_bd_render_real_actor_gear(c->data_dir, fb, w, h, stride, x, y,
            0.59f, 1.5707963267948966f, "Artwork/Hero/Still_X.gr2", c->p->dk_anim_clock,
            true, false, 2u, DIV_WPN_SWORD, false, 0x30b850u, c->p->hd2d);
    } else if (it->kind == 0 || it->kind == 1 || it->kind == 3) {
        bool dk = it->kind == 1, hero = it->kind == 0;
        bool female = hero && (c->p->retail_ui.preset_look_idx & 1u) != 0u;
        uint8_t weapon = dk ? DIV_WPN_SWORD : 0u, armor = dk ? 2u : 0u;
        bool shield = false;
        if (hero) scan_hero_gear(s, &weapon, &armor, &shield);
        uint8_t state = hero ? s->hero_anim_state : dk ? s->dk_anim_state : c->coop->p2_moving ? DIV_ANIM_WALK : DIV_ANIM_IDLE;
        float sim_yaw = hero ? s->hero_yaw : dk ? s->dk_yaw : (float)c->coop->p2_dir8 * 0.78539816f;
        float bd_yaw = 1.5707963267948966f - sim_yaw;
        bool running = hero ? s->hero_ext.running != 0u : dk && s->dk_ext.running != 0u;
        const char *anim = dk && state == DIV_ANIM_IDLE && s->dk_stance != DIV_DK_STANCE_PASSIVE && s->target_entity_id != 0
            ? "Artwork/Hero/1HS_fightstillX.gr2" : div_bd_hero_anim_for_ex(state, female, weapon, running);
        uint32_t ring_rgb = hero ? (s->party_active == 0 ? 0x3048e8u : 0)
                                : dk ? (s->party_active == 1 ? 0x3048e8u : 0) : 0x30e860u;
        float anim_clock = hero ? c->p->hero_anim_clock : dk ? c->p->dk_anim_clock : s->anim_time;
        (void)div_bd_render_real_actor_gear(c->data_dir, fb, w, h, stride, x, y,
            dk ? 0.59f : 0.56f, bd_yaw, anim, anim_clock, dk, female, armor, weapon,
            hero ? shield : false, ring_rgb, c->p->hd2d);
    } else if (it->kind == 2) {
        const div_sim_entity_t *v = &s->entities[it->entity_idx];
        float bd_yaw = 1.5707963267948966f - (float)v->dir8 * 0.78539816f;
        (void)div_bd_render_creature_actor(c->data_dir,fb,w,h,stride,x,y,0.56f,bd_yaw,v->creature_dir[0]?v->creature_dir:"Imp",v->anim_state,v->anim_state==DIV_ANIM_DIE?fmaxf(0.0f,1.5f-v->anim_timer):s->ent_ext[it->entity_idx].ent_anim_time,v->alive?(v->kind==DIV_ENT_ENEMY?0xd44848u:0x4ec468u):0,c->p->hd2d);
    } else if (div_bd_render_creature_actor(c->data_dir,fb,w,h,stride,x,y,0.56f,0,"Imp",DIV_ANIM_IDLE,s->anim_time,0x9060e0u,c->p->hd2d) != DIV_OK) {
        for (int dy=-10; dy<=10; ++dy) { int hw=10-abs(dy); fill(&c->p->game,(int)x-hw,(int)y+dy,hw*2+1,1,0x9060e0u,210); }
    }
}

static void format_display_name(const char *raw, char *out, size_t cap)
{
    const char *suffix = strrchr(raw, '_');
    bool script_tag = suffix && !raw[strspn(raw, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")];
    if (!cap) return;
    (void)snprintf(out, cap, "%s", script_tag ? suffix + 1 : raw);
    if (script_tag && out[0]) {
        for (char *p = out + 1; *p; ++p)
            if (*p >= 'A' && *p <= 'Z') *p = (char)(*p - 'A' + 'a');
    }
}

static bool render_gameplay_scene(play_t *p, div_world_scene_t *scene, const div_world_sim_t *sim,
                                  const char *data_dir, bool bd, int64_t camx, int64_t camy,
                                  double ax, double ay, uint32_t frame, const coop_state_t *coop)
{
    div_world_actor_overlay_t actors[128]; size_t count=0;
    if (!bd) {
        uint8_t weapon, armor;
        bool shield;
        scan_hero_gear(sim, &weapon, &armor, &shield);
        const div_sprite_rgba_t *hsp = div_world_scene_dd1_hero_sprite_ex(scene,
            (uint8_t)(p->retail_ui.preset_stat_idx % 3u), (p->retail_ui.preset_look_idx & 1u) != 0u,
            sim->hero_anim_state, sim->hero_ext.running != 0u, sim->hero_yaw, armor, weapon, shield, p->hero_anim_clock);
        actors[count++]=(div_world_actor_overlay_t){.world_x=(int64_t)sim->x,.world_y=(int64_t)sim->y,.foot_sort_y=(int64_t)sim->y,.bank=1,.sprite_id=hsp ? 24000 : div_world_scene_dd1_anim_sprite(scene,24000,sim->hero_dir8,sim->hero_anim_state,p->hero_anim_clock),.custom_sprite=hsp,.draw_ring=true,.ring_rgb=0x3048e8u};
        if (coop->active && coop->p2_visual_active && count < 128) {
            uint8_t state = coop->p2_moving ? DIV_ANIM_WALK : DIV_ANIM_IDLE;
            const div_sprite_rgba_t *p2sp = div_world_scene_dd1_hero_sprite_ex(scene, 0u, false, state, false,
                (float)coop->p2_dir8 * 0.78539816f, 1u, 1u, false, sim->anim_time);
            actors[count++]=(div_world_actor_overlay_t){.world_x=(int64_t)coop->p2_x,.world_y=(int64_t)coop->p2_y,.foot_sort_y=(int64_t)coop->p2_y,.bank=1,.sprite_id=p2sp ? 24000 : div_world_scene_dd1_anim_sprite(scene,24000,coop->p2_dir8,state,sim->anim_time),.custom_sprite=p2sp,.draw_ring=true,.ring_rgb=0x30e860u};
        }
        for (uint32_t i=0;i<sim->entity_count && count<128;i++) { const div_sim_entity_t *v=&sim->entities[i]; if ((v->kind==DIV_ENT_NPC || v->kind==DIV_ENT_ENEMY) && (v->alive || v->anim_state==DIV_ANIM_DIE) && v->x>=camx-128 && v->x<camx+(int64_t)p->game.width+128 && v->y>=camy-64 && v->y<camy+(int64_t)p->game.height+192) actors[count++]=(div_world_actor_overlay_t){.world_x=(int64_t)v->x,.world_y=(int64_t)v->y,.foot_sort_y=(int64_t)v->y,.bank=1,.sprite_id=div_world_scene_dd1_anim_sprite(scene,v->sprite_id,v->dir8,v->anim_state,(v->anim_state==DIV_ANIM_DIE?fmaxf(0.0f,1.5f-v->anim_timer):sim->ent_ext[i].ent_anim_time))}; } }
    bd_draw_item_t bd_items[DIV_SIM_MAX_ENTITIES+4]; div_world_actor_overlay_t bd_actors[DIV_SIM_MAX_ENTITIES+4]; size_t bd_count=0;
    if (bd) {
        bd_items[bd_count++]=(bd_draw_item_t){sim->x,sim->y,0,0};
        if (sim->dk_joined) bd_items[bd_count++]=(bd_draw_item_t){sim->dkx,sim->dky,1,0};
        else if (sim->current_map_or_act == 1u)
            bd_items[bd_count++] = (bd_draw_item_t){sim->spawn_x - 165.0, sim->spawn_y + 18.0, 5, 0};
        if (coop->active && coop->p2_visual_active) bd_items[bd_count++]=(bd_draw_item_t){coop->p2_x,coop->p2_y,3,0};
        if (sim->doll_active && sim->doll_hp>0) bd_items[bd_count++]=(bd_draw_item_t){sim->doll_x,sim->doll_y,4,0};
        for (uint32_t i=0;i<sim->entity_count && i<DIV_SIM_MAX_ENTITIES;i++) { const div_sim_entity_t *v=&sim->entities[i]; if ((v->kind==DIV_ENT_NPC || v->kind==DIV_ENT_ENEMY) && (v->alive || v->anim_state==DIV_ANIM_DIE)) bd_items[bd_count++]=(bd_draw_item_t){v->x,v->y,2,i}; }
        for (size_t i=0;i<bd_count;i++) bd_actors[i]=(div_world_actor_overlay_t){.world_x=(int64_t)bd_items[i].x,.world_y=(int64_t)bd_items[i].y,.foot_sort_y=(int64_t)bd_items[i].y,.sprite_id=(uint32_t)i};
        float dusk=0.5f-0.5f*cosf(p->day_phase*6.283185f), light=1.0f-dusk*0.25f, r=light,g=light,b=light;
        if (p->retail_gfx.has_lights && p->retail_gfx.lights.count && p->retail_gfx.lights.defs) { const div_light_def_t *l=&p->retail_gfx.lights.defs[0]; r*=l->r; g*=l->g; b*=l->b; }
        div_bd_set_scene_light(r,g,b,-0.4f,-0.7f,0.45f);
    }
    bd_actor_draw_ctx_t bd_ctx={p,sim,coop,data_dir,bd_items,bd_count};
    if (div_world_scene_render_px_ex(scene,p->game.rgba,p->game.width,p->game.height,p->game.stride_bytes,camx,camy,p->hd2d,false,bd,bd?bd_actors:actors,bd?bd_count:count,bd?bd_actor_draw_cb:NULL,bd?&bd_ctx:NULL)!=DIV_OK) return false;
    div_world_scene_set_player_pos(scene, (int64_t)ax, (int64_t)ay);
    if (!bd || p->retail_gfx.has_roof_stream) div_world_scene_render_roof_overlay(scene,p->game.rgba,p->game.width,p->game.height,p->game.stride_bytes,camx,camy,sim->roof_alpha);
    /* Subtle day/night ambient tint (peaks at midday=0.0, cools gently near dusk/night) + weather motes. */
    {
        float dusk = 0.5f - 0.5f * cosf(p->day_phase * 6.283185f);
        if (dusk > 0.08f && !bd) {
            unsigned a = (unsigned)(dusk * 48.0f);
            fill(&p->game, 0, 0, (int)p->game.width, (int)p->game.height, 0x102048u, a);
        }
        /* DD1 torchlight flickers around the hero at dusk. */
        if (!bd && dusk > 0.2f) {
            int hx = (int)(sim->x - camx), hy = (int)(sim->y - camy);
            int fl = (int)(sinf(sim->anim_time * 9.0f) * 3.0f);
            if (hx > -48 && hy > -48 && hx < (int)p->game.width + 48 && hy < (int)p->game.height + 48)
                draw_radial_glow(&p->game, hx, hy, 42 + fl, 0xffa840u, 20u);
        }
        /* Ambient weather particles: gentle rain streaks (DD1 outdoor) or drifting embers (BD). */
        int gw = (int)p->game.width, gh = (int)p->game.height;
        for (uint32_t pi = 0; pi < 24u; ++pi) {
            uint32_t seed = pi * 2654435761u + frame * (bd ? 3u : 7u);
            int px = (int)((seed >> 8) % (uint32_t)(gw > 0 ? gw : 1));
            int py = (int)(((seed >> 16) + frame * (bd ? 1u : 5u)) % (uint32_t)(gh > 0 ? gh : 1));
            if (div_world_scene_shroud_vis_at(scene, camx + px, camy + py) < 48u) continue;
            if (bd) fill(&p->game, px, py, 2, 2, 0xffb860u, 90u);
            else if (dusk > 0.35f) fill(&p->game, px, py, 1, 7, 0x90b0d8u, 70u);
        }
    }
    div_ui_layout_t ui; bool ui_ok=div_ui_layout_init(&ui,p->game.width,p->game.height,1.0f)==DIV_OK;
    bool two_portraits=bd && sim->dk_joined;
    for (uint32_t i=0;i<sim->entity_count;i++) {
        const div_sim_entity_t *v=&sim->entities[i];
        if (div_world_scene_shroud_vis_at(scene, (int64_t)v->x, (int64_t)v->y) < 32u) continue;
        double px=v->x-camx,py=v->y-camy; if (px< -128 || px>=(double)p->game.width+128 || py< -64 || py>=(double)p->game.height+192) continue; int x=(int)px,y=(int)py;
        if (!v->alive && (v->kind==DIV_ENT_DOOR || v->kind==DIV_ENT_CHEST || v->kind==DIV_ENT_LEVER || v->kind==DIV_ENT_SWITCH || v->kind==DIV_ENT_PORTAL)) continue;
        bool prop = v->kind==DIV_ENT_DOOR || v->kind==DIV_ENT_CHEST || v->kind==DIV_ENT_BARREL || v->kind==DIV_ENT_LEVER || v->kind==DIV_ENT_SWITCH || v->kind==DIV_ENT_TRAP || v->kind==DIV_ENT_PORTAL;
        bool streamed = v->world_instance_id != 0;
        bool draw_prop = prop && !streamed && (bd || sim->roof_alpha <= 0.5f ||
            !div_world_scene_is_indoor_tile(scene, (int64_t)v->x, (int64_t)v->y));
        const div_sprite_rgba_t *sp = draw_prop && v->sprite_id ? div_world_scene_sprite(scene,0,v->sprite_id) : NULL;
        if (sp && (v->kind!=DIV_ENT_TRAP || v->alive) && (v->kind!=DIV_ENT_BARREL || v->alive)) {
            div_ui_blit_sprite_fit(sp,&p->game,x-(int)sp->width/2,y-(int)sp->height/2,(int)sp->width,(int)sp->height);
            if (v->open) fill(&p->game,x-2,y-2,4,4,0x68c870u,180);
        }
        if (streamed && v->kind==DIV_ENT_DOOR && v->open) fill(&p->game,x-2,y-2,4,4,0x68c870u,180);
        if (draw_prop && !sp && (v->kind==DIV_ENT_CHEST || (v->kind==DIV_ENT_BARREL && v->alive))) draw_box(&p->game,x-8,y-7,16,14,0x604020u,0xb08848u);
        if (draw_prop && !sp && v->kind==DIV_ENT_DOOR) {
            fill(&p->game,x-14,y+3,28,3,0x080604u,90);
            if (!v->open) draw_box(&p->game,x-14,y-4,28,8,0x6b4423u,0xa88242u);
            else { fill(&p->game,x-14,y-6,4,12,0xa88242u,255); fill(&p->game,x+10,y-6,4,12,0xa88242u,255); }
        }
        if (draw_prop && !sp && v->kind==DIV_ENT_LEVER) {
            fill(&p->game,x-6,y+2,12,3,0x080604u,100);
            draw_box(&p->game,x-5,y-2,10,5,0x3f3020u,0x907040u);
            fill(&p->game,x+(v->open?2:-3),y-9,2,8,0xb89650u,255);
            fill(&p->game,x+(v->open?1:-4),y-10,4,2,0xd8be78u,255);
        }
        if (draw_prop && !sp && v->kind==DIV_ENT_SWITCH) {
            draw_box(&p->game,x-5,y-6,10,10,v->open?0x3a3228u:0x544838u,v->open?0x8a7040u:0xd8b460u);
            fill(&p->game,x-2,y-(v->open?1:3),4,3,v->open?0x68c870u:0xe8c878u,255);
        }
        if (draw_prop && !sp && v->kind==DIV_ENT_TRAP && v->alive) {
            draw_box(&p->game,x-8,y-4,16,8,0x1d1915u,0x4a4238u);
            fill(&p->game,x-5,y-2,2,2,0xa8a4a0u,190);
            fill(&p->game,x+3,y-2,2,2,0xa8a4a0u,190);
            fill(&p->game,x-5,y+1,2,2,0x888480u,180);
            fill(&p->game,x+3,y+1,2,2,0x888480u,180);
        }
        if (v->kind==DIV_ENT_PORTAL && !sp && (streamed || draw_prop)) {
            float pulse = 0.85f + 0.15f * sinf(sim->anim_time * 3.5f);
            for (int ry=-8;ry<=8;ry++) for (int rx=-14;rx<=14;rx++) {
                int d = rx*rx*36 + ry*ry*110;
                if (d <= 6800 && d >= 4400) fill(&p->game,x+rx,y+ry,1,1,0x4898e8u,(unsigned)(115.0f*pulse));
                else if (d < 4400 && d >= 1800) fill(&p->game,x+rx,y+ry,1,1,0x68c0f8u,(unsigned)(75.0f*pulse));
                else if (d < 1800) fill(&p->game,x+rx,y+ry,1,1,0xb0ecffu,(unsigned)(95.0f*pulse));
            }
            int sx = (int)(cosf(sim->anim_time * 2.8f) * 9.0f), sy = (int)(sinf(sim->anim_time * 2.8f) * 4.0f);
            fill(&p->game,x+sx-1,y+sy-1,2,2,0xe8f8ffu,210);
        }
        if (bd && (v->kind==DIV_ENT_CHEST || (v->kind==DIV_ENT_BARREL && v->alive) || (v->kind==DIV_ENT_LOOT && !v->looted))) {
            for (int ry=-6;ry<=6;ry++) for (int rx=-14;rx<=14;rx++) {
                int d=rx*rx*36+ry*ry*196;
                if (d>=5500 && d<=7056) fill(&p->game,x+rx,y+ry,1,1,0xd4a448u,120);
            }
        }
    }
    if (coop->active && coop->p2_visual_active && ui_ok) {
        int p2sx=(int)(coop->p2_x-camx), p2sy=(int)(coop->p2_y-camy)-76;
        if (p2sx>=14 && p2sy>=10 && p2sx<(int)p->game.width-14 && p2sy<(int)p->game.height-12) {
            draw_box(&p->game,p2sx-10,p2sy-2,20,11,0x102818u,0x30e860u);
            (void)div_ui_draw_text(&p->game,&ui,p2sx-6,p2sy, "P2", 0xff80ff98u, 1);
        }
    }
    for (uint32_t i=0;i<sim->entity_count;i++) {
        const div_sim_entity_t *v=&sim->entities[i];
        if (div_world_scene_shroud_vis_at(scene, (int64_t)v->x, (int64_t)v->y) < 32u) continue;
        double px=v->x-camx,py=v->y-camy; if (px< -128 || px>=(double)p->game.width+128 || py< -64 || py>=(double)p->game.height+192) continue; int x=(int)px,y=(int)py;
        if (bd && ui_ok && sim->target_entity_id == v->id &&
            ((v->alive && (v->kind == DIV_ENT_NPC || v->kind == DIV_ENT_ENEMY ||
                          v->kind == DIV_ENT_CHEST || v->kind == DIV_ENT_BARREL)) ||
             (v->kind == DIV_ENT_LOOT && !v->looted))) {
            char name[sizeof v->name];
            format_display_name(v->name, name, sizeof name);
            (void)div_ui_draw_text(&p->game,&ui,x-16,y-24,name,0xffffffffu,1);
        }
        if (v->kind==DIV_ENT_ENEMY && v->alive && v->max_hp>0 && (v->hp<v->max_hp || sim->target_entity_id==v->id)) { fill(&p->game,x-16,y-34,32,4,0xa02020u,255); fill(&p->game,x-16,y-34,(int)(32.0*fmax(0,fmin(1,(double)v->hp/v->max_hp))),4,0x30d040u,255); }
    }
    if (sim->is_bd && sim->doll_active && sim->doll_hp>0) {
        int dxp=(int)(sim->doll_x-camx), dyp=(int)(sim->doll_y-camy);
        if (dxp>=-32 && dyp>=-32 && dxp<(int)p->game.width+32 && dyp<(int)p->game.height+32) {
            if (ui_ok) (void)div_ui_draw_text(&p->game,&ui,dxp-16,dyp-24,"DOLL",0xffe0b0ffu,1);
            if (sim->doll_max_hp>0) {
                fill(&p->game,dxp-14,dyp-16,28,3,0x402060u,255);
                fill(&p->game,dxp-14,dyp-16,(int)(28.0*fmax(0.0,fmin(1.0,(double)sim->doll_hp/sim->doll_max_hp))),3,0xc080ffu,255);
            }
        }
    }
    for (uint32_t i=0;i<DIV_SIM_MAX_FX;i++) if (sim->fx[i].active && sim->fx[i].max_age>0.0f) {
        const div_sim_fx_t *fx=&sim->fx[i];
        int fx_x=(int)(fx->x-camx), fx_y=(int)(fx->y-camy);
        if (fx_x<-40 || fx_y<-40 || fx_x>(int)p->game.width+40 || fx_y>(int)p->game.height+40) continue;
        float t=fmaxf(0.0f,fminf(1.0f,fx->age/fx->max_age));
        int rad=6+(int)(t*22.0f);
        unsigned alpha=(unsigned)((1.0f-t)*220.0f);
        for (int a=0;a<16;a++) {
            float ang=(float)a*0.392699f;
            int px=fx_x+(int)(cosf(ang)*rad), py=fx_y+(int)(sinf(ang)*rad);
            fill(&p->game,px-1,py-1,3,3,fx->rgb,alpha);
        }
    }
    for (uint32_t i=0;i<DIV_SIM_MAX_PROJ;i++) if (sim->projs[i].active) { const div_sim_proj_t *v=&sim->projs[i]; double px=v->x-camx,py=v->y-camy; if (px<0 || py<0 || px>=p->game.width || py>=p->game.height) continue; int x=(int)px,y=(int)py; if (v->kind==DIV_PROJ_FIREBALL) { draw_radial_glow(&p->game, x, y, 11, 0xff6818u, 185u); draw_radial_glow(&p->game, x, y, 5, 0xffe070u, 240u); } else draw_box(&p->game,x-5,y-5,10,10,0x8a5a2au,0x3a2410u); }
    if (ui_ok) for (uint32_t i=0;i<DIV_SIM_MAX_POPUPS;i++) if (sim->popups[i].active) { const div_sim_popup_t *v=&sim->popups[i]; double px=v->x-camx,py=v->y-camy; if (px>=0 && py>=0 && px<p->game.width && py<p->game.height) (void)div_ui_draw_text(&p->game,&ui,(int)px,(int)py,v->text,0xff000000u|v->rgb,1); }
    div_world_scene_render_hud_vitals_party(scene, p->game.rgba, p->game.width, p->game.height,
        p->game.stride_bytes, bd, bd ? (two_portraits ? 0 : 600) : (int32_t)(ay / 64),
        sim->hero.max_hp > 0 ? (float)sim->hero.hp / (float)sim->hero.max_hp : 0.0f,
        sim->hero.max_mp > 0 ? (float)sim->hero.mp / (float)sim->hero.max_mp : 0.0f,
        sim->hero_ext.max_stamina > 0 ? (float)sim->hero.stamina / (float)sim->hero_ext.max_stamina : 1.0f,
        sim->dk_hero.max_hp > 0 ? (float)sim->dk_hero.hp / (float)sim->dk_hero.max_hp : 0.0f,
        sim->dk_hero.max_mp > 0 ? (float)sim->dk_hero.mp / (float)sim->dk_hero.max_mp : 0.0f,
        sim->dk_ext.max_stamina > 0 ? (float)sim->dk_hero.stamina / (float)sim->dk_ext.max_stamina : 1.0f);
    return true;
}

static void save_game(play_t *p, div_world_scene_t *scene, div_world_sim_t *sim,
                      div_story_runtime_t *story, const char *data_dir, bool bd,
                      uint32_t frame, const coop_state_t *coop, const char *path)
{
    sim->day_phase = p->day_phase;
    double ax = (sim->dk_joined && sim->party_active) ? sim->dkx : sim->x;
    double ay = (sim->dk_joined && sim->party_active) ? sim->dky : sim->y;
    int64_t snap_camx = (int64_t)llround(ax - (double)p->game.width * 0.5);
    int64_t snap_camy = (int64_t)llround(ay - (double)p->game.height * 0.5);
    uint8_t thumb_rgb[DIV_SAVE_THUMB_BYTES];
    bool has_thumb = render_gameplay_scene(p, scene, sim, data_dir, bd, snap_camx, snap_camy, ax, ay, frame, coop) &&
                     div_ui_capture_thumb_rgb(&p->game, thumb_rgb);
    size_t scene_shroud_len = 0u;
    const uint8_t *scene_shroud = div_world_scene_get_shroud(scene, &scene_shroud_len);
    bool ok = div_world_sim_save_file_ex(sim, story, path,
                    has_thumb ? thumb_rgb : NULL, has_thumb ? sizeof thumb_rgb : 0u,
                    p->shroud, sizeof p->shroud, scene_shroud, scene_shroud_len) == DIV_OK;
    if (ok) {
        ++sim->saves_done;
        p->need_refresh_saves = true;
    }
    set_toast(p, ok ? "Quicksaved" : "Save failed");
}
static float sfx_gain(const play_t *p, float base)
{
    return base * ((float)p->retail_ui.opt_sfx_vol / 100.0f);
}
static void validate_selected_save_slot(play_t *p, bool bd, const div_story_runtime_t *story)
{
    uint32_t slot = p->pending_validate_slot;
    p->pending_validate_slot = UINT32_MAX;
    if (slot >= p->retail_ui.save_slot_count || !p->save_slot_paths[slot]) return;
    if (p->save_slot_is_retail_dir[slot]) return;
    uint8_t thumb_tmp[DIV_SAVE_THUMB_BYTES];
    bool has_tmp = false;
    div_save_file_id_t fid = {0};
    uint8_t hash[32] = {0};
    div_status_t probe = div_world_sim_probe_save_file(bd, story, p->save_slot_paths[slot],
                                                       p->save_slot_allow_symlink[slot],
                                                       NULL, 0u, &fid, thumb_tmp, &has_tmp, hash);
    if (probe != DIV_OK || memcmp(&fid, &p->save_slot_ids[slot], sizeof fid) != 0 ||
        memcmp(hash, p->save_slot_hashes[slot], 32u) != 0) {
        free(p->save_slot_thumbs[slot]);
        p->save_slot_thumbs[slot] = NULL;
        p->need_refresh_saves = true;
        return;
    }
    if (has_tmp) {
        if (!p->save_slot_thumbs[slot]) {
            p->save_slot_thumbs[slot] = malloc(DIV_SAVE_THUMB_BYTES);
            if (p->save_slot_thumbs[slot]) memcpy(p->save_slot_thumbs[slot], thumb_tmp, DIV_SAVE_THUMB_BYTES);
        }
    } else {
        free(p->save_slot_thumbs[slot]);
        p->save_slot_thumbs[slot] = NULL;
    }
}
static void clear_save_slots(play_t *p)
{
    p->pending_validate_slot = UINT32_MAX;
    for (uint32_t i = 0; i < DIV_RETAIL_MAX_SAVES; ++i) {
        free(p->save_slot_paths[i]);
        p->save_slot_paths[i] = NULL;
        free(p->save_slot_thumbs[i]);
        p->save_slot_thumbs[i] = NULL;
    }
    memset(p->save_slot_is_retail_dir, 0, sizeof p->save_slot_is_retail_dir);
    p->retail_saves_scanned = false;
    p->retail_ui.save_slot_count = 0u;
    memset(p->save_slot_ids, 0, sizeof p->save_slot_ids);
    memset(p->save_slot_hashes, 0, sizeof p->save_slot_hashes);
}

static void clear_save_scan(play_t *p)
{
    free(p->scan_quicksave_path);
    p->scan_quicksave_path = NULL;
    for (uint32_t i = 0u; i < 2u; ++i) {
        free(p->scan_dir_paths[i]);
        p->scan_dir_paths[i] = NULL;
    }
    p->scan_dir_idx = 0u;
    p->scan_dir_count = 0u;
    p->scan_slot_next = DIV_RETAIL_NUMBERED_SAVES;
}

static bool add_save_slot(play_t *p, const char *path, const char *name, bool allow_symlink,
                          const div_save_file_id_t *fid, const uint8_t hash[32], const uint8_t *thumb_rgb)
{
    uint32_t n = p->retail_ui.save_slot_count;
    if (n >= DIV_RETAIL_MAX_SAVES) return false;
    for (uint32_t i = 0; i < n; ++i) {
        /* Deduplicate by OS file identity (GetFileInformationByHandle on Windows, fstat dev/ino on POSIX)
         * so case-insensitive aliases never duplicate while distinct case-sensitive NTFS dirs stay separate. */
        if (fid && p->save_slot_ids[i].a == fid->a &&
            p->save_slot_ids[i].b == fid->b &&
            p->save_slot_ids[i].c == fid->c) return false;
        if (p->save_slot_paths[i] && strcmp(p->save_slot_paths[i], path) == 0) return false;
    }
    size_t len = strlen(path);
    char *copy = malloc(len + 1u);
    if (!copy) return false;
    memcpy(copy, path, len + 1u);
    uint8_t *tcopy = NULL;
    if (thumb_rgb) {
        tcopy = malloc(DIV_SAVE_THUMB_BYTES);
        if (tcopy) memcpy(tcopy, thumb_rgb, DIV_SAVE_THUMB_BYTES);
    }
    p->save_slot_thumbs[n] = tcopy;
    p->save_slot_allow_symlink[n] = allow_symlink;
    p->save_slot_paths[n] = copy;
    if (fid) p->save_slot_ids[n] = *fid;
    if (hash) memcpy(p->save_slot_hashes[n], hash, 32u);
    snprintf(p->retail_ui.save_slots[n], sizeof p->retail_ui.save_slots[n], "%s", name);
    p->retail_ui.save_slot_count++;
    return true;
}

static void add_retail_save_folder(play_t *p, bool bd, const char *base, const char *name)
{
    char path[512], label[512];
    int n = snprintf(path, sizeof path, "%s/%s", base, name);
    if (n < 0 || (size_t)n >= sizeof path) return;
    div_world_retail_save_info_t info = {0};
    if (div_world_retail_save_load(path, bd, &info) != DIV_OK || !info.valid) return;
    snprintf(label, sizeof label, "[RETAIL] %s", name);
    uint32_t slot = p->retail_ui.save_slot_count;
    if (add_save_slot(p, path, label, false, NULL, NULL, NULL))
        p->save_slot_is_retail_dir[slot] = true;
}

static void scan_retail_save_folders(play_t *p, bool bd)
{
    if (p->retail_saves_scanned) return;
    p->retail_saves_scanned = true;
    char base[512];
    int n = snprintf(base, sizeof base, "%s/savegames", p->data_dir);
    if (n < 0 || (size_t)n >= sizeof base) return;
#ifdef _WIN32
    char pattern[520];
    n = snprintf(pattern, sizeof pattern, "%s/*", base);
    if (n < 0 || (size_t)n >= sizeof pattern) return;
    WIN32_FIND_DATAA entry;
    HANDLE h = FindFirstFileA(pattern, &entry);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (entry.cFileName[0] != '.' && (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            add_retail_save_folder(p, bd, base, entry.cFileName);
    } while (p->retail_ui.save_slot_count < DIV_RETAIL_MAX_SAVES && FindNextFileA(h, &entry));
    FindClose(h);
#else
    DIR *dir = opendir(base);
    if (!dir) return;
    struct dirent *entry;
    while (p->retail_ui.save_slot_count < DIV_RETAIL_MAX_SAVES && (entry = readdir(dir))) {
        if (entry->d_name[0] == '.') continue;
        char path[512];
        n = snprintf(path, sizeof path, "%s/%s", base, entry->d_name);
        struct stat st;
        if (n >= 0 && (size_t)n < sizeof path && stat(path, &st) == 0 && S_ISDIR(st.st_mode))
            add_retail_save_folder(p, bd, base, entry->d_name);
    }
    closedir(dir);
#endif
}

static void step_save_scan(play_t *p, bool bd, const div_story_runtime_t *story)
{
    if (p->scan_quicksave_path) {
        char *qs = p->scan_quicksave_path;
        p->scan_quicksave_path = NULL;
        if (p->retail_ui.save_slot_count < DIV_RETAIL_MAX_SAVES) {
            div_save_file_id_t fid = {0};
            uint8_t hash[32] = {0};
            uint8_t thumb_tmp[DIV_SAVE_THUMB_BYTES];
            bool has_thumb = false;
            if (div_world_sim_probe_save_file(bd, story, qs, true, NULL, 0u, &fid,
                                              thumb_tmp, &has_thumb, hash) == DIV_OK) {
                const char *base = strrchr(qs, '/'), *b = strrchr(qs, '\\');
                if (b && (!base || b > base)) base = b;
                uint32_t prev = p->retail_ui.save_slot_count;
                if (add_save_slot(p, qs, base ? base + 1 : qs, true, &fid, hash,
                                  has_thumb ? thumb_tmp : NULL) && prev == 0u)
                    p->retail_ui.selected_idx = 0u;
            }
        }
        free(qs);
        if (p->retail_ui.save_slot_count >= DIV_RETAIL_MAX_SAVES || p->scan_dir_idx >= p->scan_dir_count)
            { scan_retail_save_folders(p, bd); clear_save_scan(p); }
        return;
    }
    while (p->scan_dir_idx < p->scan_dir_count &&
           (!p->scan_dir_paths[p->scan_dir_idx] || p->scan_slot_next >= DIV_RETAIL_NUMBERED_SAVES)) {
        p->scan_dir_idx++;
        if (p->scan_dir_idx < p->scan_dir_count) p->scan_slot_next = 0u;
    }
    if (p->scan_dir_idx >= p->scan_dir_count ||
        p->retail_ui.save_slot_count >= DIV_RETAIL_MAX_SAVES) {
        { scan_retail_save_folders(p, bd); clear_save_scan(p); }
        return;
    }
    const char *scan_dir = p->scan_dir_paths[p->scan_dir_idx];
    uint32_t k = p->scan_slot_next++;
    char name[32];
    snprintf(name, sizeof name, "slot_%u.divs1", k);
    char label[64];
    if (p->scan_dir_count > 1u)
        snprintf(label, sizeof label, "%s [%s]", name, p->scan_dir_idx == 0u ? "save" : "imported");
    else
        snprintf(label, sizeof label, "%s", name);
    size_t dir_len = strlen(scan_dir), name_len = strlen(name);
    char *path = NULL;
    if (dir_len <= SIZE_MAX - 2u && name_len <= SIZE_MAX - dir_len - 2u) {
        size_t path_size = dir_len + name_len + 2u;
        path = malloc(path_size);
        if (path) snprintf(path, path_size, "%s/%s", scan_dir, name);
    }
    if (path) {
        {
            div_save_file_id_t fid = {0};
            uint8_t thumb_tmp[DIV_SAVE_THUMB_BYTES];
            bool has_thumb = false;
            uint8_t hash[32] = {0};
            if (div_world_sim_probe_save_file(bd, story, path, false,
                                              p->save_slot_ids, p->retail_ui.save_slot_count, &fid,
                                              thumb_tmp, &has_thumb, hash) == DIV_OK) {
                uint32_t prev = p->retail_ui.save_slot_count;
                if (add_save_slot(p, path, label, false, &fid, hash, has_thumb ? thumb_tmp : NULL) && prev == 0u)
                    p->retail_ui.selected_idx = 0u;
            }
        }
        free(path);
    }
    if (p->retail_ui.save_slot_count >= DIV_RETAIL_MAX_SAVES) {
        { scan_retail_save_folders(p, bd); clear_save_scan(p); }
    } else if (p->scan_slot_next >= DIV_RETAIL_NUMBERED_SAVES) {
        p->scan_dir_idx++;
        if (p->scan_dir_idx < p->scan_dir_count && p->scan_dir_paths[p->scan_dir_idx])
            p->scan_slot_next = 0u;
        else
            { scan_retail_save_folders(p, bd); clear_save_scan(p); }
    }
}

static void start_save_scan(play_t *p, const char *primary_save_dir, const char *secondary_save_dir, const char *save_path)
{
    clear_save_slots(p);
    clear_save_scan(p);
    p->retail_ui.selected_idx = 0u;
    if (save_path && *save_path) {
        size_t len = strlen(save_path);
        if (len < SIZE_MAX) {
            p->scan_quicksave_path = malloc(len + 1u);
            if (p->scan_quicksave_path) memcpy(p->scan_quicksave_path, save_path, len + 1u);
        }
    }
    const char *dir0 = (primary_save_dir && *primary_save_dir) ? primary_save_dir : ".";
    size_t dir0_len = strlen(dir0);
    if (dir0_len < SIZE_MAX) {
        p->scan_dir_paths[p->scan_dir_count] = malloc(dir0_len + 1u);
        if (p->scan_dir_paths[p->scan_dir_count]) {
            memcpy(p->scan_dir_paths[p->scan_dir_count], dir0, dir0_len + 1u);
            p->scan_dir_count++;
        }
    }
    if (secondary_save_dir && *secondary_save_dir) {
        /* Skip only exact path duplicates; case-insensitive aliases on Windows are deduplicated per file
         * by OS file ID in div_world_sim_probe_save_file/add_save_slot, keeping case-sensitive NTFS dirs distinct. */
        bool same_dir = (strcmp(dir0, secondary_save_dir) == 0);
        if (!same_dir) {
            size_t dir1_len = strlen(secondary_save_dir);
            if (dir1_len < SIZE_MAX) {
                p->scan_dir_paths[p->scan_dir_count] = malloc(dir1_len + 1u);
                if (p->scan_dir_paths[p->scan_dir_count]) {
                    memcpy(p->scan_dir_paths[p->scan_dir_count], secondary_save_dir, dir1_len + 1u);
                    p->scan_dir_count++;
                }
            }
        }
    }
    if (p->scan_dir_count > 0u) {
        p->scan_dir_idx = 0u;
        p->scan_slot_next = 0u;
    }
}
static void resolve_streamed_portals(const play_t *p, div_world_sim_t *sim);
static void stream_and_apply_story_effects(play_t *p, div_world_scene_t *scene, div_world_sim_t *sim,
                                           div_story_runtime_t *story, bool stream_dynamic)
{
    if (stream_dynamic) (void)div_world_sim_stream_dynamic_entities(sim, scene, 1024.0);
    (void)unclear_pending_resurrections(sim, story);
    (void)div_world_sim_stream_retail_population(sim, &p->retail_pop, 1536.0);
    resolve_streamed_portals(p, sim);
    apply_pending_story_effects(p, sim, story);
}
static void reload_map_retail_assets(play_t *p, div_world_scene_t *scene,
                                     const char *data_dir, bool bd,
                                     const char *effective_save_dir)
{
    div_retail_data_free(&p->retail_data);
    p->book_cached_idx = UINT32_MAX;
    div_world_scene_set_retail_gfx(scene, NULL);
    div_retail_gfx_free(&p->retail_gfx);
    uint32_t map_id = div_world_scene_current_map(scene);
    (void)div_retail_data_load(&p->retail_data, data_dir, bd, map_id);
    (void)div_retail_gfx_load(&p->retail_gfx, data_dir, bd, map_id);
    div_world_scene_set_retail_gfx(scene, &p->retail_gfx);
    /* DD1 shares one campaign-global data.000 across all maps; only BD reloads per-Act data.000. */
    if (bd) {
        div_retail_world_pop_free(&p->retail_pop);
        (void)div_retail_world_pop_load(&p->retail_pop, data_dir, bd, map_id, effective_save_dir);
    }
}

static void seed_retail_campaign_state(const play_t *p, div_world_sim_t *sim,
                                       div_story_runtime_t *story, bool import_retail_items)
{
    /* When importing a retail save, merge stackable items and add imported gear into free slots. */
    if (import_retail_items && p->retail_pop.item_count > 0u) {
        for (uint32_t k = 0; k < p->retail_pop.item_count; ++k) {
            const div_retail_item_rec_t *ri = &p->retail_pop.items[k];
            if (!ri->name[0]) continue;
            div_world_sim_add_item(sim, ri->kind ? ri->kind : DIV_ITEM_MISC,
                                   ri->name, ri->qty > 0 ? ri->qty : 1, ri->value);
        }
    }
    if (p->retail_data.itemgen.count > 0u && sim->merchant_item_count < DIV_SIM_MAX_MERCHANT_ITEMS) {
        for (uint32_t k = 0; k < p->retail_data.itemgen.count && sim->merchant_item_count < DIV_SIM_MAX_MERCHANT_ITEMS; ++k) {
            const div_itemgen_entry_t *ig = &p->retail_data.itemgen.entries[k];
            if (!(ig->slot_mask & 3u) || ig->gold <= 0) continue;
            div_sim_item_t *mi = &sim->merchant_items[sim->merchant_item_count++];
            memset(mi, 0, sizeof(*mi));
            mi->id = 200u + k;
            mi->kind = (ig->slot_mask & 1u) ? DIV_ITEM_WEAPON : DIV_ITEM_ARMOR;
            mi->qty = 1;
            mi->value = ig->gold;
            mi->slot = (mi->kind == DIV_ITEM_WEAPON) ? 8u : 2u;
            mi->power = ig->max_val > 0 ? ig->max_val + 4 : 6;
            mi->durability = mi->max_durability = 60;
            mi->weight = 6;
            snprintf(mi->name, sizeof(mi->name), "%.24s %s", ig->affix,
                     (mi->kind == DIV_ITEM_WEAPON) ? "Blade" : "Mail");
        }
    }
    /* Baseline startup quest states loaded from static main/startup/quest_log.000 (independent of --import-retail-save). */
    if (p->retail_data.quest_log.count > 0u) {
        for (uint32_t i = 0; i < p->retail_data.quest_log.count; ++i) {
            uint32_t qid = p->retail_data.quest_log.entries[i].id;
            uint32_t qst = p->retail_data.quest_log.entries[i].state;
            if (qst != 2u) continue;
            for (uint32_t j = 0; j < story->quest_count; ++j)
                if (story->quests[j].id == qid) story->quests[j].state = DIV_QUEST_COMPLETED;
            for (uint32_t j = 0; j < story->all_quest_count; ++j)
                if (story->all_quests[j].id == qid) story->all_quests[j].state = DIV_QUEST_COMPLETED;
        }
    }
}

static void run_campaign_init_story(play_t *p, div_world_sim_t *sim,
                                    div_story_runtime_t *story)
{
    {
        story_cb_ctx_t sctx = {p, sim, story, 0};
        div_story_callbacks_t cbs = make_story_cbs();
        (void)div_story_runtime_execute_init_goals(story, &cbs, &sctx);
        if (div_story_runtime_fire_event(story, DIV_OSI_EV_STORY_STARTS, NULL, 0, 0, &cbs, &sctx) == DIV_OSI_RT_FIRE_OOM)
            fprintf(stderr, "osiris rete: out of memory firing StoryStarts\n");
        (void)div_story_runtime_fire_event(story, DIV_OSI_EV_NEW_HOUR, "Time", 0, 0, &cbs, &sctx);
        if (story->has_story_db && story->story_db.xp_table_count > 0u)
            div_world_sim_apply_xp_table(sim, story->story_db.xp_table, story->story_db.xp_table_count);
    }
}

static bool quickload_game(play_t *p, div_world_sim_t *sim, div_world_scene_t *scene,
                           div_story_runtime_t *story, const char *data_dir,
                           const char *effective_save_dir, const char *save_path,
                           bool allow_symlink, const uint8_t *expected_sha256, bool bd, double *stream_x, double *stream_y,
                           double *cam_fx, double *cam_fy)
{
    uint32_t prev_map_act = sim->current_map_or_act;
    div_world_sim_t loaded_sim={0}; loaded_sim.is_bd=sim->is_bd;
    div_world_scene_t next_scene={0};
    uint8_t quest_states[DIV_STORY_MAX_QUESTS];
    for (uint32_t i=0;i<story->quest_count;i++) quest_states[i]=story->quests[i].state;
    uint32_t prev_rules=story->osiris_rules_executed, prev_goals=story->osiris_goals_completed;
    div_osiris_runtime_t *prev_osiris = malloc(sizeof *prev_osiris);
    if (prev_osiris) *prev_osiris = story->osiris_rt;
    uint32_t prev_alias_count = story->alias_count;
    div_story_alias_t *prev_aliases = NULL;
    if (prev_alias_count > 0u && sizeof *prev_aliases <= SIZE_MAX / prev_alias_count) {
        prev_aliases = malloc((size_t)prev_alias_count * sizeof *prev_aliases);
        if (prev_aliases) memcpy(prev_aliases, story->aliases, (size_t)prev_alias_count * sizeof *prev_aliases);
    }
    uint32_t prev_pending_count = story->pending_dialog_count;
    div_story_pending_dialog_t *prev_pending = NULL;
    if (prev_pending_count > 0u && sizeof *prev_pending <= SIZE_MAX / prev_pending_count) {
        prev_pending = malloc((size_t)prev_pending_count * sizeof *prev_pending);
        if (prev_pending) memcpy(prev_pending, story->pending_dialogs, (size_t)prev_pending_count * sizeof *prev_pending);
    }
    uint32_t prev_effect_count = story->pending_effect_count;
    div_story_pending_effect_t *prev_effects = NULL;
    if (prev_effect_count) {
        prev_effects = malloc((size_t)prev_effect_count * sizeof *prev_effects);
        if (prev_effects) memcpy(prev_effects, story->pending_effects, (size_t)prev_effect_count * sizeof *prev_effects);
    }
    uint64_t prev_dd1_flags[32];
    memcpy(prev_dd1_flags, story->dd1_flags, sizeof prev_dd1_flags);
    size_t snapshot_len=0;
    uint8_t *snapshot=malloc(1024u*1024u);
    div_world_sim_shroud_t *loaded_shroud = calloc(1u, sizeof *loaded_shroud);
    bool ok=loaded_shroud && prev_osiris && snapshot && (prev_alias_count == 0u || prev_aliases != NULL) &&
            (prev_pending_count == 0u || prev_pending != NULL) &&
            (prev_effect_count == 0u || prev_effects != NULL) &&
            div_ada_serialize_snapshot(snapshot,1024u*1024u,&snapshot_len)==DIV_OK;
    if (ok) ok=div_world_sim_load_file_with_shroud(&loaded_sim,story,save_path,allow_symlink,expected_sha256,loaded_shroud)==DIV_OK;
    bool map_failed=false;
    bool change_map=ok && loaded_sim.current_map_or_act!=div_world_scene_current_map(scene);
    if (change_map) {
        ok=div_world_scene_open_map(&next_scene,data_dir,bd,loaded_sim.current_map_or_act,effective_save_dir)==DIV_OK;
        map_failed=!ok;
    }
    bool has_saved_scene_shroud = ok && loaded_shroud->scene_shroud &&
                                  loaded_shroud->scene_shroud_len == DIV_SIM_SCENE_SHROUD_BYTES;
    if (has_saved_scene_shroud) {
        div_world_scene_t *dst_scene = change_map ? &next_scene : scene;
        ok = div_world_scene_set_shroud(dst_scene, loaded_shroud->scene_shroud, loaded_shroud->scene_shroud_len);
    }
    if (ok) {
        memset(story->timers, 0, sizeof story->timers);
        div_world_sim_free(sim); *sim=loaded_sim;
        p->day_phase = sim->day_phase;
        p->last_region_name[0] = '\0';
        p->last_game_hour = -1;
        if (change_map) {
            div_world_scene_close(scene); *scene=next_scene;
            reload_map_retail_assets(p, scene, data_dir, bd, effective_save_dir);
        } else if (!has_saved_scene_shroud) {
            div_world_scene_reset_shroud(scene);
        }
        div_world_sim_set_loot_tables(sim, &p->retail_data.treasure, &p->retail_data.itemgen);
        if (bd && sim->current_map_or_act != prev_map_act) {
            (void)div_story_runtime_reload_bd_act_story(story, data_dir, sim->current_map_or_act);
            (void)div_live_audio_load_bd_act_voice(&p->audio, sim->current_map_or_act);
        }
        set_retail_skill_names(p, sim);
        sim->retail_world_active = p->retail_pop.agent_count > 0u || story->has_story_db;
        sim->dd1_game_over_enabled = !bd && sim->retail_world_active;
        if (loaded_shroud->has_automap) memcpy(p->shroud, loaded_shroud->automap, sizeof p->shroud);
        else memset(p->shroud, 0, sizeof p->shroud);
        double lax = (sim->dk_joined && sim->party_active) ? sim->dkx : sim->x;
        double lay = (sim->dk_joined && sim->party_active) ? sim->dky : sim->y;
        *stream_x = lax; *stream_y = lay;
        stream_and_apply_story_effects(p, scene, sim, story, true);
        *cam_fx = lax - p->game.width * 0.5; *cam_fy = lay - p->game.height * 0.5;
    } else {
        div_world_scene_close(&next_scene); div_world_sim_free(&loaded_sim);
        if (snapshot_len) (void)div_ada_restore_snapshot(snapshot,snapshot_len);
        for (uint32_t i=0;i<story->quest_count;i++) story->quests[i].state=quest_states[i];
        story->osiris_rules_executed=prev_rules; story->osiris_goals_completed=prev_goals;
        if (prev_osiris) story->osiris_rt = *prev_osiris;
        memcpy(story->dd1_flags, prev_dd1_flags, sizeof prev_dd1_flags);
        if (prev_effect_count == 0u || prev_effects) {
            free(story->pending_effects);
            story->pending_effects = prev_effects;
            story->pending_effect_count = prev_effect_count;
            story->pending_effect_cap = prev_effect_count;
            prev_effects = NULL;
        }
        if (prev_alias_count == 0u || prev_aliases != NULL) {
            free(story->aliases);
            story->aliases = prev_aliases;
            story->alias_count = prev_alias_count;
            story->alias_cap = prev_alias_count;
            prev_aliases = NULL;
        }
        if (prev_pending_count == 0u) {
            div_story_runtime_clear_pending_dialogs(story);
        } else if (prev_pending) {
            free(story->pending_dialogs);
            story->pending_dialogs = prev_pending;
            story->pending_dialog_count = prev_pending_count;
            story->pending_dialog_cap = prev_pending_count;
            ++story->pending_dialog_gen;
            prev_pending = NULL;
        }
    }
    if (loaded_shroud) { free(loaded_shroud->scene_shroud); free(loaded_shroud); }
    free(prev_osiris);
    free(prev_aliases);
    free(prev_pending);
    free(prev_effects);
    free(snapshot);
    sync_paused(p,sim);
    set_toast(p,ok?"Quickloaded":map_failed?"Load failed: map unavailable":"Load failed");
    return ok;
}
static bool reset_campaign_story(div_story_runtime_t *story, const div_play_config_t *cfg,
                                 bool bd, uint32_t map)
{
    div_story_runtime_t *next_story = calloc(1u, sizeof *next_story);
    if (!next_story) return false;
    bool ok = div_story_runtime_load(next_story, cfg->data_dir, bd) == DIV_OK;
    if (ok && bd && map >= 2u)
        (void)div_story_runtime_reload_bd_act_story(next_story, cfg->data_dir, map);
    uint8_t *ada_snap = ok ? malloc(1024u * 1024u) : NULL;
    size_t ada_snap_len = 0u;
    ok = ada_snap && div_ada_serialize_snapshot(ada_snap, 1024u * 1024u, &ada_snap_len) == DIV_OK;
    if (ok) {
        uint32_t act = bd && map >= 1u && map <= 5u ? map : 0u;
        ok = div_ada_init(cfg->campaign, cfg->rules, UINT64_C(0xD171417400000001)) == DIV_OK &&
             div_ada_campaign_reset_to_act(cfg->campaign, act) == DIV_OK;
        if (!ok) (void)div_ada_restore_snapshot(ada_snap, ada_snap_len);
    }
    free(ada_snap);
    if (ok) {
        div_ada_rules_reset(0);
        div_story_runtime_sync_ada(next_story);
        div_story_runtime_free(story);
        *story = *next_story;
    } else {
        div_story_runtime_free(next_story);
    }
    free(next_story);
    return ok;
}

static void reset_play_session(play_t *p, div_world_sim_t *sim)
{
    memset(p->shroud, 0, sizeof p->shroud);
    p->day_phase = sim->day_phase;
    p->hero_anim_clock = 0.0f;
    p->dk_anim_clock = 0.0f;
    p->prev_hero_anim = sim->hero_anim_state;
    p->prev_dk_anim = sim->dk_anim_state;
    p->last_region_name[0] = '\0';
    p->last_game_hour = -1;
    p->reputation = 0;
    p->modal = 0; div_ui_window_init(&p->windows);
    p->active_dialog_open = false; p->active_dialog_request_name[0] = '\0';
    p->active_dialog_npc_name[0] = '\0'; p->active_dialog_name[0] = '\0';
    p->active_dialog_speaker[0] = '\0'; p->dlg_history_count = 0u;
    p->active_dialog_map_id = 0u; p->active_dialog_entity_id = 0u;
    p->active_dialog_world_instance_id = 0u; p->active_dialog_npc_index = 0u;
    p->journal_sel = 0u; p->journal_scroll = 0u; p->book_scroll = 0u;
    p->book_cached_idx = UINT32_MAX; p->active_merchant[0] = '\0';
    p->book_cached_limit = 0; p->book_total_lines = 0u;
    p->book_cached_scroll = 0u; p->book_scroll_offset = 0u;
    p->need_refresh_saves = true;
    sync_paused(p, sim);
}

static void init_campaign_sim(play_t *p, div_world_sim_t *sim, const div_story_runtime_t *story,
                              bool bd, bool dk_joined, uint32_t map, double x, double y)
{
    div_world_sim_free(sim);
    div_world_sim_init(sim, bd, dk_joined, x, y);
    div_world_sim_set_loot_tables(sim, &p->retail_data.treasure, &p->retail_data.itemgen);
    set_retail_skill_names(p, sim);
    div_world_sim_set_map(sim, map);
    div_world_sim_set_retail_mode(sim, p->retail_pop.agent_count > 0u || story->has_story_db);
    if (bd && map >= 2u) sim->bd_started_joined = false;
    if (bd && sim->dk_joined && sim->hero.max_hp > 0)
        (void)div_ada_campaign_soulforge_sync(sim->hero.hp > 0 ? (uint32_t)sim->hero.hp : 0u,
                                              (uint32_t)sim->hero.max_hp);
}

/* New Game uses cfg->save_dir even when the previous session imported a retail save. */
static bool start_new_game(play_t *p, div_world_sim_t *sim, div_world_scene_t *scene,
                           div_story_runtime_t *story, const div_play_config_t *cfg,
                           const char **effective_save_dir, double *stream_x, double *stream_y,
                           double *cam_fx, double *cam_fy)
{
    bool bd = cfg->campaign == DIV_CAMPAIGN_BD;
    const char *new_save_dir = cfg->save_dir;
    div_world_scene_t next_scene = {0};
    if (div_world_scene_open_map(&next_scene, cfg->data_dir, bd, cfg->start_map_or_act, new_save_dir) != DIV_OK ||
        !reset_campaign_story(story, cfg, bd, div_world_scene_current_map(&next_scene))) {
        div_world_scene_close(&next_scene);
        set_toast(p, "New game failed");
        return false;
    }
    uint32_t start_map = div_world_scene_current_map(&next_scene);
    if (bd) (void)div_live_audio_load_bd_act_voice(&p->audio, start_map);
    div_world_scene_close(scene);
    *scene = next_scene;
    if (*effective_save_dir != new_save_dir) {
        *effective_save_dir = new_save_dir;
        if (bd) for (uint32_t act = 1u; act <= 5u; ++act) {
            div_retail_world_pop_free(&p->bd_act_pops[act]);
            (void)div_retail_world_pop_load(&p->bd_act_pops[act], cfg->data_dir, true, act, new_save_dir);
        } else {
            div_retail_world_pop_free(&p->retail_pop);
            (void)div_retail_world_pop_load(&p->retail_pop, cfg->data_dir, false, start_map, new_save_dir);
        }
        for (uint32_t m = bd ? 1u : 0u; m <= (bd ? 5u : 4u); ++m) {
            free(p->door_bits[m]);
            p->door_bits[m] = NULL;
            p->door_bit_count[m] = 0u;
            (void)div_world_scene_load_door_bitset(cfg->data_dir, bd, m, new_save_dir, &p->door_bits[m], &p->door_bit_count[m]);
        }
    }
    reload_map_retail_assets(p, scene, cfg->data_dir, bd, new_save_dir);
    int64_t def_sx = 0, def_sy = 0;
    div_world_scene_find_default_spawn(scene, bd, &def_sx, &def_sy);
    bool bd_dk_joined = bd && (start_map >= 2u || def_sy <= 300 * 64);
    init_campaign_sim(p, sim, story, bd, bd_dk_joined, start_map, (double)def_sx, (double)def_sy);
    reset_play_session(p, sim);
    stream_and_apply_story_effects(p, scene, sim, story, true);
    seed_retail_campaign_state(p, sim, story, false);
    run_campaign_init_story(p, sim, story);
    *stream_x = sim->x; *stream_y = sim->y;
    *cam_fx = sim->x - p->game.width * 0.5; *cam_fy = sim->y - p->game.height * 0.5;
    set_toast(p, "New game started");
    (void)play_cutscene_in_game(p, cfg->data_dir, bd ? "Static/intro.mpg" : "static/scene1.bik", p->headless);
    return true;
}

static void handle_retail_ui_action(play_t *p, div_world_sim_t *sim, div_world_scene_t *scene,
                                    div_story_runtime_t *story, const div_play_config_t *cfg,
                                    const char **effective_save_dir, const char *save_path,
                                    bool bd, double *stream_x, double *stream_y,
                                    double *cam_fx, double *cam_fy,
                                    div_retail_ui_action_t act, int32_t idx)
{
    (void)save_path;
    char msg[128] = {0};
    bool sfx = false;
    switch (act) {
    case DIV_UI_ACT_CLOSE:
        div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_GAMEPLAY);
        break;
    case DIV_UI_ACT_NEW_GAME:
        if (start_new_game(p, sim, scene, story, cfg, effective_save_dir, stream_x, stream_y, cam_fx, cam_fy)) {
            div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_GAMEPLAY);
            sfx = true;
        }
        break;
    case DIV_UI_ACT_OPEN_CHARGEN:
        div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_CHARGEN);
        break;
    case DIV_UI_ACT_OPEN_LOAD:
        div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_LOAD);
        clear_save_slots(p);
        clear_save_scan(p);
        p->retail_ui.selected_idx = 0u;
        p->need_refresh_saves = true;
        break;
    case DIV_UI_ACT_OPEN_OPTIONS:
        p->retail_ui.opt_aspect_4_3 = (p->aspect == DIV_ASPECT_4_3_BORDERS);
        p->retail_ui.opt_hd2d = p->hd2d;
        p->retail_ui.opt_borders_mode = (uint8_t)p->border;
        div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_OPTIONS);
        break;
    case DIV_UI_ACT_QUIT:
        p->platform.should_quit = true;
        break;
    case DIV_UI_ACT_TOGGLE_CAMPAIGN:
        set_toast(p, bd ? "Use --campaign dd1 to switch to DD1" : "Use --campaign bd to switch to BD");
        break;
    case DIV_UI_ACT_SELECT_PRESET:
        if (idx >= 0 && (uint32_t)idx < p->retail_ui.charsel.stat_count) {
            p->retail_ui.preset_stat_idx = (uint32_t)idx;
            const div_charsel_stat_preset_t *pr = &p->retail_ui.charsel.stat_presets[idx];
            memcpy(p->retail_ui.alloc_stats, pr->stats, sizeof p->retail_ui.alloc_stats);
            p->retail_ui.stat_points_left = pr->points_left;
        }
        break;
    case DIV_UI_ACT_STAT_INC:
        if (idx >= 0 && idx < 6 && p->retail_ui.stat_points_left > 0) {
            ++p->retail_ui.alloc_stats[idx];
            --p->retail_ui.stat_points_left;
        }
        break;
    case DIV_UI_ACT_STAT_DEC:
        if (idx >= 0 && idx < 6 && p->retail_ui.alloc_stats[idx] > 1) {
            --p->retail_ui.alloc_stats[idx];
            ++p->retail_ui.stat_points_left;
        }
        break;
    case DIV_UI_ACT_NEXT_LOOK:
        if (p->retail_ui.charsel.look_count > 0u)
            p->retail_ui.preset_look_idx = (p->retail_ui.preset_look_idx + 1u) % p->retail_ui.charsel.look_count;
        break;
    case DIV_UI_ACT_NEXT_HEADPIC:
        if (p->retail_ui.charsel.headpic_count > 0u)
            p->retail_ui.headpic_idx = (p->retail_ui.headpic_idx + 1u) % p->retail_ui.charsel.headpic_count;
        break;
    case DIV_UI_ACT_CONFIRM_CHARGEN:
        if (div_retail_name_allowed(&p->retail_ui.charsel, p->retail_ui.char_name)) {
            sim->hero.str = p->retail_ui.alloc_stats[0];
            sim->hero.con = p->retail_ui.alloc_stats[1];
            sim->hero.agi = p->retail_ui.alloc_stats[2];
            sim->hero.intel = p->retail_ui.alloc_stats[5];
            sim->portrait_id = p->retail_ui.headpic_idx;
            div_world_sim_recalc_stats(sim);
            div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_GAMEPLAY);
            set_toast(p, "Character created");
            sfx = true;
        } else {
            set_toast(p, "Invalid character name");
        }
        break;
    case DIV_UI_ACT_LOAD_SLOT:
        if (idx >= 0 && idx < (int32_t)p->retail_ui.save_slot_count) {
            if (p->retail_ui.selected_idx != (uint32_t)idx) {
                p->retail_ui.selected_idx = (uint32_t)idx;
                p->pending_validate_slot = (uint32_t)idx;
            /* Opens the retail save's act, world, shroud, and door bitsets; binary hero stats remain fresh. */
            } else if (p->save_slot_is_retail_dir[idx]) {
                const char *slot_path = p->save_slot_paths[idx];
                div_world_retail_save_info_t info = {0};
                div_world_scene_t next_scene = {0};
                if (div_world_retail_save_load(slot_path, bd, &info) == DIV_OK && info.valid &&
                    div_world_scene_open_map(&next_scene, cfg->data_dir, bd, info.act_or_map, slot_path) == DIV_OK &&
                    reset_campaign_story(story, cfg, bd, info.act_or_map)) {
                    snprintf(p->active_retail_save_dir, sizeof p->active_retail_save_dir, "%s", slot_path);
                    div_world_scene_close(scene);
                    *scene = next_scene;
                    *effective_save_dir = p->active_retail_save_dir;
                    if (!bd) {
                        div_retail_world_pop_free(&p->retail_pop);
                        (void)div_retail_world_pop_load(&p->retail_pop, cfg->data_dir, false, info.act_or_map, *effective_save_dir);
                    } else {
                        for (uint32_t act = 1u; act <= 5u; ++act) {
                            div_retail_world_pop_free(&p->bd_act_pops[act]);
                            (void)div_retail_world_pop_load(&p->bd_act_pops[act], cfg->data_dir, true, act, *effective_save_dir);
                        }
                        (void)div_live_audio_load_bd_act_voice(&p->audio, info.act_or_map);
                    }
                    for (uint32_t m = bd ? 1u : 0u; m <= (bd ? 5u : 4u); ++m) {
                        free(p->door_bits[m]); p->door_bits[m] = NULL; p->door_bit_count[m] = 0u;
                        (void)div_world_scene_load_door_bitset(cfg->data_dir, bd, m, *effective_save_dir, &p->door_bits[m], &p->door_bit_count[m]);
                    }
                    reload_map_retail_assets(p, scene, cfg->data_dir, bd, *effective_save_dir);
                    int64_t sx = 0, sy = 0;
                    div_world_scene_find_default_spawn(scene, bd, &sx, &sy);
                    bool dk_joined = bd && (info.act_or_map >= 2u || sy <= 300 * 64);
                    if (info.has_shroud_center) {
                        int64_t cx = (int64_t)info.shroud_tx * 64 + 32, cy = (int64_t)info.shroud_ty * 64 + 32;
                        bool found = div_world_scene_is_walkable(scene, cx, cy, bd);
                        for (int r = 1; !found && r <= 8; ++r)
                            for (int y = -r; !found && y <= r; ++y)
                                for (int x = -r; x <= r; ++x) {
                                    if (x != -r && x != r && y != -r && y != r) continue;
                                    int64_t wx = cx + (int64_t)x * 64, wy = cy + (int64_t)y * 64;
                                    if (div_world_scene_is_walkable(scene, wx, wy, bd)) {
                                        sx = wx; sy = wy; found = true; break;
                                    }
                                }
                        if (found && div_world_scene_is_walkable(scene, cx, cy, bd)) { sx = cx; sy = cy; }
                    }
                    init_campaign_sim(p, sim, story, bd, dk_joined, info.act_or_map, (double)sx, (double)sy);
                    reset_play_session(p, sim);
                    stream_and_apply_story_effects(p, scene, sim, story, true);
                    seed_retail_campaign_state(p, sim, story, true);
                    run_campaign_init_story(p, sim, story);
                    *stream_x = sim->x; *stream_y = sim->y;
                    *cam_fx = sim->x - p->game.width * 0.5; *cam_fy = sim->y - p->game.height * 0.5;
                    div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_GAMEPLAY);
                    set_toast(p, "Opened retail area (world/act loaded)");
                } else {
                    div_world_scene_close(&next_scene);
                    set_toast(p, "Retail save load failed");
                    p->need_refresh_saves = true;
                }
            } else {
                if (quickload_game(p, sim, scene, story, cfg->data_dir, *effective_save_dir,

                                   p->save_slot_paths[idx], p->save_slot_allow_symlink[idx], p->save_slot_hashes[idx], bd, stream_x, stream_y, cam_fx, cam_fy))
                    div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_GAMEPLAY);
                else p->need_refresh_saves = true;
            }
        }
        break;
    case DIV_UI_ACT_OPT_TOGGLE_ASPECT:
        p->aspect = (p->aspect == DIV_ASPECT_4_3_BORDERS) ? DIV_ASPECT_WIDESCREEN : DIV_ASPECT_4_3_BORDERS;
        p->retail_ui.opt_aspect_4_3 = (p->aspect == DIV_ASPECT_4_3_BORDERS);
        (void)resize_play(p, p->layout.win_w, p->layout.win_h);
        break;
    case DIV_UI_ACT_OPT_TOGGLE_HD2D:
        p->hd2d = !p->hd2d;
        p->retail_ui.opt_hd2d = p->hd2d;
        break;
    case DIV_UI_ACT_OPT_CYCLE_BORDERS:
        p->border = (p->border + 1u) % 4u;
        p->retail_ui.opt_borders_mode = (uint8_t)p->border;
        (void)resize_play(p, p->layout.win_w, p->layout.win_h);
        break;
    case DIV_UI_ACT_OPT_MUSIC_DELTA: {
        int32_t v = (int32_t)p->retail_ui.opt_music_vol + idx;
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        p->retail_ui.opt_music_vol = (uint8_t)v;
        div_live_audio_set_volumes(&p->audio, p->retail_ui.opt_music_vol, p->retail_ui.opt_sfx_vol);
        break;
    }
    case DIV_UI_ACT_OPT_SFX_DELTA: {
        int32_t v = (int32_t)p->retail_ui.opt_sfx_vol + idx;
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        p->retail_ui.opt_sfx_vol = (uint8_t)v;
        div_live_audio_set_volumes(&p->audio, p->retail_ui.opt_music_vol, p->retail_ui.opt_sfx_vol);
        break;
    }
    case DIV_UI_ACT_OPT_SCALE_DELTA: {
        float ns = p->retail_ui.opt_ui_scale + (idx < 0 ? -0.1f : 0.1f);
        if (ns < DIV_UI_SCALE_MIN) ns = DIV_UI_SCALE_MIN;
        if (ns > DIV_UI_SCALE_MAX) ns = DIV_UI_SCALE_MAX;
        p->retail_ui.opt_ui_scale = ns;
        break;
    }
    case DIV_UI_ACT_INV_PAGE: {
        uint32_t count = div_world_sim_total_items(sim);
        uint32_t max_page = count ? (count - 1u) / 16u : 0u;
        uint32_t page = p->retail_ui.inv_page;
        if (page > max_page) page = max_page;
        if (idx < 0 && page > 0u) --page;
        else if (idx > 0 && page < max_page) ++page;
        p->retail_ui.inv_page = page;
        break;
    }
    case DIV_UI_ACT_ALCHEMY_RECIPE:
        if (idx >= 0 && idx < 4)
            sfx = div_world_sim_alchemy_recipe(sim, (uint32_t)idx, msg, sizeof msg);
        break;
    case DIV_UI_ACT_SOCKET_CHARM: {
        uint32_t count = div_world_sim_total_items(sim);
        uint32_t gear = count, charm = count;
        if (p->retail_ui.selected_idx < count) {
            const div_sim_item_t *it = div_world_sim_item_at_const(sim, p->retail_ui.selected_idx);
            if (it && it->qty > 0 && (it->kind == DIV_ITEM_WEAPON || it->kind == DIV_ITEM_ARMOR))
                gear = p->retail_ui.selected_idx;
        }
        for (uint32_t i = 0; i < count; ++i) {
            const div_sim_item_t *it = div_world_sim_item_at_const(sim, i);
            if (!it || it->qty <= 0) continue;
            if (gear == count && it->equipped && (it->kind == DIV_ITEM_WEAPON || it->kind == DIV_ITEM_ARMOR)) gear = i;
            if (charm == count && div_world_sim_item_is_charm(it)) charm = i;
        }
        if (gear < count && charm < count)
            sfx = div_world_sim_socket_charm(sim, gear, charm, msg, sizeof msg);
        else snprintf(msg, sizeof msg, "%s", gear == count ? "Select weapon or armor" : "No charm available");
        break;
    }
    case DIV_UI_ACT_DOLL_CLASS:
        if (idx >= 0 && idx < 4)
            sfx = div_world_sim_set_doll_class(sim, (uint8_t)idx, msg, sizeof msg);
        break;
    case DIV_UI_ACT_INV_IDENTIFY:
        sfx = div_world_sim_identify_item(sim, p->retail_ui.selected_idx, msg, sizeof msg);
        break;
    case DIV_UI_ACT_DOLL_EQUIP:
        sfx = div_world_sim_equip_doll(sim, p->retail_ui.selected_idx, msg, sizeof msg);
        break;
    case DIV_UI_ACT_DK_STANCE:
        div_world_sim_set_dk_stance(sim, (uint8_t)((sim->dk_stance + 1u) % 3u));
        snprintf(msg, sizeof msg, "Death Knight stance: %u", (unsigned)sim->dk_stance);
        break;
    case DIV_UI_ACT_TRADE_GIFT:
        if (sim->active_merchant_slot < sim->merchant_count && sim->active_merchant_slot < DIV_SIM_MAX_MERCHANTS && sim->hero.gold >= 25) {
            div_sim_merchant_t *merchant = &sim->merchants[sim->active_merchant_slot];
            sim->hero.gold -= 25;
            merchant->attitude = merchant->attitude > INT32_MAX - 10 ? INT32_MAX : merchant->attitude + 10;
            snprintf(msg, sizeof msg, "Gift given");
            sfx = true;
        } else snprintf(msg, sizeof msg, "No merchant or insufficient gold");
        break;
    case DIV_UI_ACT_INV_SPLIT: {
        uint32_t count = div_world_sim_total_items(sim), selected = p->retail_ui.selected_idx;
        bool dk = sim->is_bd && sim->dk_joined && sim->party_active;
        div_sim_item_t *item = div_world_sim_item_at(sim, selected);
        uint32_t limit = dk ? DIV_SIM_MAX_ITEMS : DIV_SIM_TOTAL_ITEMS;
        uint32_t dest = 0;
        while (dest < count) { div_sim_item_t *slot = div_world_sim_item_at(sim, dest); if (!slot->equipped && slot->qty <= 0) break; ++dest; }
        if (item && item->qty > 1 && !item->equipped && (dest < count || count < limit)) {
            drop_queued_item_slot(sim, dk, dest);
            div_sim_item_t copy = *item;
            div_sim_item_ext_t ext = dk ? sim->dk_item_ext[selected] : sim->item_ext[selected];
            copy.id = dest < count ? div_world_sim_item_at(sim, dest)->id : count + 1u;
            copy.qty = item->qty / 2;
            item->qty -= copy.qty;
            if (dest < count) { *div_world_sim_item_at(sim, dest) = copy; if (dk) { memset(&sim->dk_item_ext[dest], 0, sizeof sim->dk_item_ext[dest]); sim->dk_item_ext[dest] = ext; } else { memset(&sim->item_ext[dest], 0, sizeof sim->item_ext[dest]); sim->item_ext[dest] = ext; } }
            else if (dk) { sim->dk_items[sim->dk_item_count++] = copy; sim->dk_item_ext[count] = ext; }
            else if (sim->item_count < DIV_SIM_MAX_ITEMS) { sim->items[sim->item_count++] = copy; sim->item_ext[count] = ext; }
            else { sim->extra_items[sim->extra_item_count++] = copy; sim->item_ext[count] = ext; }
            snprintf(msg, sizeof msg, "Stack split"); sfx = true;
        } else snprintf(msg, sizeof msg, "%s", item && item->qty > 1 && !item->equipped && dest == count && count >= limit ? "Inventory full" : "Cannot split stack");
        break;
    }
    case DIV_UI_ACT_INV_USE_OR_EQUIP:
        if (idx >= 0) {
            p->retail_ui.selected_idx = (uint32_t)idx;
            if (sim->paused) { queue_cmd_toast(p,sim, DIV_CMD_USE_ITEM, (uint32_t)idx, 0, 0); }
            else sfx = div_world_sim_use_item(sim, (uint32_t)idx, msg, sizeof msg);
        }
        break;
    case DIV_UI_ACT_INV_UNEQUIP:
        if (idx >= 0 && idx < (int32_t)DIV_RETAIL_EQUIP_SLOTS)
            sfx = div_world_sim_unequip_slot(sim, (uint8_t)idx, msg, sizeof msg);
        break;
    case DIV_UI_ACT_INV_REPAIR_ALL:
    case DIV_UI_ACT_TRADE_REPAIR:
        sfx = div_world_sim_repair_all(sim, msg, sizeof msg);
        break;
    case DIV_UI_ACT_ALCHEMY:
        sfx = div_world_sim_alchemy(sim, msg, sizeof msg);
        break;
    case DIV_UI_ACT_ENCHANT:
        sfx = div_world_sim_enchant(sim, msg, sizeof msg);
        break;
    case DIV_UI_ACT_SKILL_CATEGORY:
        if (idx >= 0 && idx < (bd ? 4 : 3)) p->retail_ui.skill_category = (uint8_t)idx;
        break;
    case DIV_UI_ACT_SKILL_USE:
        if (idx >= 0 && (uint32_t)idx < DIV_SIM_MAX_SKILLS) {
            sfx = div_world_sim_use_skill_scene(sim, scene, (uint32_t)idx, story, msg, sizeof msg);
            if (sfx) div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_GAMEPLAY);
        }
        break;
    case DIV_UI_ACT_SKILL_LEARN:
        if (idx >= 0 && (uint32_t)idx < p->retail_ui.skills.count) {
            uint8_t lv = p->retail_ui.skill_levels[idx];
            int32_t cost = lv < 5u ? p->retail_ui.skills.skills[idx].level_cost[lv] : 0;
            if (lv < 5u && cost <= 0) cost = 1;
            if (lv < 5u && p->retail_ui.skill_points >= cost) {
                p->retail_ui.skill_points -= cost;
                p->retail_ui.skill_levels[idx] = (uint8_t)(lv + 1u);
                if ((uint32_t)idx < DIV_SIM_MAX_SKILLS) {
                    sim->skill_levels[idx] = (uint8_t)(lv + 1u);
                    div_world_sim_recalc_stats(sim);
                }
                const char *sn = p->retail_ui.skills.skills[idx].name;
                if (strstr(sn, "Trader") && sim->hero.trade_skill < 5u) ++sim->hero.trade_skill;
                else if (strstr(sn, "Lockpick") && sim->hero.lockpick_skill < 5u) ++sim->hero.lockpick_skill;
                else if (strstr(sn, "Pickpocket") && sim->hero.pickpocket_skill < 5u) ++sim->hero.pickpocket_skill;
                snprintf(msg, sizeof msg, "Learned %s (Lv %u)", sn, (unsigned)(lv + 1u));
                sfx = true;
            } else {
                snprintf(msg, sizeof msg, "%s", lv >= 5u ? "Skill already maxed" : "Not enough skill points");
            }
        }
        break;
    case DIV_UI_ACT_SKILL_SUMMON_DOLL:
        sfx = div_world_sim_toggle_doll(sim, msg, sizeof msg);
        break;
    case DIV_UI_ACT_BATTLEFIELD_TOGGLE:
        sfx = (idx == 1) ? div_world_sim_exit_battlefield(sim, msg, sizeof msg)
                         : div_world_sim_enter_battlefield(sim, msg, sizeof msg);
        if (sfx) div_retail_ui_set_screen(&p->retail_ui, DIV_UI_SCREEN_GAMEPLAY);
        break;
    case DIV_UI_ACT_TRADE_BUY:
        if (idx >= 0) sfx = div_world_sim_buy_item(sim, (uint32_t)idx, msg, sizeof msg);
        break;
    case DIV_UI_ACT_TRADE_SELL:
        if (idx >= 0) sfx = div_world_sim_sell_item(sim, (uint32_t)idx, msg, sizeof msg);
        break;
    default:
        break;
    }
    if (msg[0]) set_toast(p, msg);
    if (sfx) div_live_audio_play_event(&p->audio, DIV_SFX_UI_CLICK, sfx_gain(p, 0.4f));
}
static void interact_nearest(play_t *p, div_world_sim_t *sim, div_story_runtime_t *story,
                             bool bd, uint32_t *dialog_npc, uint32_t *dialog_stage,
                             div_story_dialog_t *active_dlg)
{
    double ax=(sim->dk_joined && sim->party_active)?sim->dkx:sim->x, ay=(sim->dk_joined && sim->party_active)?sim->dky:sim->y;
    double best=110.0, best_portal=110.0;
    uint32_t id=0, portal_id=0;
    for (uint32_t i=0;i<sim->entity_count;i++) {
        div_sim_entity_t *v=&sim->entities[i];
        if (v->kind==DIV_ENT_PORTAL) {
            double d=hypot(v->x-ax,v->y-ay);
            if (d<best_portal) { best_portal=d; portal_id=v->id; }
            continue;
        }
        if (!(v->kind==DIV_ENT_NPC || v->kind==DIV_ENT_DOOR || v->kind==DIV_ENT_LEVER || v->kind==DIV_ENT_SWITCH || (v->kind==DIV_ENT_TRAP && v->alive) || ((v->kind==DIV_ENT_CHEST || v->kind==DIV_ENT_LOOT) && !v->looted))) continue;
        double d=hypot(v->x-ax,v->y-ay);
        if (d<best) { best=d; id=v->id; }
    }
    if (!id) id=portal_id;
    if (id) {
        if (sim->paused) { queue_cmd_toast(p,sim,DIV_CMD_INTERACT,id,0,0); }
        else interact(p,sim,story,bd,id,dialog_npc,dialog_stage,active_dlg);
    }
}

static uint32_t portal_map_hint(const char *name, bool bd)
{
    if (!name) return UINT32_MAX;
    char lower[256]; size_t i = 0;
    for (; name[i] && i + 1u < sizeof lower; ++i)
        lower[i] = (char)tolower((unsigned char)name[i]);
    lower[i] = '\0';
    if (bd) {
        for (const char *s = lower; (s = strstr(s, "act")) != NULL; ++s) {
            const char *n = s + 3;
            while (*n == ' ' || *n == '_' || *n == '-') ++n;
            if (*n >= '1' && *n <= '5' && !isdigit((unsigned char)n[1]))
                return (uint32_t)(*n - '0');
        }
    } else {
        for (const char *s = lower; (s = strstr(s, "map")) != NULL; ++s) {
            const char *n = s + 3;
            while (*n == ' ' || *n == '_' || *n == '-') ++n;
            if (*n >= '0' && *n <= '4' && !isdigit((unsigned char)n[1]))
                return (uint32_t)(*n - '0');
        }
        if (strstr(lower, "catacomb") || strstr(lower, "dungeon")) return 1u;
        if (strstr(lower, "wasteland")) return 2u;
        if (strstr(lower, "council")) return 3u;
        if (strstr(lower, "rivellon") || strstr(lower, "verdistis") ||
            strstr(lower, "stormfist")) return 0u;
    }
    return UINT32_MAX;
}

static void resolve_streamed_portals(const play_t *p, div_world_sim_t *sim)
{
    if (p->retail_data.locations.count > 0u) {
        for (uint32_t i = 0; i < sim->entity_count; ++i) {
            div_sim_entity_t *e = &sim->entities[i];
            if (e->kind != DIV_ENT_PORTAL || e->portal_target_map != UINT32_MAX) continue;
            const char *oname = e->world_instance_id
                ? div_retail_world_pop_find_osiris_name(&p->retail_pop, (uint32_t)(e->world_instance_id & 0xFFFFFFFFu))
                : NULL;
            const div_location_entry_t *loc = oname ? div_locations_find(&p->retail_data.locations, oname) : NULL;
            const char *target = loc ? loc->name : NULL;
            if (!loc && oname && p->retail_data.traps.count > 0u) {
                for (uint32_t t = 0; t < p->retail_data.traps.count; ++t) {
                    const div_trap_entry_t *tr = &p->retail_data.traps.entries[t];
                    if (tr->teleport_target[0] && strstr(oname, tr->teleport_target) != NULL) {
                        const div_location_entry_t *cand = div_locations_find(&p->retail_data.locations, tr->teleport_target);
                        if (cand && cand->x > 0 && cand->y > 0) { loc = cand; target = tr->teleport_target; break; }
                    }
                }
            }
            if (loc && loc->x > 0 && loc->y > 0) {
                uint32_t map = portal_map_hint(target, sim->is_bd);
                if (map == UINT32_MAX) map = portal_map_hint(loc->name, sim->is_bd);
                if (map == UINT32_MAX && sim->is_bd) map = portal_map_hint(oname, true);
                if (map == UINT32_MAX) map = sim->current_map_or_act;
                e->portal_target_map = map;
                e->portal_tx = loc->x / 64;
                e->portal_ty = loc->y / 64;
            }
        }
    }
}

typedef struct {
    uint32_t map_id;
    uint32_t entity_id;
    uint64_t world_instance_id;
    uint32_t npc_index;
    char dialog_name[64];
} scan_res_key_t;

static uint64_t scan_res_hash(uint32_t map_id, uint32_t eid, uint64_t wid, uint32_t nidx, const char *canon_dlg)
{
    uint64_t h = UINT64_C(14695981039346656037);
    uint32_t key_eid = (wid == 0u) ? eid : 0u;
    for (unsigned b = 0u; b < 4u; ++b) h = (h ^ (((uint64_t)map_id >> (b * 8u)) & 0xFFu)) * UINT64_C(1099511628211);
    for (unsigned b = 0u; b < 4u; ++b) h = (h ^ (((uint64_t)key_eid >> (b * 8u)) & 0xFFu)) * UINT64_C(1099511628211);
    for (unsigned b = 0u; b < 8u; ++b) h = (h ^ ((wid >> (b * 8u)) & 0xFFu)) * UINT64_C(1099511628211);
    for (unsigned b = 0u; b < 4u; ++b) h = (h ^ (((uint64_t)nidx >> (b * 8u)) & 0xFFu)) * UINT64_C(1099511628211);
    if (canon_dlg) {
        for (const char *p = canon_dlg; *p; ++p) {
            unsigned char c = (unsigned char)*p;
            if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
            h = (h ^ (uint64_t)c) * UINT64_C(1099511628211);
        }
    }
    h ^= h >> 30;
    h *= UINT64_C(0xbf58476d1ce4e5b9);
    h ^= h >> 27;
    h *= UINT64_C(0x94d049bb133111eb);
    h ^= h >> 31;
    return h;
}

static bool scan_res_insert(uint32_t *slots, size_t cap, scan_res_key_t *keys, uint32_t *key_count,
                            uint32_t map_id, uint32_t eid, uint64_t wid, uint32_t nidx, const char *canon_dlg)
{
    uint32_t key_eid = (wid == 0u) ? eid : 0u;
    size_t mask = cap - 1u;
    size_t s = (size_t)scan_res_hash(map_id, eid, wid, nidx, canon_dlg) & mask;
    while (slots[s] != UINT32_MAX) {
        const scan_res_key_t *k = &keys[slots[s]];
        if (k->map_id == map_id && k->entity_id == key_eid && k->world_instance_id == wid && k->npc_index == nidx &&
            play_ci_eq(k->dialog_name, canon_dlg ? canon_dlg : ""))
            return false;
        s = (s + 1u) & mask;
    }
    uint32_t idx = (*key_count)++;
    keys[idx].map_id = map_id;
    keys[idx].entity_id = key_eid;
    keys[idx].world_instance_id = wid;
    keys[idx].npc_index = nidx;
    snprintf(keys[idx].dialog_name, sizeof(keys[idx].dialog_name), "%s", canon_dlg ? canon_dlg : "");
    slots[s] = idx;
    return true;
}

int div_play_run_interactive(const div_play_config_t *cfg)
{
    if (!cfg || !cfg->data_dir || !cfg->width || !cfg->height) return 1;
    bool bd=cfg->campaign==DIV_CAMPAIGN_BD, ada=false, story_ready=false, resize_failed=false, present_failed=false;
    bool keys[DIV_KEY_COUNT]={false};
    play_t p={0}; div_world_scene_t scene={0}; div_story_runtime_t story={0}; div_world_sim_t sim={0};
    p.keys = keys;
    p.data_dir = cfg->data_dir;
    p.headless = cfg->headless;
    p.pending_validate_slot = UINT32_MAX;
    p.book_cached_idx=UINT32_MAX; p.book_cached_scroll=UINT32_MAX;
    uint32_t dialog_npc=0, dialog_stage=0, frame=0, last_voiced_cue=0, last_failed_voice_cue=0, observed_voice_cue=0; bool p2_prev_btn0=false, p2_prev_btn1=false; div_story_dialog_t active_dlg={0};
    char observed_voice_name[64] = {0}, last_voiced_name[64] = {0}, last_failed_voice_name[64] = {0};
    bool pending_scan_valid = false;
    uint32_t prev_pending_count = 0u, prev_alias_count = 0u, prev_events_dispatched = 0u;
    uint32_t prev_map_act = 0u, prev_cleared_count = 0u, prev_pending_modal = 0u;
    uint64_t prev_npc_sig = 0u;
    uint64_t prev_pending_gen = 0u;
    uint64_t prev_dd1_flags[32] = {0};
    input_script_t script={0}; bool script_active=false;
    coop_state_t coop={0};
    int result=1; int64_t sx=0,sy=0,camx=0,camy=0;
    if (cfg->input_script && cfg->input_script[0]) {
        if (!script_load(&script, cfg->input_script)) {
            fprintf(stderr, "failed to load input script: %s\n", cfg->input_script);
            goto done;
        }
        script_active = true;
    }
    div_world_retail_save_info_t save_info={0};
    const char *effective_save_dir=cfg->save_dir;
    char default_save_path[1024];
    const char *save_name = bd ? "divinity_bd_quicksave.divs1" : "divinity_dd1_quicksave.divs1";
    const char *save_path = NULL;
    if (cfg->save_file && cfg->save_file[0]) {
        save_path = cfg->save_file;
    } else if (cfg->save_dir && cfg->save_dir[0]) {
        size_t sdl = strlen(cfg->save_dir);
        int sn = snprintf(default_save_path, sizeof(default_save_path),
                          (sdl && (cfg->save_dir[sdl - 1u] == '/' || cfg->save_dir[sdl - 1u] == '\\'))
                              ? "%.960s%s" : "%.960s/%s",
                          cfg->save_dir, save_name);
        save_path = (sn > 0 && (size_t)sn < sizeof(default_save_path)) ? default_save_path : save_name;
    } else {
        save_path = save_name;
    }
    p.border=cfg->borders; p.aspect=cfg->aspect; p.hd2d=cfg->hd2d;
    div_side_borders_init(&p.sb); div_ui_window_init(&p.windows);
    div_retail_ui_init(&p.retail_ui, bd);
    (void)div_retail_ui_load_dir(&p.retail_ui, cfg->data_dir, bd);
    p.retail_ui.opt_aspect_4_3 = (cfg->aspect == DIV_ASPECT_4_3_BORDERS);
    p.retail_ui.opt_hd2d = cfg->hd2d;
    p.retail_ui.opt_borders_mode = (uint8_t)cfg->borders;
    p.need_refresh_saves = true;
    if (cfg->initial_ui_screen != DIV_UI_SCREEN_GAMEPLAY)
        div_retail_ui_set_screen(&p.retail_ui, cfg->initial_ui_screen);
    else if (cfg->start_menu)
        div_retail_ui_set_screen(&p.retail_ui, DIV_UI_SCREEN_TITLE);
    if (cfg->import_retail_save && cfg->import_retail_save[0]) {
        if (div_world_retail_save_load(cfg->import_retail_save,bd,&save_info)!=DIV_OK) {
            fprintf(stderr,"failed to import retail save: %s\n",cfg->import_retail_save);
            goto done;
        }
        effective_save_dir=cfg->import_retail_save;
        set_toast(&p,"Imported retail save (world + spawn)");
    }
    if (bd)
        for (uint32_t act = 1u; act <= 5u; ++act)
            (void)div_retail_world_pop_load(&p.bd_act_pops[act], cfg->data_dir, true, act, effective_save_dir);
    for (uint32_t m = bd ? 1u : 0u; m <= (bd ? 5u : 4u); ++m)
        (void)div_world_scene_load_door_bitset(cfg->data_dir, bd, m, effective_save_dir, &p.door_bits[m], &p.door_bit_count[m]);
    if (div_world_scene_open_map(&scene,cfg->data_dir,bd,cfg->start_map_or_act,effective_save_dir)!=DIV_OK) goto done;
    if (div_retail_data_load(&p.retail_data, cfg->data_dir, bd, div_world_scene_current_map(&scene)) != DIV_OK)
        fprintf(stderr, "failed to load retail data for map %u\n", div_world_scene_current_map(&scene));
    if (div_retail_gfx_load(&p.retail_gfx, cfg->data_dir, bd, div_world_scene_current_map(&scene)) != DIV_OK)
        fprintf(stderr, "failed to load retail graphics for map %u\n", div_world_scene_current_map(&scene));
    div_world_scene_set_retail_gfx(&scene, &p.retail_gfx);
    if (div_retail_world_pop_load(&p.retail_pop, cfg->data_dir, bd, div_world_scene_current_map(&scene), effective_save_dir) != DIV_OK)
        fprintf(stderr, "failed to load retail population for map %u\n", div_world_scene_current_map(&scene));
    if (div_live_audio_init(&p.audio,cfg->data_dir,bd,cfg->headless)!=DIV_OK) goto done;
    uint32_t start_map=div_world_scene_current_map(&scene);
    if (bd && start_map >= 2u && start_map <= 4u)
        (void)div_live_audio_load_bd_act_voice(&p.audio, start_map);
    divinity_init(); ada=true;
    if (div_ada_init(cfg->campaign,cfg->rules,UINT64_C(0xD171417400000001))!=DIV_OK) goto done;
    div_ada_rules_reset(0); div_ada_osiris_reset(); div_ada_quest_reset(); div_ada_campaign_reset(cfg->campaign);
    story_ready=true;
    if (div_story_runtime_init(&story,cfg->data_dir,bd)!=DIV_OK) goto done;
    if (bd && start_map >= 2u && start_map <= 5u)
        (void)div_story_runtime_reload_bd_act_story(&story, cfg->data_dir, start_map);
    int64_t def_sx=0, def_sy=0;
    div_world_scene_find_default_spawn(&scene,bd,&def_sx,&def_sy);
    sx=def_sx; sy=def_sy;
    if (cfg->has_cam) { sx=(int64_t)cfg->start_cam_tx*64+32; sy=(int64_t)cfg->start_cam_ty*64+32; }
    if (save_info.has_shroud_center && !cfg->has_cam &&
        (bd ? (cfg->start_map_or_act==0u || cfg->start_map_or_act==1u) : cfg->start_map_or_act==0u)) {
        int64_t cx=(int64_t)save_info.shroud_tx*64+32, cy=(int64_t)save_info.shroud_ty*64+32;
        bool found=div_world_scene_is_walkable(&scene,cx,cy,bd);
        for (int r=1; !found && r<=8; ++r) {
            for (int dy=-r; !found && dy<=r; ++dy) {
                for (int dx=-r; dx<=r; ++dx) {
                    if (dx!=-r && dx!=r && dy!=-r && dy!=r) continue;
                    int64_t x=cx+(int64_t)dx*64, y=cy+(int64_t)dy*64;
                    if (div_world_scene_is_walkable(&scene,x,y,bd)) {
                        cx=x; cy=y; found=true; break;
                    }
                }
            }
        }
        if (found) { sx=cx; sy=cy; }
    }
    /* In BD, Acts 2-5 always have the Death Knight joined; in Act 1, rows <= 300 are the post-join Citadel/Temple region (rows > 300 are the Prison start). */
    /* Derive initial party membership from map/act default spawn, independent of camera/shroud override. */
    bool bd_dk_joined=bd && (start_map>=2u || def_sy<=300*64);
    div_world_sim_init(&sim,bd,bd_dk_joined,(double)def_sx,(double)def_sy);
    div_world_sim_set_loot_tables(&sim, &p.retail_data.treasure, &p.retail_data.itemgen);
    set_retail_skill_names(&p, &sim);
    div_world_sim_set_map(&sim,start_map);
    if (p.retail_pop.agent_count > 0u || story.has_story_db)
        div_world_sim_set_retail_mode(&sim, true);
    if (bd && start_map >= 2u) sim.bd_started_joined = false;
    sim.x=(double)sx; sim.y=(double)sy;
    sim.dkx=(double)sx-32.0; sim.dky=(double)sy;
    if (bd) {
        uint32_t act=div_world_scene_current_map(&scene);
        if (act>=1u && act<=5u) {
            uint32_t active_act=0, gen=0;
            if (div_ada_campaign_stage_act(act,0,act,0,0)!=DIV_OK ||
                div_ada_campaign_validate_and_commit_act(1,1,1,&active_act,&gen)!=DIV_OK) goto done;
        }
        if (sim.dk_joined && sim.hero.max_hp > 0)
            (void)div_ada_campaign_soulforge_sync(sim.hero.hp > 0 ? (uint32_t)sim.hero.hp : 0u,
                                                  (uint32_t)sim.hero.max_hp);
    }
    stream_and_apply_story_effects(&p, &scene, &sim, &story, true);
    seed_retail_campaign_state(&p, &sim, &story, cfg->import_retail_save && cfg->import_retail_save[0]);
    run_campaign_init_story(&p, &sim, &story);
    double stream_x=sim.x, stream_y=sim.y;
    const div_platform_config_t pc={.width=cfg->width,.height=cfg->height,.title=bd?"Beyond Divinity - Clean-Room Port":"Divine Divinity - Clean-Room Port",.gl_profile=DIV_GL_NONE,.headless=cfg->headless};
    if (div_platform_init(&p.platform,&pc)!=DIV_OK) goto done;
    bool effective_headless = cfg->headless || p.platform.backend == DIV_PLATFORM_HEADLESS;
    p.headless = effective_headless;
    if (effective_headless && cfg->max_frames == 0 && !script_active) {
        fprintf(stderr, "headless interactive mode requires --max-frames N\n");
        goto done;
    }
    if ((cfg->coop_host || cfg->coop_join) && !coop_start(&coop, cfg)) goto done;
    if (!resize_play(&p,cfg->width,cfg->height)) goto done;
    double cam_fx=(double)sx-p.game.width*0.5, cam_fy=(double)sy-p.game.height*0.5;
    uint32_t pan_pct = cfg->pan_speed_pct ? cfg->pan_speed_pct : 100u;
    if (pan_pct < 50u) pan_pct = 50u;
    if (pan_pct > 300u) pan_pct = 300u;
    double cam_alpha = fmin(1.0, 0.18 * ((double)pan_pct / 100.0));
    const double fixed_dt=1.0/60.0; uint64_t last_ms=div_platform_ticks_ms(); double accum_s=fixed_dt;
    while (!p.platform.should_quit && (!cfg->max_frames || frame<cfg->max_frames)) {
        uint64_t frame_start_ms=div_platform_ticks_ms(); unsigned steps=0;
        if (effective_headless) steps=1u;
        else {
            double frame_s=frame_start_ms>=last_ms?(double)(frame_start_ms-last_ms)/1000.0:0.0;
            if (frame_s>0.25) frame_s=0.25;
            accum_s+=frame_s;
            while (accum_s>=fixed_dt && steps<8u) { accum_s-=fixed_dt; ++steps; }
        }
        last_ms=frame_start_ms;
        if (script_active) script_step_frame(&script, &p);
        if (p.retail_ui.screen == DIV_UI_SCREEN_LOAD) {
            if (p.need_refresh_saves) {
                start_save_scan(&p, cfg->save_dir, effective_save_dir, save_path);
                p.need_refresh_saves = false;
                if (p.scan_quicksave_path || p.scan_dir_idx < p.scan_dir_count || !p.retail_saves_scanned)
                    step_save_scan(&p, bd, &story);
            } else if (p.pending_validate_slot != UINT32_MAX) {
                validate_selected_save_slot(&p, bd, &story);
                if (p.need_refresh_saves) {
                    start_save_scan(&p, cfg->save_dir, effective_save_dir, save_path);
                    p.need_refresh_saves = false;
                }
            } else if (p.scan_quicksave_path || p.scan_dir_idx < p.scan_dir_count || !p.retail_saves_scanned) {
                step_save_scan(&p, bd, &story);
            }
        } else {
            p.pending_validate_slot = UINT32_MAX;
            if (p.scan_quicksave_path || p.scan_dir_count > 0u) clear_save_scan(&p);
        }
        div_platform_event_t e;
        for (;;) {
            div_platform_set_text_input(&p.platform, p.retail_ui.screen == DIV_UI_SCREEN_CHARGEN);
            bool scripted = script_active && script_pop_ev(&script, &e);
            if (!scripted && !div_platform_poll_event(&p.platform,&e)) break;
            if (e.kind==DIV_EVENT_QUIT) p.platform.should_quit=true;
            if (e.kind==DIV_EVENT_WINDOW_RESIZED && e.width && e.height && !resize_play(&p,e.width,e.height)) { p.platform.should_quit=true; resize_failed=true; }
            if (p.platform.should_quit) break;
            bool chargen = p.retail_ui.screen == DIV_UI_SCREEN_CHARGEN;
            if (e.kind == DIV_EVENT_TEXT_INPUT) {
                if (chargen) div_ui_text_append(p.retail_ui.char_name, sizeof p.retail_ui.char_name,
                                                e.text, &p.retail_ui.charsel);
                continue;
            }
            if ((e.kind==DIV_EVENT_KEY_DOWN || e.kind==DIV_EVENT_KEY_UP) && e.key<DIV_KEY_COUNT) {
                bool down=e.kind==DIV_EVENT_KEY_DOWN; keys[e.key]=down && !chargen;
                if (chargen && e.key != DIV_KEY_ESCAPE) {
                    if (down && (e.key == DIV_KEY_BACKSPACE || (scripted && e.key == DIV_KEY_MINUS)))
                        div_ui_text_backspace(p.retail_ui.char_name, sizeof p.retail_ui.char_name);
                    else if (down && !e.key_repeat && e.key == DIV_KEY_RETURN)
                        handle_retail_ui_action(&p,&sim,&scene,&story,cfg,&effective_save_dir,
                                                save_path,bd,&stream_x,&stream_y,&cam_fx,&cam_fy,
                                                DIV_UI_ACT_CONFIRM_CHARGEN,-1);
                    else if (down && scripted) {
                        char ch = script_chargen_char(e.key);
                        if (ch && !(e.key == DIV_KEY_SPACE && !p.retail_ui.char_name[0])) {
                            char text[2] = { ch, '\0' };
                            div_ui_text_append(p.retail_ui.char_name, sizeof p.retail_ui.char_name,
                                               text, &p.retail_ui.charsel);
                        }
                    }
                    continue;
                }
                if (down && p.retail_ui.screen==DIV_UI_SCREEN_GAMEPLAY && p.modal==2 &&
                    (e.key==DIV_KEY_UP || e.key==DIV_KEY_DOWN)) {
                    uint32_t jcnt=div_story_runtime_journal_count(&story);
                    if (jcnt>0u) {
                        if (e.key==DIV_KEY_UP && p.journal_sel>0u) p.journal_sel--;
                        else if (e.key==DIV_KEY_DOWN && p.journal_sel+1u<jcnt) p.journal_sel++;
                        if (p.journal_sel<p.journal_scroll) p.journal_scroll=p.journal_sel;
                        if (p.journal_sel>=p.journal_scroll+8u) p.journal_scroll=p.journal_sel-7u;
                    }
                }
                else if (down && !e.key_repeat) {
                    if (e.key==DIV_KEY_ESCAPE) {
                        if (p.retail_ui.screen!=DIV_UI_SCREEN_GAMEPLAY) div_retail_ui_set_screen(&p.retail_ui,DIV_UI_SCREEN_GAMEPLAY);
                        else if (p.modal) close_modal(&p, &sim, &story);
                        else p.platform.should_quit=true;
                    }
                    else if (e.key==DIV_KEY_I && !p.modal) {
                        div_retail_ui_set_screen(&p.retail_ui, p.retail_ui.screen==DIV_UI_SCREEN_INVENTORY ? DIV_UI_SCREEN_GAMEPLAY : DIV_UI_SCREEN_INVENTORY);
                        if (p.retail_ui.screen!=DIV_UI_SCREEN_GAMEPLAY) ++p.opened;
                    }
                    else if (e.key==DIV_KEY_K && !p.modal) {
                        div_retail_ui_set_screen(&p.retail_ui, p.retail_ui.screen==DIV_UI_SCREEN_SKILLS ? DIV_UI_SCREEN_GAMEPLAY : DIV_UI_SCREEN_SKILLS);
                        if (p.retail_ui.screen!=DIV_UI_SCREEN_GAMEPLAY) ++p.opened;
                    }
                    else if (e.key==DIV_KEY_T && !p.modal) {
                        if (p.retail_ui.screen==DIV_UI_SCREEN_TRADE) div_retail_ui_set_screen(&p.retail_ui, DIV_UI_SCREEN_GAMEPLAY);
                        else {
                            double ax=(sim.dk_joined && sim.party_active)?sim.dkx:sim.x, ay=(sim.dk_joined && sim.party_active)?sim.dky:sim.y, best=1e30;
                            p.active_merchant[0]='\0';
                            for (uint32_t i=0;i<sim.entity_count;i++) {
                                if (sim.entities[i].is_merchant) {
                                    double d=hypot(sim.entities[i].x-ax, sim.entities[i].y-ay);
                                    if (d<best) { best=d; snprintf(p.active_merchant,sizeof p.active_merchant,"%s",sim.entities[i].name); }
                                }
                            }
                            div_retail_ui_set_screen(&p.retail_ui, DIV_UI_SCREEN_TRADE);
                            ++p.opened;
                        }
                    }
                    else if (p.retail_ui.screen!=DIV_UI_SCREEN_GAMEPLAY) {
                        /* Gameplay controls are inactive on retail screens. */
                    }
                    else if (e.key==DIV_KEY_B && (!p.modal || p.modal==6)) { if (p.modal==6) close_modal(&p, &sim, &story); else open_modal(&p,6); }
                    else if (p.modal==6 && p.retail_data.books.count>0u && (e.key==DIV_KEY_LEFT || e.key==DIV_KEY_RIGHT)) {
                        uint32_t count=p.retail_data.books.count, bi=sim.active_book_idx%count;
                        sim.active_book_idx=e.key==DIV_KEY_LEFT ? (bi ? bi-1u : count-1u) : (bi+1u)%count;
                        p.book_scroll=0u;
                        p.book_cached_idx=UINT32_MAX;
                    }
                    else if (p.modal==6 && e.key==DIV_KEY_UP) { if (p.book_scroll>0u) --p.book_scroll; }
                    else if (p.modal==6 && e.key==DIV_KEY_DOWN) { if (p.book_scroll<UINT32_MAX) ++p.book_scroll; }
                    else if (p.modal==5 && e.key>=DIV_KEY_1 && e.key<=DIV_KEY_5)
                        choose_dialog(&p,&sim,&story,bd,dialog_npc,&dialog_stage,&active_dlg,e.key-DIV_KEY_1);
                    else if (p.modal==3 && e.key>=DIV_KEY_1 && e.key<=DIV_KEY_4 && sim.hero.stat_points>0)
                        (void)div_world_sim_allocate_stat(&sim,e.key-DIV_KEY_1);
                    else if (sim.game_over && (e.key==DIV_KEY_RETURN || e.key==DIV_KEY_SPACE)) {
                        div_world_sim_respawn(&sim);
                        set_toast(&p, "RESPAWNED");
                    }
                    else if (!p.modal) {
                        char msg[128]={0}; bool used=false;
                        switch (e.key) {
                        case DIV_KEY_SPACE: sim.paused=!sim.paused; sync_paused(&p,&sim); if (sim.paused) set_toast(&p,"PAUSED - COMMANDS QUEUED"); break;
                        case DIV_KEY_J: open_modal(&p,2); break;
                        case DIV_KEY_C: open_modal(&p,3); break; case DIV_KEY_M: open_modal(&p,4); break;
                        case DIV_KEY_L: p.show_combat_log = !p.show_combat_log; break;
                        case DIV_KEY_N: p.show_minimap = !p.show_minimap; break;
                        case DIV_KEY_RETURN: case DIV_KEY_E:
                            interact_nearest(&p,&sim,&story,bd,&dialog_npc,&dialog_stage,&active_dlg);
                            break;
                        case DIV_KEY_P: {
                            double ax=(sim.dk_joined && sim.party_active)?sim.dkx:sim.x, ay=(sim.dk_joined && sim.party_active)?sim.dky:sim.y, best=120.0;
                            uint32_t id=0;
                            for (uint32_t i=0;i<sim.entity_count;i++) {
                                div_sim_entity_t *v=&sim.entities[i];
                                if (v->kind!=DIV_ENT_NPC || !v->alive) continue;
                                double d=hypot(v->x-ax,v->y-ay);
                                if (d<best) { best=d; id=v->id; }
                            }
                            if (id) used=div_world_sim_pickpocket(&sim,id,msg,sizeof msg);
                            else snprintf(msg,sizeof msg,"No NPC nearby");
                            break;
                        }
                        case DIV_KEY_1: case DIV_KEY_2: {
                            uint32_t kind = e.key == DIV_KEY_1 ? DIV_ITEM_POTION_HP : DIV_ITEM_POTION_MP;
                            if (sim.paused) {
                                if (div_world_sim_has_potion(&sim, kind)) {
                                    queue_cmd_toast(&p,&sim, DIV_CMD_USE_POTION, kind, 0, 0);
                                } else {
                                    set_toast(&p, "No potion available");
                                }
                            } else {
                                used = div_world_sim_use_potion(&sim, kind, msg, sizeof msg);
                            }
                            break;
                        }
                        case DIV_KEY_3: if (sim.paused) queue_cmd_toast(&p,&sim,DIV_CMD_FIREBALL,0,0,0); else used=div_world_sim_cast_fireball(&sim,&story,msg,sizeof msg); break;
                        case DIV_KEY_4: if (sim.paused) { queue_cmd_toast(&p,&sim,DIV_CMD_HEAL,0,0,0); } else used=div_world_sim_cast_heal(&sim,msg,sizeof msg); break;
                        case DIV_KEY_5: if (sim.paused) { queue_cmd_toast(&p,&sim,DIV_CMD_PYRAMID,0,0,0); } else { bool was_placed=sim.pyramid_placed; double old_x=sim.x, old_y=sim.y, old_dkx=sim.dkx, old_dky=sim.dky; used=div_world_sim_use_pyramid(&sim,msg,sizeof msg); if (used && was_placed && (sim.x!=old_x || sim.y!=old_y || sim.dkx!=old_dkx || sim.dky!=old_dky)) { story_cb_ctx_t c = {&p, &sim, &story, 0}; div_story_callbacks_t b = make_story_cbs(); (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_TELEPORT, "Hero", 0, 0, &b, &c); } } break;
                        case DIV_KEY_6: if (sim.paused) queue_cmd_toast(&p,&sim,DIV_CMD_BARREL,0,0,0); else used=div_world_sim_throw_barrel(&sim,msg,sizeof msg); break;
                        case DIV_KEY_F5: save_game(&p, &scene, &sim, &story, cfg->data_dir, bd, frame, &coop, save_path); break;
                        case DIV_KEY_F9: (void)quickload_game(&p,&sim,&scene,&story,cfg->data_dir,effective_save_dir,save_path,true,NULL,bd,&stream_x,&stream_y,&cam_fx,&cam_fy); break;
                        case DIV_KEY_TAB: set_party_active(&p, &sim, sim.party_active^1u); break;
                        case DIV_KEY_F11: p.hd2d=!p.hd2d; p.retail_ui.opt_hd2d=p.hd2d; break; case DIV_KEY_F12: p.screenshot=true; break;
                        default: break;
                        }
                        if (msg[0]) set_toast(&p,msg);
                        if (used) div_live_audio_play_event(&p.audio, e.key == DIV_KEY_1 || e.key == DIV_KEY_2 ? DIV_SFX_POTION : e.key == DIV_KEY_3 ? DIV_SFX_FIREBALL : e.key == DIV_KEY_4 ? DIV_SFX_HEAL : DIV_SFX_UI_CLICK, sfx_gain(&p,0.4f));
                    }
                }
            }
            if (!chargen && e.kind==DIV_EVENT_HOTKEY_SCREENSHOT) p.screenshot=true;
            if (!chargen && e.kind==DIV_EVENT_HOTKEY_TOGGLE_RENDER_MODE) p.hd2d=!p.hd2d;
            bool touch=e.kind==DIV_EVENT_TOUCH_DOWN || e.kind==DIV_EVENT_TOUCH_MOVE || e.kind==DIV_EVENT_TOUCH_UP;
            bool mouse=e.kind==DIV_EVENT_MOUSE_BUTTON_DOWN || e.kind==DIV_EVENT_MOUSE_BUTTON_UP || e.kind==DIV_EVENT_MOUSE_MOVE;
            if (touch || mouse) {
                float mx=touch?e.touch_x*p.layout.win_w:e.mouse_x, my=touch?e.touch_y*p.layout.win_h:e.mouse_y;
                div_display_region_t region=DIV_REGION_NONE; div_rect_t r={0};
                if (mx>=0 && my>=0 && mx<p.layout.win_w && my<p.layout.win_h) {
                    if (mx<p.layout.game.x) { region=DIV_REGION_LEFT; r=p.layout.left; }
                    else if (mx>=p.layout.game.x+p.layout.game.w) { region=DIV_REGION_RIGHT; r=p.layout.right; }
                    else { region=DIV_REGION_GAME; r=p.layout.game; }
                }
                if (region==DIV_REGION_LEFT || region==DIV_REGION_RIGHT || (touch && p.sb.stick_active && p.sb.stick_touch_id==e.touch_id) || (mouse && p.sb.stick_is_mouse && p.sb.stick_active)) {
                    div_border_action_t a=DIV_BORDER_ACT_NONE; bool changed=false;
                    if (region==DIV_REGION_NONE || region==DIV_REGION_GAME) { region=DIV_REGION_LEFT; r=p.layout.left; }
                    if (touch) (void)div_side_borders_pointer_touch(&p.sb,e.touch_id,region,mx-r.x,my-r.y,e.kind==DIV_EVENT_TOUCH_DOWN?0:e.kind==DIV_EVENT_TOUCH_MOVE?1:2,&a,&changed);
                    else (void)div_side_borders_pointer_mouse(&p.sb,region,mx-r.x,my-r.y,e.kind==DIV_EVENT_MOUSE_BUTTON_DOWN && e.mouse_button==1,e.kind==DIV_EVENT_MOUSE_BUTTON_UP && e.mouse_button==1,&a,&changed);
                    if (a != DIV_BORDER_ACT_NONE) div_live_audio_play_event(&p.audio, DIV_SFX_UI_CLICK, sfx_gain(&p, 0.4f));
                    if (a==DIV_BORDER_ACT_QUICKSAVE) save_game(&p, &scene, &sim, &story, cfg->data_dir, bd, frame, &coop, save_path);
                    else if (a==DIV_BORDER_ACT_PYRAMID_WARP) { if (sim.paused) { queue_cmd_toast(&p,&sim,DIV_CMD_PYRAMID,0,0,0); } else { char msg[128]={0}; bool was_placed=sim.pyramid_placed; double old_x=sim.x, old_y=sim.y, old_dkx=sim.dkx, old_dky=sim.dky; bool warped = div_world_sim_use_pyramid(&sim,msg,sizeof msg); if (warped && was_placed && (sim.x!=old_x || sim.y!=old_y || sim.dkx!=old_dkx || sim.dky!=old_dky)) { story_cb_ctx_t c = {&p, &sim, &story, 0}; div_story_callbacks_t b = make_story_cbs(); (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_TELEPORT, "Hero", 0, 0, &b, &c); } if (msg[0]) set_toast(&p,msg); } }
                    else { action(&p,&sim,&story,a); if (a==DIV_BORDER_ACT_TOGGLE_PAUSE) { sim.paused=p.paused; sync_paused(&p,&sim); if (sim.paused) set_toast(&p,"PAUSED - COMMANDS QUEUED"); } }
                } else if (region==DIV_REGION_GAME && e.kind==DIV_EVENT_MOUSE_BUTTON_DOWN && e.mouse_button==3 && !p.modal && p.retail_ui.screen==DIV_UI_SCREEN_GAMEPLAY) {
                    char msg[128]={0};
                    bool used=false;
                    if (sim.paused) set_toast(&p,"Paused");
                    else used=div_world_sim_cast_at_scene(&sim,&scene,&story,sim.skill_hotbar[0],(double)camx+mx-r.x,(double)camy+my-r.y,msg,sizeof msg);
                    if (msg[0]) set_toast(&p,msg);
                    if (used) div_live_audio_play_event(&p.audio,DIV_SFX_SPELL_CAST,sfx_gain(&p,0.4f));
                } else if (region==DIV_REGION_GAME && (e.kind==DIV_EVENT_TOUCH_DOWN || (e.kind==DIV_EVENT_MOUSE_BUTTON_DOWN && e.mouse_button==1))) {
                    int gx=(int)(mx-r.x),gy=(int)(my-r.y),gw=r.w,gh=r.h;
                    int mw=gw<500?gw-16:500,mh=gh<320?gh-16:320,left=(gw-mw)/2,top=(gh-mh)/2;
                    if (p.retail_ui.screen!=DIV_UI_SCREEN_GAMEPLAY) {
                        div_retail_ui_view_t view; int32_t hit_idx=-1;
                        fill_ui_view(&sim,p.retail_ui.char_name,p.active_merchant,p.toast_frames?p.toast:"",&view); view.book_count = p.retail_data.books.count;
                        div_retail_ui_action_t uact=div_retail_ui_hit_test(&p.retail_ui,&view,(uint32_t)gw,(uint32_t)gh,gx,gy,&hit_idx);
                        if (uact != DIV_UI_ACT_NONE) div_live_audio_play_event(&p.audio, DIV_SFX_UI_CLICK, sfx_gain(&p, 0.4f));
                        handle_retail_ui_action(&p,&sim,&scene,&story,cfg,&effective_save_dir,save_path,bd,&stream_x,&stream_y,&cam_fx,&cam_fy,uact,hit_idx);
                        continue;
                    }
                    if (p.modal) {
                        if (gx>=left+mw-36 && gx<left+mw && gy>=top && gy<top+32) close_modal(&p, &sim, &story);
                        else if (p.modal==1) { int sw=(mw-32)/4,sh=(mh-90)/2; if (sw>0 && sh>0 && gx>=left+16 && gx<left+16+4*sw && gy>=top+40 && gy<top+40+2*sh) { uint32_t idx=(uint32_t)((gy-top-40)/sh*4+(gx-left-16)/sw); char msg[128]={0}; bool ok=false; if (sim.paused) { queue_cmd_toast(&p,&sim,DIV_CMD_USE_ITEM,idx,0,0); } else ok=div_world_sim_use_item(&sim,idx,msg,sizeof msg); if (msg[0]) set_toast(&p,msg); if (ok) div_live_audio_play_event(&p.audio,DIV_SFX_UI_CLICK,sfx_gain(&p,0.4f)); } }
                        else if (p.modal==2) {
                            uint32_t jcnt=div_story_runtime_journal_count(&story);
                            if (gx>=left+mw-72 && gx<left+mw-40 && gy>=top+32 && gy<top+56 && p.journal_scroll>0u) { p.journal_scroll=(p.journal_scroll>=4u)?p.journal_scroll-4u:0u; p.journal_sel=p.journal_scroll; }
                            else if (gx>=left+mw-38 && gx<left+mw-6 && gy>=top+32 && gy<top+56 && p.journal_scroll+8u<jcnt) { p.journal_scroll+=4u; p.journal_sel=p.journal_scroll; }
                            else if (gy>=top+38 && gy<top+38+8*14) { uint32_t row=(uint32_t)(gy-(top+38))/14u; if (p.journal_scroll+row<jcnt) p.journal_sel=p.journal_scroll+row; }
                        }
                        else if (p.modal==6 && p.retail_data.books.count>0u && gy>=top+mh-34 && gy<top+mh-10) {
                            uint32_t count=p.retail_data.books.count, bi=sim.active_book_idx%count;
                            if (gx>=left+12 && gx<left+72) { sim.active_book_idx=bi ? bi-1u : count-1u; p.book_scroll=0u; p.book_cached_idx=UINT32_MAX; }
                            else if (gx>=left+mw-72 && gx<left+mw-12) { sim.active_book_idx=(bi+1u)%count; p.book_scroll=0u; p.book_cached_idx=UINT32_MAX; }
                            else if (gx>=left+mw/2-36 && gx<left+mw/2-4) { if (p.book_scroll>0u) --p.book_scroll; }
                            else if (gx>=left+mw/2+4 && gx<left+mw/2+36) { if (p.book_scroll<UINT32_MAX) ++p.book_scroll; }
                        }
                        else if (p.modal==5 && gx>=left+12 && gx<left+mw-12 && gy>=top+mh-76 && gy<top+mh-6) choose_dialog(&p,&sim,&story,bd,dialog_npc,&dialog_stage,&active_dlg,(uint32_t)(gy-(top+mh-76))/14);
                        continue;
                    }
                    bool two_portraits=bd && sim.dk_joined;
                    if (bd && gy>=4 && gy<100) {
                        if (two_portraits && gx>=gw-184) { set_party_active(&p,&sim,gx>=gw-92?1u:0u); continue; }
                        if (!two_portraits && gx>=gw-92) { set_party_active(&p,&sim,0u); continue; }
                    }
                    if (bd && gx>=gw-183 && gx<gw-6 && gy>=107 && gy<171) { int i=(gy<139?0:3)+(gx-(gw-183))/59; static const uint32_t ids[]={1,4,2,3}; if (i<4) open_modal(&p,ids[i]); else if (i==4) { sim.paused=!sim.paused; sync_paused(&p,&sim); } else if (i==5) set_party_active(&p,&sim,sim.party_active^1u); continue; }
                    if (!bd) {
                        static const int slot_x[6] = {171, 223, 275, 344, 396, 448};
                        static const int bot_x[6] = {144, 190, 236, 389, 435, 481};
                        static const uint32_t top_ids[6] = {4, 2, 0, 3, 3, 1};
                        static const uint32_t bottom_ids[6] = {3, 2, 0, 3, 1, 1};
                        int bar_x = (gw - 660) / 2, bar_y = gh - 101;
                        bool hit = false;
                        if (gy >= bar_y + 26 && gy < bar_y + 61) {
                            for (size_t i = 0; i < 6; ++i) {
                                int x = bar_x + slot_x[i];
                                if (gx < x || gx >= x + 42) continue;
                                if (i == 2) {
                                    sim.paused = !sim.paused;
                                    sync_paused(&p, &sim);
                                } else open_modal(&p, top_ids[i]);
                                hit = true;
                                break;
                            }
                        } else if (gy >= bar_y + 66 && gy < bar_y + 96) {
                            for (size_t i = 0; i < 6; ++i) {
                                int x = bar_x + bot_x[i];
                                if (gx < x || gx >= x + 36) continue;
                                if (i == 2)
                                    handle_retail_ui_action(&p, &sim, &scene, &story, cfg,
                                        &effective_save_dir, save_path, bd, &stream_x, &stream_y,
                                        &cam_fx, &cam_fy, DIV_UI_ACT_OPEN_OPTIONS, -1);
                                else open_modal(&p, bottom_ids[i]);
                                hit = true;
                                break;
                            }
                        }
                        if (hit) continue;
                    }
                    double wx=(double)camx+gx,wy=(double)camy+gy,ax=(sim.dk_joined && sim.party_active)?sim.dkx:sim.x,ay=(sim.dk_joined && sim.party_active)?sim.dky:sim.y;
                    div_sim_entity_t *entity=NULL; double best=44;
                    for (uint32_t i=0;i<sim.entity_count;i++) { div_sim_entity_t *v=&sim.entities[i]; double d=hypot(wx-v->x,wy-v->y); if (d<best && (v->kind!=DIV_ENT_ENEMY || v->alive)) { best=d; entity=v; } }
                    if (entity && entity->kind==DIV_ENT_ENEMY) {
                        if (sim.paused) queue_cmd_toast(&p,&sim,DIV_CMD_ATTACK,entity->id,entity->x,entity->y);
                        else if (div_world_sim_find_path(&sim,&scene,ax,ay,entity->x,entity->y)>0u || hypot(entity->x-ax,entity->y-ay)<84.0)
                            sim.target_entity_id=entity->id;
                        else
                            sim.target_entity_id=0;
                    }
                    else if (entity && hypot(entity->x-ax,entity->y-ay)<120) { if (sim.paused) { queue_cmd_toast(&p,&sim,DIV_CMD_INTERACT,entity->id,0,0); } else interact(&p,&sim,&story,bd,entity->id,&dialog_npc,&dialog_stage,&active_dlg); }
                    else if (sim.paused) queue_cmd_toast(&p,&sim,DIV_CMD_MOVE,0,entity?entity->x:wx,entity?entity->y:wy);
                    else { sim.target_entity_id=0; (void)div_world_sim_find_path(&sim,&scene,ax,ay,entity?entity->x:wx,entity?entity->y:wy); }
                }
            }
        }

        if (p.platform.should_quit) break;
        set_retail_skill_names(&p, &sim);
        double dx=0,dy=0; if (!p.modal && p.retail_ui.screen==DIV_UI_SCREEN_GAMEPLAY) { dx=(keys[DIV_KEY_D]||keys[DIV_KEY_RIGHT])-(keys[DIV_KEY_A]||keys[DIV_KEY_LEFT])+p.sb.stick_nx; dy=(keys[DIV_KEY_S]||keys[DIV_KEY_DOWN])-(keys[DIV_KEY_W]||keys[DIV_KEY_UP])+p.sb.stick_ny; if (script_active && script.move_active) { dx+=script.move_dx; dy+=script.move_dy; } }
        if (coop.active) {
            div_input_frame_t lin = {
                .move_x = (int16_t)(dx * 100.0),
                .move_y = (int16_t)(dy * 100.0),
                .active = 1u
            };
            if (!coop_step_lockstep(&coop, (uint64_t)(frame + 1u), &lin)) {
                fprintf(stderr, "coop lockstep failed or diverged at frame %u\n", frame + 1u);
                resize_failed = true;
                break;
            }
            if (!coop.p2_visual_active) {
                coop.p2_visual_active = true;
                coop.p2_x = sim.x + 48.0;
                coop.p2_y = sim.y;
                coop.p2_dir8 = 2u;
            }
            double rdx = (double)coop.last_remote_in.move_x / 100.0;
            double rdy = (double)coop.last_remote_in.move_y / 100.0;
            double rlen = hypot(rdx, rdy);
            coop.p2_moving = (rlen > 0.05);
            if (rlen > 0.05) {
                double nrx = coop.p2_x + (rdx / rlen) * 150.0 * fixed_dt;
                double nry = coop.p2_y + (rdy / rlen) * 150.0 * fixed_dt;
                if (div_world_scene_is_walkable(&scene, (int64_t)nrx, (int64_t)nry, bd)) {
                    coop.p2_x = nrx;
                    coop.p2_y = nry;
                }
                coop.p2_dir8 = div_world_sim_dir8_from_vec(rdx, rdy);
            }
        }
        if (coop.active && coop.p2_visual_active) {
            bool btn0 = p.platform.gamepads[1].connected && (p.platform.gamepads[1].buttons & 1u) != 0u;
            bool btn1 = p.platform.gamepads[1].connected && (p.platform.gamepads[1].buttons & 2u) != 0u;
            if (btn0 && !p2_prev_btn0 && !sim.paused && !p.modal && p.retail_ui.screen == DIV_UI_SCREEN_GAMEPLAY) {
                div_sim_entity_t *nearest = NULL; double best = 96.0;
                for (uint32_t i = 0; i < sim.entity_count; ++i) {
                    div_sim_entity_t *v = &sim.entities[i];
                    if (v->kind == DIV_ENT_CHEST || v->kind == DIV_ENT_LOOT) {
                        if (v->looted) continue;
                    } else if (!v->alive) continue;
                    if (v->kind != DIV_ENT_ENEMY && v->kind != DIV_ENT_NPC && v->kind != DIV_ENT_DOOR &&
                        v->kind != DIV_ENT_CHEST && v->kind != DIV_ENT_LOOT && v->kind != DIV_ENT_LEVER && v->kind != DIV_ENT_SWITCH) continue;
                    double d = hypot(v->x - coop.p2_x, v->y - coop.p2_y);
                    if (d <= best) { best = d; nearest = v; }
                }
                if (nearest && nearest->kind == DIV_ENT_ENEMY) {
                    int32_t dmg = sim.hero.atk > 4 ? sim.hero.atk : 8;
                    char text[32]; snprintf(text, sizeof text, "-%d", dmg);
                    int32_t old_level = sim.hero.level; uint32_t old_kills = sim.kills;
                    div_world_sim_apply_enemy_damage(&sim, &story, nearest, dmg);
                    if (sim.hero.level > old_level) div_live_audio_play_event(&p.audio, DIV_SFX_LEVEL_UP, sfx_gain(&p, 0.4f));
                    if (sim.kills > old_kills) div_live_audio_play_event(&p.audio, DIV_SFX_ENEMY_DIE, sfx_gain(&p, 0.4f));
                    div_world_sim_add_popup(&sim, nearest->x, nearest->y - 36, 0xff4040u, text);
                    div_live_audio_play_event(&p.audio, DIV_SFX_MELEE_HIT, sfx_gain(&p, 0.4f));
                } else if (nearest) interact(&p, &sim, &story, bd, nearest->id, &dialog_npc, &dialog_stage, &active_dlg);
            }
            if (btn1 && !p2_prev_btn1 && !sim.paused && !p.modal && p.retail_ui.screen == DIV_UI_SCREEN_GAMEPLAY && sim.hero.hp < sim.hero.max_hp) {
                char msg[128] = {0};
                if (div_world_sim_use_potion(&sim, DIV_ITEM_POTION_HP, msg, sizeof msg))
                    div_live_audio_play_event(&p.audio, DIV_SFX_POTION, sfx_gain(&p, 0.4f));
                if (msg[0]) set_toast(&p, msg);
            }
            p2_prev_btn0 = btn0; p2_prev_btn1 = btn1;
        } else { p2_prev_btn0 = false; p2_prev_btn1 = false; }
        bool footstep=false,hit_sfx=false;

        sim.shift_run = keys[DIV_KEY_LSHIFT] || keys[DIV_KEY_RSHIFT];
        double ax=(sim.dk_joined && sim.party_active)?sim.dkx:sim.x,ay=(sim.dk_joined && sim.party_active)?sim.dky:sim.y;
        for (unsigned step=0;step<steps;++step) {
            bool step_foot=false,step_hit=false;
            bool queued_pyramid=false;
            for (uint32_t qi=0; qi<sim.cmd_queue_len && qi<DIV_SIM_MAX_CMD_QUEUE; ++qi)
                if (sim.cmd_queue[qi].cmd==DIV_CMD_PYRAMID) queued_pyramid=true;
            double old_ax=(sim.dk_joined && sim.party_active)?sim.dkx:sim.x;
            double old_ay=(sim.dk_joined && sim.party_active)?sim.dky:sim.y;
            double old_pyr_x=sim.pyramid_x, old_pyr_y=sim.pyramid_y;
            uint32_t old_pyr_map=sim.pyr_map[0];
            bool old_pyramid_placed=sim.pyramid_placed;
            int32_t old_level = sim.hero.level; uint32_t old_kills = sim.kills;
            const float dt = (float)fixed_dt;
            div_world_sim_tick(&sim,&scene,&story,dt,dx,dy,&step_foot,&step_hit);
            if (sim.hero_anim_state != p.prev_hero_anim) {
                p.prev_hero_anim = sim.hero_anim_state;
                p.hero_anim_clock = 0.0f;
            } else {
                p.hero_anim_clock += dt;
            }
            if (sim.dk_anim_state != p.prev_dk_anim) {
                p.prev_dk_anim = sim.dk_anim_state;
                p.dk_anim_clock = 0.0f;
            } else {
                p.dk_anim_clock += dt;
            }
            if (sim.hero.level > old_level) div_live_audio_play_event(&p.audio, DIV_SFX_LEVEL_UP, sfx_gain(&p, 0.4f));
            if (sim.kills > old_kills) div_live_audio_play_event(&p.audio, DIV_SFX_ENEMY_DIE, sfx_gain(&p, 0.4f));
            story_cb_ctx_t tick_ctx = {&p, &sim, &story, 0};
            div_story_callbacks_t tick_cbs = make_story_cbs();
            double new_ax=(sim.dk_joined && sim.party_active)?sim.dkx:sim.x;
            double new_ay=(sim.dk_joined && sim.party_active)?sim.dky:sim.y;
            if (queued_pyramid && !sim.paused && old_pyramid_placed &&
                old_pyr_map == sim.current_map_or_act &&
                hypot(new_ax-old_pyr_x,new_ay-old_pyr_y) <= 24.0 &&
                hypot(new_ax-old_ax,new_ay-old_ay) > 1.0)
                (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_TELEPORT, "Hero", 0, 0, &tick_cbs, &tick_ctx);
            if (!sim.paused) (void)div_story_runtime_tick_timers(&story, (float)fixed_dt, &tick_cbs, &tick_ctx);
            div_sim_killed_ev_t kev;
            while (div_world_sim_pop_killed_event(&sim, &kev)) {
                const char *n = NULL;
                if (p.retail_pop.agents && kev.npc_index < p.retail_pop.agent_count && p.retail_pop.agents[kev.npc_index].unique_name[0]) n = p.retail_pop.agents[kev.npc_index].unique_name;
                if (!n) n = div_story_runtime_find_alias(&story, sim.current_map_or_act, 0, kev.world_instance_id, kev.npc_index);
                if (!n || !n[0]) n = kev.name;
                (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_CHAR_DIED, n, (int32_t)kev.npc_index, 0, &tick_cbs, &tick_ctx);
            }
            div_sim_item_ev_t iev;
            uint32_t item_batch = sim.item_queue_len;
            while (item_batch-- > 0u && div_world_sim_pop_item_event(&sim, &iev))
                (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_ITEM_PICKED_UP, iev.name, iev.qty, 0, &tick_cbs, &tick_ctx);
            int hour = (int)(p.day_phase * 24.0f) % 24;
            if (hour != p.last_game_hour) { p.last_game_hour = hour; (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_NEW_HOUR, "Time", hour, 0, &tick_cbs, &tick_ctx); }
            if (!sim.paused && sim.map_transition_pending) {
                sim.map_transition_pending=false;
                if (p.last_region_name[0]) {
                    (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_REGION_LEFT, p.last_region_name, 0, 0, &tick_cbs, &tick_ctx);
                    p.last_region_name[0] = '\0';
                }
                if (div_world_sim_transition_map(&sim,&scene,cfg->data_dir,effective_save_dir,
                        sim.pending_target_map,sim.pending_target_tx,sim.pending_target_ty)==DIV_OK) {
                    if (bd && (sim.current_map_or_act == 2u || sim.current_map_or_act == 3u || sim.current_map_or_act == 4u)) {
                        char mpath[32];
                        snprintf(mpath, sizeof mpath, "Static/Act%u.mpg", (unsigned)sim.current_map_or_act);
                        (void)play_cutscene_in_game(&p, cfg->data_dir, mpath, p.headless);
                    }
                    bool story_available = true;
                    if (bd) { story_available = div_story_runtime_reload_bd_act_story(&story, cfg->data_dir, sim.current_map_or_act); (void)div_live_audio_load_bd_act_voice(&p.audio, sim.current_map_or_act); }
                    reload_map_retail_assets(&p, &scene, cfg->data_dir, bd, effective_save_dir);
                    div_world_sim_set_loot_tables(&sim, &p.retail_data.treasure, &p.retail_data.itemgen);
                    stream_and_apply_story_effects(&p, &scene, &sim, &story, false);
                    (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_TELEPORT, "Hero", 0, 0, &tick_cbs, &tick_ctx);
                    memset(p.shroud, 0, sizeof(p.shroud));
                    sim.shroud_explored_count = 0u;
                    stream_x=sim.x; stream_y=sim.y;
                    cam_fx=sim.x-p.game.width*0.5; cam_fy=sim.y-p.game.height*0.5;
                    snprintf(p.toast,sizeof p.toast,"Entered map/act %u",sim.current_map_or_act);
                    p.toast_frames=150;
                    if (!story_available) set_toast(&p, "Act story unavailable");
                } else {
                    set_toast(&p, "Map transition failed");
                }
            }
            footstep|=step_foot; hit_sfx|=step_hit;
            ax=sim.party_active?sim.dkx:sim.x; ay=sim.party_active?sim.dky:sim.y;
            if (!sim.paused && hypot(ax-stream_x,ay-stream_y)>320.0) {
                stream_and_apply_story_effects(&p, &scene, &sim, &story, true);
                stream_x=ax; stream_y=ay;
            }
            else if (!sim.paused && story.pending_effect_count > 0u && unclear_pending_resurrections(&sim, &story))
                stream_and_apply_story_effects(&p, &scene, &sim, &story, false);
            cam_fx+=(ax-p.game.width*0.5-cam_fx)*cam_alpha; cam_fy+=(ay-p.game.height*0.5-cam_fy)*cam_alpha;
            bool in_combat = (sim.hero_anim_state == DIV_ANIM_ATTACK);
            for (uint32_t ei=0; !in_combat && ei<sim.entity_count; ++ei) {
                if (sim.entities[ei].kind==DIV_ENT_ENEMY && sim.entities[ei].alive && sim.entities[ei].aggro) in_combat=true;
            }
            const div_region_entry_t *reg = div_regions_find_at(&p.retail_data.regions, (int32_t)ax, (int32_t)ay);
            const char *region_name = reg ? reg->name : "";
            if (strcmp(p.last_region_name, region_name) != 0) {
                if (p.last_region_name[0]) (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_REGION_LEFT, p.last_region_name, 0, 0, &tick_cbs, &tick_ctx);
                snprintf(p.last_region_name, sizeof p.last_region_name, "%s", region_name);
                if (p.last_region_name[0]) (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_REGION_ENTERED, p.last_region_name, 0, 0, &tick_cbs, &tick_ctx);
            }
            div_live_audio_update_zone_ex(&p.audio, reg ? reg->name : NULL, div_world_scene_is_indoor_tile(&scene, (int64_t)ax, (int64_t)ay), (int32_t)floor(ax/64.0), (int32_t)floor(ay/64.0), in_combat);
            div_live_audio_tick(&p.audio,800);
        }
        if ((story.pending_dialog_count > 0u || sim.pending_dialog) && p.retail_ui.screen == DIV_UI_SCREEN_GAMEPLAY && p.modal == 0u) {
            bool have_queued_dialog = false;
            uint32_t selected_pending_idx = UINT32_MAX;
            div_story_pending_dialog_t req = {0};
            bool has_dialog_catalog = (story.has_dd1_dialogs || story.all_bd_dialog_count > 0u);
            if (story.pending_dialog_count > 0u) {
                uint64_t npc_sig = UINT64_C(14695981039346656037);
                npc_sig = (npc_sig ^ p.windows.depth) * UINT64_C(1099511628211);
                for (uint32_t i = 0u; i < sim.entity_count; ++i) {
                    const div_sim_entity_t *e = &sim.entities[i];
                    npc_sig = (npc_sig ^ e->kind) * UINT64_C(1099511628211);
                    npc_sig = (npc_sig ^ e->id) * UINT64_C(1099511628211);
                    npc_sig = (npc_sig ^ e->world_instance_id) * UINT64_C(1099511628211);
                    npc_sig = (npc_sig ^ e->npc_index) * UINT64_C(1099511628211);
                    npc_sig = (npc_sig ^ (e->alive ? 1u : 0u)) * UINT64_C(1099511628211);
                }
                uint32_t cur_cleared = sim.current_map_or_act < 6u ? sim.cleared_instance_count[sim.current_map_or_act] : 0u;
                bool need_scan = !pending_scan_valid ||
                                 story.pending_dialog_count != prev_pending_count ||
                                 story.alias_count != prev_alias_count ||
                                 story.pending_dialog_gen != prev_pending_gen ||
                                 story.events_dispatched != prev_events_dispatched ||
                                 sim.current_map_or_act != prev_map_act ||
                                 cur_cleared != prev_cleared_count ||
                                 npc_sig != prev_npc_sig ||
                                 prev_pending_modal != 0u ||
                                 memcmp(prev_dd1_flags, story.dd1_flags, sizeof(prev_dd1_flags)) != 0;
                if (need_scan) {
                    uint32_t w = 0u;
                    bool queue_mutated = false;
                    uint32_t scan_start_alias_count = story.alias_count;
                    bool need_dedup = false;
                    for (uint32_t i = 0u; i < story.pending_dialog_count; ++i) {
                        const div_story_pending_dialog_t *entry = &story.pending_dialogs[i];
                        if (entry->world_instance_id == 0u &&
                            (entry->npc_index == DIV_STORY_PENDING_UNRESOLVED_NPC ||
                             (entry->entity_id == 0u && entry->map_id == sim.current_map_or_act))) {
                            need_dedup = true;
                            break;
                        }
                    }
                    uint32_t *res_slots = NULL;
                    scan_res_key_t *res_keys = NULL;
                    size_t res_cap = 0u;
                    uint32_t res_key_count = 0u;
                    bool res_oom = false;
                    if (need_dedup) {
                        size_t count = (size_t)story.pending_dialog_count;
                        if (count > SIZE_MAX / 2u || count > SIZE_MAX / sizeof(*res_keys)) {
                            res_oom = true;
                        } else {
                            size_t needed = count * 2u;
                            res_cap = 4u;
                            while (res_cap < needed && res_cap <= SIZE_MAX / 2u) res_cap *= 2u;
                            if (res_cap < needed || res_cap > SIZE_MAX / sizeof(*res_slots)) {
                                res_oom = true;
                            } else {
                                res_slots = malloc(res_cap * sizeof(*res_slots));
                                res_keys = malloc(count * sizeof(*res_keys));
                                if (!res_slots || !res_keys) {
                                    free(res_slots);
                                    free(res_keys);
                                    res_slots = NULL;
                                    res_keys = NULL;
                                    res_oom = true;
                                } else {
                                    memset(res_slots, 0xFF, res_cap * sizeof(*res_slots));
                                }
                            }
                        }
                    }
                    for (uint32_t pi = 0u; pi < story.pending_dialog_count; ++pi) {
                        div_story_pending_dialog_t cand = story.pending_dialogs[pi];
                        bool dlg_defined = (!cand.dialog_name[0] || !has_dialog_catalog ||
                                            div_story_runtime_dialog_defined(&story, bd, cand.dialog_name));
                        if (!dlg_defined) {
                            queue_mutated = true;
                            continue;
                        }
                        bool was_newly_resolved = false;
                        if (cand.world_instance_id == 0u && cand.npc_index == DIV_STORY_PENDING_UNRESOLVED_NPC) {
                            if (res_oom || !res_slots) {
                                if (w != pi) story.pending_dialogs[w] = cand;
                                ++w;
                                continue;
                            }
                            story_cb_ctx_t rctx = {&p, &sim, &story, 0};
                            uint32_t reid = 0u, rnidx = 0u, rlive = UINT32_MAX;
                            uint64_t rwid = 0u;
                            const char *rdisp = NULL;
                            bool dead_or_hostile = false;
                            if (!resolve_story_dialog_target(&rctx, cand.npc_name, &reid, &rwid,
                                                             &rnidx, &rlive, &rdisp, &dead_or_hostile)) {
                                if (dead_or_hostile) {
                                    queue_mutated = true;
                                    continue;
                                }
                                if (w != pi) story.pending_dialogs[w] = cand;
                                ++w;
                                continue;
                            }
                            sync_default_dialog_alias(&rctx, cand.npc_name);
                            cand.map_id = sim.current_map_or_act;
                            cand.entity_id = reid;
                            cand.world_instance_id = rwid;
                            cand.npc_index = rnidx;
                            was_newly_resolved = true;
                            queue_mutated = true;
                        }
                        const char *cand_canon = div_story_runtime_canonical_dialog_name(&story, bd, cand.dialog_name);
                        if (cand.map_id != sim.current_map_or_act) {
                            if (res_slots && !scan_res_insert(res_slots, res_cap, res_keys, &res_key_count,
                                                              cand.map_id, cand.entity_id, cand.world_instance_id,
                                                              cand.npc_index, cand_canon)) {
                                queue_mutated = true;
                                continue;
                            }
                            if (w != pi || queue_mutated) story.pending_dialogs[w] = cand;
                            ++w;
                            continue;
                        }
                        const div_sim_entity_t *matched_npc = NULL;
                        bool turned_hostile_or_non_npc = false;
                        for (uint32_t i = 0; i < sim.entity_count; ++i) {
                            const div_sim_entity_t *e = &sim.entities[i];
                            if (e->world_instance_id != cand.world_instance_id || e->npc_index != cand.npc_index)
                                continue;
                            if (cand.world_instance_id == 0u && cand.entity_id != 0u && e->id != cand.entity_id)
                                continue;
                            if (e->kind == DIV_ENT_NPC) {
                                if (!matched_npc || (cand.entity_id != 0u && e->id == cand.entity_id)) {
                                    matched_npc = e;
                                    if (cand.entity_id != 0u && e->id == cand.entity_id) break;
                                }
                            } else if (cand.world_instance_id != 0u || (cand.entity_id != 0u && e->id == cand.entity_id)) {
                                turned_hostile_or_non_npc = true;
                            }
                        }
                        bool npc_found = (matched_npc != NULL) || turned_hostile_or_non_npc;
                        bool npc_alive = (matched_npc != NULL && matched_npc->alive);
                        if (matched_npc && npc_alive && cand.entity_id != matched_npc->id) {
                            if (cand.world_instance_id == 0u && cand.entity_id == 0u &&
                                (res_oom || !res_slots)) {
                                if (w != pi) story.pending_dialogs[w] = cand;
                                ++w;
                                continue;
                            }
                            cand.entity_id = matched_npc->id;
                            queue_mutated = true;
                        }
                        if (npc_found && !npc_alive) {
                            queue_mutated = true;
                            continue;
                        }
                        if (!npc_found) {
                            if (cand.world_instance_id == 0u) {
                                queue_mutated = true;
                                continue;
                            }
                            bool cleared = false;
                            if (sim.current_map_or_act < 6u) {
                                for (uint32_t i = 0; i < sim.cleared_instance_count[sim.current_map_or_act]; ++i) {
                                    if (sim.cleared_instances[sim.current_map_or_act][i] == cand.world_instance_id) {
                                        cleared = true;
                                        break;
                                    }
                                }
                            }
                            if (cleared) {
                                queue_mutated = true;
                                continue;
                            }
                            if ((cand.world_instance_id >> 32) == UINT64_C(0x52455400) && p.retail_pop.agents) {
                                uint32_t ag_idx = (uint32_t)(cand.world_instance_id & 0xFFFFFFFFu);
                                if (ag_idx >= p.retail_pop.agent_count || p.retail_pop.agents[ag_idx].is_hostile) {
                                    queue_mutated = true;
                                    continue;
                                }
                            }
                            if ((was_newly_resolved && is_active_dialog_match(&p, &story, bd, cand.map_id,
                                    cand.entity_id, cand.world_instance_id, cand.npc_index, cand_canon)) ||
                                (res_slots && !scan_res_insert(res_slots, res_cap, res_keys, &res_key_count,
                                    cand.map_id, cand.entity_id, cand.world_instance_id, cand.npc_index, cand_canon))) {
                                queue_mutated = true;
                                continue;
                            }
                            if (w != pi || queue_mutated) story.pending_dialogs[w] = cand;
                            ++w;
                            continue;
                        }
                        if ((was_newly_resolved && is_active_dialog_match(&p, &story, bd, cand.map_id,
                                cand.entity_id, cand.world_instance_id, cand.npc_index, cand_canon)) ||
                            (res_slots && !scan_res_insert(res_slots, res_cap, res_keys, &res_key_count,
                                cand.map_id, cand.entity_id, cand.world_instance_id, cand.npc_index, cand_canon))) {
                            queue_mutated = true;
                            continue;
                        }
                        if (!have_queued_dialog &&
                            (!cand.dialog_name[0] || !has_dialog_catalog ||
                             div_story_runtime_dialog_exists(&story, bd, cand.dialog_name))) {
                            req = cand;
                            have_queued_dialog = true;
                            selected_pending_idx = w;
                        }
                        if (w != pi || queue_mutated) story.pending_dialogs[w] = cand;
                        ++w;
                    }
                    free(res_keys);
                    free(res_slots);
                    if (w != story.pending_dialog_count || queue_mutated) {
                        story.pending_dialog_count = w;
                        ++story.pending_dialog_gen;
                    }
                    if (story.alias_count != scan_start_alias_count || res_oom) {
                        pending_scan_valid = false;
                    } else {
                        pending_scan_valid = true;
                        prev_alias_count = story.alias_count;
                    }
                    prev_pending_count = story.pending_dialog_count;
                    prev_pending_gen = story.pending_dialog_gen;
                    prev_events_dispatched = story.events_dispatched;
                    prev_map_act = sim.current_map_or_act;
                    prev_cleared_count = cur_cleared;
                    prev_npc_sig = npc_sig;
                    memcpy(prev_dd1_flags, story.dd1_flags, sizeof(prev_dd1_flags));
                }
            }
            if ((have_queued_dialog || sim.pending_dialog) && p.windows.depth < DIV_UI_WINDOW_STACK_MAX) {
                bool open_dlg = true;
                uint32_t open_eid = 0u, open_nidx = 0u;
                uint64_t open_wid = 0u;
                dialog_stage = 0;
                story.bd_choice_page = 0; p.dlg_history_count = 0;
                p.active_dialog_npc_name[0] = '\0';
                p.active_dialog_open = false;
                p.active_dialog_name[0] = '\0';
                p.active_dialog_request_name[0] = '\0';
                bool sim_matches_req_ent = false;
                bool has_sim_dlg = false;
                char sim_dlg_name[64] = {0};
                if (have_queued_dialog && sim.pending_dialog && sim.pending_dialog_npc == req.npc_index) {
                    for (uint32_t i = 0; i < sim.entity_count; ++i) {
                        if (sim.entities[i].kind == DIV_ENT_NPC && sim.entities[i].alive && sim.entities[i].npc_index == sim.pending_dialog_npc) {
                            if (same_pending_entity(req.map_id, req.entity_id, req.world_instance_id, req.npc_index,
                                                    sim.current_map_or_act, sim.entities[i].id,
                                                    sim.entities[i].world_instance_id, sim.entities[i].npc_index)) {
                                char sim_npc_name[512] = {0};
                                sim_matches_req_ent = true;
                                resolve_npc_dialog_name(&p, &sim, &story, bd, &sim.entities[i],
                                                        sim_npc_name, sizeof(sim_npc_name));
                                has_sim_dlg = div_story_runtime_resolve_npc_dialog_name(
                                    &story, bd, sim_npc_name, sim.pending_dialog_npc, sim_dlg_name, sizeof(sim_dlg_name));
                            }
                            break;
                        }
                    }
                }
                if (have_queued_dialog) {
                    open_eid = req.entity_id;
                    open_wid = req.world_instance_id;
                    open_nidx = req.npc_index;
                    dialog_npc = req.npc_index;
                    snprintf(p.active_dialog_npc_name, sizeof(p.active_dialog_npc_name), "%s", req.npc_name);
                    if (req.dialog_name[0] != '\0' && has_dialog_catalog) {
                        bool built = div_story_runtime_build_dialog_by_name(&story, bd, req.dialog_name, dialog_stage, &active_dlg);
                        if (built) {
                            const char *canon_dlg = story.current_dialog_name[0] ? story.current_dialog_name :
                                div_story_runtime_canonical_dialog_name(&story, bd, req.dialog_name);
                            snprintf(p.active_dialog_name, sizeof(p.active_dialog_name), "%s", canon_dlg);
                            if (open_dlg)
                                snprintf(p.active_dialog_request_name, sizeof(p.active_dialog_request_name), "%s", canon_dlg);
                        } else
                            open_dlg = false;
                    } else {
                        div_story_runtime_build_dialog_for_npc(&story, bd, p.active_dialog_npc_name, dialog_npc, dialog_stage, &active_dlg);
                        if (story.current_dialog_name[0])
                            snprintf(p.active_dialog_name, sizeof(p.active_dialog_name), "%s", story.current_dialog_name);
                    }
                    if (open_dlg && !(req.dialog_name[0] != '\0' && has_dialog_catalog))
                        snprintf(p.active_dialog_request_name, sizeof(p.active_dialog_request_name), "%s",
                                 req.dialog_name[0] ? req.dialog_name : p.active_dialog_name);
                } else {
                    dialog_npc = sim.pending_dialog_npc;
                    open_nidx = dialog_npc;
                    bool found_live = false;
                    for (uint32_t i = 0; i < sim.entity_count; ++i) {
                        if (sim.entities[i].kind == DIV_ENT_NPC && sim.entities[i].alive && sim.entities[i].npc_index == dialog_npc) {
                            found_live = true;
                            open_eid = sim.entities[i].id;
                            open_wid = sim.entities[i].world_instance_id;
                            open_nidx = sim.entities[i].npc_index;
                            resolve_npc_dialog_name(&p, &sim, &story, bd, &sim.entities[i],
                                                    p.active_dialog_npc_name, sizeof(p.active_dialog_npc_name));
                            break;
                        }
                    }
                    if (!found_live) {
                        sim.pending_dialog = false;
                        open_dlg = false;
                    } else {
                        div_story_runtime_build_dialog_for_npc(&story, bd, p.active_dialog_npc_name, dialog_npc, dialog_stage, &active_dlg);
                        if (story.current_dialog_name[0])
                            snprintf(p.active_dialog_name, sizeof(p.active_dialog_name), "%s", story.current_dialog_name);
                        snprintf(p.active_dialog_request_name, sizeof(p.active_dialog_request_name), "%s", p.active_dialog_name);
                    }
                }
                if (open_dlg) {
                    open_modal(&p, 5);
                    if (p.modal == 5) {
                        if (have_queued_dialog && selected_pending_idx < story.pending_dialog_count) {
                            memmove(&story.pending_dialogs[selected_pending_idx],
                                    &story.pending_dialogs[selected_pending_idx + 1u],
                                    (story.pending_dialog_count - selected_pending_idx - 1u) * sizeof(story.pending_dialogs[0]));
                            --story.pending_dialog_count;
                            ++story.pending_dialog_gen;
                            prev_pending_count = story.pending_dialog_count;
                            prev_pending_gen = story.pending_dialog_gen;
                        }
                        if (!have_queued_dialog || (sim_matches_req_ent &&
                            (!has_dialog_catalog || !req.dialog_name[0] ||
                             (has_sim_dlg && ((p.active_dialog_name[0] && play_ci_eq(sim_dlg_name, p.active_dialog_name)) ||
                                              (story.current_dialog_name[0] && play_ci_eq(sim_dlg_name, story.current_dialog_name)))))))
                            sim.pending_dialog = false;
                        p.active_dialog_open = true;
                        p.active_dialog_map_id = sim.current_map_or_act;
                        snprintf(p.active_dialog_speaker, sizeof(p.active_dialog_speaker), "%s", active_dlg.speaker);
                        p.active_dialog_entity_id = open_eid;
                        p.active_dialog_world_instance_id = open_wid;
                        p.active_dialog_npc_index = open_nidx;
                        story_cb_ctx_t sctx = {&p, &sim, &story, 0};
                        div_story_callbacks_t cbs = make_story_cbs();
                        (void)div_story_runtime_fire_event(&story, DIV_OSI_EV_DIALOG_STARTED, active_dlg.speaker, (int32_t)dialog_npc, 0, &cbs, &sctx);
                        if (p.modal == 5 && p.active_dialog_open) prune_active_dialog_from_pending(&p, &sim, &story, bd);
                        if (p.modal != 5) { p.active_dialog_open = false; p.active_dialog_speaker[0] = '\0'; }
                    } else {
                        p.active_dialog_open = false;
                        p.active_dialog_speaker[0] = '\0';
                        p.active_dialog_npc_name[0] = '\0';
                        p.active_dialog_name[0] = '\0';
                        p.active_dialog_request_name[0] = '\0';
                    }
                }
            }
        }
        prev_pending_modal = p.modal;
        if (p.modal == 5) {
            if (active_dlg.voice_cue_name[0]) {
                observed_voice_cue = last_voiced_cue = last_failed_voice_cue = 0u;
                if (strcmp(active_dlg.voice_cue_name, observed_voice_name) != 0) {
                    snprintf(observed_voice_name, sizeof observed_voice_name, "%s", active_dlg.voice_cue_name);
                    last_voiced_name[0] = last_failed_voice_name[0] = '\0';
                }
                if (strcmp(active_dlg.voice_cue_name, last_voiced_name) != 0 && strcmp(active_dlg.voice_cue_name, last_failed_voice_name) != 0) {
                    div_status_t vst = div_live_audio_play_voice_name(&p.audio, active_dlg.voice_cue_name);
                    if (!bd && vst != DIV_OK && active_dlg.voice_cue_id != 0u)
                        vst = div_live_audio_play_voice_cue(&p.audio, active_dlg.voice_cue_id);
                    if (vst == DIV_OK) snprintf(last_voiced_name, sizeof last_voiced_name, "%s", active_dlg.voice_cue_name);
                    else snprintf(last_failed_voice_name, sizeof last_failed_voice_name, "%s", active_dlg.voice_cue_name);
                }
            } else {
                observed_voice_name[0] = last_voiced_name[0] = last_failed_voice_name[0] = '\0';
                if (active_dlg.voice_cue_id != observed_voice_cue) {
                    observed_voice_cue = active_dlg.voice_cue_id; last_voiced_cue = 0u; last_failed_voice_cue = 0u;
                }
                if (active_dlg.voice_cue_id != 0u && active_dlg.voice_cue_id != last_voiced_cue && active_dlg.voice_cue_id != last_failed_voice_cue) {
                    if (div_live_audio_play_voice_cue(&p.audio, active_dlg.voice_cue_id) == DIV_OK) last_voiced_cue = active_dlg.voice_cue_id;
                    else last_failed_voice_cue = active_dlg.voice_cue_id;
                }
            }
        } else {
            last_voiced_cue = 0u; last_failed_voice_cue = 0u; observed_voice_cue = 0u;
            observed_voice_name[0] = last_voiced_name[0] = last_failed_voice_name[0] = '\0';
        }
        if (footstep) div_live_audio_play_event(&p.audio,DIV_SFX_FOOTSTEP,sfx_gain(&p,0.25f));
        if (hit_sfx) div_live_audio_play_event(&p.audio,DIV_SFX_MELEE_HIT,sfx_gain(&p,0.4f));
        /* Dynamic fog-of-war shroud unveiling (in-world shroud.x* + 4x4 automap grid). */
        {
            double uax=(sim.dk_joined && sim.party_active)?sim.dkx:sim.x;
            double uay=(sim.dk_joined && sim.party_active)?sim.dky:sim.y;
            double other_x=(sim.dk_joined && sim.party_active)?sim.x:sim.dkx;
            double other_y=(sim.dk_joined && sim.party_active)?sim.y:sim.dky;
            div_world_scene_reveal_shroud(&scene, (int64_t)uax, (int64_t)uay, 6 + (int32_t)sim.extra_sight_radius);
            if (sim.dk_joined)
                div_world_scene_reveal_shroud(&scene, (int64_t)other_x, (int64_t)other_y, 4);
            int sx0=(int)floor(uax/256.0), sy0=(int)floor(uay/256.0);
            for (int dy=-3; dy<=3; ++dy) for (int dx=-3; dx<=3; ++dx) {
                if (dx*dx + dy*dy > 9) continue;
                int gx=sx0+dx, gy=sy0+dy;
                if (gx>=0 && gx<128 && gy>=0 && gy<256 && !p.shroud[gy*128+gx]) {
                    p.shroud[gy*128+gx]=1u;
                    if (sim.shroud_explored_count < 128u*256u) ++sim.shroud_explored_count;
                }
            }
            if (sim.dk_joined) {
                int dgx=(int)floor(other_x/256.0), dgy=(int)floor(other_y/256.0);
                for (int dy=-2; dy<=2; ++dy) for (int dx=-2; dx<=2; ++dx) {
                    if (dx*dx + dy*dy > 4) continue;
                    int gx=dgx+dx, gy=dgy+dy;
                    if (gx>=0 && gx<128 && gy>=0 && gy<256 && !p.shroud[gy*128+gx]) {
                        p.shroud[gy*128+gx]=1u;
                        if (sim.shroud_explored_count < 128u*256u) ++sim.shroud_explored_count;
                    }
                }
            }
        }
        p.day_phase = fmodf(p.day_phase + 0.0005f, 1.0f);
        camx=(int64_t)llround(cam_fx); camy=(int64_t)llround(cam_fy);
        if (!render_gameplay_scene(&p, &scene, &sim, cfg->data_dir, bd, camx, camy, ax, ay, frame, &coop)) goto done;
        div_ui_layout_t ui; bool ui_ok = div_ui_layout_init(&ui, p.game.width, p.game.height, 1.0f) == DIV_OK;

        if (ui_ok && !p.modal && p.retail_ui.screen == DIV_UI_SCREEN_GAMEPLAY) {
            if (p.show_combat_log && sim.combat_log_count) {
                uint32_t n=sim.combat_log_count<6u?sim.combat_log_count:6u;
                int h=(int)n*14+12, y=(int)p.game.height-h-12;
                draw_panel(&p.game,8,y,280,h,0x15120eu,0x907040u,210);
                for (uint32_t i=0;i<n;++i) {
                    uint32_t idx=(sim.combat_log_head+DIV_SIM_MAX_LOG-n+i)%DIV_SIM_MAX_LOG;
                    (void)div_ui_draw_text(&p.game,&ui,14,y+6+(int)i*14,sim.combat_log[idx],0xffe8ddc0u,1);
                }
            }
            if (p.show_minimap) {
                int left=8, top=8, cx=left+52, cy=top+52;
                draw_panel(&p.game,left,top,104,104,0x101820u,0x907040u,220);
                const div_automap_img_t *am=&p.retail_gfx.automap_img;
                size_t scene_shroud_len = 0;
                const uint8_t *scene_shroud = div_world_scene_get_shroud(&scene, &scene_shroud_len);
                bool live_shroud = scene_shroud && scene_shroud_len > 0;
                int hero_gx = (int)floor(sim.x/256.0), hero_gy = (int)floor(sim.y/256.0);
                for (int py=-48;py<48;++py) for (int px=-48;px<48;++px) {
                    int gx=hero_gx+px, gy=hero_gy+py;
                    if (gx<0 || gy<0 || gx>=128 || gy>=256) continue;
                    int64_t wx=(int64_t)gx*256, wy=(int64_t)gy*256;
                    bool explored = live_shroud
                        ? (div_world_scene_shroud_vis_at(&scene, wx+128, wy+128) >= 16u ||
                           div_world_scene_shroud_vis_at(&scene, wx+64, wy+64) >= 16u ||
                           div_world_scene_shroud_vis_at(&scene, wx+192, wy+192) >= 16u)
                        : p.shroud[gy*128+gx] != 0u;
                    if (!explored) continue;
                    uint32_t color=0x46525au;
                    if (p.retail_gfx.has_automap_img && am->rgb565 && am->width && am->height) {
                        uint32_t mx=(uint32_t)gx*am->width/128u, my=(uint32_t)gy*am->height/256u;
                        uint16_t c=am->rgb565[(size_t)my*am->width+mx];
                        color=((uint32_t)(c>>11)*255u/31u<<16)|((uint32_t)((c>>5)&63u)*255u/63u<<8)|((uint32_t)(c&31u)*255u/31u);
                    }
                    fill(&p.game,cx+px,cy+py,1,1,color,255);
                }
                for (uint32_t i=0;i<sim.entity_count;++i) {
                    const div_sim_entity_t *v=&sim.entities[i];
                    if (!v->alive || (v->kind!=DIV_ENT_NPC && v->kind!=DIV_ENT_ENEMY)) continue;
                    int gx=(int)floor(v->x/256.0), gy=(int)floor(v->y/256.0);
                    if (gx<0 || gy<0 || gx>=128 || gy>=256) continue;
                    bool visible = live_shroud
                        ? div_world_scene_shroud_vis_at(&scene, (int64_t)v->x, (int64_t)v->y) >= 32u
                        : p.shroud[gy*128+gx] != 0u;
                    if (!visible) continue;
                    int x=gx-hero_gx, y=gy-hero_gy;
                    if (abs(x)<47 && abs(y)<47) fill(&p.game,cx+x,cy+y,2,2,v->kind==DIV_ENT_ENEMY?0xe04040u:0x40d060u,255);
                }
                if (sim.dk_joined) { int x=(int)floor(sim.dkx/256.0)-(int)floor(sim.x/256.0), y=(int)floor(sim.dky/256.0)-(int)floor(sim.y/256.0); if (abs(x)<47 && abs(y)<47) fill(&p.game,cx+x,cy+y,3,3,0x40e8e8u,255); }
                fill(&p.game,cx-1,cy-1,3,3,0x5080ffu,255);
            }
        }

        if (ui_ok && p.modal) {
            int gw=(int)p.game.width, gh=(int)p.game.height;
            int w=gw<500?gw-16:500, h=gh<320?gh-16:320, l=(gw-w)/2, t=(gh-h)/2;
            const char *titles[]={"", "INVENTORY", "JOURNAL", "CHARACTER", "AUTOMAP", "DIALOG", "BOOKS"};
            char line[256];
            draw_panel(&p.game,l,t,w,h,0x1b1814u,0x9c7b42u,235);
            if (p.retail_gfx.has_font && p.retail_gfx.font.glyphs['I'].width > 0u)
                (void)div_ml_font_draw_rgba(&p.retail_gfx.font,p.game.rgba,p.game.width,p.game.height,p.game.stride_bytes,l+12,t+8,titles[p.modal],0xffd080u);
            else
                (void)div_ui_draw_text(&p.game,&ui,l+12,t+10,titles[p.modal],0xffffd080u,1);
            (void)div_ui_draw_text(&p.game,&ui,l+w-24,t+10,"X",0xffffffffu,1);
            if (p.modal==6) {
                uint32_t count=p.retail_data.books.count;
                if (!count) (void)div_ui_draw_text(&p.game,&ui,l+12,t+42,"No books loaded.",0xffffffffu,1);
                else {
                    uint32_t bi=sim.active_book_idx%count;
                    const div_book_entry_t *book=&p.retail_data.books.entries[bi];
                    const char *body=book->full_text ? book->full_text : book->text;
                    int limit=(w-24)/8;
                    if (p.book_cached_idx!=bi || p.book_cached_limit!=limit) {
                        p.book_total_lines=book_lines(NULL,NULL,0,0,limit,body,UINT32_MAX,NULL);
                        p.book_cached_idx=bi; p.book_cached_limit=limit;
                        p.book_cached_scroll=UINT32_MAX;
                    }
                    uint32_t page=h>=126 ? (uint32_t)((h-126)/14+1) : 0u;
                    uint32_t max_scroll=p.book_total_lines>page && page>0u ? p.book_total_lines-page : 0u;
                    if (p.book_scroll>max_scroll) p.book_scroll=max_scroll;
                    if (p.book_cached_scroll!=p.book_scroll) {
                        (void)book_lines(NULL,NULL,0,0,limit,body,p.book_scroll,&p.book_scroll_offset);
                        p.book_cached_scroll=p.book_scroll;
                    }
                    if (max_scroll) (void)div_ui_draw_text(&p.game,&ui,l+w-110,t+10,"[UP/DN]",0xffffd080u,1);
                    snprintf(line,sizeof line,"Book %u/%u",(unsigned)bi+1u,(unsigned)count);
                    (void)div_ui_draw_text(&p.game,&ui,l+12,t+36,line,0xffffffffu,1);
                    size_t max_chars=(w>48)?(size_t)((w-24)/8):1u;
                    if (strlen(book->title)>max_chars) snprintf(line,sizeof line,"%.*s%.*s",(int)(max_chars>3?max_chars-3:0),book->title,(int)(max_chars<3?max_chars:3),"..."); else snprintf(line,sizeof line,"%s",book->title);
                    (void)div_ui_draw_text(&p.game,&ui,l+12,t+56,line,0xffffd888u,1);
                    (void)book_lines(&p.game,&ui,l+12,t+76,limit,body+p.book_scroll_offset,page,NULL);
                    draw_box(&p.game,l+12,t+h-34,60,24,0x29241du,0x9c7b42u);
                    draw_box(&p.game,l+w-72,t+h-34,60,24,0x29241du,0x9c7b42u);
                    draw_box(&p.game,l+w/2-36,t+h-34,32,24,0x29241du,0x9c7b42u);
                    draw_box(&p.game,l+w/2+4,t+h-34,32,24,0x29241du,0x9c7b42u);
                    (void)div_ui_draw_text(&p.game,&ui,l+20,t+h-27,"PREV",0xffffffffu,1);
                    (void)div_ui_draw_text(&p.game,&ui,l+w-64,t+h-27,"NEXT",0xffffffffu,1);
                    (void)div_ui_draw_text(&p.game,&ui,l+w/2-28,t+h-27,"UP",0xffffffffu,1);
                    (void)div_ui_draw_text(&p.game,&ui,l+w/2+12,t+h-27,"DN",0xffffffffu,1);
                }
            } else if (p.modal==1) {
                int sw=(w-32)/4, sh=(h-90)/2;
                for (uint32_t i=0;i<8;i++) {
                    int x=l+16+(int)(i%4)*sw, y=t+40+(int)(i/4)*sh;
                    draw_box(&p.game,x,y,sw-4,sh-4,0x29241du,0x9c7b42u);
                    if (i<div_world_sim_total_items(&sim)) {
                        const div_sim_item_t *item=div_world_sim_item_at_const(&sim,i);
                        if (!item) continue;
                        (void)draw_wrapped_text(&p.game,&ui,x+4,y+5,sw-12,y+sh-24,item->name,NULL);
                        snprintf(line,sizeof line,"%s%s",item->equipped?"*":"",item->qty>1?" x":"");
                        if (item->qty>1) snprintf(line,sizeof line,"%s x%d",item->equipped?"*":"",item->qty);
                        (void)div_ui_draw_text(&p.game,&ui,x+4,y+sh-20,line,0xffffffffu,1);
                    }
                }
                (void)div_ui_draw_text(&p.game,&ui,l+12,t+h-22,"* = EQUIPPED - CLICK ITEM OR ESC",0xffffffffu,1);
            } else if (p.modal==2) {
                uint32_t jcnt=div_story_runtime_journal_count(&story);
                if (p.journal_sel>=jcnt && jcnt>0u) p.journal_sel=jcnt-1u;
                if (p.journal_scroll>=jcnt && jcnt>0u) p.journal_scroll=0u;
                int y=t+38;
                snprintf(line,sizeof line,"Quests %u/%u [UP/DN]",jcnt?p.journal_sel+1u:0u,jcnt);
                (void)div_ui_draw_text(&p.game,&ui,l+w-200,t+10,line,0xffffd080u,1);
                draw_box(&p.game,l+w-70,t+32,28,18,0x29241du,0x9c7b42u);
                (void)div_ui_draw_text(&p.game,&ui,l+w-66,t+36,"UP",0xffffffffu,1);
                draw_box(&p.game,l+w-38,t+32,28,18,0x29241du,0x9c7b42u);
                (void)div_ui_draw_text(&p.game,&ui,l+w-34,t+36,"DN",0xffffffffu,1);
                for (uint32_t i=p.journal_scroll;i<jcnt && i<p.journal_scroll+8u && y+14<t+h-96;i++,y+=14) {
                    const div_story_quest_t *jq=div_story_runtime_journal_get(&story,i);
                    if (!jq) continue;
                    if (i==p.journal_sel) fill(&p.game,l+10,y-1,w-88,13,0x3a2f1eu,220);
                    snprintf(line,sizeof line,"%s %s",jq->state==DIV_QUEST_COMPLETED?"[DONE]":"[ACT]",jq->title);
                    (void)div_ui_draw_text(&p.game,&ui,l+12,y,line,i==p.journal_sel?0xffffe080u:0xffffffffu,1);
                }
                const div_story_quest_t *selq=div_story_runtime_journal_get(&story,p.journal_sel);
                y=t+h-92;
                if (selq && selq->description[0]) {
                    y=draw_wrapped_text(&p.game,&ui,l+12,y,w-24,t+h-38,selq->description,NULL);
                } else {
                    const char *lore[32]; size_t n=collect_text_lines(&story.text_table,lore,32);
                    for (size_t i=0;i<n;i++) if (!strchr(lore[i],'|')) {
                        y=draw_wrapped_text(&p.game,&ui,l+12,y,w-24,t+h-38,lore[i],NULL); break;
                    }
                }
                if (selq && selq->reward[0]) {
                    snprintf(line,sizeof line,"Reward: %s",selq->reward);
                    (void)div_ui_draw_text(&p.game,&ui,l+12,t+h-36,line,0xff90e090u,1);
                }
                snprintf(line,sizeof line,"Osiris: %u str %u rules %u goals | %u dlg",story.osiris_string_count,story.osiris_rules_executed,story.osiris_goals_completed,story.dialog_id_count);
                (void)div_ui_draw_text(&p.game,&ui,l+12,t+h-20,line,0xffffd080u,1);
            } else if (p.modal==3) {
                int y=t+38;
#define CHARACTER_LINE(...) do { snprintf(line,sizeof line,__VA_ARGS__); (void)div_ui_draw_text(&p.game,&ui,l+12,y,line,0xffffffffu,1); y+=20; } while (0)
                CHARACTER_LINE("Campaign: %s (%s %u)",bd?"Beyond Divinity":"Divine Divinity",bd?"Act":"Map",sim.current_map_or_act);
                CHARACTER_LINE("Level %d  XP %d / %d",sim.hero.level,sim.hero.xp,sim.hero.xp_next);
                CHARACTER_LINE("HP %d / %d  MP %d / %d",sim.hero.hp,sim.hero.max_hp,sim.hero.mp,sim.hero.max_mp);
                CHARACTER_LINE("STR %d  AGI %d  INT %d  CON %d",sim.hero.str,sim.hero.agi,sim.hero.intel,sim.hero.con);
                CHARACTER_LINE("ATK %d  DEF %d  Gold %d  WT %d/%d",sim.hero.atk,sim.hero.def,sim.hero.gold,div_world_sim_carry_weight(&sim),div_world_sim_max_carry_weight(&sim));
                CHARACTER_LINE("Kills %u  Stat Points %d%s",sim.kills,sim.hero.stat_points,sim.hero.stat_points>0?" [1-4] alloc":"");
                CHARACTER_LINE("Ruleset %u  Render %s",cfg->rules,p.hd2d?"HD-2D":"classic");
                CHARACTER_LINE("Audio RMS %.4f",p.audio.rms_samples?sqrt(p.audio.rms_accum/p.audio.rms_samples):0.0);
                if (bd) {
                    CHARACTER_LINE("Soul-Forge: %s  DK HP %d/%d  MP %d/%d",sim.dk_joined?"active":"inactive",sim.dk_hero.hp,sim.dk_hero.max_hp,sim.dk_hero.mp,sim.dk_hero.max_mp);
                    if (sim.dk_joined) CHARACTER_LINE("DK ATK %d  DEF %d  Active: %s",sim.dk_hero.atk,sim.dk_hero.def,sim.party_active?"Death Knight":"Hero");
                    if (p.retail_data.bd_skills.count > 0u && y+12 <= t+h-16) {
                        bool dk=sim.dk_joined && sim.party_active==1u;
                        const uint8_t *levels=dk?sim.dk_skill_levels:sim.skill_levels;
                        unsigned learned=0;
                        for (uint32_t i=0;i<DIV_SIM_MAX_SKILLS;i++) if (levels[i]) learned++;
                        CHARACTER_LINE("%s skills: %d points, %u learned",dk?"DK":"Hero",dk?sim.dk_skill_points:sim.skill_points,learned);
                        unsigned shown=0;
                        for (uint32_t i=0;i<p.retail_data.bd_skills.count && shown<3u && y+12<=t+h-16;i++) {
                            const div_bd_skill_entry_t *skill=&p.retail_data.bd_skills.entries[i];
                            if (!skill->passive && skill->name[0]) { CHARACTER_LINE("%s",skill->name); shown++; }
                        }
                    }
                }
#undef CHARACTER_LINE
            } else if (p.modal==4) {
                int mw = w - 24, mh = h - 64;
                int64_t tx=(int64_t)floor(ax/64.0), ty=(int64_t)floor(ay/64.0);
                if (p.retail_gfx.has_automap_img && p.retail_gfx.automap_img.rgb565 &&
                    p.retail_gfx.automap_img.width > 0u && p.retail_gfx.automap_img.height > 0u) {
                    const div_automap_img_t *am = &p.retail_gfx.automap_img;
                    /* Center decoded retail 1024x2048 parchment automap around player tile (scale 2 px/tile), clamped cleanly to map edges. */
                    int64_t half_w = mw / 2, rem_w = mw - half_w;
                    int64_t half_h = mh / 2, rem_h = mh - half_h;
                    int64_t pcx = tx * 2, pcy = ty * 2;
                    if ((int64_t)am->width > mw) {
                        if (pcx < half_w) pcx = half_w;
                        if (pcx > (int64_t)am->width - rem_w) pcx = (int64_t)am->width - rem_w;
                    } else {
                        pcx = half_w;
                    }
                    if ((int64_t)am->height > mh) {
                        if (pcy < half_h) pcy = half_h;
                        if (pcy > (int64_t)am->height - rem_h) pcy = (int64_t)am->height - rem_h;
                    } else {
                        pcy = half_h;
                    }
                    for (int yy = 0; yy < mh; ++yy) {
                        int64_t my = pcy + (yy - mh / 2);
                        uint8_t *dst = p.game.rgba + (size_t)(t + 36 + yy) * p.game.stride_bytes + (size_t)(l + 12) * 4u;
                        for (int xx = 0; xx < mw; ++xx, dst += 4u) {
                            int64_t mx = pcx + (xx - mw / 2);
                            if (mx >= 0 && my >= 0 && mx < (int64_t)am->width && my < (int64_t)am->height) {
                                uint16_t px = am->rgb565[(size_t)my * am->width + (size_t)mx];
                                uint8_t r = (uint8_t)(((px >> 11) & 31u) << 3);
                                uint8_t g = (uint8_t)(((px >> 5) & 63u) << 2);
                                uint8_t b = (uint8_t)((px & 31u) << 3);
                                int64_t stx = mx / 8, sty = my / 8;
                                bool seen = (stx >= 0 && sty >= 0 && stx < 128 && sty < 256) && p.shroud[sty * 128 + stx] != 0u;
                                /* Warm dimmed fog for unexplored areas, vivid retail map for explored areas. */
                                if (!seen) { r = (uint8_t)(r / 3 + 8); g = (uint8_t)(g / 3 + 7); b = (uint8_t)(b / 3 + 5); }
                                dst[0] = r; dst[1] = g; dst[2] = b; dst[3] = 255u;
                            } else {
                                dst[0] = 12u; dst[1] = 10u; dst[2] = 8u; dst[3] = 255u;
                            }
                        }
                    }
                    for (uint32_t i=0;i<sim.entity_count;i++) {
                        div_sim_entity_t *v=&sim.entities[i]; uint32_t color=0;
                        if (v->kind==DIV_ENT_DOOR || v->kind==DIV_ENT_CHEST || v->kind==DIV_ENT_LEVER || v->kind==DIV_ENT_SWITCH) color=0xe0b040u;
                        else if (v->kind==DIV_ENT_TRAP && v->alive) color=0xff6020u;
                        else if (v->kind==DIV_ENT_NPC) color=0x40e060u;
                        else if (v->kind==DIV_ENT_ENEMY && v->alive) color=0xe04040u;
                        int sx = mw / 2 + (int)((int64_t)floor(v->x / 32.0) - pcx);
                        int sy = mh / 2 + (int)((int64_t)floor(v->y / 32.0) - pcy);
                        int mx0 = sx - 1 < 0 ? 0 : sx - 1;
                        int my0 = sy - 1 < 0 ? 0 : sy - 1;
                        int mx1 = sx + 2 > mw ? mw : sx + 2;
                        int my1 = sy + 2 > mh ? mh : sy + 2;
                        if (color && mx0 < mx1 && my0 < my1)
                            fill(&p.game, l + 12 + mx0, t + 36 + my0, mx1 - mx0, my1 - my0, color, 255);
                    }
                    if (p.retail_gfx.has_usernotes) {
                        for (uint32_t ni = 0u; ni < p.retail_gfx.usernotes.count; ++ni) {
                            const div_usernote_entry_t *un = &p.retail_gfx.usernotes.entries[ni];
                            int sx = mw / 2 + (int)(un->x / 32 - pcx);
                            int sy = mh / 2 + (int)(un->y / 32 - pcy);
                            int mx0 = sx - 2 < 0 ? 0 : sx - 2;
                            int my0 = sy - 2 < 0 ? 0 : sy - 2;
                            int mx1 = sx + 2 > mw ? mw : sx + 2;
                            int my1 = sy + 2 > mh ? mh : sy + 2;
                            if (mx0 < mx1 && my0 < my1)
                                fill(&p.game, l + 12 + mx0, t + 36 + my0, mx1 - mx0, my1 - my0, 0xffd040u, 255);
                        }
                    }
                    {
                        int psx = mw / 2 + (int)(tx * 2 - pcx);
                        int psy = mh / 2 + (int)(ty * 2 - pcy);
                        int mx0 = psx - 2 < 0 ? 0 : psx - 2;
                        int my0 = psy - 2 < 0 ? 0 : psy - 2;
                        int mx1 = psx + 3 > mw ? mw : psx + 3;
                        int my1 = psy + 3 > mh ? mh : psy + 3;
                        if (mx0 < mx1 && my0 < my1)
                            fill(&p.game, l + 12 + mx0, t + 36 + my0, mx1 - mx0, my1 - my0, 0x4090ffu, 255);
                    }
                } else {
                    int cell=4, cols=mw/cell, rows=mh/cell;
                    int64_t ox=tx-cols/2, oy=ty-rows/2;
                    for (int yy=0;yy<rows;yy++) for (int xx=0;xx<cols;xx++) {
                        int64_t x=ox+xx,y=oy+yy; uint32_t color=0x0c0a08u;
                        if (x>=0 && y>=0 && x<512 && y<1024 && div_world_scene_get_sector(&scene,(uint32_t)x/16,(uint32_t)y/32)) {
                            bool seen = p.shroud[(y/4)*128+(x/4)] != 0u;
                            bool walk_ok = div_world_scene_is_walkable(&scene,x*64+32,y*64+32,bd);
                            color = seen ? (walk_ok ? 0x766c56u : 0x302c26u) : (walk_ok ? 0x26221bu : 0x12100du);
                        }
                        fill(&p.game,l+12+xx*cell,t+36+yy*cell,cell,cell,color,255);
                    }
                    for (uint32_t i=0;i<sim.entity_count;i++) {
                        div_sim_entity_t *v=&sim.entities[i]; uint32_t color=0;
                        if (v->kind==DIV_ENT_DOOR || v->kind==DIV_ENT_CHEST || v->kind==DIV_ENT_LEVER || v->kind==DIV_ENT_SWITCH) color=0xe0b040u;
                        else if (v->kind==DIV_ENT_TRAP && v->alive) color=0xff6020u;
                        else if (v->kind==DIV_ENT_NPC) color=0x40e060u;
                        else if (v->kind==DIV_ENT_ENEMY && v->alive) color=0xe04040u;
                        int64_t x=(int64_t)floor(v->x/64.0)-ox,y=(int64_t)floor(v->y/64.0)-oy;
                        if (color && x>=0 && x<cols && y>=0 && y<rows) fill(&p.game,l+12+(int)x*cell,t+36+(int)y*cell,cell,cell,color,255);
                    }
                    fill(&p.game,l+12+(cols/2)*cell,t+36+(rows/2)*cell,cell,cell,0x4080ffu,255);
                }
                snprintf(line,sizeof line,"(%" PRId64 ", %" PRId64 ") explored=%u roofs=%u automap=%ux%u notes=%u",tx,ty,sim.shroud_explored_count,p.retail_gfx.roofs.count,p.retail_gfx.automap.width,p.retail_gfx.automap.height,p.retail_gfx.usernotes.count);
                (void)div_ui_draw_text(&p.game,&ui,l+12,t+h-20,line,0xffffffffu,1);
            } else if (p.modal==5) {
                int px=l+12, py=t+34, pw=48, ph=48;
                uint32_t shash=0u;
                for (const char *sc=active_dlg.speaker; *sc; ++sc) shash = shash * 33u + (unsigned char)*sc;
                draw_box(&p.game,px-1,py-1,pw+2,ph+2,0x100c08u,0x5c4220u);
                draw_box(&p.game,px,py,pw,ph,0x1e160eu,0xc8a258u);
                {
                    uint32_t accent = bd
                        ? ((shash & 1u) ? 0x5078b0u : 0x705898u)
                        : ((shash & 1u) ? 0xb87838u : 0x508850u);
                    fill(&p.game,px+4,py+4,pw-8,ph-8,accent,80);
                    fill(&p.game,px+3,py+3,3,3,0xe8c878u,255);
                    fill(&p.game,px+pw-6,py+3,3,3,0xe8c878u,255);
                    fill(&p.game,px+3,py+ph-6,3,3,0xe8c878u,255);
                    fill(&p.game,px+pw-6,py+ph-6,3,3,0xe8c878u,255);
                    char initials[3] = { '?', '\0', '\0' };
                    if (active_dlg.speaker[0]) {
                        initials[0] = (char)toupper((unsigned char)active_dlg.speaker[0]);
                        const char *space = strchr(active_dlg.speaker, ' ');
                        if (space && space[1]) initials[1] = (char)toupper((unsigned char)space[1]);
                        else if (active_dlg.speaker[1]) initials[1] = (char)toupper((unsigned char)active_dlg.speaker[1]);
                    }
                    uint32_t iw = div_ui_measure_text_w(initials, 2);
                    (void)div_ui_draw_text(&p.game,&ui,px+(pw-(int)iw)/2,py+17,initials,0xffffe8b0u,2);
                }
                const div_ml_font_t *font = p.retail_ui.has_font_body ? &p.retail_ui.font_body : NULL;
                const div_ml_font_t *speaker_fallback = p.retail_gfx.has_font ? &p.retail_gfx.font : NULL;
                int sx=l+70, sy=t+36;
                if (!draw_retail_dialog_line(&p.game, font, sx, sy, w-82, 18, active_dlg.speaker, 0xffd888u) &&
                    !draw_retail_dialog_line(&p.game, speaker_fallback, sx, sy, w-82, 18, active_dlg.speaker, 0xffd888u))
                    (void)div_ui_draw_text(&p.game,&ui,sx,sy+2,active_dlg.speaker,0xffffd888u,1);
                fill(&p.game,sx,t+54,w-82,1,0x9c7b42u,255);
                if (p.dlg_history_count>0u) {
                    snprintf(line,sizeof line,"Prev: %.52s",p.dlg_history[p.dlg_history_count-1u]);
                    (void)div_ui_draw_text(&p.game,&ui,sx,t+60,line,0xffa89a88u,1);
                } else {
                    (void)div_ui_draw_text(&p.game,&ui,sx,t+60,bd?"Beyond Divinity Dialogue":"Divine Divinity Dialogue",0xff908070u,1);
                }
                fill(&p.game,l+12,t+88,w-24,1,0x6a5028u,255);
                (void)draw_wrapped_text(&p.game,&ui,l+12,t+94,w-24,t+h-84,active_dlg.body,font);
                for (uint32_t i=0;i<active_dlg.choice_count && i<5;i++) {
                    int cy=t+h-76+(int)i*14;
                    draw_box(&p.game,l+12,cy,w-24,13,i==0?0x332618u:0x241c13u,i==0?0xd8b264u:0x7c6034u);
                    snprintf(line,sizeof line,"[%u] %s",i+1,active_dlg.choices[i].text);
                    size_t ln=strlen(line);
                    while (ln>6u && div_ui_measure_text_w(line,1)>(uint32_t)(w-36)) {
                        line[--ln]='\0';
                    }
                    if (ln < strlen(active_dlg.choices[i].text) + 4u && ln > 4u) {
                        line[ln-3]='.'; line[ln-2]='.'; line[ln-1]='.'; line[ln]='\0';
                    }
                    (void)div_ui_draw_text(&p.game,&ui,l+16,cy+3,line,i==0?0xffffefc0u:0xffe8dcc4u,1);
                }
            }
        }
        if (ui_ok && p.retail_ui.screen!=DIV_UI_SCREEN_GAMEPLAY) {
            div_retail_ui_view_t view; div_ui_layout_t rui_layout;
            fill_ui_view(&sim,p.retail_ui.char_name,p.active_merchant,p.toast_frames?p.toast:"",&view); view.book_count = p.retail_data.books.count;
            if (p.retail_ui.screen == DIV_UI_SCREEN_LOAD) {
                uint32_t sel = p.retail_ui.selected_idx;
                const uint8_t *thumb = (sel < p.retail_ui.save_slot_count && sel != p.pending_validate_slot)
                                           ? p.save_slot_thumbs[sel]
                                           : NULL;
                view.load_thumb_rgb = thumb;
                view.has_load_thumb = (thumb != NULL);
            }
            if (div_ui_layout_init(&rui_layout,p.game.width,p.game.height,p.retail_ui.opt_ui_scale)==DIV_OK)
                (void)div_retail_ui_draw(&p.retail_ui,&view,&p.game,&rui_layout);
        }
        if (ui_ok && sim.game_over) {
            int gw=(int)p.game.width, gh=(int)p.game.height, bw=gw<360?gw-16:360, bx=(gw-bw)/2, by=(gh-88)/2;
            draw_panel(&p.game,bx,by,bw,88,0x2a0e0eu,0xff5050u,245);
            (void)div_ui_draw_text(&p.game,&ui,bx+24,by+20,bd ? "SOUL-FORGE SHATTERED - GAME OVER" : "YOU HAVE FALLEN - GAME OVER",0xffff8080u,1);
            (void)div_ui_draw_text(&p.game,&ui,bx+24,by+46,"PRESS ENTER/SPACE TO RESPAWN OR F9",0xffffffffu,1);
        }
        if (ui_ok && p.toast_frames) {
            int w=(int)p.game.width<400?(int)p.game.width-16:400, x=((int)p.game.width-w)/2;
            draw_panel(&p.game,x,8,w,38,0x1b1814u,0x9c7b42u,235);
            (void)div_ui_draw_text(&p.game,&ui,x+10,20,p.toast,0xffffffffu,1);
            --p.toast_frames;
        }
        (void)div_side_borders_update(&p.sb,&p.layout,(p.modal || p.retail_ui.screen!=DIV_UI_SCREEN_GAMEPLAY)?DIV_BORDER_CTX_MODAL:DIV_BORDER_CTX_GAMEPLAY);
        (void)div_side_borders_compose(&p.sb,&p.full,&p.game,&p.layout);
        if (p.screenshot) { (void)div_render_write_png_file(&p.full,"divinity_shot.png"); p.screenshot=false; }
        if (script_active && script.pending_shot) { (void)div_render_write_png_file(&p.full, script.shot_path); script.pending_shot=false; }
        if (div_platform_present_rgba(&p.platform,p.full.rgba,p.full.width,p.full.height,p.full.stride_bytes) != DIV_OK) { present_failed=true; break; }
        ++frame;
        if (!effective_headless) { uint64_t spent_ms=div_platform_ticks_ms()-frame_start_ms; if (spent_ms<16u) div_platform_sleep_ms((uint32_t)(16u-spent_ms)); }
    }
    if (coop.active && coop.checkpoints_ok == 0u && coop.ticks >= DIV_COOP_CHECKPOINT_INTERVAL) {
        uint64_t wait_end = div_platform_ticks_ms() + 300u;
        while (coop.checkpoints_ok == 0u && !coop.diverged && div_platform_ticks_ms() < wait_end) {
            coop_poll_rx(&coop);
            div_platform_sleep_ms(2u);
        }
    }
    result=(resize_failed || present_failed || coop.diverged)?1:0;
    printf("interactive_frames=%u player=(%.0f,%.0f) hp=%d/%d level=%d xp=%d gold=%d kills=%u quests_done=%u osiris_rules=%u story_goals=%u rete_nodes=%u rete_fires=%u story_init_calls=%u story_events=%u retail_props=%u retail_locs=%u retail_regs=%u retail_traps=%u retail_itemgen=%u retail_books=%u retail_telp=%u retail_qlog=%u retail_agents=%u retail_osiris_names=%u retail_font=%u retail_roofs=%u retail_collide=%u retail_automap=%u mode=%s audio_frames=%" PRIu64 " audio_rms=%.4f modals_opened=%u saves=%u borders=%u map=%u entities=%u coop_mode=%s coop_ticks=%u coop_checkpoints_ok=%u coop_diverged=%d script_cmds=%u\n",
           frame,sim.x,sim.y,sim.hero.hp,sim.hero.max_hp,sim.hero.level,sim.hero.xp,sim.hero.gold,sim.kills,div_story_runtime_completed_count(&story),story.osiris_rules_executed,story.has_story_db?story.story_db.goal_count:0u,story.has_story_db?story.story_db.parsed_rete_count:0u,story.osiris_rt.total_rules_fired,story.init_calls_dispatched,story.events_dispatched,
           p.retail_data.props.count,p.retail_data.locations.count,p.retail_data.regions.count,p.retail_data.traps.count,p.retail_data.itemgen.count,p.retail_data.books.count,p.retail_data.telpstates.count,p.retail_data.quest_log.count,
           p.retail_pop.agent_count,p.retail_pop.osiris_name_count,
           p.retail_gfx.has_font?1u:0u,p.retail_gfx.roofs.count,p.retail_gfx.collide.count,p.retail_gfx.has_automap?1u:0u,
           p.hd2d?"hd2d":"classic",p.audio.frames_mixed,p.audio.rms_samples?sqrt(p.audio.rms_accum/p.audio.rms_samples):0.0,p.opened,sim.saves_done,p.border,sim.current_map_or_act,sim.entity_count,
           cfg->coop_host?"host":(cfg->coop_join?"join":"off"),coop.ticks,coop.checkpoints_ok,coop.diverged?1:0,script.executed);
done:
    for (uint32_t m = 0u; m < 6u; ++m) free(p.door_bits[m]);
    for (uint32_t act = 0u; act <= 5u; ++act) div_retail_world_pop_free(&p.bd_act_pops[act]);
    clear_save_scan(&p);
    coop_stop(&coop);
    clear_save_slots(&p);
    div_retail_ui_free(&p.retail_ui);
    div_retail_world_pop_free(&p.retail_pop);
    div_retail_gfx_free(&p.retail_gfx);
    div_retail_data_free(&p.retail_data);
    div_world_sim_free(&sim);
    if (story_ready) div_story_runtime_free(&story);
    div_fb_free(&p.game); div_fb_free(&p.full);
    div_platform_shutdown(&p.platform); div_live_audio_shutdown(&p.audio);
    div_world_scene_close(&scene);
    if (ada) divinity_final();
    return result;
}
