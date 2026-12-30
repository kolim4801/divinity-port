/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "divinity/audio.h"
#include "divinity/formats.h"
#include "divinity/media.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define div_mkdir(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define div_mkdir(p) mkdir((p), 0700)
#endif

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__); \
        g_failures++; \
    } \
} while (0)

static void put_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void write_file_bytes(const char *path, const uint8_t *data, size_t sz) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL, "fopen write");
    if (!f) return;
    CHECK(fwrite(data, 1, sz, f) == sz, "fwrite");
    fclose(f);
}

static void make_sine_wav(uint8_t **out, size_t *out_sz, uint32_t sr, uint32_t frames, double hz) {
    size_t data_sz = (size_t)frames * 2u;
    size_t total = 44u + data_sz;
    uint8_t *b = calloc(1u, total);
    CHECK(b != NULL, "wav alloc");
    if (!b) return;
    memcpy(b, "RIFF", 4); put_u32(b + 4, (uint32_t)(total - 8u)); memcpy(b + 8, "WAVE", 4);
    memcpy(b + 12, "fmt ", 4); put_u32(b + 16, 16u); put_u16(b + 20, 1u); put_u16(b + 22, 1u);
    put_u32(b + 24, sr); put_u32(b + 28, sr * 2u); put_u16(b + 32, 2u); put_u16(b + 34, 16u);
    memcpy(b + 36, "data", 4); put_u32(b + 40, (uint32_t)data_sz);
    for (uint32_t i = 0; i < frames; ++i) {
        int16_t s = (int16_t)(sin(6.283185307179586 * hz * (double)i / (double)sr) * 16000.0);
        put_u16(b + 44u + i * 2u, (uint16_t)s);
    }
    *out = b;
    *out_sz = total;
}

static void build_synthetic_bink(uint8_t **out, size_t *out_sz, bool use_dct) {
    /* Minimal valid BIKi container: 16x16, 1 frame, 1 stereo 22050 Hz audio track. */
    uint8_t pkt_aud[64];
    memset(pkt_aud, 0, sizeof(pkt_aud));
    put_u32(pkt_aud, 3840u); /* 960 stereo s16 samples */
    /* 16x16 minimal video packet: skip 32-bit plane size + 9 identity trees + 0-count bundles. */
    uint8_t pkt_vid[256];
    memset(pkt_vid, 0, sizeof(pkt_vid));

    uint32_t hdr_sz = 44u + 12u + 8u; /* 1 track (12 bytes) + 2 u32 index entries */
    uint32_t frame_sz = 4u + (uint32_t)sizeof(pkt_aud) + (uint32_t)sizeof(pkt_vid);
    uint32_t total = hdr_sz + frame_sz;
    uint8_t *b = calloc(1u, total);
    CHECK(b != NULL, "bink alloc");
    if (!b) return;
    memcpy(b, "BIKi", 4);
    put_u32(b + 4, total - 8u);
    put_u32(b + 8, 1u);   /* frame_count */
    put_u32(b + 12, frame_sz);
    put_u32(b + 16, 1u);  /* frame_count_dup */
    put_u32(b + 20, 16u); /* width */
    put_u32(b + 24, 16u); /* height */
    put_u32(b + 28, 25u); /* fps_num */
    put_u32(b + 32, 1u);  /* fps_den */
    put_u32(b + 36, 0u);  /* flags */
    put_u32(b + 40, 1u);  /* audio_track_count */
    put_u32(b + 44, 65536u); /* max_in_buf */
    put_u16(b + 48, 22050u); /* sample_rate */
    put_u16(b + 50, use_dct ? 0x7000u : 0xE000u); /* flags */
    put_u32(b + 52, 0u);  /* track_id */
    put_u32(b + 56, hdr_sz | 1u); /* frame 0 keyframe */
    put_u32(b + 60, total);       /* sentinel */
    put_u32(b + hdr_sz, (uint32_t)sizeof(pkt_aud));
    memcpy(b + hdr_sz + 4u, pkt_aud, sizeof(pkt_aud));
    memcpy(b + hdr_sz + 4u + sizeof(pkt_aud), pkt_vid, sizeof(pkt_vid));
    *out = b;
    *out_sz = total;
}

static void test_mpeg1_and_mp2(void) {
    div_mpeg1_video_decoder_t vdec;
    div_mpeg1_video_decoder_init(&vdec);
    /* Sequence header + I-frame minimal bounds guard checks. */
    const uint8_t bad_seq[4] = { 0x00, 0x00, 0x01, 0xB3 };
    CHECK(div_mpeg1_video_decode_seq_header(&vdec, bad_seq, sizeof(bad_seq)) != DIV_OK,
          "truncated mpeg1 seq header rejected");
    div_mpeg1_video_decoder_free(&vdec);

    div_mp2_decoder_t adec;
    div_mp2_decoder_init(&adec);
    int16_t pcm[1152 * 2];
    size_t consumed = 0, out_frames = 0;
    const uint8_t bad_mp2[4] = { 0x00, 0x00, 0x00, 0x00 };
    CHECK(div_mp2_decode_frame(&adec, bad_mp2, sizeof(bad_mp2), &consumed, pcm, 1152, &out_frames) != DIV_OK,
          "invalid mp2 frame rejected");
}

static void test_bink_codec_configs(void) {
    uint8_t *bik_rdft = NULL, *bik_dct = NULL;
    size_t sz_r = 0, sz_d = 0;
    build_synthetic_bink(&bik_rdft, &sz_r, false);
    build_synthetic_bink(&bik_dct, &sz_d, true);

    div_bink_stream_t sr, sd;
    CHECK(div_bink_open_memory(&sr, bik_rdft, sz_r) == DIV_OK, "open synthetic RDFT bink");
    CHECK(div_bink_open_memory(&sd, bik_dct, sz_d) == DIV_OK, "open synthetic DCT bink");

    div_bink_audio_decoder_t ar, ad;
    CHECK(div_bink_audio_decoder_configure(&ar, &sr.header, 0u) == DIV_OK, "configure RDFT audio");
    CHECK(!ar.uses_dct && ar.frame_len == 2048u && ar.overlap_len == 128u, "RDFT 22050 stereo params");
    CHECK(div_bink_audio_decoder_configure(&ad, &sd.header, 0u) == DIV_OK, "configure DCT audio");
    CHECK(ad.uses_dct && ad.frame_len == 1024u && ad.overlap_len == 64u, "DCT 22050 stereo params");

    /* Reject 1x1 video to prevent chroma bw/bh underflow. */
    div_bink_header_t tiny = sr.header;
    tiny.width = 1u; tiny.height = 1u;
    div_bink_video_decoder_t vdec;
    div_bink_video_decoder_init(&vdec);
    CHECK(div_bink_video_decoder_configure(&vdec, &tiny) != DIV_OK, "reject 1x1 bink video");
    CHECK(div_bink_video_decoder_configure(&vdec, &sr.header) == DIV_OK, "configure 16x16 bink video");

    div_bink_video_frame_t vf = {0};
    div_bink_frame_entry_t fe = {0};
    CHECK(div_bink_get_frame_entry(&sr, 0u, &fe) == DIV_OK, "get frame 0 entry");
    /* Zero-filled synthetic video packet decodes cleanly (all 0-count bundles -> 16x16 frame). */
    const uint8_t *vptr = bik_rdft + fe.offset + 4u + 64u;
    size_t vsz = fe.size - (4u + 64u);
    CHECK(div_bink_video_decode_packet(&vdec, vptr, vsz, 0u, &vf) == DIV_OK, "decode synthetic BIKi frame");
    CHECK(vf.width == 16u && vf.height == 16u && vf.rgba != NULL, "synthetic BIKi frame dims");
    div_bink_video_frame_free(&vf);
    div_bink_video_decoder_free(&vdec);
    free(bik_rdft);
    free(bik_dct);
}

static void test_spatial_audio_and_voice_cmp(void) {
    char root[256], dir_snd[320], dir_loc[320], dir_eng[352], p[420];
#ifdef _WIN32
    snprintf(root, sizeof(root), "l3_media_audio_tmp");
#else
    snprintf(root, sizeof(root), "/tmp/div_l3_media_audio_test_%d", (int)getpid());
#endif
    snprintf(dir_snd, sizeof(dir_snd), "%s/sound", root);
    snprintf(dir_loc, sizeof(dir_loc), "%s/localizations", root);
    snprintf(dir_eng, sizeof(dir_eng), "%s/localizations/english", root);
    (void)div_mkdir(root);
    (void)div_mkdir(dir_snd);
    (void)div_mkdir(dir_loc);
    (void)div_mkdir(dir_eng);

    /* music.dat: 2 entries */
    uint8_t mdat[128];
    size_t mp = 0;
    put_u32(mdat + mp, 2u); mp += 4u;
    put_u32(mdat + mp, 4u); mp += 4u; memcpy(mdat + mp, "calm", 4); mp += 4u;
    put_u32(mdat + mp, 8u); mp += 4u; memcpy(mdat + mp, "calm.ogg", 8); mp += 8u;
    put_u32(mdat + mp, 1u); mp += 4u;
    put_u32(mdat + mp, 6u); mp += 4u; memcpy(mdat + mp, "battle", 6); mp += 6u;
    put_u32(mdat + mp, 10u); mp += 4u; memcpy(mdat + mp, "battle.ogg", 10); mp += 10u;
    put_u32(mdat + mp, 2u); mp += 4u;
    snprintf(p, sizeof(p), "%s/music.dat", dir_snd);
    write_file_bytes(p, mdat, mp);

    /* reverbs.dat: 2 presets (Cave, Tavern) */
    uint8_t rdat[256];
    size_t rp = 0;
    put_u32(rdat + rp, 2u); rp += 4u;
    /* Cave -> REGION_TestCave */
    put_u32(rdat + rp, 4u); rp += 4u; memcpy(rdat + rp, "Cave", 4); rp += 4u;
    put_u32(rdat + rp, 8u); rp += 4u;
    for (int i = 0; i < 12; ++i) { put_u32(rdat + rp, 0u); rp += 4u; }
    put_u32(rdat + rp, 1u); rp += 4u;
    put_u32(rdat + rp, 15u); rp += 4u; memcpy(rdat + rp, "REGION_TestCave", 15); rp += 15u;
    /* Tavern -> REGION_TestInn */
    put_u32(rdat + rp, 6u); rp += 4u; memcpy(rdat + rp, "Tavern", 6); rp += 6u;
    put_u32(rdat + rp, 5u); rp += 4u;
    for (int i = 0; i < 12; ++i) { put_u32(rdat + rp, 0u); rp += 4u; }
    put_u32(rdat + rp, 1u); rp += 4u;
    put_u32(rdat + rp, 14u); rp += 4u; memcpy(rdat + rp, "REGION_TestInn", 14); rp += 14u;
    snprintf(p, sizeof(p), "%s/reverbs.dat", dir_snd);
    write_file_bytes(p, rdat, rp);

    /* reverbregions.dat */
    const char *rtxt =
        "object {REGION_TestCave,7,(7,0,0,0)}\n"
        "object {REGION_TestInn,7,(7,1,0,0)}\n";
    snprintf(p, sizeof(p), "%s/reverbregions.dat", dir_snd);
    write_file_bytes(p, (const uint8_t *)rtxt, strlen(rtxt));

    /* localizations/english/voice.cmp with 2 WAV entries */
    uint8_t *w1 = NULL, *w2 = NULL; size_t s1 = 0, s2 = 0;
    make_sine_wav(&w1, &s1, 22050u, 2205u, 440.0);
    make_sine_wav(&w2, &s2, 22050u, 2205u, 660.0);
    uint32_t hdr_sz = 4u + (4u + 4u + 1u + 12u) + (4u + 4u + 1u + 12u);
    uint8_t *vcmp = calloc(1u, hdr_sz + s1 + s2);
    CHECK(vcmp != NULL, "vcmp alloc");
    size_t vp = 0;
    put_u32(vcmp + vp, 2u); vp += 4u;
    put_u32(vcmp + vp, 4u); vp += 4u; memcpy(vcmp + vp, "v001", 4); vp += 4u; vcmp[vp++] = 0u;
    put_u32(vcmp + vp, hdr_sz); vp += 4u; put_u32(vcmp + vp, (uint32_t)s1); vp += 4u; put_u32(vcmp + vp, 0u); vp += 4u;
    put_u32(vcmp + vp, 4u); vp += 4u; memcpy(vcmp + vp, "v002", 4); vp += 4u; vcmp[vp++] = 0u;
    put_u32(vcmp + vp, hdr_sz + (uint32_t)s1); vp += 4u; put_u32(vcmp + vp, (uint32_t)s2); vp += 4u; put_u32(vcmp + vp, 0u); vp += 4u;
    memcpy(vcmp + hdr_sz, w1, s1);
    memcpy(vcmp + hdr_sz + s1, w2, s2);
    snprintf(p, sizeof(p), "%s/voice.cmp", dir_eng);
    write_file_bytes(p, vcmp, hdr_sz + s1 + s2);

    div_live_audio_t audio;
    CHECK(div_live_audio_init(&audio, root, false, true) == DIV_OK, "live audio init synthetic root");
    CHECK(audio.music_table.count == 2u, "music.dat loaded");
    CHECK(audio.reverbs.preset_count == 2u, "reverbs.dat loaded");
    CHECK(audio.reverb_regions.count == 2u, "reverbregions.dat loaded");
    CHECK(audio.voice_index_loaded && audio.voice_archive.count == 2u, "voice.cmp loaded");

    div_live_audio_update_spatial(&audio, 0, 0, false);
    CHECK(audio.active_reverb_preset == DIV_EAX_FOREST_PLAINS, "no region defaults to outdoors");
    div_live_audio_update_spatial(&audio, 1, 0, false);
    CHECK(audio.active_reverb_preset == DIV_EAX_FOREST_PLAINS, "coordinates do not change outdoor preset");
    div_live_audio_update_zone_ex(&audio, "REGION_Cave", false, 0, 0, false);
    CHECK(audio.active_reverb_preset == DIV_EAX_CATACOMBS, "cave region selects Catacombs");
    div_live_audio_update_zone_ex(&audio, "REGION_Tavern", false, 1, 0, false);
    CHECK(audio.active_reverb_preset == DIV_EAX_TAVERN, "tavern region selects Tavern");
    div_live_audio_update_zone_ex(&audio, NULL, true, 0, 0, false);
    CHECK(audio.active_reverb_preset == DIV_EAX_TAVERN, "DD1 indoor fallback selects Tavern");
    div_live_audio_update_spatial(&audio, 1, 0, true);
    CHECK(audio.active_reverb_preset == DIV_EAX_BATTLEFIELDS, "combat selects Battlefields");
    CHECK(audio.music_fade_t > 0.0f && audio.music_track_index == 1u, "combat crossfade advances");

    /* Replace voice cue twice to verify stop-before-free (no UAF under ASan). */
    CHECK(div_live_audio_play_voice_cue(&audio, 0u) == DIV_OK, "play voice cue 0");
    div_live_audio_tick(&audio, 800u);
    CHECK(div_live_audio_play_voice_cue(&audio, 1u) == DIV_OK, "replace voice cue 1");
    CHECK(div_live_audio_play_voice_cue(&audio, 2u) == DIV_ERR_BOUNDS, "voice cue index does not wrap");
    div_live_audio_tick(&audio, 800u);
    CHECK(audio.rms_samples > 0u && audio.rms_accum > 0.0, "voice cue produced non-zero RMS");

    /* Push raw s16 PCM (cutscene streaming path). */
    int16_t s16[256];
    for (int i = 0; i < 256; ++i) s16[i] = (int16_t)((i % 32) * 512 - 8192);
    div_live_audio_push_pcm_s16(&audio, s16, 128u, 22050u, 2u);
    CHECK(audio.frames_mixed >= 128u, "push_pcm_s16 advances frames_mixed");

    /* Volume scaling & region.000 zone EAX lookup. */
    div_live_audio_set_volumes(&audio, 50u, 25u);
    CHECK(audio.music_vol > 0.49f && audio.music_vol < 0.51f, "music volume scaled to 50%");
    CHECK(audio.sfx_vol > 0.24f && audio.sfx_vol < 0.26f, "sfx volume scaled to 25%");
    div_live_audio_update_zone(&audio, "Verdistis Sewers", 10, 10, false);
    CHECK(audio.active_reverb_preset == DIV_EAX_VERDISTIS_SEWERS, "zone sewer sets EAX sewer preset");
    div_live_audio_update_zone(&audio, "Aleroth Tavern", 10, 10, false);
    CHECK(audio.active_reverb_preset == DIV_EAX_TAVERN, "zone tavern sets EAX tavern preset");
    div_live_audio_update_zone(&audio, "Aleroth Tavern", 10, 10, true);
    float fade_in = audio.music_fade_t;
    div_live_audio_update_zone(&audio, "Aleroth Tavern", 10, 10, false);
    CHECK(fade_in > 0.0f && audio.music_fade_t < fade_in, "zone update fades combat music back down");

    div_live_audio_shutdown(&audio);
    free(w1); free(w2); free(vcmp);

    /* Clean up synthetic temp files. */
    snprintf(p, sizeof(p), "%s/music.dat", dir_snd); (void)remove(p);
    snprintf(p, sizeof(p), "%s/reverbs.dat", dir_snd); (void)remove(p);
    snprintf(p, sizeof(p), "%s/reverbregions.dat", dir_snd); (void)remove(p);
    snprintf(p, sizeof(p), "%s/voice.cmp", dir_eng); (void)remove(p);
    (void)remove(dir_snd); (void)remove(dir_eng); (void)remove(dir_loc); (void)remove(root);
}

static void test_bd_track_switch_and_voice_scan(void)
{
    char root[256], dir_wav[300], dir_mus[340], dir_acts[300], dir_a1[340], dir_v[380], p[440];
    const char *td = getenv("TMPDIR");
    if (!td || !td[0]) td = ".";
#ifdef _WIN32
    snprintf(root, sizeof(root), "%s/div_bd_audio_tmp", td);
#else
    snprintf(root, sizeof(root), "%s/div_bd_audio_tmp_%d", td, (int)getpid());
#endif
    snprintf(dir_wav, sizeof(dir_wav), "%s/Wav", root);
    snprintf(dir_mus, sizeof(dir_mus), "%s/Wav/music", root);
    snprintf(dir_acts, sizeof(dir_acts), "%s/Acts", root);
    snprintf(dir_a1, sizeof(dir_a1), "%s/Acts/Act1", root);
    snprintf(dir_v, sizeof(dir_v), "%s/Acts/Act1/Voice", root);
    (void)div_mkdir(root);
    (void)div_mkdir(dir_wav);
    (void)div_mkdir(dir_mus);
    (void)div_mkdir(dir_acts);
    (void)div_mkdir(dir_a1);
    (void)div_mkdir(dir_v);

    uint8_t *w0 = NULL, *w1 = NULL, *vv = NULL;
    size_t s0 = 0, s1 = 0, sv = 0;
    make_sine_wav(&w0, &s0, 22050u, 2205u, 261.63);
    make_sine_wav(&w1, &s1, 22050u, 2205u, 329.63);
    make_sine_wav(&vv, &sv, 22050u, 1102u, 440.0);
    snprintf(p, sizeof(p), "%s/t0.wav", dir_mus); write_file_bytes(p, w0, s0);
    snprintf(p, sizeof(p), "%s/t1.wav", dir_mus); write_file_bytes(p, w1, s1);
    snprintf(p, sizeof(p), "%s/v1.wav", dir_v);   write_file_bytes(p, vv, sv);
    free(w0); free(w1); free(vv);

    div_live_audio_t bd = {0};
    CHECK(div_live_audio_init(&bd, root, true, true) == DIV_OK, "BD live audio init");
    CHECK(div_live_audio_bd_voice_count(&bd) == 1u, "BD Act1 Voice cue count == 1");
    CHECK(div_live_audio_select_track(&bd, 0u) == DIV_OK, "BD select track 0");
    CHECK(bd.music_track_index == 0u && bd.music_loaded, "BD track 0 loaded");
    div_live_audio_tick(&bd, 800u);
    CHECK(div_live_audio_select_track(&bd, 1u) == DIV_OK, "BD select track 1");
    CHECK(bd.music_track_index == 1u, "BD track 1 active");
    div_live_audio_tick(&bd, 800u);
    CHECK(div_live_audio_select_track(&bd, 0u) == DIV_OK, "BD switch back to track 0");
    CHECK(div_live_audio_select_track(&bd, 9u) == DIV_ERR_BOUNDS, "BD OOB track rejected");
    CHECK(bd.music_track_index == 0u, "BD failed switch keeps active track");
    div_live_audio_shutdown(&bd);

    snprintf(p, sizeof(p), "%s/t0.wav", dir_mus); (void)remove(p);
    snprintf(p, sizeof(p), "%s/t1.wav", dir_mus); (void)remove(p);
    snprintf(p, sizeof(p), "%s/v1.wav", dir_v);   (void)remove(p);
    (void)remove(dir_v); (void)remove(dir_a1); (void)remove(dir_acts);
    (void)remove(dir_mus); (void)remove(dir_wav); (void)remove(root);
}

static void test_mpeg1_stream_cursor_and_skip(void)
{
    /* Minimal valid MPEG-1 PS carrying 2 16x16 intra I-frames + sequence end. */
    static const uint8_t es[] = {
        /* Sequence header: 16x16, no custom quant */
        0x00,0x00,0x01,0xB3, 0x01,0x00,0x10,0x13, 0xFF,0xFF,0xE0,0x00,
        /* Picture 0 (I-frame) + Slice 1 (qs=8, 1 macroblock, 6 DC=0+EOB blocks) */
        0x00,0x00,0x01,0x00, 0x00,0x08,0xFF,0xF8,
        0x00,0x00,0x01,0x01, 0x43,0x94,0xA5,0x22,0x20,
        /* Picture 1 (I-frame) + Slice 1 */
        0x00,0x00,0x01,0x00, 0x00,0x48,0xFF,0xF8,
        0x00,0x00,0x01,0x01, 0x43,0x94,0xA5,0x22,0x20,
        /* Sequence end */
        0x00,0x00,0x01,0xB7
    };
    uint8_t ps[128] = {0};
    size_t z = 0;
    /* MPEG-1 Pack header (12 bytes) */
    ps[z++]=0; ps[z++]=0; ps[z++]=1; ps[z++]=0xBA;
    ps[z++]=0x21; ps[z++]=0; ps[z++]=1; ps[z++]=0; ps[z++]=1;
    ps[z++]=0x80; ps[z++]=0; ps[z++]=3;
    /* Video PES packet (no PTS/DTS, 0x0F stuffing sentinel = 1 byte) */
    ps[z++]=0; ps[z++]=0; ps[z++]=1; ps[z++]=0xE0;
    uint16_t pes_len = (uint16_t)(1u + sizeof(es));
    ps[z++] = (uint8_t)(pes_len >> 8); ps[z++] = (uint8_t)(pes_len & 0xFFu);
    ps[z++] = 0x0Fu;
    memcpy(ps + z, es, sizeof(es)); z += sizeof(es);
    /* Program end */
    ps[z++]=0; ps[z++]=0; ps[z++]=1; ps[z++]=0xB9;

    div_mpeg1_stream_t s;
    CHECK(div_mpeg1_stream_init(&s, ps, z) == DIV_OK, "mpeg1 stream init");
    div_mpeg1_video_frame_t f0 = {0}, f1 = {0}, f2 = {0};
    CHECK(div_mpeg1_stream_next_frame(&s, &f0) == DIV_OK && f0.width == 16u && f0.height == 16u && f0.rgba != NULL,
          "mpeg1 stream frame 0");
    CHECK(div_mpeg1_stream_next_frame(&s, &f1) == DIV_OK && f1.width == 16u && f1.height == 16u && f1.rgba != NULL,
          "mpeg1 stream frame 1 (drained)");
    CHECK(s.frames_emitted == 2u, "mpeg1 stream emitted 2 frames");
    CHECK(div_mpeg1_stream_next_frame(&s, &f2) == DIV_ERR_BOUNDS, "mpeg1 stream EOF");
    div_mpeg1_video_frame_free(&f0);
    div_mpeg1_video_frame_free(&f1);
    div_mpeg1_video_frame_free(&f2);
    div_mpeg1_stream_free(&s);

    /* Skip aborts stream cleanly with zero leaks. */
    CHECK(div_mpeg1_stream_init(&s, ps, z) == DIV_OK, "mpeg1 stream re-init for skip");
    CHECK(div_mpeg1_stream_next_frame(&s, &f0) == DIV_OK, "mpeg1 stream frame before skip");
    div_mpeg1_video_frame_free(&f0);
    div_mpeg1_stream_skip(&s);
    CHECK(div_mpeg1_stream_next_frame(&s, &f1) == DIV_ERR_BOUNDS, "mpeg1 stream skip stops playback");
    div_mpeg1_stream_free(&s);
}

int main(void) {
    test_mpeg1_and_mp2();
    test_bink_codec_configs();
    test_spatial_audio_and_voice_cmp();
    test_bd_track_switch_and_voice_scan();
    test_mpeg1_stream_cursor_and_skip();
    if (g_failures != 0) {
        fprintf(stderr, "test_l3_media_audio: %d failures\n", g_failures);
        return 1;
    }
    puts("test_l3_media_audio: PASS");
    return 0;
}
