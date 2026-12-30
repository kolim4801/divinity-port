#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "divinity/abi.h"
#include "divinity/audio.h"
#include "divinity/bd3d.h"
#include "divinity/borders.h"
#include "divinity/editor.h"
#include "divinity/formats.h"
#include "divinity/media.h"
#include "divinity/museum.h"
#include "divinity/net.h"
#include "divinity/osiris.h"
#include "divinity/platform.h"
#include "divinity/render.h"
#include "divinity/setup.h"
#include "divinity/ui.h"
#include "div_play_loop.h"
#include "../setup/div_sha256.h"

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/resource.h>
#endif

enum { CANONICAL_TICKS = 1200, TICK_HZ = 60, AUTOSAVE_INTERVAL = 120 };

typedef struct {
    div_campaign_id_t campaign;
    const char *campaign_name;
    uint32_t rules;
    uint64_t seed;
    const char *source, *target, *manifest, *data_dir, *real_data;
    const char *input_script, *screenshot, *join;
    const char *verify_extras, *editor_out;
    const char *replay_file;
    const char *save_dir;
    const char *import_retail_save;
    const char *save_file, *cutscene_in, *cutscene_out, *play_cutscene_file;
    uint32_t cutscene_frame;
    bool has_cutscene_frame;
    const uint8_t *replay_data;
    int32_t cam_tx, cam_ty;
    bool has_cam;
    uint32_t width, height, soak_ticks;
    uint32_t max_frames, start_map_or_act;
    div_aspect_mode_t aspect;
    div_border_mode_t borders;
    uint32_t pan_speed_pct;
    bool pan_speed_explicit;
    bool probe, setup, verify, repair, headless, host, editor;
    bool hd2d, soak, soak_bd, replay, borders_explicit, campaign_explicit;
    bool start_menu;
    char join_ip[64];
    uint16_t coop_port;
    div_ui_screen_t ui_screen;
} config_t;

static bool parse_ui_screen(const char *s, div_ui_screen_t *out)
{
    if (!s || !out) return false;
    if (!strcmp(s, "title")) *out = DIV_UI_SCREEN_TITLE;
    else if (!strcmp(s, "chargen")) *out = DIV_UI_SCREEN_CHARGEN;
    else if (!strcmp(s, "load")) *out = DIV_UI_SCREEN_LOAD;
    else if (!strcmp(s, "options")) *out = DIV_UI_SCREEN_OPTIONS;
    else if (!strcmp(s, "inventory")) *out = DIV_UI_SCREEN_INVENTORY;
    else if (!strcmp(s, "skills")) *out = DIV_UI_SCREEN_SKILLS;
    else if (!strcmp(s, "trade")) *out = DIV_UI_SCREEN_TRADE;
    else return false;
    return true;
}

static void usage(void)
{
    puts("Usage: divinity-port [options]\n"
         "  --help | --version | --abi-probe\n"
         "  --setup --source DIR --target DIR --manifest FILE [--repair]\n"
         "  --verify-manifest FILE --source DIR\n"
         "  --campaign dd1|bd|lmk --verify-real-data DIR\n"
         "  --verify-extras DIR\n"
         "  --editor --editor-out DIR [--data-dir GAME_DIR]\n"
         "  --campaign dd1|bd|lmk|rift  --vanilla-rules | --modern-balance\n"
         "  --randomizer SEED  --data-dir PATH  --headless\n"
         "  --save-dir DIR  --save-file PATH  --camera TX,TY\n"
         "  --map N (0..5)  --import-retail-save DIR\n"
         "  --decode-cutscene IN OUT [--frame N]\n"
         "  --play-cutscene FILE [--max-frames N]\n"
         "  --nightmare  --pan-speed PCT\n"
         "  --widescreen  --aspect widescreen|4:3  --borders touch|controller|art|off\n"
         "  --replay [FILE]  Run DD1 replay (FILE: DIVR1 followed by 1200 records\n"
         "                   of little-endian int16 move_x, int16 move_y, two button bytes)\n"
         "  --screenshot-internal FILE\n"
         "  --hd2d  --width W  --height H\n"
         "  --soak-dd1 | --soak-bd [--soak-ticks N]\n"
         "  --max-frames N   Auto-exit interactive mode after N frames\n"
         "  --host [PORT]    Host 2-player UDP lockstep co-op (default port 27770)\n"
         "  --join IP[:PORT] Join 2-player UDP lockstep co-op\n"
         "  --input-script F Run scripted inputs (wait/key/click/move/ui/screenshot/quit)\n"
         "  --start-menu     Open on the retail title menu\n"
         "  --ui-screen S    title|chargen|load|options|inventory|skills|trade\n"
         "  --editor");
}

static double calc_pcm_rms_i16(const int16_t *pcm, size_t frames, uint32_t ch)
{
    size_t n = frames * ch;
    if (!pcm || n == 0u) return 0.0;
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double s = (double)pcm[i] / 32768.0;
        sum += s * s;
    }
    return sqrt(sum / (double)n);
}

static uint8_t *read_cutscene_file(const char *path, size_t *out_size)
{
    const size_t limit = 256u * 1024u * 1024u;
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return NULL; }
    long len = ftell(file);
    if (len <= 0 || (size_t)len > limit || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    uint8_t *buf = malloc((size_t)len);
    if (!buf) { fclose(file); return NULL; }
    size_t got = fread(buf, 1, (size_t)len, file);
    bool ok = (got == (size_t)len && !ferror(file));
    fclose(file);
    if (!ok) { free(buf); return NULL; }
    *out_size = (size_t)len;
    return buf;
}

static int decode_cutscene(const config_t *cfg)
{
    const char *in_path = cfg->cutscene_in;
    const char *out_path = cfg->cutscene_out;
    size_t read_len = 0;
    uint8_t *buf = read_cutscene_file(in_path, &read_len);
    if (!buf) return 1;
    int result = 1;
    if (read_len >= 4u && memcmp(buf, "BIK", 3) == 0) {
        div_bink_video_frame_t frame = {0};
        uint32_t target = cfg->has_cutscene_frame ? cfg->cutscene_frame : 45u;
        div_bink_stream_t stream;
        if (div_bink_open_memory(&stream, buf, read_len) != DIV_OK) goto done_buf;
        if (target >= stream.header.frame_count) target = stream.header.frame_count - 1u;
        if (div_bink_decode_frame_n(buf, read_len, target, &frame) != DIV_OK) goto done_buf;
        div_framebuffer_t fb = {
            .width = frame.width, .height = frame.height,
            .stride_bytes = (size_t)frame.width * 4u, .rgba = frame.rgba,
            .capacity_bytes = frame.rgba_size
        };
        if (div_render_write_png_file(&fb, out_path) != DIV_OK) {
            div_bink_video_frame_free(&frame);
            goto done_buf;
        }
        int16_t *pcm = NULL; size_t aframes = 0; uint32_t sr = 0, ch = 0;
        double rms = 0.0;
        if (stream.header.audio_track_count > 0u &&
            div_bink_decode_audio_all(buf, read_len, 0u, 22050u * 10u, &pcm, &aframes, &sr, &ch) == DIV_OK) {
            rms = calc_pcm_rms_i16(pcm, aframes, ch);
        }
        printf("cutscene=%s codec=bink1 %" PRIu32 "x%" PRIu32 " frame=%" PRIu32
               " fnv1a=%016" PRIx64 " audio_sr=%" PRIu32 " audio_ch=%" PRIu32
               " audio_frames=%zu audio_rms=%.5f\n",
               in_path, frame.width, frame.height, frame.frame_index,
               div_render_hash_fnv1a64(frame.rgba, frame.rgba_size), sr, ch, aframes, rms);
        free(pcm);
        div_bink_video_frame_free(&frame);
        result = 0;
    } else {
        div_mpeg1_video_frame_t frame = {0};
        div_status_t st = cfg->has_cutscene_frame
            ? div_mpeg1_video_decode_ps_frame_n(buf, read_len, cfg->cutscene_frame, &frame)
            : div_mpeg1_video_decode_preview_iframe(buf, read_len, &frame);
        if (st != DIV_OK) goto done_buf;
        div_framebuffer_t fb = {
            .width = frame.width, .height = frame.height,
            .stride_bytes = (size_t)frame.width * 4u, .rgba = frame.rgba,
            .capacity_bytes = frame.rgba_size
        };
        if (div_render_write_png_file(&fb, out_path) != DIV_OK) {
            div_mpeg1_video_frame_free(&frame);
            goto done_buf;
        }
        int16_t *pcm = NULL; size_t aframes = 0; uint32_t sr = 0, ch = 0;
        double rms = 0.0;
        if (div_mp2_decode_ps_audio(buf, read_len, 44100u * 10u, &pcm, &aframes, &sr, &ch) == DIV_OK) {
            rms = calc_pcm_rms_i16(pcm, aframes, ch);
        }
        printf("cutscene=%s codec=mpeg1 %" PRIu32 "x%" PRIu32 " type=%" PRIu32 " frame=%" PRIu32
               " fnv1a=%016" PRIx64 " audio_sr=%" PRIu32 " audio_ch=%" PRIu32
               " audio_frames=%zu audio_rms=%.5f\n",
               in_path, frame.width, frame.height, frame.picture_type, frame.frame_index,
               div_render_hash_fnv1a64(frame.rgba, frame.rgba_size), sr, ch, aframes, rms);
        free(pcm);
        div_mpeg1_video_frame_free(&frame);
        result = 0;
    }
done_buf:
    free(buf);
    return result;
}

static int play_cutscene(const config_t *cfg)
{
    size_t read_len = 0;
    uint8_t *buf = read_cutscene_file(cfg->play_cutscene_file, &read_len);
    if (!buf) {
        fprintf(stderr, "failed to read cutscene: %s\n", cfg->play_cutscene_file);
        return 1;
    }
    uint32_t limit = cfg->max_frames > 0u ? cfg->max_frames : UINT32_MAX;
    bool is_bink = (read_len >= 4u && memcmp(buf, "BIK", 3) == 0);
    div_platform_t plat = {0};
    div_live_audio_t audio = {0};
    uint32_t played = 0u, w = 640u, h = 480u;
    int16_t *pcm = NULL; size_t aframes = 0; uint32_t sr = 0, ch = 0;
    int result = 1;

    if (div_live_audio_init(&audio, NULL, false, cfg->headless) != DIV_OK) {
        free(buf);
        return 1;
    }

    if (is_bink) {
        div_bink_stream_t stream;
        if (div_bink_open_memory(&stream, buf, read_len) != DIV_OK) goto cleanup;
        w = stream.header.width; h = stream.header.height;
        div_platform_config_t pcfg = { .title = "Divinity Cutscene", .width = w, .height = h,
                                       .headless = cfg->headless, .vsync = true };
        if (div_platform_init(&plat, &pcfg) != DIV_OK) goto cleanup;
        div_bink_video_decoder_t vdec; div_bink_video_decoder_init(&vdec);
        if (div_bink_video_decoder_configure(&vdec, &stream.header) != DIV_OK) goto cleanup;
        div_bink_audio_decoder_t adec; bool has_aud = false;
        if (stream.header.audio_track_count > 0u &&
            div_bink_audio_decoder_configure(&adec, &stream.header, 0u) == DIV_OK) {
            has_aud = true;
            sr = adec.sample_rate; ch = adec.channels;
        }
        uint64_t frame_ms = (stream.header.fps_num > 0u)
            ? (1000u * (uint64_t)stream.header.fps_den) / stream.header.fps_num : 40u;
        bool quit = false;
        while (!quit && played < limit && stream.next_frame_index < stream.header.frame_count) {
            uint64_t t0 = div_platform_ticks_ms();
            div_platform_event_t ev;
            while (div_platform_poll_event(&plat, &ev)) {
                if (ev.kind == DIV_EVENT_QUIT ||
                    (ev.kind == DIV_EVENT_KEY_DOWN && ev.key == DIV_KEY_ESCAPE)) quit = true;
            }
            if (quit) break;
            if (div_bink_enqueue_next(&stream) != DIV_OK) break;
            div_bink_packet_t pkt;
            while (div_bink_dequeue_packet(&stream, &pkt)) {
                if (pkt.is_audio && has_aud && pkt.audio_track_index == 0u) {
                    int16_t *chunk = NULL; size_t nf = 0;
                    if (div_bink_audio_decode_packet(&adec, buf + pkt.offset, pkt.size, &chunk, &nf) == DIV_OK && nf > 0u) {
                        div_live_audio_push_pcm_s16(&audio, chunk, nf, sr, ch);
                        aframes += nf;
                    }
                    free(chunk);
                } else if (!pkt.is_audio && !pkt.skipped_unsupported) {
                    div_bink_video_frame_t vf = {0};
                    if (div_bink_video_decode_packet(&vdec, buf + pkt.offset, pkt.size, pkt.frame_index, &vf) == DIV_OK) {
                        (void)div_platform_present_rgba(&plat, vf.rgba, vf.width, vf.height, (size_t)vf.width * 4u);
                        div_bink_video_frame_free(&vf);
                        ++played;
                    }
                }
            }
            if (!cfg->headless) {
                uint64_t dt = div_platform_ticks_ms() - t0;
                if (dt < frame_ms) div_platform_sleep_ms((uint32_t)(frame_ms - dt));
            }
        }
        div_bink_video_decoder_free(&vdec);
        result = played > 0u ? 0 : 1;
    } else {
        if (div_mp2_decode_ps_audio(buf, read_len, 44100u * 30u, &pcm, &aframes, &sr, &ch) == DIV_OK && aframes > 0u) {
            div_live_audio_push_pcm_s16(&audio, pcm, aframes, sr, ch);
        }
        free(pcm); pcm = NULL;
        div_platform_config_t pcfg = { .title = "Divinity Cutscene", .width = w, .height = h,
                                       .headless = cfg->headless, .vsync = true };
        if (div_platform_init(&plat, &pcfg) != DIV_OK) goto cleanup;
        bool quit = false;
        div_mpeg1_stream_t stream = {0};
        div_status_t stream_status = div_mpeg1_stream_init(&stream, buf, read_len);
        while (stream_status == DIV_OK && !quit && played < limit) {
            div_platform_event_t ev;
            while (div_platform_poll_event(&plat, &ev)) {
                if (ev.kind == DIV_EVENT_QUIT ||
                    (ev.kind == DIV_EVENT_KEY_DOWN && ev.key == DIV_KEY_ESCAPE)) quit = true;
            }
            if (quit) break;
            div_mpeg1_video_frame_t vf = {0};
            if (div_mpeg1_stream_next_frame(&stream, &vf) != DIV_OK) break;
            w = vf.width; h = vf.height;
            (void)div_platform_present_rgba(&plat, vf.rgba, vf.width, vf.height, (size_t)vf.width * 4u);
            div_mpeg1_video_frame_free(&vf);
            ++played;
            if (!cfg->headless) div_platform_sleep_ms(33u);
        }
        div_mpeg1_stream_free(&stream);
        result = played > 0u ? 0 : 1;
    }

cleanup:
    printf("play_cutscene=%s codec=%s %" PRIu32 "x%" PRIu32 " frames_played=%" PRIu32
           " audio_sr=%" PRIu32 " audio_ch=%" PRIu32 " audio_frames=%zu audio_rms=%.5f\n",
           cfg->play_cutscene_file, is_bink ? "bink1" : "mpeg1", w, h, played, sr, ch, aframes,
           audio.rms_samples ? sqrt(audio.rms_accum / audio.rms_samples) : 0.0);
    div_platform_shutdown(&plat);
    div_live_audio_shutdown(&audio);
    free(pcm);
    free(buf);
    return result;
}

static int probe(const config_t *cfg)
{
    div_tick_input_batch_t input = {0};
    div_render_snapshot_t render = {0};
    div_audio_event_batch_t audio = {0};
    div_sha256_t hash;
    char hex[65];
    int result = 1;

    divinity_init();
    if (div_ada_abi_version() != DIV_ABI_VERSION) {
        fputs("ABI version mismatch\n", stderr);
        goto done;
    }
    if (div_ada_init(cfg->campaign, cfg->rules,
                     (cfg->rules & DIV_RULE_RANDOMIZER) ? cfg->seed :
                     UINT64_C(0xD171417400000001)) != DIV_OK) {
        fputs("Ada initialization failed\n", stderr);
        goto done;
    }
    for (uint64_t i = 0; i < 1000; ++i) {
        input.tick = i + 1;
        if (div_ada_step_tick(&input, &render, &audio) != DIV_OK) {
            fputs("Ada tick failed\n", stderr);
            goto done;
        }
    }
    if (div_ada_state_sha256(&hash) != DIV_OK) {
        fputs("Ada state hash failed\n", stderr);
        goto done;
    }
    div_sha256_to_hex(&hash, hex);
    result = 0;
done:
    divinity_final();
    if (result == 0)
        printf("abi=%u ticks=1000 campaign=%s rules=%s sha256=%s\n",
               (unsigned)DIV_ABI_VERSION, cfg->campaign_name,
               (cfg->rules & DIV_RULE_MODERN_BALANCE) ? "modern" : "classic", hex);
    return result;
}

static void report_setup(const div_setup_report_t *report)
{
    printf("checked=%zu valid=%zu missing=%zu mismatched=%zu copied=%zu "
           "repaired=%zu skipped=%zu bytes=%" PRIu64 " %s\n",
           report->checked, report->valid, report->missing, report->mismatched,
           report->copied, report->repaired, report->skipped,
           report->total_bytes, report->message);
}

static div_status_t read_real_file(const char *root, const char *relative,
                                   size_t prefix, uint8_t **out, size_t *out_size)
{
    const size_t max_file_size = 256u * 1024u * 1024u;
    size_t root_len = strlen(root);
    size_t relative_len = strlen(relative);
    if (root_len > SIZE_MAX - relative_len - 2)
        return DIV_ERR_BOUNDS;
    char *path = malloc(root_len + relative_len + 2);
    if (!path)
        return DIV_ERR_INTERNAL;
    const char *separator = root_len && root[root_len - 1] == '/' ? "" : "/";
    snprintf(path, root_len + relative_len + 2, "%s%s%s", root, separator, relative);
    FILE *file = fopen(path, "rb");
    free(path);
    if (!file)
        return DIV_ERR_INVALID;

    uint8_t *data = NULL;
    size_t size = prefix;
    div_status_t status = DIV_ERR_INVALID;
    if (!prefix) {
        if (fseek(file, 0, SEEK_END) != 0)
            goto done;
        long length = ftell(file);
        if (length <= 0 || (uintmax_t)length > max_file_size) {
            status = DIV_ERR_BOUNDS;
            goto done;
        }
        size = (size_t)length;
        if (fseek(file, 0, SEEK_SET) != 0)
            goto done;
    }

    data = malloc(size);
    if (!data) {
        status = DIV_ERR_INTERNAL;
        goto done;
    }
    size_t got = fread(data, 1, size, file);
    if (!got || (!prefix && (got != size || fgetc(file) != EOF)) || ferror(file))
        goto done;
    size = got;
    status = DIV_OK;
done:
    if (fclose(file) != 0)
        status = DIV_ERR_INVALID;
    if (status == DIV_OK) {
        *out = data;
        *out_size = size;
    } else {
        free(data);
    }
    return status;
}

typedef enum {
    REAL_CMP, REAL_MUSIC, REAL_REVERBS, REAL_REGIONS, REAL_TEXT, REAL_TGA,
    REAL_CPACKED, REAL_STORY, REAL_OSINAMES, REAL_QST, REAL_GSM, REAL_BINK, REAL_MPEG
} real_format_t;

typedef struct {
    const char *name;
    const char *unit;
    real_format_t format;
    const char *paths[5];
} real_family_t;

static div_status_t verify_mpeg_prefix(const uint8_t *data, size_t size, uint64_t *count)
{
    const uint64_t packet_limit = 64;
    div_mpeg1_demuxer_t demuxer;
    div_status_t status = div_mpeg1_init_memory(&demuxer, data, size);
    if (status != DIV_OK)
        return status;
    while (*count < packet_limit && !demuxer.at_end) {
        status = div_mpeg1_step(&demuxer);
        if (status != DIV_OK)
            return status;
        div_mpeg1_packet_t packet;
        if (div_mpeg1_dequeue_video(&demuxer, &packet) ||
            div_mpeg1_dequeue_audio(&demuxer, &packet))
            ++*count;
    }
    return *count == packet_limit ? DIV_OK : DIV_ERR_BOUNDS;
}

static div_status_t verify_real_file(real_format_t format, const uint8_t *data, size_t size,
                                     size_t file_index, uint32_t *blob_offset, uint64_t *count)
{
    div_status_t status;
    switch (format) {
    case REAL_CMP: {
        div_cmp_archive_t archive = {0};
        status = div_cmp_parse(data, size, &archive);
        *count = archive.count;
        div_cmp_free(&archive);
        return status;
    }
    case REAL_MUSIC: {
        div_music_table_t table = {0};
        status = div_music_parse(data, size, &table);
        *count = table.count;
        div_music_free(&table);
        return status;
    }
    case REAL_REVERBS: {
        div_reverbs_t reverbs = {0};
        status = div_reverbs_parse(data, size, &reverbs);
        *count = reverbs.preset_count;
        div_reverbs_free(&reverbs);
        return status;
    }
    case REAL_REGIONS: {
        div_reverb_region_list_t regions = {0};
        status = div_reverb_regions_parse((const char *)data, size, &regions);
        *count = regions.count;
        div_reverb_regions_free(&regions);
        return status;
    }
    case REAL_TEXT: {
        div_text_cmp_t table = {0};
        status = div_text_cmp_parse(data, size, &table);
        *count = table.section_count;
        div_text_cmp_free(&table);
        return status;
    }
    case REAL_TGA: {
        div_tga_image_t image = {0};
        status = div_tga_decode_rgba8(data, size, &image);
        *count = (uint64_t)image.width * image.height;
        div_tga_free(&image);
        return status;
    }
    case REAL_CPACKED: {
        if (file_index == 1) {
            div_cpacked_blob_header_t header;
            return div_cpacked_parse_blob_header(data, size, *blob_offset, &header);
        }
        div_cpacked_record_t *records = NULL;
        uint32_t record_count = 0;
        status = div_cpacked_read_index(data, size, &records, &record_count);
        if (status == DIV_OK && record_count == 0)
            status = DIV_ERR_INVALID;
        if (status == DIV_OK && file_index == 0)
            *blob_offset = records[0].offset;
        *count = record_count;
        free(records);
        return status;
    }
    case REAL_STORY:
    case REAL_OSINAMES: {
        div_osiris_ir_t ir;
        status = format == REAL_STORY ? div_story000_to_ir(data, size, &ir)
                                      : div_osinames000_to_ir(data, size, &ir);
        if (status == DIV_OK)
            *count = ir.story_info.string_count;
        return status;
    }
    case REAL_QST: {
        div_qst_quest_t quest;
        status = div_qst_parse((const char *)data, size, &quest);
        *count = status == DIV_OK;
        return status;
    }
    case REAL_GSM: {
        div_gsm_table_t table = {0};
        status = div_gsm_parse((const char *)data, size, &table);
        *count = table.count;
        div_gsm_free(&table);
        return status;
    }
    case REAL_BINK: {
        div_bink_stream_t stream;
        status = div_bink_open_memory(&stream, data, size);
        if (status == DIV_OK)
            *count = stream.header.frame_count;
        return status;
    }
    case REAL_MPEG:
        return verify_mpeg_prefix(data, size, count);
    }
    return DIV_ERR_INVALID;
}

static bool verify_real_family(const char *root, const real_family_t *family)
{
    size_t checked = 0, passed = 0;
    uint64_t total = 0;
    uint32_t blob_offset = UINT32_MAX;
    const char *first_failed = NULL;
    div_status_t first_status = DIV_OK;
    for (size_t i = 0; i < sizeof family->paths / sizeof family->paths[0]; ++i) {
        const char *path = family->paths[i];
        if (!path)
            break;
        ++checked;
        uint8_t *data = NULL;
        size_t size = 0;
        size_t prefix = family->format == REAL_MPEG ? 256u * 1024u : 0;
        div_status_t status = read_real_file(root, path, prefix, &data, &size);
        uint64_t count = 0;
        if (status == DIV_OK)
            status = verify_real_file(family->format, data, size, i, &blob_offset, &count);
        free(data);
        if (status == DIV_OK) {
            ++passed;
            total += count;
        } else if (!first_failed) {
            first_failed = path;
            first_status = status;
        }
    }
    printf("%s %s files=%zu/%zu %s=%" PRIu64,
           first_failed ? "FAIL" : "OK", family->name, passed, checked, family->unit, total);
    if (first_failed)
        printf(" first_failure=%s status=%" PRId32, first_failed, first_status);
    putchar('\n');
    return first_failed == NULL;
}

static bool nonzero_digest(const div_sha256_t *digest)
{
    const div_sha256_t zero = {0};
    return memcmp(digest->bytes, zero.bytes, sizeof digest->bytes) != 0;
}

static bool verify_real_ada(void)
{
    div_sha256_t osiris_digest = {0}, quest_digest = {0};
    uint32_t executed = 0, budget_hit = 0, goal_state = 0;

    divinity_init();
    div_ada_osiris_reset();
    bool osiris_ok = div_ada_osiris_assert_fact(1, 0, 0) == DIV_OK &&
        div_ada_osiris_register_goal(1, 0) == DIV_OK &&
        div_ada_osiris_register_rule(1, 1, DIV_OSIRIS_ACT_COMPLETE_GOAL, 1, 0, 0) == DIV_OK &&
        div_ada_osiris_step(DIV_OSIRIS_WORK_BUDGET, &executed, &budget_hit) == DIV_OK &&
        div_ada_osiris_goal_state(1, &goal_state) == DIV_OK &&
        goal_state == DIV_OSIRIS_GOAL_COMPLETED &&
        div_ada_osiris_digest(&osiris_digest) == DIV_OK && nonzero_digest(&osiris_digest);

    div_ada_quest_reset();
    bool quest_ok = div_ada_quest_open(1) == DIV_OK &&
        div_ada_quest_advance(1, 1) == DIV_OK &&
        div_ada_quest_complete(1) == DIV_OK &&
        div_ada_quest_digest(&quest_digest) == DIV_OK && nonzero_digest(&quest_digest);
    divinity_final();

    printf("%s Ada Osiris rules_executed=%" PRIu32 " goals_completed=%d\n",
           osiris_ok ? "OK" : "FAIL", executed, goal_state == DIV_OSIRIS_GOAL_COMPLETED);
    printf("%s Ada Quest checks_passed=%d/1\n", quest_ok ? "OK" : "FAIL", quest_ok);
    return osiris_ok && quest_ok;
}

typedef struct {
    uint64_t files, parsed, crc, fmt0, fmt1;
} gr2_counts_t;

#ifndef _WIN32
static div_status_t scan_gr2(const char *dir, gr2_counts_t *counts, unsigned depth)
{
    if (depth > 128) return DIV_ERR_BOUNDS;
    DIR *stream = opendir(dir);
    if (!stream) return DIV_ERR_INVALID;
    div_status_t status = DIV_OK;
    struct dirent *entry;
    for (;;) {
        errno = 0;
        entry = readdir(stream);
        if (!entry) {
            if (errno) status = DIV_ERR_INVALID;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        size_t a = strlen(dir), b = strlen(entry->d_name);
        if (a > SIZE_MAX - b - 2) { status = DIV_ERR_BOUNDS; break; }
        char *path = malloc(a + b + 2);
        if (!path) { status = DIV_ERR_INTERNAL; break; }
        snprintf(path, a + b + 2, "%s/%s", dir, entry->d_name);
        struct stat st;
        if (lstat(path, &st) != 0) status = DIV_ERR_INVALID;
        else if (S_ISDIR(st.st_mode)) status = scan_gr2(path, counts, depth + 1);
        else if (S_ISREG(st.st_mode) && b >= 4 && entry->d_name[b-4] == '.' &&
                 (entry->d_name[b-3] == 'g' || entry->d_name[b-3] == 'G') &&
                 (entry->d_name[b-2] == 'r' || entry->d_name[b-2] == 'R') &&
                 entry->d_name[b-1] == '2') {
            uint8_t *bytes = NULL;
            size_t size = 0;
            div_bd_gr2_file_t file;
            ++counts->files;
            status = read_real_file(dir, entry->d_name, 0, &bytes, &size);
            if (status == DIV_OK) status = div_bd_gr2_parse(bytes, size, &file);
            if (status == DIV_OK) {
                ++counts->parsed;
                if (file.crc32_valid) ++counts->crc;
                for (uint32_t i = 0; i < file.section_count; ++i) {
                    if (file.sections[i].data_size && file.sections[i].compression == 0) ++counts->fmt0;
                    if (file.sections[i].data_size && file.sections[i].compression == 1) ++counts->fmt1;
                }
            }
            free(bytes);
        }
        if (status != DIV_OK) fprintf(stderr, "GR2 scan failure: %s (status %" PRId32 ")\n", path, status);
        free(path);
        if (status != DIV_OK) break;
    }
    if (closedir(stream) != 0 && status == DIV_OK) status = DIV_ERR_INVALID;
    return status;
}
#else
static div_status_t scan_gr2(const char *dir, gr2_counts_t *counts, unsigned depth)
{
    if (depth > 128) return DIV_ERR_BOUNDS;
    DWORD attrs = GetFileAttributesA(dir);
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return DIV_ERR_INVALID;
    size_t a = strlen(dir);
    if (a > SIZE_MAX - 3) return DIV_ERR_BOUNDS;
    char *pattern = malloc(a + 3);
    if (!pattern) return DIV_ERR_INTERNAL;
    snprintf(pattern, a + 3, "%s/*", dir);
    WIN32_FIND_DATAA entry;
    HANDLE stream = FindFirstFileA(pattern, &entry);
    free(pattern);
    if (stream == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND ? DIV_OK : DIV_ERR_INVALID;
    div_status_t status = DIV_OK;
    for (;;) {
        const char *name = entry.cFileName;
        size_t b = strlen(name);
        if (strcmp(name, ".") && strcmp(name, "..") &&
            !(entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            if (a > SIZE_MAX - b - 2) { status = DIV_ERR_BOUNDS; break; }
            char *path = malloc(a + b + 2);
            if (!path) { status = DIV_ERR_INTERNAL; break; }
            snprintf(path, a + b + 2, "%s/%s", dir, name);
            if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                status = scan_gr2(path, counts, depth + 1);
            else if (b >= 4 && name[b-4] == '.' &&
                     (name[b-3] == 'g' || name[b-3] == 'G') &&
                     (name[b-2] == 'r' || name[b-2] == 'R') && name[b-1] == '2') {
                uint8_t *bytes = NULL;
                size_t size = 0;
                div_bd_gr2_file_t file;
                ++counts->files;
                status = read_real_file(dir, name, 0, &bytes, &size);
                if (status == DIV_OK) status = div_bd_gr2_parse(bytes, size, &file);
                if (status == DIV_OK) {
                    ++counts->parsed;
                    if (file.crc32_valid) ++counts->crc;
                    for (uint32_t i = 0; i < file.section_count; ++i) {
                        if (file.sections[i].data_size && file.sections[i].compression == 0) ++counts->fmt0;
                        if (file.sections[i].data_size && file.sections[i].compression == 1) ++counts->fmt1;
                    }
                }
                free(bytes);
            }
            if (status != DIV_OK) fprintf(stderr, "GR2 scan failure: %s (status %" PRId32 ")\n", path, status);
            free(path);
            if (status != DIV_OK) break;
        }
        if (!FindNextFileA(stream, &entry)) {
            if (GetLastError() != ERROR_NO_MORE_FILES) status = DIV_ERR_INVALID;
            break;
        }
    }
    if (!FindClose(stream) && status == DIV_OK) status = DIV_ERR_INVALID;
    return status;
}
#endif

static bool verify_bd_files(const char *root)
{
    static const char *const paths[] = {"Localizations/text.cmp", "Map/game.sav", "Map/battlefield.sav"};
    unsigned acts = 0;
    char relative[128], failed[128] = "";
    for (unsigned act = 1; act <= 5; ++act) {
        bool ok = true;
        for (size_t i = 0; i < sizeof paths / sizeof paths[0]; ++i) {
            snprintf(relative, sizeof relative, "Acts/Act%u/%s", act, paths[i]);
            if (i != 0) {
                uint8_t *bytes = NULL;
                size_t size = 0;
                div_bd_sav_header_t header = {0};
                div_status_t status = read_real_file(root, relative, 0, &bytes, &size);
                if (status == DIV_OK) status = div_bd_sav_parse_header(bytes, size, &header);
                div_bd_sav_free(&header);
                free(bytes);
                if (status != DIV_OK) {
                    ok = false;
                    if (!failed[0]) snprintf(failed, sizeof failed, "%s", relative);
                }
                continue;
            }
            uint8_t *bytes = NULL;
            size_t size = 0;
            div_text_cmp_t table = {0};
            div_status_t status = read_real_file(root, relative, 0, &bytes, &size);
            if (status == DIV_OK) status = div_text_cmp_parse(bytes, size, &table);
            div_text_cmp_free(&table);
            free(bytes);
            if (status != DIV_OK) {
                ok = false;
                if (!failed[0]) snprintf(failed, sizeof failed, "%s", relative);
            }
        }
        if (ok) ++acts;
    }
    printf("%s BD Acts files=%u/5 acts=%u", acts == 5 ? "OK" : "FAIL", acts, acts);
    if (failed[0]) printf(" first_failure=%s", failed);
    putchar('\n');
    gr2_counts_t c = {0};
    div_status_t status = scan_gr2(root, &c, 0);
    bool ok = status == DIV_OK && c.files > 0 && c.parsed == c.files && c.crc == c.files;
    printf("%s GR2 files=%" PRIu64 "/%" PRIu64 " crc_ok=%" PRIu64
           " fmt0=%" PRIu64 " fmt1=%" PRIu64, ok ? "OK" : "FAIL",
           c.parsed, c.files, c.crc, c.fmt0, c.fmt1);
    if (status != DIV_OK) printf(" status=%" PRId32, status);
    putchar('\n');
    return acts == 5 && ok;
}

static int verify_real_data(const config_t *cfg)
{
    static const real_family_t dd1[] = {
        {"sound.cmp", "entries", REAL_CMP, {"dat/sound.cmp"}},
        {"voice.cmp", "entries", REAL_CMP, {"localizations/english/voice.cmp"}},
        {"music.dat", "entries", REAL_MUSIC, {"sound/music.dat"}},
        {"reverbs.dat", "presets", REAL_REVERBS, {"sound/reverbs.dat"}},
        {"reverbregions.dat", "regions", REAL_REGIONS, {"sound/reverbregions.dat"}},
        {"text.cmp", "sections", REAL_TEXT, {"localizations/english/text.cmp"}},
        {"TGA", "pixels", REAL_TGA, {"static/load_screen_a.tga"}},
        {"CPacked", "records", REAL_CPACKED,
         {"static/imagelists/CPackedi.0c", "static/imagelists/CPackedb.0c",
          "static/imagelists/CPackedi.1c"}},
        {"story.000", "strings", REAL_STORY, {"main/startup/story.000"}},
        {"Bink 1", "frames", REAL_BINK,
         {"static/larian.bik", "static/kz.bik", "static/scene1.bik", "static/scene2.bik"}},
    };
    static const real_family_t bd[] = {
        {"voice.cmp", "entries", REAL_CMP,
         {"Acts/Act1/Voice/voice.cmp", "Acts/Act2/Voice/voice.cmp",
          "Acts/Act3/Voice/voice.cmp", "Acts/Act4/Voice/voice.cmp"}},
        {"music.dat", "entries", REAL_MUSIC, {"Acts/Act1/Music/music.dat"}},
        {"text.cmp", "sections", REAL_TEXT, {"Acts/Act1/Localizations/text.cmp"}},
        {"osinames.000", "strings", REAL_OSINAMES, {"Acts/Act1/Dynamic/osinames.000"}},
        {"QST", "quests", REAL_QST, {"Acts/Act1/Quests/Archer Champion.qst"}},
        {"GSM", "rows", REAL_GSM, {"Acts/Act1/Quests/Archer Champion.gsm"}},
        {"MPEG-1 PS", "packets", REAL_MPEG,
         {"Static/intro.mpg", "Static/Act2.mpg", "Static/Act3.mpg",
          "Static/Act4.mpg", "Static/outro.mpg"}},
    };
    const real_family_t *families;
    size_t family_count;
    if (cfg->campaign == DIV_CAMPAIGN_LMK_MUSEUM) {
        div_lmk_museum_report_t report = {0};
        char buf[4096] = {0};
        div_status_t status = div_lmk_museum_probe(cfg->real_data, &report);
        if (div_lmk_museum_format_report(&report, buf, sizeof buf) == DIV_OK)
            puts(buf);
        return status == DIV_OK && report.files_scanned > 0 && report.has_apacked_pair &&
               report.apackedb.invalid == 0 && report.apackedi.invalid == 0 &&
               report.tga.invalid == 0 && report.wav.invalid == 0 ? 0 : 1;
    }
    if (cfg->campaign == DIV_CAMPAIGN_DD1) {
        families = dd1;
        family_count = sizeof dd1 / sizeof dd1[0];
    } else if (cfg->campaign == DIV_CAMPAIGN_BD) {
        families = bd;
        family_count = sizeof bd / sizeof bd[0];
    } else {
        fputs("--verify-real-data requires campaign dd1, bd or lmk\n", stderr);
        return 1;
    }

    bool ok = true;
    for (size_t i = 0; i < family_count; ++i) {
        if (!verify_real_family(cfg->real_data, &families[i]))
            ok = false;
    }
    if (cfg->campaign == DIV_CAMPAIGN_DD1 && !verify_real_ada())
        ok = false;
    if (cfg->campaign == DIV_CAMPAIGN_BD && !verify_bd_files(cfg->real_data))
        ok = false;
    return ok ? 0 : 1;
}

static int verify_extras(const char *dir)
{
    div_lore_index_t lore = {0};
    div_jukebox_t jb;
    bool ok = div_lore_scan_extras(dir, false, &lore) == DIV_OK && lore.count >= 2;
    for (uint32_t i = 0; i < lore.count && i < DIV_LORE_MAX_DOCS; ++i) {
        const div_lore_doc_t *doc = &lore.docs[i];
        bool valid = doc->exists && doc->valid_pdf && doc->page_count > 0;
        printf("%s lore=%s pages=%" PRIu32 " bytes=%" PRIu64 "\n",
               valid ? "OK" : "FAIL", doc->filename, doc->page_count, doc->file_size);
        if (!valid) ok = false;
    }
    div_jukebox_init(&jb);
    const char *collections[] = {"dd1_ost", "bd_ost"};
    for (size_t i = 0; i < sizeof collections / sizeof collections[0]; ++i) {
        char path[DIV_JUKEBOX_PATH_MAX];
        int n = snprintf(path, sizeof path, "%s/%s", dir, collections[i]);
        uint32_t before = jb.track_count;
        div_status_t status = n >= 0 && (size_t)n < sizeof path
            ? div_jukebox_scan_dir(&jb, path, collections[i]) : (div_status_t)-1;
        uint32_t count = jb.track_count - before;
        printf("%s ost=%s tracks=%" PRIu32 "\n",
               status == DIV_OK && count > 0 ? "OK" : "FAIL", collections[i], count);
        if (status != DIV_OK || count == 0) ok = false;
    }
    return ok && jb.track_count > 0 ? 0 : 1;
}

static int run_editor(const config_t *cfg)
{
    div_editor_workspace_t ws;
    if (!cfg->editor_out) {
        fputs("--editor requires --editor-out\n", stderr);
        return 1;
    }
    if (div_editor_init(&ws, cfg->editor_out, cfg->data_dir) != DIV_OK ||
        div_editor_add_world_delta(&ws, "sample_marker", 10, 12, 1,
                                   "Clean-room editor overlay sample") != DIV_OK ||
        div_editor_save_overlay(&ws, "overlay.json") != DIV_OK ||
        div_editor_export_deltas(&ws, "overlay_export.json") != DIV_OK) {
        fputs("editor workspace or export failed\n", stderr);
        return 1;
    }
    printf("Editor overlay saved in %s\n", cfg->editor_out);
    return 0;
}

static div_status_t start_aleroth(const config_t *cfg, div_renderer_t *renderer,
                                  div_framebuffer_t *fb, uint32_t width, uint32_t height)
{
    const div_render_config_t settings = {
        .mode = cfg->hd2d ? DIV_RENDER_MODE_HD2D_ULTRA : DIV_RENDER_MODE_CLASSIC,
        .profile = DIV_RENDER_PROFILE_DESKTOP,
        .bloom_enabled = true, .bloom_intensity = 0.65f, .show_hud = true
    };
    div_status_t status = div_renderer_init(renderer, &settings);
    if (status == DIV_OK) {
        div_renderer_load_aleroth_demo_scene(renderer);
        status = div_fb_init(fb, width, height);
    }
    return status;
}

static int screenshot(const config_t *cfg, const div_render_snapshot_t *replay_snapshot)
{
    if (cfg->campaign != DIV_CAMPAIGN_DD1 && cfg->campaign != DIV_CAMPAIGN_BD) {
        fprintf(stderr, "screenshot unsupported for campaign %s\n", cfg->campaign_name);
        return 1;
    }
    div_renderer_t renderer = {0};
    div_framebuffer_t fb = {0};
    div_framebuffer_t full_fb = {0};
    div_framebuffer_t *output = &fb;
    div_display_layout_t layout;
    int32_t cam_tx = 0, cam_ty = 0;
    div_world_retail_save_info_t save_info = {0};
    const char *effective_save_dir = cfg->save_dir;
    div_status_t status = div_display_layout_compute(cfg->width, cfg->height,
                                                      cfg->aspect, cfg->borders, &layout);
    if (status == DIV_OK && cfg->import_retail_save && cfg->import_retail_save[0]) {
        status = div_world_retail_save_load(cfg->import_retail_save, cfg->campaign == DIV_CAMPAIGN_BD, &save_info);
        if (status != DIV_OK) {
            fprintf(stderr, "failed to import retail save: %s\n", cfg->import_retail_save);
            goto cleanup;
        }
        effective_save_dir = cfg->import_retail_save;
    }
    if (status == DIV_OK && cfg->data_dir != NULL) {
        div_world_scene_t scene = {0};
        status = div_world_scene_open_map(&scene, cfg->data_dir,
                                      cfg->campaign == DIV_CAMPAIGN_BD, cfg->start_map_or_act, effective_save_dir);
        if (status == DIV_OK) {
            if (cfg->has_cam) {
                cam_tx = cfg->cam_tx;
                cam_ty = cfg->cam_ty;
            } else if (save_info.has_shroud_center &&
                       ((cfg->campaign == DIV_CAMPAIGN_BD) ?
                        (cfg->start_map_or_act == 0u || cfg->start_map_or_act == 1u) :
                        cfg->start_map_or_act == 0u)) {
                cam_tx = save_info.shroud_tx;
                cam_ty = save_info.shroud_ty;
            } else if (!div_world_scene_find_shroud_center(&scene, &cam_tx, &cam_ty)) {
                uint32_t sx, sy, count;
                if (div_world_scene_find_densest_sector(&scene, &sx, &sy, &count)) {
                    cam_tx = (int32_t)sx * 16 + 8;
                    cam_ty = (int32_t)sy * 32 + 16;
                } else {
                    status = DIV_ERR_INVALID;
                }
            }
            if (status == DIV_OK)
                status = div_fb_init(&fb, (uint32_t)layout.game.w, (uint32_t)layout.game.h);
            if (status == DIV_OK) {
                int64_t cam_x = (int64_t)cam_tx * 64 - (int64_t)fb.width / 2;
                int64_t cam_y = (int64_t)cam_ty * 64 - (int64_t)fb.height / 2;
                if (cfg->campaign == DIV_CAMPAIGN_DD1) {
                    div_world_actor_overlay_t actors[4];
                    int64_t hero_x = (int64_t)cam_tx * 64 + 16;
                    int64_t hero_y = (int64_t)cam_ty * 64 + 32;
                    if (cam_tx >= 114 && cam_tx <= 126 && cam_ty >= 300 && cam_ty <= 310) {
                        hero_x = 118 * 64 + 32;
                        hero_y = 304 * 64 + 16;
                    }
                    size_t actor_count = div_play_dd1_showcase_actors(
                        hero_x, hero_y, actors, 4);
                    status = div_world_scene_render_px(&scene, fb.rgba, fb.width, fb.height,
                        fb.stride_bytes, cam_x, cam_y, cfg->hd2d, false, false, actors, actor_count);
                } else {
                    if (!cfg->has_cam) {
                        if (cam_ty > 300) {
                            cam_x = 172 * 64 + 64 - (int64_t)fb.width / 2;
                            cam_y = 585 * 64 + 64 - (int64_t)fb.height / 2;
                        } else {
                            cam_y = ((int64_t)cam_ty + 1) * 64 - (int64_t)fb.height / 2;
                        }
                    }
                    status = div_world_scene_render_px(&scene, fb.rgba, fb.width, fb.height,
                        fb.stride_bytes, cam_x, cam_y, cfg->hd2d, false, true, NULL, 0);
                }
            }
            if (status == DIV_OK && cfg->campaign == DIV_CAMPAIGN_BD)
                status = div_bd_composite_real_characters(cfg->data_dir, fb.rgba, fb.width,
                                                          fb.height, fb.stride_bytes, cam_ty, cfg->hd2d);
            if (status == DIV_OK)
                div_world_scene_render_hud(&scene, fb.rgba, fb.width, fb.height, fb.stride_bytes,
                                           cfg->campaign == DIV_CAMPAIGN_BD, cam_ty);
        }
        div_world_scene_close(&scene);
    } else if (status == DIV_OK && cfg->campaign == DIV_CAMPAIGN_BD) {
        status = div_fb_init(&fb, (uint32_t)layout.game.w, (uint32_t)layout.game.h);
        if (status == DIV_OK)
            status = div_bd_render_demo_citadel_scene(&fb, cfg->hd2d ? DIV_RENDER_MODE_HD2D_ULTRA : DIV_RENDER_MODE_CLASSIC, false);
    } else if (status == DIV_OK) {
        float elapsed_seconds = 0.0f;
        status = start_aleroth(cfg, &renderer, &fb, (uint32_t)layout.game.w,
                               (uint32_t)layout.game.h);
        if (status == DIV_OK && replay_snapshot != NULL) {
            for (uint32_t door = 0; door < 2 && status == DIV_OK; ++door) {
                status = div_renderer_set_door_state(&renderer, door,
                    (replay_snapshot->door_open_mask & (1u << door)) != 0);
            }
            renderer.scene.player_x = 11.0f + replay_snapshot->players[0].pos_x_q16 / 65536.0f;
            renderer.scene.player_y = 14.0f + replay_snapshot->players[0].pos_y_q16 / 65536.0f;
            renderer.scene.apprentice_x = 13.0f + replay_snapshot->players[1].pos_x_q16 / 65536.0f;
            renderer.scene.apprentice_y = 12.0f + replay_snapshot->players[1].pos_y_q16 / 65536.0f;
            elapsed_seconds = (float)replay_snapshot->tick / TICK_HZ;
        }
        if (status == DIV_OK)
            status = div_renderer_render_frame(&renderer, &fb, 1.0f, elapsed_seconds);
    }
    if (status == DIV_OK && cfg->ui_screen != DIV_UI_SCREEN_GAMEPLAY)
        status = div_play_render_ui_overlay(cfg->data_dir, cfg->campaign == DIV_CAMPAIGN_BD,
                                            cfg->ui_screen, &fb);
    if (status == DIV_OK && cfg->aspect == DIV_ASPECT_4_3_BORDERS) {
        div_side_borders_t sb;
        div_side_borders_init(&sb);
        sb.hd2d_active = cfg->hd2d;
        status = div_fb_init(&full_fb, cfg->width, cfg->height);
        if (status == DIV_OK)
            status = div_side_borders_update(&sb, &layout, DIV_BORDER_CTX_GAMEPLAY);
        if (status == DIV_OK)
            status = div_side_borders_compose(&sb, &full_fb, &fb, &layout);
        output = &full_fb;
    }
    if (status == DIV_OK)
        status = div_render_write_png_file(output, cfg->screenshot);
    if (status == DIV_OK) {
        printf("screenshot=%s mode=%s %" PRIu32 "x%" PRIu32
               " fnv1a=%016" PRIx64 " draw_calls=%" PRIu32,
               cfg->screenshot, cfg->hd2d ? "hd2d" : "classic", output->width, output->height,
               div_render_hash_fnv1a64(output->rgba, output->stride_bytes * output->height),
               renderer.stats.draw_calls);
        if (cfg->data_dir != NULL)
            printf(" cam=(%" PRId32 ",%" PRId32 ")", cam_tx, cam_ty);
        putchar('\n');
    } else {
        fprintf(stderr, "screenshot failed for %s (status %" PRId32 ")\n",
                cfg->screenshot, status);
    }
cleanup:
    div_fb_free(&fb);
    div_fb_free(&full_fb);
    div_renderer_shutdown(&renderer);
    return status == DIV_OK ? 0 : 1;
}

static bool start_dd1_session(const config_t *cfg)
{
    if (div_ada_abi_version() != DIV_ABI_VERSION ||
        div_ada_init(DIV_CAMPAIGN_DD1, cfg->rules,
                     (cfg->rules & DIV_RULE_RANDOMIZER) ? cfg->seed :
                     UINT64_C(0xD171417400000001)) != DIV_OK)
        return false;
    div_ada_rules_reset(0);
    div_ada_coop_reset();
    div_ada_replay_reset();
    div_ada_osiris_reset();
    div_ada_quest_reset();
    return div_ada_rules_spawn_actor(1, 0, 0, 32768, 32768) == DIV_OK &&
           div_ada_rules_spawn_actor(2, 1, 1, 32768, 98304) == DIV_OK &&
           div_ada_rules_spawn_object(2, 5, 0, 0) == DIV_OK &&
           div_ada_osiris_register_rule(1, 1, DIV_OSIRIS_ACT_ASSERT_FACT,
                                        2, 0, 0) == DIV_OK &&
           div_ada_osiris_assert_fact(1, 0, 0) == DIV_OK &&
           div_ada_quest_open(1) == DIV_OK;
}

static bool step_rules(uint32_t tick)
{
    const uint32_t cycle = (tick - 1) / AUTOSAVE_INTERVAL;
    const uint32_t phase = (tick - 1) % AUTOSAVE_INTERVAL;
    const int32_t barrel_tile = cycle % 2 ? 3 : 0;
    const int32_t destination = (3 - barrel_tile) * 65536 + 32768;
    uint32_t cc;

    if (phase == 0 &&
        (div_ada_rules_spawn_object(1, 1, barrel_tile, 0) != DIV_OK ||
         div_ada_rules_put_in_container(1, 2, 1) != DIV_OK ||
         div_ada_rules_apply_cc(2, 8, &cc) != DIV_OK || cc != 8))
        return false;
    /* Hold the barrel throw and CC timer during one tactical pause tick. */
    if (phase == 1)
        return true;
    if (phase == 2) {
        int32_t x, y;
        if (div_ada_rules_throw_object(1, 1, destination, 32768, 1) != DIV_OK ||
            div_ada_rules_warp_to_pyramid(1, 2, &x, &y) != DIV_OK ||
            x != destination || y != 32768 ||
            div_ada_rules_destroy_container(1) != DIV_OK)
            return false;
    }
    return div_ada_rules_tick_cc(2, &cc) == DIV_OK &&
           (phase != 0 || cc == 7) && (phase != 2 || cc == 6);
}

static const char *step_dd1_session(uint32_t tick, div_render_snapshot_t *snapshot,
                                    const uint8_t *replay_data)
{
    const uint32_t phase = (tick - 1) % AUTOSAVE_INTERVAL;
    const bool p2_active = phase < 90;
    div_tick_input_batch_t input = {
        .tick = tick, .active_mask = p2_active ? 3u : 1u,
        .players = {
            {.move_x = phase < 60 ? 256 : -256, .buttons = phase == 15},
            {.move_y = phase < 45 ? 256 : -256, .buttons = phase == 30}
        }
    };
    if (replay_data) {
        const uint8_t *record = replay_data + (tick - 1) * 6u;
        uint32_t x = (uint32_t)record[0] | (uint32_t)record[1] << 8;
        uint32_t y = (uint32_t)record[2] | (uint32_t)record[3] << 8;
        input.players[0].move_x = (int16_t)(x < 32768 ? (int32_t)x : (int32_t)x - 65536);
        input.players[1].move_y = (int16_t)(y < 32768 ? (int32_t)y : (int32_t)y - 65536);
        input.players[0].buttons = record[4];
        input.players[1].buttons = record[5];
    }
    div_audio_event_batch_t audio;
    uint32_t executed, budget_hit, fact;
    if ((phase == 0 && div_ada_coop_join_p2() != DIV_OK) ||
        (phase == 45 && div_ada_coop_warp_p2_to_p1() != DIV_OK) ||
        (phase == 90 && div_ada_coop_leave_p2() != DIV_OK))
        return "co-op";
    if (div_ada_step_tick(&input, snapshot, &audio) != DIV_OK ||
        snapshot->tick != tick || snapshot->players[1].active != p2_active)
        return "core";
    if (div_ada_osiris_step(DIV_OSIRIS_WORK_BUDGET, &executed, &budget_hit) != DIV_OK ||
        executed != 1 || budget_hit ||
        div_ada_osiris_has_fact(2, &fact) != DIV_OK || !fact)
        return "Osiris";
    if ((tick == 1 && (div_ada_quest_set_flag(1, fact) != DIV_OK ||
                       div_ada_quest_advance(1, 1) != DIV_OK)) ||
        (tick == 3 && div_ada_quest_complete(1) != DIV_OK))
        return "quest";
    return step_rules(tick) ? NULL : "rules";
}

static bool session_checkpoint(uint32_t tick, uint32_t total, uint32_t *next_slot)
{
    if (tick % TICK_HZ != 0 && tick != total)
        return true;

    /* Hash ordered, canonical Ada digests instead of native C struct layouts. */
    div_sha256_t state[5], hash;
    uint32_t paused;
    uint64_t first_divergence;
    if (div_ada_state_sha256(&state[0]) != DIV_OK ||
        div_ada_rules_digest(&state[1]) != DIV_OK ||
        div_ada_coop_digest(&state[2]) != DIV_OK ||
        div_ada_osiris_digest(&state[3]) != DIV_OK ||
        div_ada_quest_digest(&state[4]) != DIV_OK)
        return false;
    div_sha256_bytes(state[0].bytes, sizeof state[0].bytes, &hash);
    div_sha256_ctx_t ctx;
    div_sha256_init(&ctx);
    for (size_t i = 0; i < sizeof state / sizeof state[0]; ++i)
        div_sha256_update(&ctx, state[i].bytes, sizeof state[i].bytes);
    div_sha256_final(&ctx, &hash);
    if (div_ada_replay_record_checkpoint(tick, &hash) != DIV_OK ||
        div_ada_replay_compare_peer(tick, &hash, &paused, &first_divergence) != DIV_OK ||
        paused || first_divergence)
        return false;
    if (tick % AUTOSAVE_INTERVAL == 0 || tick == total) {
        uint32_t slot;
        if (div_ada_replay_commit_autosave(tick, &hash, &slot) != DIV_OK ||
            slot != *next_slot)
            return false;
        *next_slot = (slot + 1) % 5;
    }
    return true;
}

static bool mix_soak_audio(div_eax_dsp_t *dsp, uint32_t tick, uint32_t total)
{
    float samples[2 * 48000 / TICK_HZ];
    /* Run every preset even when a short soak ends before tick nine. */
    uint32_t end = tick == total && tick < DIV_EAX_PRESET_COUNT ? DIV_EAX_PRESET_COUNT : tick;
    for (uint32_t i = tick - 1; i < end; ++i) {
        div_eax_preset_t preset = (div_eax_preset_t)(i % DIV_EAX_PRESET_COUNT);
        if (div_eax_dsp_set_preset(dsp, preset, 5) != DIV_OK)
            return false;
        div_eax_dsp_mix_stereo(dsp, samples, sizeof samples / sizeof samples[0] / 2);
        for (size_t j = 0; j < sizeof samples / sizeof samples[0]; ++j) {
            if (!(samples[j] >= -0.99f && samples[j] <= 0.99f))
                return false;
        }
        if (dsp->current_preset != preset)
            return false;
    }
    return true;
}

static bool render_soak_tick(div_platform_t *platform, div_renderer_t *renderer,
                             div_framebuffer_t *fb, const div_render_snapshot_t *snapshot,
                             bool toggle, uint32_t pan_speed_pct)
{
    const div_render_mode_t previous = renderer->config.mode;
    if (toggle) {
        const div_platform_event_t f11 = {.kind = DIV_EVENT_KEY_DOWN, .key = DIV_KEY_F11};
        div_platform_event_t event;
        if (div_platform_inject_event(platform, &f11) != DIV_OK ||
            !div_platform_poll_event(platform, &event) || !platform->render_toggle_requested)
            return false;
        platform->render_toggle_requested = false;
        div_renderer_request_mode_toggle(renderer);
    }
    for (uint32_t door = 0; door < 2; ++door) {
        if (div_renderer_set_door_state(renderer, door,
                                       (snapshot->door_open_mask & (1u << door)) != 0) != DIV_OK)
            return false;
    }
    renderer->scene.player_x = 11.0f + snapshot->players[0].pos_x_q16 / 65536.0f;
    renderer->scene.apprentice_y = 12.0f + snapshot->players[1].pos_y_q16 / 65536.0f;
    if (pan_speed_pct != 100)
        div_camera_apply_pan(&renderer->camera, 1.0f, 0.0f, 1.0f / TICK_HZ, pan_speed_pct);
    renderer->prev_tick = renderer->current_tick;
    renderer->current_tick = snapshot->tick;
    return div_renderer_render_frame(renderer, fb, 1.0f, (float)snapshot->tick / TICK_HZ) == DIV_OK &&
           ((renderer->stats.last_mode != previous) == toggle) && renderer->stats.draw_calls > 0;
}

static bool get_peak_rss_kib(uint64_t *peak)
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS usage;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &usage, sizeof usage))
        return false;
    *peak = usage.PeakWorkingSetSize / 1024u;
#else
    struct rusage usage;
    if (getrusage(RUSAGE_SELF, &usage) != 0 || usage.ru_maxrss < 0)
        return false;
    *peak = (uint64_t)usage.ru_maxrss;
#ifdef __APPLE__
    *peak /= 1024u;
#endif
#endif
    return true;
}

static int run_dd1_session(const config_t *cfg, div_render_snapshot_t *out_final_snapshot)
{
    const uint32_t ticks = cfg->soak ? cfg->soak_ticks : CANONICAL_TICKS;
    uint32_t tick = 0, next_slot = 0;
    div_renderer_t renderer = {0};
    div_framebuffer_t fb = {0};
    div_platform_t platform = {0};
    div_eax_dsp_t dsp;
    div_sha256_t hash;
    char hex[65];
    const char *error = "Ada initialization";
    int result = 1;

    divinity_init();
    if (!start_dd1_session(cfg))
        goto done;
    if (cfg->soak) {
        const div_platform_config_t platform_cfg = {.width = cfg->width, .height = cfg->height, .headless = true};
        error = "soak rendering initialization";
        if (start_aleroth(cfg, &renderer, &fb, cfg->width, cfg->height) != DIV_OK ||
            div_platform_init(&platform, &platform_cfg) != DIV_OK)
            goto done;
        /* A looping impulse drives the reverb and deliberately hits the limiter. */
        static const float impulse[128] = {1.0f};
        const div_audio_voice_desc_t voice = {
            .pcm = impulse, .frame_count = sizeof impulse / sizeof impulse[0],
            .sample_rate = 48000, .gain = 8.0f, .pitch = 1.0f, .looping = true,
            .ref_dist = 1.0f, .max_dist = 16.0f, .rolloff = 1.0f
        };
        uint32_t voice_id;
        error = "soak audio initialization";
        if (div_eax_dsp_init(&dsp, voice.sample_rate, DIV_EAX_CATACOMBS) != DIV_OK ||
            div_eax_dsp_play_voice(&dsp, &voice, &voice_id) != DIV_OK)
            goto done;
    }
    const uint64_t start_ms = div_platform_ticks_ms();
    while (tick < ticks) {
        div_render_snapshot_t snapshot;
        ++tick;
        error = step_dd1_session(tick, &snapshot, cfg->replay_data);
        if (error)
            goto done;
        error = "replay checkpoint or autosave";
        if (!session_checkpoint(tick, ticks, &next_slot))
            goto done;
        if (cfg->soak) {
            error = "EAX mix or limiter";
            if (!mix_soak_audio(&dsp, tick, ticks))
                goto done;
            error = "software render";
            if (!render_soak_tick(&platform, &renderer, &fb, &snapshot,
                                  tick == ticks / 2 + 1, cfg->pan_speed_pct))
                goto done;
        }
        if (tick == ticks && out_final_snapshot != NULL)
            *out_final_snapshot = snapshot;
    }
    error = "replay digest";
    if (div_ada_replay_digest(&hash) != DIV_OK)
        goto done;
    div_sha256_to_hex(&hash, hex);
    if (cfg->soak) {
        const uint64_t end_ms = div_platform_ticks_ms();
        const uint64_t elapsed_ms = end_ms > start_ms ? end_ms - start_ms : 1;
        uint64_t peak = 0;
        error = "peak RSS measurement";
        if (!get_peak_rss_kib(&peak))
            goto done;
        printf("ticks=%" PRIu32 " fps_equiv=%.2f peak_rss_kib=%" PRIu64
               " audio_underruns=%" PRIu64 " audio_peak=%.3f replay_sha256=%s\n",
               tick, tick * 1000.0 / elapsed_ms, peak, dsp.underrun_count, dsp.peak_out, hex);
        error = "soak telemetry limits";
        if (dsp.underrun_count || dsp.clip_count == 0 || !(dsp.peak_out <= 0.99f) || peak >= 262144)
            goto done;
    } else {
        printf("replay_sha256=%s\n", hex);
    }
    result = 0;
done:
    if (result != 0)
        fprintf(stderr, "DD1 session failed at tick %" PRIu32 " (%s)\n", tick, error);
    div_platform_shutdown(&platform);
    div_fb_free(&fb);
    div_renderer_shutdown(&renderer);
    divinity_final();
    return result;
}

static int run_bd_session(const config_t *cfg)
{
    /* div_bd_render_demo_citadel_scene uses a fixed internal camera. */
    div_framebuffer_t fb = {0};
    div_eax_dsp_t dsp;
    div_sha256_t state[5], hash;
    div_sha256_ctx_t ctx;
    uint32_t tick = 0, active, generation, lethal, hp, rooms, waves, reachable, voice_id;
    uint64_t peak = 0;
    char hex[65];
    const char *error = "campaign initialization";
    int result = 1;
    static const float impulse[128] = {1.0f};
    const div_audio_voice_desc_t voice = {
        .pcm = impulse, .frame_count = sizeof impulse / sizeof impulse[0],
        .sample_rate = 48000, .gain = 8.0f, .pitch = 1.0f, .looping = true,
        .ref_dist = 1.0f, .max_dist = 16.0f, .rolloff = 1.0f
    };
    divinity_init();
    div_ada_campaign_reset(DIV_CAMPAIGN_BD);
    div_ada_legacy_reset();
    div_ada_rifts_reset(1);
    div_ada_randomizer_reset();
    div_ada_qol_reset();
    for (uint32_t act = 1; act <= 5; ++act) {
        if (div_ada_campaign_stage_act(act, 0, act, 0, 0) != DIV_OK ||
            div_ada_campaign_validate_and_commit_act(1, 1, 1, &active, &generation) != DIV_OK ||
            active != act) goto done;
    }
    error = "BD, Rift, randomizer or QoL setup";
    if (div_ada_campaign_soulforge_damage(0, 1, &lethal, &hp) != DIV_OK ||
        !lethal || hp != 0 ||
        div_ada_rifts_generate_floor(1, 1, &rooms, &waves) != DIV_OK || !rooms || !waves ||
        div_ada_randomizer_commit_default(42, &reachable) != DIV_OK || !reachable ||
        div_ada_qol_add_map_note(1, 1, 1, 1, 1) != DIV_OK) goto done;
    error = "render or audio initialization";
    if (div_fb_init(&fb, cfg->width, cfg->height) != DIV_OK ||
        div_eax_dsp_init(&dsp, voice.sample_rate, DIV_EAX_CATACOMBS) != DIV_OK ||
        div_eax_dsp_play_voice(&dsp, &voice, &voice_id) != DIV_OK) goto done;
    const uint64_t start_ms = div_platform_ticks_ms();
    while (tick < cfg->soak_ticks) {
        ++tick;
        error = "EAX mix or BD render";
        if (!mix_soak_audio(&dsp, tick, cfg->soak_ticks) ||
            div_bd_render_demo_citadel_scene(&fb, cfg->hd2d ? DIV_RENDER_MODE_HD2D_ULTRA : DIV_RENDER_MODE_CLASSIC, false) != DIV_OK)
            goto done;
    }
    error = "state digest";
    if (div_ada_campaign_digest(&state[0]) != DIV_OK || div_ada_legacy_digest(&state[1]) != DIV_OK ||
        div_ada_rifts_digest(&state[2]) != DIV_OK || div_ada_randomizer_digest(&state[3]) != DIV_OK ||
        div_ada_qol_digest(&state[4]) != DIV_OK) goto done;
    div_sha256_init(&ctx);
    for (size_t i = 0; i < 5; ++i) div_sha256_update(&ctx, state[i].bytes, sizeof state[i].bytes);
    div_sha256_final(&ctx, &hash);
    div_sha256_to_hex(&hash, hex);
    const uint64_t end_ms = div_platform_ticks_ms();
    const uint64_t elapsed_ms = end_ms > start_ms ? end_ms - start_ms : 1;
    error = "soak telemetry limits";
    if (!get_peak_rss_kib(&peak) || peak >= 393216 || dsp.underrun_count ||
        !dsp.clip_count || !(dsp.peak_out <= 0.99f)) goto done;
    printf("ticks=%" PRIu32 " fps_equiv=%.2f peak_rss_kib=%" PRIu64
           " audio_underruns=%" PRIu64 " audio_peak=%.3f replay_sha256=%s\n",
           tick, tick * 1000.0 / elapsed_ms, peak, dsp.underrun_count, dsp.peak_out, hex);
    result = 0;
done:
    if (result) fprintf(stderr, "BD session failed at tick %" PRIu32 " (%s)\n", tick, error);
    div_fb_free(&fb);
    divinity_final();
    return result;
}

static bool parse_cli_number(const char *text, intmax_t *number)
{
    const char *digits = (*text == '-' || *text == '+') ? text + 1 : text;
    char *end;
    if (*digits < '0' || *digits > '9')
        return false;
    *number = strtoimax(text, &end, 10);
    return *end == '\0';
}

int main(int argc, char **argv)
{
    config_t cfg = {.campaign = DIV_CAMPAIGN_DD1, .campaign_name = "dd1",
                    .width = 1280, .height = 720, .soak_ticks = CANONICAL_TICKS,
                    .aspect = DIV_ASPECT_WIDESCREEN, .borders = DIV_BORDERS_OFF,
                    .pan_speed_pct = 100};
    bool help = false, version = false;
    bool manifest_set = false;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        const char *value = NULL;
        if (!strcmp(arg, "--campaign") || !strcmp(arg, "--randomizer") ||
            !strcmp(arg, "--source") || !strcmp(arg, "--target") ||
            !strcmp(arg, "--manifest") || !strcmp(arg, "--verify-manifest") ||
            !strcmp(arg, "--verify-real-data") || !strcmp(arg, "--verify-extras") ||
            !strcmp(arg, "--editor-out") ||
            !strcmp(arg, "--data-dir") || !strcmp(arg, "--save-dir") || !strcmp(arg, "--save-file") ||
            !strcmp(arg, "--camera") || !strcmp(arg, "--map") || !strcmp(arg, "--import-retail-save") || !strcmp(arg, "--width") ||
            !strcmp(arg, "--height") || !strcmp(arg, "--soak-ticks") || !strcmp(arg, "--max-frames") ||
            !strcmp(arg, "--input-script") || !strcmp(arg, "--screenshot-internal") ||
            !strcmp(arg, "--join") || !strcmp(arg, "--aspect") ||
            !strcmp(arg, "--borders") || !strcmp(arg, "--pan-speed") ||
            !strcmp(arg, "--ui-screen") || !strcmp(arg, "--play-cutscene") ||
            !strcmp(arg, "--frame")) {
            if (i + 1 >= argc || (argv[i + 1][0] == '-' &&
                strcmp(arg, "--width") && strcmp(arg, "--height") &&
                strcmp(arg, "--soak-ticks") && strcmp(arg, "--max-frames") && strcmp(arg, "--pan-speed") &&
                strcmp(arg, "--camera"))) {
                fprintf(stderr, "missing value for %s\n", arg);
                return 1;
            }
            value = argv[++i];
            if (!*value) {
                fprintf(stderr, "empty value for %s\n", arg);
                return 1;
            }
        }
        if (!strcmp(arg, "--decode-cutscene")) {
            if (i + 2 >= argc || !*argv[i + 1] || !*argv[i + 2] ||
                argv[i + 1][0] == '-' || argv[i + 2][0] == '-') {
                fputs("missing values for --decode-cutscene\n", stderr);
                return 1;
            }
            cfg.cutscene_in = argv[++i];
            cfg.cutscene_out = argv[++i];
        }
        else if (!strcmp(arg, "--play-cutscene")) cfg.play_cutscene_file = value;
        else if (!strcmp(arg, "--frame")) {
            intmax_t number;
            errno = 0;
            if (!parse_cli_number(value, &number) || errno == ERANGE ||
                number < 0 || (uintmax_t)number > UINT32_MAX) {
                fprintf(stderr, "invalid value for %s: %s\n", arg, value);
                return 1;
            }
            cfg.cutscene_frame = (uint32_t)number;
            cfg.has_cutscene_frame = true;
        }
        else if (!strcmp(arg, "--help")) help = true;
        else if (!strcmp(arg, "--version")) version = true;
        else if (!strcmp(arg, "--abi-probe")) cfg.probe = true;
        else if (!strcmp(arg, "--setup")) cfg.setup = true;
        else if (!strcmp(arg, "--repair")) cfg.repair = true;
        else if (!strcmp(arg, "--headless")) cfg.headless = true;
        else if (!strcmp(arg, "--hd2d")) cfg.hd2d = true;
        else if (!strcmp(arg, "--start-menu")) cfg.start_menu = true;
        else if (!strcmp(arg, "--ui-screen")) {
            if (!parse_ui_screen(value, &cfg.ui_screen)) {
                fprintf(stderr, "invalid ui-screen: %s\n", value);
                return 1;
            }
        }
        else if (!strcmp(arg, "--nightmare")) cfg.rules |= DIV_RULE_NIGHTMARE;
        else if (!strcmp(arg, "--widescreen")) cfg.aspect = DIV_ASPECT_WIDESCREEN;
        else if (!strcmp(arg, "--aspect")) {
            if (!strcmp(value, "widescreen")) cfg.aspect = DIV_ASPECT_WIDESCREEN;
            else if (!strcmp(value, "4:3")) {
                cfg.aspect = DIV_ASPECT_4_3_BORDERS;
                if (!cfg.borders_explicit) cfg.borders = DIV_BORDERS_TOUCH;
            } else {
                fprintf(stderr, "invalid aspect: %s\n", value);
                return 1;
            }
        } else if (!strcmp(arg, "--borders")) {
            if (!strcmp(value, "touch")) cfg.borders = DIV_BORDERS_TOUCH;
            else if (!strcmp(value, "controller")) cfg.borders = DIV_BORDERS_CONTROLLER;
            else if (!strcmp(value, "art")) cfg.borders = DIV_BORDERS_ART;
            else if (!strcmp(value, "off")) cfg.borders = DIV_BORDERS_OFF;
            else {
                fprintf(stderr, "invalid borders: %s\n", value);
                return 1;
            }
            cfg.borders_explicit = true;
        } else if (!strcmp(arg, "--pan-speed")) {
            intmax_t number;
            errno = 0;
            if (!parse_cli_number(value, &number) || errno == ERANGE ||
                number < 50 || number > 300) {
                fprintf(stderr, "invalid value for %s: %s\n", arg, value);
                return 1;
            }
            cfg.pan_speed_pct = (uint32_t)number;
            cfg.pan_speed_explicit = true;
        }
        else if (!strcmp(arg, "--soak-dd1")) cfg.soak = true;
        else if (!strcmp(arg, "--soak-bd")) cfg.soak_bd = true;
        else if (!strcmp(arg, "--width") || !strcmp(arg, "--height") ||
                 !strcmp(arg, "--soak-ticks") || !strcmp(arg, "--max-frames")) {
            intmax_t number;
            errno = 0;
            if (!parse_cli_number(value, &number) || errno == ERANGE ||
                number < 0 || (number == 0 && strcmp(arg, "--max-frames")) ||
                (uintmax_t)number > UINT32_MAX) {
                fprintf(stderr, "invalid value for %s: %s\n", arg, value);
                return 1;
            }
            if (!strcmp(arg, "--width")) cfg.width = (uint32_t)number;
            else if (!strcmp(arg, "--height")) cfg.height = (uint32_t)number;
            else if (!strcmp(arg, "--soak-ticks")) cfg.soak_ticks = (uint32_t)number;
            else cfg.max_frames = (uint32_t)number;
        }
        else if (!strcmp(arg, "--host")) {
            cfg.host = true;
            cfg.coop_port = (uint16_t)DIV_NET_DEFAULT_PORT;
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {
                intmax_t port = 0;
                errno = 0;
                if (!parse_cli_number(argv[i + 1], &port) || errno == ERANGE ||
                    port < 1 || port > 65535) {
                    fprintf(stderr, "invalid port for --host: %s\n", argv[i + 1]);
                    return 1;
                }
                cfg.coop_port = (uint16_t)port;
                ++i;
            }
        }
        else if (!strcmp(arg, "--editor")) cfg.editor = true;
        else if (!strcmp(arg, "--vanilla-rules")) cfg.rules &= ~DIV_RULE_MODERN_BALANCE;
        else if (!strcmp(arg, "--modern-balance")) cfg.rules |= DIV_RULE_MODERN_BALANCE;
        else if (!strcmp(arg, "--campaign")) {
            if (!strcmp(value, "dd1")) cfg.campaign = DIV_CAMPAIGN_DD1;
            else if (!strcmp(value, "bd")) cfg.campaign = DIV_CAMPAIGN_BD;
            else if (!strcmp(value, "lmk")) cfg.campaign = DIV_CAMPAIGN_LMK_MUSEUM;
            else if (!strcmp(value, "rift")) cfg.campaign = DIV_CAMPAIGN_RIFT;
            else {
                fprintf(stderr, "invalid campaign: %s\n", value);
                return 1;
            }
            cfg.campaign_name = value;
            cfg.campaign_explicit = true;
        } else if (!strcmp(arg, "--randomizer")) {
            char *end;
            int base = (value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) ? 16 : 10;
            errno = 0;
            unsigned long long seed = strtoull(value, &end, base);
            if (errno == ERANGE || end == value || *end != '\0' ||
                value[0] < '0' || value[0] > '9' || seed > UINT64_MAX) {
                fprintf(stderr, "invalid randomizer seed: %s\n", value);
                return 1;
            }
            cfg.seed = (uint64_t)seed;
            cfg.rules |= DIV_RULE_RANDOMIZER;
        } else if (!strcmp(arg, "--source")) cfg.source = value;
        else if (!strcmp(arg, "--target")) cfg.target = value;
        else if (!strcmp(arg, "--manifest")) {
            if (cfg.verify) {
                fputs("--manifest cannot be combined with --verify-manifest\n", stderr);
                return 1;
            }
            cfg.manifest = value;
            manifest_set = true;
        }
        else if (!strcmp(arg, "--verify-manifest")) {
            if (manifest_set) {
                fputs("--verify-manifest cannot be combined with --manifest\n", stderr);
                return 1;
            }
            cfg.verify = true;
            cfg.manifest = value;
        }
        else if (!strcmp(arg, "--verify-real-data")) cfg.real_data = value;
        else if (!strcmp(arg, "--verify-extras")) cfg.verify_extras = value;
        else if (!strcmp(arg, "--editor-out")) cfg.editor_out = value;
        else if (!strcmp(arg, "--data-dir")) cfg.data_dir = value;
        else if (!strcmp(arg, "--save-dir")) cfg.save_dir = value;
        else if (!strcmp(arg, "--save-file")) cfg.save_file = value;
        else if (!strcmp(arg, "--import-retail-save")) cfg.import_retail_save = value;
        else if (!strcmp(arg, "--map")) {
            intmax_t number;
            errno = 0;
            if (!parse_cli_number(value, &number) || errno == ERANGE || number < 0 || (uintmax_t)number > UINT32_MAX) {
                fprintf(stderr, "invalid value for %s: %s\n", arg, value);
                return 1;
            }
            cfg.start_map_or_act = (uint32_t)number;
        }
        else if (!strcmp(arg, "--camera")) {
            const char *digits = (*value == '-' || *value == '+') ? value + 1 : value;
            char *end;
            errno = 0;
            intmax_t x = strtoimax(value, &end, 10);
            if (*digits < '0' || *digits > '9' || errno == ERANGE ||
                x < INT32_MIN || x > INT32_MAX || *end != ',') {
                fprintf(stderr, "invalid value for %s: %s\n", arg, value);
                return 1;
            }
            const char *y_text = end + 1;
            digits = (*y_text == '-' || *y_text == '+') ? y_text + 1 : y_text;
            errno = 0;
            intmax_t y = strtoimax(y_text, &end, 10);
            if (*digits < '0' || *digits > '9' || errno == ERANGE ||
                y < INT32_MIN || y > INT32_MAX || *end != '\0') {
                fprintf(stderr, "invalid value for %s: %s\n", arg, value);
                return 1;
            }
            cfg.cam_tx = (int32_t)x;
            cfg.cam_ty = (int32_t)y;
            cfg.has_cam = true;
        }
        else if (!strcmp(arg, "--replay")) {
            cfg.replay = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                if (!*argv[++i]) {
                    fputs("empty value for --replay\n", stderr);
                    return 1;
                }
                cfg.replay_file = argv[i];
            }
        }
        else if (!strcmp(arg, "--input-script")) {
            cfg.input_script = value;
        }
        else if (!strcmp(arg, "--screenshot-internal")) cfg.screenshot = value;
        else if (!strcmp(arg, "--join")) {
            cfg.join = value;
            const char *colon = strchr(cfg.join, ':');
            if (colon) {
                size_t iplen = (size_t)(colon - cfg.join);
                if (iplen == 0 || iplen >= sizeof(cfg.join_ip)) {
                    fprintf(stderr, "invalid IP for --join: %s\n", cfg.join);
                    return 1;
                }
                memcpy(cfg.join_ip, cfg.join, iplen);
                cfg.join_ip[iplen] = '\0';
                intmax_t port = 0;
                errno = 0;
                if (!parse_cli_number(colon + 1, &port) || errno == ERANGE ||
                    port < 1 || port > 65535) {
                    fprintf(stderr, "invalid port for --join: %s\n", cfg.join);
                    return 1;
                }
                cfg.coop_port = (uint16_t)port;
            } else {
                if (strlen(cfg.join) >= sizeof(cfg.join_ip)) {
                    fprintf(stderr, "invalid IP for --join: %s\n", cfg.join);
                    return 1;
                }
                snprintf(cfg.join_ip, sizeof(cfg.join_ip), "%s", cfg.join);
                cfg.coop_port = (uint16_t)DIV_NET_DEFAULT_PORT;
            }
        }
        else {
            fprintf(stderr, "unknown option: %s\n", arg);
            return 1;
        }
    }
    if (help) { usage(); return 0; }
    if (version) { puts("divinity-port 5.0.0 (abi=1)"); return 0; }
    if (cfg.replay && cfg.soak_bd) {
        fputs("--replay cannot be combined with --soak-bd\n", stderr);
        return 1;
    }
    if (cfg.replay && !cfg.replay_file && cfg.screenshot) {
        fputs("bare --replay cannot be combined with --screenshot-internal\n", stderr);
        return 1;
    }
    if (cfg.soak && cfg.soak_bd) {
        fputs("--soak-dd1 cannot be combined with --soak-bd\n", stderr);
        return 1;
    }
    if (cfg.soak && cfg.campaign_explicit && cfg.campaign != DIV_CAMPAIGN_DD1) {
        fputs("--soak-dd1 supports only --campaign dd1\n", stderr);
        return 1;
    }
    if (cfg.soak_bd && cfg.campaign_explicit && cfg.campaign != DIV_CAMPAIGN_BD) {
        fputs("--soak-bd supports only --campaign bd\n", stderr);
        return 1;
    }
    if (cfg.soak_bd && cfg.pan_speed_explicit) {
        fputs("--pan-speed is not supported with fixed-camera --soak-bd\n", stderr);
        return 1;
    }
    if (cfg.soak_bd && !cfg.campaign_explicit) {
        cfg.campaign = DIV_CAMPAIGN_BD;
        cfg.campaign_name = "bd";
    }
    if (cfg.campaign == DIV_CAMPAIGN_DD1 && cfg.start_map_or_act > 4u) {
        fputs("invalid --map for dd1 (expected 0..4)\n", stderr);
        return 1;
    }
    if (cfg.campaign == DIV_CAMPAIGN_BD && cfg.start_map_or_act > 5u) {
        fputs("invalid --map for bd (expected 1..5)\n", stderr);
        return 1;
    }
    if (cfg.editor && !cfg.editor_out) {
        fputs("--editor requires --editor-out\n", stderr);
        usage();
        return 1;
    }
    const unsigned primary_modes = (unsigned)cfg.probe + (unsigned)cfg.setup +
        (unsigned)cfg.verify + (unsigned)(cfg.real_data != NULL) +
        (unsigned)(cfg.verify_extras != NULL) + (unsigned)cfg.editor +
        (unsigned)(cfg.replay && (!cfg.soak || !cfg.replay_file)) +
        (unsigned)cfg.soak + (unsigned)cfg.soak_bd + (unsigned)(cfg.cutscene_in != NULL) +
        (unsigned)(cfg.play_cutscene_file != NULL) +
        (unsigned)(cfg.screenshot != NULL && !cfg.replay && !cfg.soak && !cfg.soak_bd);
    if (primary_modes > 1) {
        fputs("conflicting primary modes: choose only one of --abi-probe, --setup, "
              "--verify-manifest, --verify-real-data, --verify-extras, --editor, "
              "--replay, --soak-dd1, --soak-bd, --decode-cutscene, --play-cutscene or standalone --screenshot-internal\n",
              stderr);
        return 1;
    }
    if (cfg.cutscene_in) return decode_cutscene(&cfg);
    if (cfg.play_cutscene_file) return play_cutscene(&cfg);
    if (cfg.probe) return probe(&cfg);
    if (cfg.replay && cfg.campaign_explicit && cfg.campaign != DIV_CAMPAIGN_DD1) {
        fputs("--replay supports only --campaign dd1\n", stderr);
        return 1;
    }
    if (cfg.real_data) return verify_real_data(&cfg);
    if (cfg.verify_extras) return verify_extras(cfg.verify_extras);
    if (cfg.editor && cfg.editor_out) return run_editor(&cfg);
    if (cfg.setup || cfg.verify) {
        div_setup_report_t report = {0};
        if (!cfg.source || !cfg.manifest || (cfg.setup && !cfg.target)) {
            fputs("missing required setup or manifest arguments\n", stderr);
            return 1;
        }
        int32_t status = cfg.setup
            ? div_setup_stage_copy(cfg.source, cfg.target, cfg.manifest, cfg.repair, &report)
            : div_setup_verify_manifest(cfg.source, cfg.manifest, true, &report);
        report_setup(&report);
        return status == DIV_OK ? 0 : 1;
    }
    int result = 0;
    div_render_snapshot_t final_snapshot = {0};
    if (cfg.soak_bd) {
        result = run_bd_session(&cfg);
    } else if (cfg.soak || cfg.replay) {
        uint8_t *data = NULL;
        if (cfg.replay_file) {
            const size_t size = 5u + CANONICAL_TICKS * 6u;
            data = malloc(size);
            FILE *file = fopen(cfg.replay_file, "rb");
            bool valid = data && file && fread(data, 1, size, file) == size &&
                         fgetc(file) == EOF && !ferror(file) && !memcmp(data, "DIVR1", 5);
            if (file && fclose(file) != 0) valid = false;
            if (!valid || (cfg.soak && cfg.soak_ticks > CANONICAL_TICKS)) {
                fprintf(stderr, "invalid or unreadable replay: %s\n", cfg.replay_file);
                free(data);
                return 1;
            }
            cfg.replay_data = data + 5;
        }
        result = run_dd1_session(&cfg, cfg.screenshot ? &final_snapshot : NULL);
        free(data);
    }
    if (result != 0) return result;
    if (cfg.screenshot) return screenshot(&cfg, final_snapshot.tick ? &final_snapshot : NULL);
    if (cfg.soak || cfg.soak_bd || cfg.replay) return 0;
    if (cfg.host && cfg.join) {
        fputs("--host cannot be combined with --join\n", stderr);
        return 1;
    }
    if (cfg.data_dir != NULL && (cfg.campaign == DIV_CAMPAIGN_DD1 || cfg.campaign == DIV_CAMPAIGN_BD)) {
        div_play_config_t pcfg = {
            .campaign = cfg.campaign, .data_dir = cfg.data_dir, .save_dir = cfg.save_dir,
            .save_file = cfg.save_file,
            .import_retail_save = cfg.import_retail_save, .start_map_or_act = cfg.start_map_or_act,
            .width = cfg.width, .height = cfg.height, .rules = cfg.rules,
            .pan_speed_pct = cfg.pan_speed_pct, .max_frames = cfg.max_frames,
            .start_cam_tx = cfg.cam_tx, .start_cam_ty = cfg.cam_ty, .has_cam = cfg.has_cam,
            .hd2d = cfg.hd2d, .headless = cfg.headless,
            .start_menu = cfg.start_menu, .initial_ui_screen = cfg.ui_screen,
            .aspect = cfg.aspect, .borders = cfg.borders,
            .coop_host = cfg.host, .coop_join = (cfg.join != NULL),
            .coop_port = cfg.coop_port ? cfg.coop_port : (uint16_t)DIV_NET_DEFAULT_PORT,
            .input_script = cfg.input_script
        };
        if (cfg.join) snprintf(pcfg.coop_ip, sizeof(pcfg.coop_ip), "%s", cfg.join_ip);
        return div_play_run_interactive(&pcfg);
    }
    printf("L0 shell: campaign=%s rules=%s randomizer=%s seed=%" PRIu64
           " data-dir=%s headless=%d replay=%s input-script=%s screenshot=%s"
           " host=%d join=%s editor=%d pan_speed=%" PRIu32 "\n", cfg.campaign_name,
           (cfg.rules & DIV_RULE_MODERN_BALANCE) ? "modern" : "classic",
           (cfg.rules & DIV_RULE_RANDOMIZER) ? "on" : "off", cfg.seed,
           cfg.data_dir ? cfg.data_dir : "-", cfg.headless,
           cfg.replay ? "on" : "-", cfg.input_script ? cfg.input_script : "-",
           cfg.screenshot ? cfg.screenshot : "-", cfg.host,
           cfg.join ? cfg.join : "-", cfg.editor, cfg.pan_speed_pct);
    return 0;
}
