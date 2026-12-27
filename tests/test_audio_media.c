#include "divinity/audio.h"
#include "divinity/media.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)

static void u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void u32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8u * i)); }
static void be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static size_t put_pts(uint8_t *p, uint8_t prefix, uint64_t pts) {
    p[0]=(uint8_t)(prefix|(((pts>>30)&7u)<<1)|1u); p[1]=(uint8_t)(pts>>22);
    p[2]=(uint8_t)((((pts>>15)&0x7fu)<<1)|1u); p[3]=(uint8_t)(pts>>7);
    p[4]=(uint8_t)(((pts&0x7fu)<<1)|1u); return 5;
}

static uint8_t wav[200000];
static uint8_t tone_wav_a[192044], tone_wav_b[192044];
static uint8_t tone_bytes[192000];
static int16_t tone_a[48000 * 2], tone_b[48000 * 2];
static size_t make_wav(uint16_t channels, uint16_t bits, uint16_t format, const uint8_t *samples, size_t n)
{
    size_t size = 44 + n;
    memset(wav, 0, sizeof(wav)); memcpy(wav, "RIFF", 4); u32(wav + 4, (uint32_t)(size - 8)); memcpy(wav + 8, "WAVEfmt ", 8);
    u32(wav + 16, 16); u16(wav + 20, format); u16(wav + 22, channels); u32(wav + 24, 48000);
    u32(wav + 28, 48000u * channels * bits / 8u); u16(wav + 32, (uint16_t)(channels * bits / 8u)); u16(wav + 34, bits);
    memcpy(wav + 36, "data", 4); u32(wav + 40, (uint32_t)n); memcpy(wav + 44, samples, n); return size;
}

static int audio_tests(void)
{
    static div_eax_dsp_t dsp;
    div_eax_params_t p;
    for (int i = 0; i < DIV_EAX_PRESET_COUNT; ++i) CHECK(div_eax_get_preset_params((div_eax_preset_t)i, &p) == DIV_OK && div_eax_preset_name((div_eax_preset_t)i)[0]);
    CHECK(div_eax_dsp_init(&dsp, 48000, DIV_EAX_CATACOMBS) == DIV_OK);
    CHECK(div_eax_dsp_set_preset(&dsp, DIV_EAX_FOREST_PLAINS, 300) == DIV_OK);
    float wave[64]; for (size_t i = 0; i < 64; ++i) wave[i] = 4.0f;
    div_audio_voice_desc_t v = {.pcm=wave,.frame_count=64,.sample_rate=48000,.gain=8,.pitch=1,.ref_dist=1,.max_dist=100,.rolloff=1,.looping=true};
    uint32_t vid;
    for (unsigned i = 0; i < 32; ++i) CHECK(div_eax_dsp_play_voice(&dsp, &v, &vid) == DIV_OK);
    float out[256]; div_eax_dsp_mix_stereo(&dsp, out, 128);
    for (size_t i = 0; i < 256; ++i) CHECK(isfinite(out[i]) && fabsf(out[i]) <= 0.99f);
    for (int i = -10000; i <= 10000; ++i) { float x = (float)i / 100.0f, y = div_audio_soft_limit(x); CHECK(isfinite(y) && fabsf(y) <= 0.99f); }
    CHECK(fabsf(div_audio_soft_limit(NAN)) <= .99f && fabsf(div_audio_soft_limit(INFINITY)) <= .99f);
    float pos[3] = {1,0,0}, vel[3] = {1000,0,0}; CHECK(div_audio_doppler_factor(&dsp.listener,pos,vel) >= .85f && div_audio_doppler_factor(&dsp.listener,pos,vel) <= 1.18f);

    div_occlusion_tile_t tiles[45] = {{0}}; for (unsigned y=0;y<5;y++) tiles[y*9+4].kind=DIV_OCC_TILE_WALL; tiles[2*9+4]=(div_occlusion_tile_t){DIV_OCC_TILE_DOOR,0};
    div_occlusion_map_t map; CHECK(div_occlusion_map_init(&map,tiles,9,5,1,32)==DIV_OK);
    float a[2]={1.5f,2.5f}, b[2]={7.5f,2.5f}; div_occlusion_result_t closed=div_occlusion_raycast(&map,a,b);
    div_occlusion_set_door_mask(&map,1); div_occlusion_result_t open=div_occlusion_raycast(&map,a,b);
    CHECK(closed.valid && closed.door_hits && closed.gain<open.gain && closed.lpf_hz<open.lpf_hz && closed.wet_send>open.wet_send && !open.occluded);
    div_occlusion_cache_t cache; static div_eax_dsp_t occlusion_dsp;
    CHECK(div_eax_dsp_init(&occlusion_dsp,48000,DIV_EAX_CATACOMBS)==DIV_OK);
    occlusion_dsp.listener.pos[0]=1.5f; occlusion_dsp.listener.pos[1]=2.5f;
    div_occlusion_cache_init(&cache); div_occlusion_set_door_mask(&map,0);
    div_audio_voice_desc_t voice={.pcm=wave,.frame_count=64,.sample_rate=48000,.gain=1,.pitch=1,.pos={7.5f,2.5f,0},.ref_dist=1,.max_dist=20,.rolloff=1,.looping=true};
    uint32_t voice_id; CHECK(div_eax_dsp_play_voice(&occlusion_dsp,&voice,&voice_id)==DIV_OK);
    div_occlusion_update_voices(&map,&cache,&occlusion_dsp,7); float cached=occlusion_dsp.voices[0].occlusion_gain_target;
    div_occlusion_set_door_mask(&map,1); div_occlusion_update_voices(&map,&cache,&occlusion_dsp,7);
    CHECK(occlusion_dsp.voices[0].occlusion_gain_target>cached);

    static div_eax_dsp_t closed_dsp, open_dsp;
    static float hf_pcm[4096], hf_out[2048];
    for (size_t i=0;i<4096;i++) hf_pcm[i]=0.5f*sinf(6.283185307179586f*6000.0f*(float)i/48000.0f);
    CHECK(div_eax_dsp_init(&closed_dsp,48000,DIV_EAX_CATACOMBS)==DIV_OK);
    CHECK(div_eax_dsp_init(&open_dsp,48000,DIV_EAX_CATACOMBS)==DIV_OK);
    div_audio_voice_desc_t hf_voice={.pcm=hf_pcm,.frame_count=4096,.sample_rate=48000,.gain=1,.pitch=1,.ref_dist=1,.max_dist=100,.rolloff=1,.looping=true};
    uint32_t closed_id, open_id;
    CHECK(div_eax_dsp_play_voice(&closed_dsp,&hf_voice,&closed_id)==DIV_OK);
    CHECK(div_eax_dsp_play_voice(&open_dsp,&hf_voice,&open_id)==DIV_OK);
    CHECK(div_eax_dsp_set_voice_occlusion(&closed_dsp,closed_id,&closed)==DIV_OK);
    CHECK(div_eax_dsp_set_voice_occlusion(&open_dsp,open_id,&open)==DIV_OK);
    div_eax_dsp_mix_stereo(&closed_dsp,hf_out,1024);
    div_eax_dsp_mix_stereo(&open_dsp,hf_out,1024);
    double closed_sq=0.0, open_sq=0.0;
    div_eax_dsp_mix_stereo(&closed_dsp,hf_out,1024);
    for(size_t i=0;i<2048;i++) closed_sq+=(double)hf_out[i]*hf_out[i];
    div_eax_dsp_mix_stereo(&open_dsp,hf_out,1024);
    for(size_t i=0;i<2048;i++) open_sq+=(double)hf_out[i]*hf_out[i];
    float closed_rms=(float)sqrt(closed_sq/2048.0), open_rms=(float)sqrt(open_sq/2048.0);
    CHECK(closed_rms<open_rms*.5f);

    div_openal_bridge_t bridge; CHECK(div_openal_bridge_init(&bridge,true)==DIV_OK && bridge.status.backend_name[0]); CHECK(div_openal_bridge_apply_eax(&bridge,&p)==DIV_OK); div_openal_bridge_shutdown(&bridge);

    const uint8_t s16m[]={0x00,0x40,0x00,0xc0}; size_t n=make_wav(1,16,1,s16m,sizeof(s16m)); div_wav_pcm_t pcm; int16_t decoded[16]; size_t frames;
    CHECK(div_wav_parse_header(wav,n,&pcm)==DIV_OK && div_wav_decode_i16_stereo(&pcm,decoded,8,&frames)==DIV_OK && frames==2 && decoded[0]==16384 && decoded[1]==16384 && decoded[2]==-16384);
    const uint8_t s8[]={0,255}; n=make_wav(1,8,1,s8,sizeof(s8)); CHECK(div_wav_parse_header(wav,n,&pcm)==DIV_OK && div_wav_decode_i16_stereo(&pcm,decoded,8,&frames)==DIV_OK && decoded[0]==-32768 && decoded[2]==32512);
    const uint8_t s24[]={0,0,0x40,0,0,0xc0}; n=make_wav(2,24,1,s24,sizeof(s24)); CHECK(div_wav_parse_header(wav,n,&pcm)==DIV_OK && div_wav_decode_i16_stereo(&pcm,decoded,8,&frames)==DIV_OK && decoded[0]==16384 && decoded[1]==-16384);
    const uint8_t s16s[]={1,0,2,0}; n=make_wav(2,16,1,s16s,sizeof(s16s)); CHECK(div_wav_parse_header(wav,n,&pcm)==DIV_OK && div_wav_decode_i16_stereo(&pcm,decoded,8,&frames)==DIV_OK && decoded[0]==1 && decoded[1]==2);
    wav[0]='X'; CHECK(div_wav_parse_header(wav,n,&pcm)!=DIV_OK); wav[0]='R'; u32(wav+4,UINT32_MAX); CHECK(div_wav_parse_header(wav,n,&pcm)!=DIV_OK);
    n=make_wav(1,16,1,s16m,sizeof(s16m)); u16(wav+32,9); CHECK(div_wav_parse_header(wav,n,&pcm)!=DIV_OK); u16(wav+32,2); u16(wav+20,3); CHECK(div_wav_parse_header(wav,n,&pcm)!=DIV_OK);
    uint8_t ogg[64]={0}; memcpy(ogg,"OggS",4); ogg[5]=0x02; ogg[26]=1; ogg[27]=30; memcpy(ogg+28,"\1vorbis",7); u32(ogg+40,44100); ogg[39]=2; ogg[56]=0xb8; ogg[57]=1; div_ogg_info_t oi;
    uint32_t ogg_crc=0; for(size_t i=0;i<58;i++){uint8_t byte=(i>=22&&i<26)?0:ogg[i]; ogg_crc^=(uint32_t)byte<<24; for(unsigned bit=0;bit<8;bit++) ogg_crc=(ogg_crc&0x80000000u)?(ogg_crc<<1)^0x04c11db7u:ogg_crc<<1;} u32(ogg+22,ogg_crc);
    CHECK(div_ogg_verify_header(ogg,58,&oi)==DIV_OK); ogg[0]='X'; CHECK(div_ogg_verify_header(ogg,58,&oi)!=DIV_OK);
    const div_music_cue_entry_t *cue=div_soundtrack_lookup_cue(DIV_CAMPAIGN_DD1,1,1); CHECK(cue && strstr(cue->pack_name,"DD_game_OST_MP3.zip"));
    cue=div_soundtrack_lookup_cue(DIV_CAMPAIGN_BD,1,1); CHECK(cue && strstr(cue->pack_name,"BG_ingame_soundtrack.zip"));

    for (size_t i=0;i<48000;i++) { tone_a[2*i]=tone_a[2*i+1]=(int16_t)(12000.0*sin(6.283185307179586*440.0*(double)i/48000.0)); tone_b[2*i]=tone_b[2*i+1]=(int16_t)(12000.0*sin(6.283185307179586*660.0*(double)i/48000.0)); }
    for(size_t i=0;i<48000;i++){u16(tone_bytes+i*4,(uint16_t)tone_a[2*i]);u16(tone_bytes+i*4+2,(uint16_t)tone_a[2*i+1]);} n=make_wav(2,16,1,tone_bytes,192000); memcpy(tone_wav_a,wav,n);
    for(size_t i=0;i<48000;i++){u16(tone_bytes+i*4,(uint16_t)tone_b[2*i]);u16(tone_bytes+i*4+2,(uint16_t)tone_b[2*i+1]);} n=make_wav(2,16,1,tone_bytes,192000); memcpy(tone_wav_b,wav,n);
    static div_soundtrack_mixer_t mixer; CHECK(div_soundtrack_init(&mixer,48000,300)==DIV_OK);
    CHECK(div_soundtrack_start_cue(&mixer,1,tone_wav_a,sizeof(tone_wav_a),tone_a,48000,.5f,true)==DIV_OK);
    CHECK(div_soundtrack_crossfade_to(&mixer,2,tone_wav_b,sizeof(tone_wav_b),tone_b,48000,.5f,true)==DIV_OK);
    float block[1024]; float prev_l=0,prev_r=0; for (unsigned k=0;k<29;k++) { div_soundtrack_render_f32_stereo(&mixer,block,512); for(size_t j=0;j<1024;j+=2){CHECK(isfinite(block[j])&&fabsf(block[j])<=.99f); CHECK(isfinite(block[j+1])&&fabsf(block[j+1])<=.99f); CHECK(fabsf(block[j]-prev_l)<.15f); CHECK(fabsf(block[j+1]-prev_r)<.15f);prev_l=block[j];prev_r=block[j+1];} }
    div_soundtrack_render_f32_stereo(&mixer,block,32); CHECK(!mixer.crossfading && mixer.current.cue_id==2);
    div_soundtrack_set_mastering(&mixer,DIV_MUSIC_MASTER_REMASTERED); div_soundtrack_render_f32_stereo(&mixer,block,512); for(size_t j=0;j<1024;j++) CHECK(isfinite(block[j])&&fabsf(block[j])<=.99f);
    CHECK(div_soundtrack_init(&mixer,48000,0)==DIV_OK); CHECK(div_soundtrack_start_cue(&mixer,1,tone_wav_a,sizeof(tone_wav_a),tone_a,48000,.2f,true)==DIV_OK);
    static div_eax_dsp_t long_dsp; CHECK(div_eax_dsp_init(&long_dsp,48000,DIV_EAX_CATACOMBS)==DIV_OK);
    CHECK(div_eax_dsp_play_voice(&long_dsp,&voice,&vid)==DIV_OK);
    for(unsigned k=0;k<6000;k++) { div_soundtrack_render_f32_stereo(&mixer,block,480); div_eax_dsp_mix_stereo(&long_dsp,block,480); }
    CHECK(div_soundtrack_underruns(&mixer)==0 && long_dsp.underrun_count==0 && long_dsp.peak_out<=.99f);
    return 0;
}

static int media_tests(void)
{
    uint8_t b[256]={0}; memcpy(b,"BIKi",4); u32(b+4,88); u32(b+8,3); u32(b+12,32); u32(b+16,3); u32(b+20,320); u32(b+24,200); u32(b+28,30); u32(b+32,1); u32(b+40,2);
    u32(b+44,100);u32(b+48,100);u16(b+52,22050);u16(b+54,0xe000);u16(b+56,44100);u16(b+58,0x7000);u32(b+60,1);u32(b+64,2);
    u32(b+68,85);u32(b+72,86);u32(b+76,89);u32(b+80,90); b[84]=1;b[86]=2;b[88]=3;
    div_bink_stream_t bs; CHECK(div_bink_open_memory(&bs,b,96)==DIV_OK); div_bink_frame_entry_t fe; CHECK(div_bink_get_frame_entry(&bs,0,&fe)==DIV_OK&&fe.is_keyframe&&fe.offset==84&&fe.size==2);
    const uint8_t *fp;size_t fs;CHECK(div_bink_read_frame(&bs,1,&fp,&fs)==DIV_OK&&fs==2);CHECK(div_bink_seek_keyframe(&bs,2)==DIV_OK&&bs.next_frame_index==2);
    div_bink_update_av_sync(&bs,100,150);CHECK(bs.sync.video_minus_audio_us==50);
    b[0]='X';CHECK(div_bink_open_memory(&bs,b,96)!=DIV_OK);b[0]='B';u32(b+16,2);CHECK(div_bink_open_memory(&bs,b,96)!=DIV_OK);u32(b+16,3);
    u32(b+76,300);CHECK(div_bink_open_memory(&bs,b,96)!=DIV_OK);u32(b+76,89);
    u32(b+40,2); u32(b+68,85);u32(b+72,108);u32(b+76,113);u32(b+80,116);
    u32(b+84,4);b[88]=0xA1;b[89]=0xA2;b[90]=0xA3;b[91]=0xA4;
    u32(b+92,4);b[96]=0xB1;b[97]=0xB2;b[98]=0xB3;b[99]=0xB4;
    b[100]=0xC1;b[101]=0xC2;b[102]=0xC3;b[103]=0xC4;b[104]=0xC5;b[105]=0xC6;b[106]=0xC7;b[107]=0xC8;
    b[108]=0xD1;b[109]=0xD2;b[110]=0xD3;b[111]=0xD4;b[112]=0xE1;b[113]=0xE2;b[114]=0xE3;b[115]=0xE4; u32(b+4,108); u32(b+16,3); CHECK(div_bink_open_memory(&bs,b,116)==DIV_OK);
    CHECK(div_bink_enqueue_next(&bs)==DIV_OK); div_bink_packet_t bp;
    CHECK(div_bink_dequeue_packet(&bs,&bp)&&!bp.is_audio&&bp.size==8);
    CHECK(div_bink_dequeue_packet(&bs,&bp)&&bp.is_audio&&bp.audio_track_index==0&&!bp.skipped_unsupported&&bp.size==4);
    CHECK(div_bink_dequeue_packet(&bs,&bp)&&bp.is_audio&&bp.audio_track_index==1&&!bp.skipped_unsupported&&bp.size==4);
    u32(b+40,DIV_BINK_MAX_AUDIO_TRACKS+1u); CHECK(div_bink_open_memory(&bs,b,116)!=DIV_OK); u32(b+40,2);
    u32(b+76,200000); CHECK(div_bink_open_memory(&bs,b,116)!=DIV_OK); u32(b+76,113);

    uint8_t ps[128]={0}; size_t z=0;
    ps[z++]=0;ps[z++]=0;ps[z++]=1;ps[z++]=0xba;ps[z++]=0x21;ps[z++]=0;ps[z++]=1;ps[z++]=0;ps[z++]=1;ps[z++]=0x80;ps[z++]=0;ps[z++]=3;
    ps[z++]=0;ps[z++]=0;ps[z++]=1;ps[z++]=0xbb;be16(ps+z,6);z+=2;ps[z]=0x80;ps[z+1]=0;ps[z+2]=0x03;ps[z+3]=0x04;ps[z+4]=0x21;ps[z+5]=0xff;z+=6;
    ps[z++]=0;ps[z++]=0;ps[z++]=1;ps[z++]=0xe0;be16(ps+z,14);z+=2;z+=put_pts(ps+z,0x30,90000);z+=put_pts(ps+z,0x10,89900);memcpy(ps+z,"VID!",4);z+=4;
    ps[z++]=0;ps[z++]=0;ps[z++]=1;ps[z++]=0xc0;be16(ps+z,9);z+=2;z+=put_pts(ps+z,0x20,45000);memcpy(ps+z,"AUD!",4);z+=4;
    ps[z++]=0;ps[z++]=0;ps[z++]=1;ps[z++]=0xbe;be16(ps+z,2);z+=2;ps[z++]=0;ps[z++]=0;
    ps[z++]=0;ps[z++]=0;ps[z++]=1;ps[z++]=0xb9;
    div_mpeg1_demuxer_t demux; CHECK(div_mpeg1_init_memory(&demux,ps,z)==DIV_OK&&div_mpeg1_demux_all(&demux)==DIV_OK&&demux.at_end);
    div_mpeg1_packet_t mp; CHECK(div_mpeg1_dequeue_video(&demux,&mp)&&mp.has_pts&&mp.has_dts&&mp.pts_90khz==90000&&mp.dts_90khz==89900&&mp.size==4&&mp.stream_id==0xe0);
    CHECK(div_mpeg1_dequeue_audio(&demux,&mp)&&mp.has_pts&&!mp.has_dts&&mp.pts_90khz==45000&&mp.size==4&&mp.stream_id==0xc0);
    CHECK(!div_mpeg1_dequeue_video(&demux,&mp)&&!div_mpeg1_dequeue_audio(&demux,&mp));
    uint8_t bad[128]; memcpy(bad,ps,z); bad[2]=2; CHECK(div_mpeg1_init_memory(&demux,bad,z)==DIV_OK&&div_mpeg1_demux_all(&demux)!=DIV_OK);
    memcpy(bad,ps,z); bad[11]&=(uint8_t)~1u; CHECK(div_mpeg1_init_memory(&demux,bad,z)==DIV_OK&&div_mpeg1_demux_all(&demux)!=DIV_OK);
    CHECK(div_mpeg1_init_memory(&demux,ps,8)==DIV_OK&&div_mpeg1_demux_all(&demux)!=DIV_OK);
    size_t pes=24; memcpy(bad,ps,z); bad[pes+4]=0;bad[pes+5]=30;CHECK(div_mpeg1_init_memory(&demux,bad,z)==DIV_OK&&div_mpeg1_demux_all(&demux)!=DIV_OK);
    memcpy(bad,ps,z); bad[24 + 6 + 4]&=(uint8_t)~1u; CHECK(div_mpeg1_init_memory(&demux,bad,z)==DIV_OK&&div_mpeg1_demux_all(&demux)!=DIV_OK);

    const char *names[]={"intro.mpg","Act2.mpg","Act3.mpg","Act4.mpg","outro.mpg"};for(size_t i=0;i<5;i++)CHECK(div_mpeg1_cutscene_name_valid(names[i]));CHECK(div_mpeg1_cutscene_name_valid("folder/act2.MPG")&&!div_mpeg1_cutscene_name_valid("bad.mpg"));
    return 0;
}

int main(void)
{
    if (audio_tests()) return 1;
    if (media_tests()) return 1;
    puts("ALL AUDIO & MEDIA TESTS PASSED"); return 0;
}
