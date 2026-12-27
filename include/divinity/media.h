#ifndef DIVINITY_MEDIA_H
#define DIVINITY_MEDIA_H

#include "divinity/abi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_BINK_MAX_AUDIO_TRACKS 16u
#define DIV_BINK_MAX_FRAMES 1048576u
#define DIV_BINK_QUEUE_CAP 32u
#define DIV_BINK_AUD_FLAG_STEREO 0x2000u
#define DIV_BINK_AUD_FLAG_DCT 0x1000u

#define DIV_MPEG1_QUEUE_CAP 64u
#define DIV_MPEG1_PACK_START 0x000001BAu
#define DIV_MPEG1_SYS_HDR_START 0x000001BBu
#define DIV_MPEG1_END_CODE 0x000001B9u

typedef struct {
    uint32_t max_in_buf;
    uint16_t sample_rate;
    uint16_t flags;
    uint32_t track_id;
    uint8_t channels;
    bool uses_dct;
    bool supported;
} div_bink_audio_track_t;

typedef struct {
    char signature[4]; /* Four file bytes, including the BIKi or BIKf revision. */
    char revision;
    uint32_t file_size_field;
    uint64_t total_file_size;
    uint32_t frame_count;
    uint32_t max_frame_size;
    uint32_t frame_count_dup;
    uint32_t width;
    uint32_t height;
    uint32_t fps_num;
    uint32_t fps_den;
    uint32_t video_flags;
    uint32_t audio_track_count;
    div_bink_audio_track_t audio_tracks[DIV_BINK_MAX_AUDIO_TRACKS];
    size_t index_table_offset;
    bool video_supported;
} div_bink_header_t;

typedef struct {
    uint32_t offset;
    uint32_t size;
    bool is_keyframe;
} div_bink_frame_entry_t;

typedef struct {
    uint32_t frame_index;
    uint32_t offset;
    uint32_t size;
    uint64_t pts_us;
    bool is_keyframe;
    bool is_audio;
    uint8_t audio_track_index;
    bool skipped_unsupported;
} div_bink_packet_t;

typedef struct {
    div_bink_packet_t packets[DIV_BINK_QUEUE_CAP];
    size_t head;
    size_t count;
} div_bink_queue_t;

typedef struct {
    uint64_t audio_clock_us;
    uint64_t video_pts_us;
    int64_t video_minus_audio_us;
} div_bink_av_sync_t;

typedef struct {
    div_bink_header_t header;
    const uint8_t *data;
    size_t data_size;
    uint32_t next_frame_index;
    div_bink_queue_t queue;
    div_bink_av_sync_t sync;
    uint32_t skipped_frames;
} div_bink_stream_t;

/* Stream data is borrowed. Packet and frame offsets are relative to its start. */
div_status_t div_bink_open_memory(div_bink_stream_t *stream,
                                  const uint8_t *data, size_t data_size);
div_status_t div_bink_get_frame_entry(const div_bink_stream_t *stream,
                                      uint32_t frame_index,
                                      div_bink_frame_entry_t *out_entry);
/* Return a borrowed view of the complete indexed frame. */
div_status_t div_bink_read_frame(const div_bink_stream_t *stream, uint32_t frame_index,
                                 const uint8_t **out_data, size_t *out_size);
/* Set the cursor to the keyframe at or before frame_index and clear the queue. */
div_status_t div_bink_seek_keyframe(div_bink_stream_t *stream, uint32_t frame_index);
/* Enqueue all packets for one frame. A full queue leaves the cursor unchanged. */
div_status_t div_bink_enqueue_next(div_bink_stream_t *stream);
bool div_bink_dequeue_packet(div_bink_stream_t *stream, div_bink_packet_t *out_packet);
void div_bink_update_av_sync(div_bink_stream_t *stream, uint64_t audio_clock_us,
                             uint64_t video_pts_us);

typedef enum {
    DIV_MPEG1_STREAM_OTHER = 0,
    DIV_MPEG1_STREAM_VIDEO,
    DIV_MPEG1_STREAM_AUDIO
} div_mpeg1_stream_kind_t;

typedef struct {
    div_mpeg1_stream_kind_t kind;
    uint8_t stream_id;
    size_t offset; /* Payload offset from the start of the input. */
    size_t size;
    uint64_t pts_90khz;
    uint64_t dts_90khz;
    bool has_pts;
    bool has_dts;
} div_mpeg1_packet_t;

typedef struct {
    div_mpeg1_packet_t packets[DIV_MPEG1_QUEUE_CAP];
    size_t head;
    size_t count;
} div_mpeg1_queue_t;

typedef struct {
    const uint8_t *data;
    size_t data_size;
    size_t cursor;
    div_mpeg1_queue_t video_queue;
    div_mpeg1_queue_t audio_queue;
    bool at_end;
} div_mpeg1_demuxer_t;

/* Input storage must remain available while the demuxer and its packets are used. */
div_status_t div_mpeg1_init_memory(div_mpeg1_demuxer_t *demuxer,
                                   const uint8_t *data, size_t data_size);
/* Process one packet or header. On queue backpressure, drain and retry. */
div_status_t div_mpeg1_step(div_mpeg1_demuxer_t *demuxer);
/* Run until at_end, backpressure, or a parse error. */
div_status_t div_mpeg1_demux_all(div_mpeg1_demuxer_t *demuxer);
bool div_mpeg1_dequeue_video(div_mpeg1_demuxer_t *demuxer, div_mpeg1_packet_t *out_packet);
bool div_mpeg1_dequeue_audio(div_mpeg1_demuxer_t *demuxer, div_mpeg1_packet_t *out_packet);
bool div_mpeg1_cutscene_name_valid(const char *name);

typedef struct {
    uint32_t width;
    uint32_t height;
    uint8_t *rgba;
    size_t rgba_size;
    uint32_t picture_type;
    uint32_t frame_index;
} div_mpeg1_video_frame_t;

div_status_t div_mpeg1_video_decode_es_iframe(const uint8_t *es_data, size_t es_size,
                                              div_mpeg1_video_frame_t *out_frame);
div_status_t div_mpeg1_video_decode_first_iframe(const uint8_t *ps_data, size_t ps_size,
                                                 div_mpeg1_video_frame_t *out_frame);
/* Decode the first visually non-black I-frame for cutscene preview extraction,
 * falling back to the first valid I-frame if all decoded I-frames are dark. */
div_status_t div_mpeg1_video_decode_preview_iframe(const uint8_t *ps_data, size_t ps_size,
                                                  div_mpeg1_video_frame_t *out_frame);
void div_mpeg1_video_frame_free(div_mpeg1_video_frame_t *frame);

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t fps_num;
    uint32_t fps_den;
    uint8_t intra_q[64];
    uint8_t non_intra_q[64];
    uint8_t *ref_fwd_y, *ref_fwd_cb, *ref_fwd_cr;
    uint8_t *ref_bwd_y, *ref_bwd_cb, *ref_bwd_cr;
    uint8_t *cur_y, *cur_cb, *cur_cr;
    size_t mw, mh, ys, cs, yn, cn;
    bool initialized;
    bool has_fwd;
    bool has_bwd;
    bool has_pending_bwd;
    uint32_t pending_bwd_type;
    uint32_t decoded_count;
    double idct_c[8][8];
} div_mpeg1_video_decoder_t;

void div_mpeg1_video_decoder_init(div_mpeg1_video_decoder_t *dec);
void div_mpeg1_video_decoder_free(div_mpeg1_video_decoder_t *dec);
void div_mpeg1_video_decoder_flush_refs(div_mpeg1_video_decoder_t *dec);
div_status_t div_mpeg1_video_decode_seq_header(div_mpeg1_video_decoder_t *dec,
                                               const uint8_t *es_data, size_t es_size);
div_status_t div_mpeg1_video_decode_es_picture(div_mpeg1_video_decoder_t *dec,
                                               const uint8_t *pic_es, size_t pic_size,
                                               div_mpeg1_video_frame_t *out_frame,
                                               bool *out_has_frame);
div_status_t div_mpeg1_video_decoder_drain(div_mpeg1_video_decoder_t *dec,
                                           div_mpeg1_video_frame_t *out_frame,
                                           bool *out_has_frame);
div_status_t div_mpeg1_video_decode_ps_frame_n(const uint8_t *ps_data, size_t ps_size,
                                               uint32_t target_frame,
                                               div_mpeg1_video_frame_t *out_frame);

typedef struct {
    div_mpeg1_demuxer_t demux;
    div_mpeg1_video_decoder_t dec;
    const uint8_t *ps_data;
    size_t ps_size;
    uint8_t *es;
    size_t es_len;
    size_t es_cap;
    uint32_t frames_emitted;
    bool initialized;
    bool finished;
    bool skipped;
    bool drained;
} div_mpeg1_stream_t;

div_status_t div_mpeg1_stream_init(div_mpeg1_stream_t *stream,
                                   const uint8_t *ps_data, size_t ps_size);
div_status_t div_mpeg1_stream_next_frame(div_mpeg1_stream_t *stream,
                                         div_mpeg1_video_frame_t *out_frame);
void div_mpeg1_stream_skip(div_mpeg1_stream_t *stream);
void div_mpeg1_stream_free(div_mpeg1_stream_t *stream);

typedef struct {
    uint32_t sample_rate;
    uint32_t bitrate_kbps;
    uint32_t channels;
    double synth_buf[2][1024];
    double proto_win[512];
    double synth_cos[32][64];
    uint32_t synth_pos[2];
    uint64_t frames_decoded;
    bool initialized;
} div_mp2_decoder_t;

void div_mp2_decoder_init(div_mp2_decoder_t *dec);
div_status_t div_mp2_decode_frame(div_mp2_decoder_t *dec, const uint8_t *data, size_t len,
                                  size_t *out_consumed, int16_t *out_pcm,
                                  size_t max_frames, size_t *out_frames);
div_status_t div_mp2_decode_ps_audio(const uint8_t *ps_data, size_t ps_size,
                                     size_t max_out_frames,
                                     int16_t **out_pcm, size_t *out_frames,
                                     uint32_t *out_sample_rate, uint32_t *out_channels);

div_status_t div_bink_probe_summary(const uint8_t *data, size_t data_size,
                                    div_bink_header_t *out_hdr, uint32_t *out_keyframes);

#define DIV_BINK_AUD_MAX_LEN 2048u
#define DIV_BINK_AUD_MAX_OVERLAP 128u
#define DIV_BINK_AUD_MAX_CH 2u

typedef struct {
    uint32_t sample_rate;
    uint32_t channels;
    uint32_t frame_len;
    uint32_t overlap_len;
    uint32_t block_size;
    uint32_t num_bands;
    uint32_t bands[26];
    float root;
    float quant_table[96];
    float previous[DIV_BINK_AUD_MAX_CH][DIV_BINK_AUD_MAX_OVERLAP];
    bool uses_dct;
    bool version_b;
    bool first;
    bool initialized;
} div_bink_audio_decoder_t;

void div_bink_audio_decoder_init(div_bink_audio_decoder_t *dec);
void div_bink_audio_decoder_reset(div_bink_audio_decoder_t *dec);
div_status_t div_bink_audio_decoder_configure(div_bink_audio_decoder_t *dec,
                                              const div_bink_header_t *hdr,
                                              uint32_t track_index);
div_status_t div_bink_audio_decode_packet(div_bink_audio_decoder_t *dec,
                                          const uint8_t *pkt_data, size_t pkt_size,
                                          int16_t **out_pcm, size_t *out_frames);
div_status_t div_bink_decode_audio_all(const uint8_t *data, size_t data_size,
                                       uint32_t track_index, size_t max_out_frames,
                                       int16_t **out_pcm, size_t *out_frames,
                                       uint32_t *out_sample_rate, uint32_t *out_channels);

typedef struct {
    uint32_t width;
    uint32_t height;
    uint8_t *rgba;
    size_t rgba_size;
    uint32_t frame_index;
    bool has_alpha;
} div_bink_video_frame_t;

typedef struct {
    int vlc_num;
    uint8_t syms[16];
} div_bink_tree_t;

typedef struct {
    int len;
    div_bink_tree_t tree;
    uint8_t *data;
    uint8_t *data_end;
    uint8_t *cur_dec;
    uint8_t *cur_ptr;
} div_bink_bundle_t;

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t y_stride;
    uint32_t uv_stride;
    uint32_t y_alloc_h;
    uint32_t uv_alloc_h;
    char revision;
    bool has_alpha;
    bool swap_planes;
    bool is_full_range;
    bool has_prev;
    bool initialized;
    uint32_t frame_num;
    uint8_t *cur_y, *cur_u, *cur_v, *cur_a;
    uint8_t *prev_y, *prev_u, *prev_v, *prev_a;
    uint8_t *bundle_arena;
    div_bink_bundle_t bundle[10];
    div_bink_tree_t col_high[16];
    int col_lastval;
} div_bink_video_decoder_t;

void div_bink_video_decoder_init(div_bink_video_decoder_t *dec);
void div_bink_video_decoder_free(div_bink_video_decoder_t *dec);
void div_bink_video_decoder_reset(div_bink_video_decoder_t *dec);
div_status_t div_bink_video_decoder_configure(div_bink_video_decoder_t *dec,
                                              const div_bink_header_t *hdr);
div_status_t div_bink_video_decode_packet(div_bink_video_decoder_t *dec,
                                          const uint8_t *pkt_data, size_t pkt_size,
                                          uint32_t frame_index,
                                          div_bink_video_frame_t *out_frame);
div_status_t div_bink_decode_frame_n(const uint8_t *data, size_t data_size,
                                     uint32_t target_frame,
                                     div_bink_video_frame_t *out_frame);
void div_bink_video_frame_free(div_bink_video_frame_t *frame);

#ifdef __cplusplus
}
#endif

#endif
