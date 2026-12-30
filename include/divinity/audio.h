#ifndef DIVINITY_AUDIO_H
#define DIVINITY_AUDIO_H

#include "divinity/abi.h"
#include "divinity/formats.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_AUDIO_MAX_VOICES 32u
#define DIV_EAX_FDN_LINES 4u
#define DIV_EAX_MAX_DELAY_SAMPLES 8192u
#define DIV_EAX_EARLY_BUF_SAMPLES 8192u

typedef enum {
    DIV_EAX_CATACOMBS,
    DIV_EAX_ALEROTH_HALL,
    DIV_EAX_DWARVEN_HALLS,
    DIV_EAX_FOREST_PLAINS,
    DIV_EAX_DARK_FOREST,
    DIV_EAX_TAVERN,
    DIV_EAX_VERDISTIS_SEWERS,
    DIV_EAX_IMP_CITADEL,
    DIV_EAX_BATTLEFIELDS,
    DIV_EAX_PRESET_COUNT = 9
} div_eax_preset_t;

typedef struct {
    float decay_sec;
    float early_reflection;
    float hf_damping;
    float wet_send;
    float room_gain;
    float pre_delay_ms;
    float diffusion;
} div_eax_params_t;

typedef struct {
    float pos[3];
    float vel[3];
    float forward[3];
    float up[3];
} div_audio_listener_t;

typedef struct {
    const float *pcm; /* Mono source frames borrowed for the voice lifetime. */
    size_t frame_count;
    uint32_t sample_rate;
    uint32_t priority;
    float gain;
    float pitch;
    float pos[3];
    float vel[3];
    float ref_dist;
    float max_dist;
    float rolloff;
    uint16_t cue_id;
    bool looping;
} div_audio_voice_desc_t;

typedef struct {
    div_audio_voice_desc_t desc;
    bool active;
    uint32_t id;
    double playback_pos;
    float doppler;
    float attenuation;
    float occlusion_gain;
    float occlusion_gain_target;
    float occlusion_lpf_hz;
    float occlusion_lpf_hz_target;
    float occlusion_wet_send;
    float occlusion_wet_send_target;
    float lpf_state;
    uint64_t last_ray_tick;
    double aa_ic1[6];
    double aa_ic2[6];
    double aa_prev_sample;
    double aa_curr_sample;
    size_t aa_index;
    uint32_t aa_tail_frames;
    bool aa_primed;
    double aa_blend;
    bool aa_tail_active;
} div_audio_voice_t;

typedef struct {
    uint32_t sample_rate;
    div_eax_preset_t current_preset;
    div_eax_preset_t target_preset;
    div_eax_params_t blended_params;
    div_eax_params_t crossfade_start_params;
    size_t crossfade_total_frames;
    size_t crossfade_pos_frames;
    float preset_weights[DIV_EAX_PRESET_COUNT];
    float preset_start_weights[DIV_EAX_PRESET_COUNT];
    float fdn_delay[DIV_EAX_FDN_LINES][DIV_EAX_MAX_DELAY_SAMPLES];
    float early_buffer[DIV_EAX_EARLY_BUF_SAMPLES];
    size_t fdn_write_indices[DIV_EAX_FDN_LINES];
    size_t early_write_index;
    float damping_state[DIV_EAX_FDN_LINES];
    float dc_input_state[DIV_EAX_FDN_LINES];
    float dc_output_state[DIV_EAX_FDN_LINES];
    div_audio_voice_t voices[DIV_AUDIO_MAX_VOICES];
    uint32_t next_voice_id;
    div_audio_listener_t listener;
    float peak_out;
    uint64_t clip_count;
    uint64_t underrun_count;
} div_eax_dsp_t;

enum {
    DIV_OCC_TILE_OPEN = 0,
    DIV_OCC_TILE_WALL = 1,
    DIV_OCC_TILE_DOOR = 2
};

typedef struct {
    uint8_t kind;
    uint8_t door_index;
} div_occlusion_tile_t;

typedef struct {
    const div_occlusion_tile_t *tiles; /* Borrowed row-major array. */
    uint32_t width;
    uint32_t height;
    float tile_size;
    uint32_t door_open_mask;
    uint32_t cache_version;
    uint32_t max_rays_per_tick;
    uint64_t instance_id;
} div_occlusion_map_t;

typedef struct {
    float gain;
    float lpf_hz;
    float wet_send;
    uint32_t wall_hits;
    uint32_t door_hits;
    bool occluded;
    bool valid;
} div_occlusion_result_t;

typedef struct {
    uint32_t voice_id;
    uint32_t map_version;
    uint32_t listener_tile[2];
    uint32_t voice_tile[2];
    div_occlusion_result_t result;
    float listener_pos[2];
    float voice_pos[2];
} div_occlusion_cache_entry_t;

typedef struct {
    div_occlusion_cache_entry_t entries[DIV_AUDIO_MAX_VOICES];
    const div_occlusion_map_t *map_ptr;
    uint64_t map_instance_id;
    const div_occlusion_tile_t *tiles_ptr;
    uint32_t map_width;
    uint32_t map_height;
    float map_tile_size;
    uint32_t door_mask_stamp;
    uint64_t last_tick;
    uint32_t rays_used_last_tick;
    bool has_tick;
} div_occlusion_cache_t;

typedef struct {
    bool library_loaded;
    bool device_opened;
    bool efx_available;
    bool hrtf_available;
    bool fallback_active;
    uint32_t active_source_count;
    char backend_name[64];
} div_openal_status_t;

typedef struct {
    void *lib_handle;
    void *device;
    void *context;
    void *aux_slot;
    void *effect;
    div_openal_status_t status;
} div_openal_bridge_t;

typedef enum {
    DIV_SFX_FOOTSTEP = 0, DIV_SFX_UI_CLICK, DIV_SFX_MELEE_SWING,
    DIV_SFX_MELEE_HIT, DIV_SFX_SPELL_CAST, DIV_SFX_FIREBALL, DIV_SFX_HEAL,
    DIV_SFX_LEVEL_UP, DIV_SFX_DOOR, DIV_SFX_CHEST, DIV_SFX_PICKUP,
    DIV_SFX_GOLD, DIV_SFX_POTION, DIV_SFX_BOW, DIV_SFX_ENEMY_DIE,
    DIV_SFX_HERO_HURT, DIV_SFX_COUNT
} div_sfx_event_t;
#define DIV_LIVE_AUDIO_SFX_CACHE 24u
typedef struct {
    int32_t event_id;
    float *pcm;
    uint32_t frames;
    uint64_t last_used;
    uint32_t voice_id;
} div_sfx_cache_entry_t;
#define DIV_LIVE_AUDIO_MAX_SFX 8u
#define DIV_LIVE_AUDIO_PATH_CAP 4096u
typedef struct {
    div_eax_dsp_t dsp;
    div_openal_bridge_t oal;
    float *music_pcm;
    uint32_t music_frames;
    float *combat_music_pcm;
    uint32_t combat_music_frames;
    float *ambient_pcm;
    uint32_t ambient_frames;
    float *sfx_pcm[DIV_LIVE_AUDIO_MAX_SFX];
    uint32_t sfx_frames[DIV_LIVE_AUDIO_MAX_SFX];
    float *voice_pcm;
    uint32_t voice_frames;
    uint32_t active_voice_id;
    uint32_t last_voice_cue_id;
    uint32_t music_voice_id;
    uint32_t combat_voice_id;
    uint32_t music_track_index;
    float music_fade_t;
    div_eax_preset_t active_reverb_preset;
    int32_t last_spatial_tx;
    int32_t last_spatial_ty;
    bool last_in_combat;
    bool spatial_initialized;
    div_music_table_t music_table;
    div_reverbs_t reverbs;
    div_reverb_region_list_t reverb_regions;
    div_cmp_archive_t voice_archive;
    uint8_t *voice_blob;
    size_t voice_blob_size;
    char voice_cmp_path[DIV_LIVE_AUDIO_PATH_CAP];
    bool voice_index_loaded;
    uint32_t oal_source;
    uint32_t oal_buffers[4];
    bool oal_streaming;
    void *alsa_lib;
    void *alsa_pcm;
    long (*alsa_writei)(void *, const void *, unsigned long);
    int (*alsa_prepare)(void *);
    int (*alsa_close)(void *);
    bool alsa_streaming;
    bool music_loaded;
    bool sfx_loaded;
    bool muted;
    bool initialized;
    float music_vol;
    float sfx_vol;
    div_cmp_archive_t sound_archive;
    char sound_cmp_path[DIV_LIVE_AUDIO_PATH_CAP];
    bool sound_index_loaded;
    char data_root[512];
    bool is_bd;
    uint32_t bd_voice_count;
    uint64_t frames_mixed;
    double rms_accum;
    uint64_t rms_samples;
    double peak_rms;
    div_sfx_cache_entry_t sfx_cache[DIV_LIVE_AUDIO_SFX_CACHE];
    uint64_t sfx_cache_clock;
    int32_t sfx_event_indices[DIV_SFX_COUNT];
    char sfx_event_paths[DIV_SFX_COUNT][256];
    uint32_t dd1_music_entries[64];
    uint32_t dd1_music_count;
    uint32_t loaded_music_track_index;
    uint32_t active_bd_voice_act;
    char last_voice_cue_name[64];

} div_live_audio_t;

div_status_t div_live_audio_decode_wav(const uint8_t *data, size_t len, float **out_mono_48k, uint32_t *out_frames);
div_status_t div_live_audio_decode_ogg(const uint8_t *data, size_t len, float **out_mono_48k, uint32_t *out_frames);
div_status_t div_live_audio_init(div_live_audio_t *audio, const char *data_dir, bool is_bd, bool headless);
void div_live_audio_play_event(div_live_audio_t *audio, div_sfx_event_t ev, float gain);
void div_live_audio_update_zone_ex(div_live_audio_t *audio, const char *zone_name, bool is_indoor, int32_t tile_x, int32_t tile_y, bool in_combat);
div_status_t div_live_audio_load_bd_act_voice(div_live_audio_t *audio, uint32_t act);
void div_live_audio_play_sfx(div_live_audio_t *audio, uint32_t sfx_slot, float gain);
void div_live_audio_set_volumes(div_live_audio_t *audio, uint8_t music_vol_pct, uint8_t sfx_vol_pct);
void div_live_audio_update_spatial(div_live_audio_t *audio, int32_t tile_x, int32_t tile_y, bool in_combat);
void div_live_audio_update_zone(div_live_audio_t *audio, const char *zone_name, int32_t tile_x, int32_t tile_y, bool in_combat);
div_status_t div_live_audio_play_sound_cue(div_live_audio_t *audio, uint32_t cue_id, float gain);
div_status_t div_live_audio_play_voice_cue(div_live_audio_t *audio, uint32_t voice_cue_id);
div_status_t div_live_audio_play_voice_name(div_live_audio_t *audio, const char *cue_name);
div_status_t div_live_audio_select_track(div_live_audio_t *audio, uint32_t track_idx);
uint32_t div_live_audio_bd_voice_count(const div_live_audio_t *audio);
void div_live_audio_push_pcm_s16(div_live_audio_t *audio, const int16_t *pcm, size_t frames, uint32_t sample_rate, uint32_t channels);
void div_live_audio_tick(div_live_audio_t *audio, uint32_t frames);
void div_live_audio_set_muted(div_live_audio_t *audio, bool muted);
void div_live_audio_shutdown(div_live_audio_t *audio);


typedef enum {
    DIV_MUSIC_MASTER_CLASSIC = 0,
    DIV_MUSIC_MASTER_REMASTERED = 1
} div_music_mastering_mode_t;

typedef struct {
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bits_per_sample;
    size_t frame_count;
    size_t data_offset;
    size_t data_size;
    const uint8_t *pcm_bytes;
    bool is_valid;
} div_wav_pcm_t;

typedef struct {
    uint32_t serial_number;
    uint8_t version;
    uint8_t channels;
    uint32_t sample_rate;
    bool is_vorbis;
    bool is_valid;
} div_ogg_info_t;

typedef struct {
    /* A null callback disables Vorbis decoding. Capacity is in stereo frames. */
    div_status_t (*decode_i16_stereo)(const uint8_t *data, size_t data_size,
                                      int16_t *out_pcm, size_t frame_capacity,
                                      size_t *out_frames, uint32_t *out_sample_rate);
} div_vorbis_hook_t;

typedef struct {
    uint16_t cue_id;
    const char *pack_name;
    const char *entry_name;
} div_music_cue_entry_t;

typedef struct {
    const int16_t *pcm_stereo;
    size_t frame_count;
    size_t frame_pos;
    uint32_t sample_rate;
    uint16_t cue_id;
    float gain;
    bool active;
    bool looping;
} div_music_slot_t;

typedef struct {
    uint32_t sample_rate;
    div_music_mastering_mode_t mastering;
    uint32_t crossfade_ms;
    div_music_slot_t current;
    div_music_slot_t incoming;
    size_t crossfade_total_frames;
    size_t crossfade_pos_frames;
    bool crossfading;
    float master_gain;
    uint64_t underrun_count;
    float peak_out;
    float eq_low_state[2];
    float eq_high_state[2];
    div_vorbis_hook_t vorbis_hook;
    div_vorbis_hook_t mp3_hook;
    float current_fade_start_weight;
    div_music_slot_t retiring[4];
    size_t retiring_pos[4];
    size_t retiring_total[4];
    float retiring_start_gain[4];
} div_soundtrack_mixer_t;

div_status_t div_eax_get_preset_params(div_eax_preset_t preset,
                                       div_eax_params_t *out_params);
const char *div_eax_preset_name(div_eax_preset_t preset);
div_status_t div_eax_dsp_init(div_eax_dsp_t *dsp, uint32_t sample_rate,
                              div_eax_preset_t preset);
div_status_t div_eax_dsp_set_preset(div_eax_dsp_t *dsp, div_eax_preset_t preset,
                                    uint32_t crossfade_ms);
void div_eax_dsp_set_listener(div_eax_dsp_t *dsp,
                              const div_audio_listener_t *listener);
div_status_t div_eax_dsp_play_voice(div_eax_dsp_t *dsp,
                                    const div_audio_voice_desc_t *desc,
                                    uint32_t *out_voice_id);
div_status_t div_eax_dsp_stop_voice(div_eax_dsp_t *dsp, uint32_t voice_id);
div_status_t div_eax_dsp_set_voice_occlusion(div_eax_dsp_t *dsp, uint32_t voice_id,
                                            const div_occlusion_result_t *result);
float div_audio_soft_limit(float sample);
float div_audio_doppler_factor(const div_audio_listener_t *listener,
                                const float source_pos[3], const float source_vel[3]);
/* Writes two interleaved samples per frame using only caller-owned storage. */
void div_eax_dsp_mix_stereo(div_eax_dsp_t *dsp, float *out_stereo, size_t frame_count);

div_status_t div_occlusion_map_init(div_occlusion_map_t *map,
                                     const div_occlusion_tile_t *tiles,
                                     uint32_t width, uint32_t height, float tile_size,
                                     uint32_t max_rays_per_tick);
void div_occlusion_set_door_mask(div_occlusion_map_t *map, uint32_t door_open_mask);
void div_occlusion_cache_init(div_occlusion_cache_t *cache);
/* Positions use map-plane world coordinates. */
div_occlusion_result_t div_occlusion_raycast(const div_occlusion_map_t *map,
                                              const float from[2], const float to[2]);
void div_occlusion_update_voices(const div_occlusion_map_t *map,
                                 div_occlusion_cache_t *cache, div_eax_dsp_t *dsp,
                                 uint64_t tick);

div_status_t div_openal_bridge_init(div_openal_bridge_t *bridge, bool request_hrtf);
void div_openal_bridge_shutdown(div_openal_bridge_t *bridge);
div_status_t div_openal_bridge_apply_eax(div_openal_bridge_t *bridge,
                                         const div_eax_params_t *params);
div_openal_status_t div_openal_bridge_get_status(const div_openal_bridge_t *bridge);

/* The parsed PCM view borrows the input bytes. */
div_status_t div_wav_parse_header(const uint8_t *data, size_t data_size,
                                  div_wav_pcm_t *out_pcm);
div_status_t div_wav_decode_i16_stereo(const div_wav_pcm_t *pcm,
                                       int16_t *out_stereo, size_t frame_capacity,
                                       size_t *out_frames);
div_status_t div_ogg_verify_header(const uint8_t *data, size_t data_size,
                                   div_ogg_info_t *out_info);
const div_music_cue_entry_t *div_soundtrack_lookup_cue(div_campaign_id_t campaign,
                                                       uint32_t act, uint16_t cue_id);
div_status_t div_soundtrack_init(div_soundtrack_mixer_t *mixer, uint32_t sample_rate,
                                 uint32_t crossfade_ms);
void div_soundtrack_set_mastering(div_soundtrack_mixer_t *mixer,
                                  div_music_mastering_mode_t mastering);
void div_soundtrack_set_vorbis_hook(div_soundtrack_mixer_t *mixer,
                                    div_vorbis_hook_t hook);
void div_soundtrack_set_mp3_hook(div_soundtrack_mixer_t *mixer,
                                 div_vorbis_hook_t hook);
/* Decode a WAV or hooked Vorbis cue at the mixer rate into caller-owned PCM.
 * The buffer must remain available until its slot stops playing. */
div_status_t div_soundtrack_start_cue(div_soundtrack_mixer_t *mixer, uint16_t cue_id,
                                      const uint8_t *data, size_t data_size,
                                      int16_t *pcm_stereo, size_t frame_capacity,
                                      float gain, bool looping);
div_status_t div_soundtrack_crossfade_to(div_soundtrack_mixer_t *mixer, uint16_t cue_id,
                                         const uint8_t *data, size_t data_size,
                                         int16_t *pcm_stereo, size_t frame_capacity,
                                         float gain, bool looping);
void div_soundtrack_render_i16_stereo(div_soundtrack_mixer_t *mixer,
                                      int16_t *out_stereo, size_t frame_count);
void div_soundtrack_render_f32_stereo(div_soundtrack_mixer_t *mixer,
                                      float *out_stereo, size_t frame_count);
uint64_t div_soundtrack_underruns(const div_soundtrack_mixer_t *mixer);

#ifdef __cplusplus
}
#endif

#endif
