/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/media.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void div_mpeg1_video_frame_free(div_mpeg1_video_frame_t *frame) {
    if (frame) {
        free(frame->rgba);
        memset(frame, 0, sizeof *frame);
    }
}

typedef struct { const uint8_t *data; size_t size, bit_pos; } br_t;
static size_t bits_left(const br_t *b) { return b->bit_pos <= b->size * 8 ? b->size * 8 - b->bit_pos : 0; }
static uint32_t peek(const br_t *b, unsigned n) {
    uint32_t v = 0;
    if (n > 32 || bits_left(b) < n) return 0;
    for (unsigned i = 0; i < n; ++i) { size_t p = b->bit_pos + i; v = (v << 1) | ((b->data[p / 8] >> (7 - p % 8)) & 1u); }
    return v;
}
static void skip(br_t *b, unsigned n) { if (bits_left(b) >= n) b->bit_pos += n; else b->bit_pos = b->size * 8; }
static uint32_t get(br_t *b, unsigned n) { uint32_t v = peek(b, n); skip(b, n); return v; }
typedef struct { uint16_t code; uint8_t bits, run, level; } vlc_t;
static const vlc_t ac[] = {
 {3,2,0,1},{3,3,1,1},{4,4,0,2},{5,4,2,1},{5,5,0,3},{7,5,3,1},{6,5,4,1},
 {6,6,1,2},{7,6,5,1},{5,6,6,1},{4,6,7,1},{6,7,0,4},{4,7,2,2},{7,7,8,1},{5,7,9,1},
 {0x26,8,0,5},{0x21,8,0,6},{0x25,8,1,3},{0x24,8,3,2},{0x27,8,10,1},{0x23,8,11,1},{0x22,8,12,1},{0x20,8,13,1},
 {10,10,0,7},{12,10,1,4},{11,10,2,3},{15,10,4,2},{9,10,5,2},{14,10,14,1},{13,10,15,1},{8,10,16,1},
 {0x10,12,0,11},{0x11,12,8,2},{0x12,12,4,3},{0x13,12,0,10},{0x14,12,2,4},{0x15,12,7,2},{0x16,12,21,1},{0x17,12,20,1},{0x18,12,0,9},{0x19,12,19,1},{0x1a,12,18,1},{0x1b,12,1,5},{0x1c,12,3,3},{0x1d,12,0,8},{0x1e,12,6,2},{0x1f,12,17,1},
 {0x10,13,10,2},{0x11,13,9,2},{0x12,13,5,3},{0x13,13,3,4},{0x14,13,2,5},{0x15,13,1,7},{0x16,13,1,6},{0x17,13,0,15},{0x18,13,0,14},{0x19,13,0,13},{0x1a,13,0,12},{0x1b,13,26,1},{0x1c,13,25,1},{0x1d,13,24,1},{0x1e,13,23,1},{0x1f,13,22,1},
 {0x10,14,0,31},{0x11,14,0,30},{0x12,14,0,29},{0x13,14,0,28},{0x14,14,0,27},{0x15,14,0,26},{0x16,14,0,25},{0x17,14,0,24},{0x18,14,0,23},{0x19,14,0,22},{0x1a,14,0,21},{0x1b,14,0,20},{0x1c,14,0,19},{0x1d,14,0,18},{0x1e,14,0,17},{0x1f,14,0,16},
 {0x10,15,0,40},{0x11,15,0,39},{0x12,15,0,38},{0x13,15,0,37},{0x14,15,0,36},{0x15,15,0,35},{0x16,15,0,34},{0x17,15,0,33},{0x18,15,0,32},{0x19,15,1,14},{0x1a,15,1,13},{0x1b,15,1,12},{0x1c,15,1,11},{0x1d,15,1,10},{0x1e,15,1,9},{0x1f,15,1,8},
 {0x10,16,1,18},{0x11,16,1,17},{0x12,16,1,16},{0x13,16,1,15},{0x14,16,6,3},{0x15,16,16,2},{0x16,16,15,2},{0x17,16,14,2},{0x18,16,13,2},{0x19,16,12,2},{0x1a,16,11,2},{0x1b,16,31,1},{0x1c,16,30,1},{0x1d,16,29,1},{0x1e,16,28,1},{0x1f,16,27,1}
};
static const uint8_t zig[64] = {0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};
static const uint8_t q_def[64] = {8,16,19,22,26,27,29,34,16,16,22,24,27,29,34,37,19,22,26,27,29,34,34,38,22,22,26,27,29,34,37,40,22,26,27,29,32,35,40,48,26,27,29,32,35,40,48,58,26,27,29,34,38,46,56,69,27,29,35,38,46,56,69,83};
static size_t start_code(const uint8_t *p, size_t n, size_t pos) {
    while (pos < n && n - pos >= 4) { if (!p[pos] && !p[pos+1] && p[pos+2] == 1) return pos; ++pos; } return n;
}
static int address_increment(br_t *b) {
    static const uint8_t codes[] = {1,3,2,3,2,3,2,7,6,11,10,9,8,7,6,23,22,21,20,19,18,35,34,33,32,31,30,29,28,27,26,25,24};
    static const uint8_t lens[] = {1,3,3,4,4,5,5,7,7,8,8,8,8,8,8,10,10,10,10,10,10,11,11,11,11,11,11,11,11,11,11,11,11};
    int inc = 0;
    for (;;) {
        if (bits_left(b) >= 11 && peek(b,11) == 15) { skip(b,11); continue; }
        if (bits_left(b) >= 11 && peek(b,11) == 8) { skip(b,11); if (inc > 100000) return -1; inc += 33; continue; }
        for (unsigned i = 0; i < 33; ++i) if (bits_left(b) >= lens[i] && peek(b,lens[i]) == codes[i]) { skip(b,lens[i]); return inc + (int)i + 1; }
        return -1;
    }
}
static int dc_size(br_t *b, bool chroma) {
    static const uint8_t lc[] = {4,0,1,5,6,14,30,62,126}, ll[] = {3,2,2,3,3,4,5,6,7};
    static const uint8_t cc[] = {0,1,2,6,14,30,62,126,254}, cl[] = {2,2,2,3,4,5,6,7,8};
    const uint8_t *c = chroma ? cc : lc, *l = chroma ? cl : ll;
    for (int i = 0; i < 9; ++i) if (bits_left(b) >= l[i] && peek(b,l[i]) == c[i]) { skip(b,l[i]); return i; }
    return -1;
}
static bool block_decode(br_t *b, int32_t *blk, int *pred, unsigned qs, const uint8_t *q, bool chroma) {
    int size = dc_size(b,chroma);
    if (size < 0 || bits_left(b) < (unsigned)size) return false;
    if (size) { int diff = (int)get(b,(unsigned)size); if (diff < (1 << (size-1))) diff -= (1 << size)-1; *pred += diff; }
    if (*pred < -32768 || *pred > 32767) return false;
    blk[0] = *pred * 8;
    unsigned idx = 0;
    for (;;) {
        if (bits_left(b) >= 2 && peek(b,2) == 2) { skip(b,2); return true; }
        unsigned run = 0; int level = 0;
        if (bits_left(b) >= 6 && peek(b,6) == 1) {
            skip(b,6); if (bits_left(b) < 14) return false;
            run = get(b,6); unsigned v = get(b,8);
            if (v == 0 || v == 128) { if (bits_left(b) < 8) return false; level = (int)get(b,8) - (v == 128 ? 256 : 0); }
            else level = v >= 128 ? (int)v - 256 : (int)v;
        } else {
            bool found = false;
            for (size_t i = 0; i < sizeof ac / sizeof ac[0]; ++i) if (bits_left(b) >= ac[i].bits && peek(b,ac[i].bits) == ac[i].code) {
                skip(b,ac[i].bits); if (!bits_left(b)) return false; run = ac[i].run; level = ac[i].level; if (get(b,1)) level = -level; found = true; break;
            }
            if (!found) return false;
        }
        idx += run + 1; if (idx >= 64) return false;
        int32_t v = (2 * level * (int32_t)qs * q[idx]) / 16;
        if (v && v % 2 == 0) v += v > 0 ? -1 : 1;
        if (v < -2048) v = -2048;
        if (v > 2047) v = 2047;
        blk[zig[idx]] = v;
    }
}
static uint8_t clip(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
static void idct_write(const int32_t *blk, uint8_t *dst, size_t stride, const double c[8][8]) {
    double tmp[8][8];
    for (int v = 0; v < 8; ++v) for (int x = 0; x < 8; ++x) { double s = 0; for (int u = 0; u < 8; ++u) s += c[x][u] * blk[v*8+u]; tmp[v][x] = s; }
    for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) { double s = 0; for (int v = 0; v < 8; ++v) s += c[y][v] * tmp[v][x]; dst[(size_t)y*stride+x] = clip((int)lround(s)); }
}
div_status_t div_mpeg1_video_decode_es_iframe(const uint8_t *es_data, size_t es_size, div_mpeg1_video_frame_t *out_frame) {
    if (!out_frame) return DIV_ERR_INVALID;
    memset(out_frame,0,sizeof *out_frame);
    if (!es_data || es_size > SIZE_MAX / 8) return DIV_ERR_INVALID;
    size_t seq = 0;
    while ((seq = start_code(es_data,es_size,seq)) < es_size && es_data[seq+3] != 0xb3) seq += 4;
    if (seq == es_size || es_size-seq < 12) return DIV_ERR_INVALID;
    const uint8_t *p = es_data + seq;
    uint32_t width = ((uint32_t)p[4]<<4) | (p[5]>>4), height = (((uint32_t)p[5]&15u)<<8) | p[6];
    if (width < 16 || height < 16 || width > 1920 || height > 1088) return DIV_ERR_INVALID;
    uint8_t q[64]; for (unsigned i = 0; i < 64; ++i) q[i] = q_def[zig[i]];
    if (p[11] & 2u) { br_t br = {es_data,es_size,(seq+11)*8+7}; if (bits_left(&br) < 512) return DIV_ERR_INVALID; for (unsigned i = 0; i < 64; ++i) q[i] = (uint8_t)get(&br,8); }
    size_t pic = seq+4;
    while ((pic = start_code(es_data,es_size,pic)) < es_size) { if (es_data[pic+3] == 0 && es_size-pic >= 6 && ((es_data[pic+5]>>3)&7u) == 1) break; pic += 4; }
    if (pic == es_size) return DIV_ERR_INVALID;
    size_t mw = (width+15)/16, mh = (height+15)/16, ys = mw*16, cs = mw*8, yn = ys*mh*16, cn = cs*mh*8;
    uint8_t *mb_seen = calloc(mw * mh, 1);
    uint8_t *y = malloc(yn), *cb = malloc(cn), *cr = malloc(cn);
    if (!mb_seen || !y || !cb || !cr) { free(mb_seen); free(y); free(cb); free(cr); return DIV_ERR_INTERNAL; }
    memset(y,16,yn); memset(cb,128,cn); memset(cr,128,cn);
    double c[8][8]; for (int x = 0; x < 8; ++x) for (int u = 0; u < 8; ++u) c[x][u] = cos((2*x+1)*u*3.14159265358979323846/16.0)*(u == 0 ? 0.70710678118654752440 : 1.0)*0.5;
    bool frame_error = false;
    size_t pos = pic+4;
    while ((pos = start_code(es_data,es_size,pos)) < es_size) {
        unsigned sc = es_data[pos+3]; if (sc == 0 || sc == 0xb3 || sc == 0xb7 || sc == 0xb8) break;
        if (sc < 1 || sc > 0xaf) { pos += 4; continue; }
        size_t end = start_code(es_data,es_size,pos+4);
        br_t br = {es_data+pos+4,end-pos-4,0};
        pos = end;
        if (sc-1 >= mh || bits_left(&br) < 6) { frame_error = true; break; }
        unsigned qs = get(&br,5);
        if (!qs) { frame_error = true; break; }
        bool valid = true;
        while (get(&br,1)) {
            if (bits_left(&br) < 9) { valid = false; break; }
            skip(&br,8);
        }
        if (!valid) { frame_error = true; break; }
        int pred[3] = {128,128,128}, col = -1; size_t row = sc-1;
        while (bits_left(&br)) {
            size_t remaining = bits_left(&br);
            if (peek(&br, remaining < 23 ? (unsigned)remaining : 23u) == 0) break;
            int inc = address_increment(&br);
            if (inc < 1) { valid = false; break; }
            col += inc;
            row += (size_t)col / mw;
            col %= (int)mw;
            if (row >= mh || !bits_left(&br)) { valid = false; break; }
            if (!get(&br,1)) {
                if (bits_left(&br) < 6 || !get(&br,1)) { valid = false; break; }
                qs = get(&br,5);
                if (!qs) { valid = false; break; }
            }
            if (inc > 1) pred[0] = pred[1] = pred[2] = 128;
            for (int b = 0; b < 6; ++b) {
                int comp = b < 4 ? 0 : b-3; int32_t blk[64] = {0};
                if (!block_decode(&br,blk,&pred[comp],qs,q,comp != 0)) { valid = false; break; }
                uint8_t *plane = comp == 0 ? y : comp == 1 ? cb : cr; size_t stride = comp == 0 ? ys : cs;
                size_t bx = comp == 0 ? (size_t)col*16+(size_t)(b%2)*8 : (size_t)col*8;
                size_t by = comp == 0 ? row*16+(size_t)(b/2)*8 : row*8;
                idct_write(blk,plane+by*stride+bx,stride,c);
            }
            if (!valid) break;
            mb_seen[row * mw + (size_t)col] = 1;
        }
        if (!valid) { frame_error = true; break; }
    }
    if (!frame_error) {
        for (size_t idx = 0; idx < mw * mh; ++idx) {
            if (mb_seen[idx] != 1) { frame_error = true; break; }
        }
    }
    free(mb_seen);
    if (frame_error) { free(y); free(cb); free(cr); return DIV_ERR_INVALID; }
    size_t rgba_size = (size_t)width*height*4; uint8_t *rgba = malloc(rgba_size);
    if (!rgba) { free(y); free(cb); free(cr); return DIV_ERR_INTERNAL; }
    for (size_t j = 0; j < height; ++j) for (size_t i = 0; i < width; ++i) {
        int a = (int)y[j*ys+i]-16, d = (int)cb[(j/2)*cs+i/2]-128, e = (int)cr[(j/2)*cs+i/2]-128; size_t o = (j*width+i)*4;
        rgba[o] = clip((298*a+409*e+128)>>8); rgba[o+1] = clip((298*a-100*d-208*e+128)>>8); rgba[o+2] = clip((298*a+516*d+128)>>8); rgba[o+3] = 255;
    }
    free(y); free(cb); free(cr); out_frame->width = width; out_frame->height = height; out_frame->rgba = rgba; out_frame->rgba_size = rgba_size; out_frame->picture_type = 1; out_frame->frame_index = 0; return DIV_OK;
}
static div_status_t decode_ps_iframe(const uint8_t *ps_data, size_t ps_size, bool skip_dark,
                                     div_mpeg1_video_frame_t *out_frame) {
    enum { ES_LIMIT = 2 * 1024 * 1024 };
    if (!out_frame) return DIV_ERR_INVALID;
    memset(out_frame,0,sizeof *out_frame);
    div_mpeg1_demuxer_t demuxer; div_status_t status = div_mpeg1_init_memory(&demuxer,ps_data,ps_size);
    if (status != DIV_OK) return status;
    uint8_t *es = malloc(ES_LIMIT); if (!es) return DIV_ERR_INTERNAL;
    size_t length = 0;
    while (length < ES_LIMIT && !demuxer.at_end && demuxer.cursor < demuxer.data_size) {
        status = div_mpeg1_step(&demuxer); if (status != DIV_OK) break;
        div_mpeg1_packet_t packet; while (div_mpeg1_dequeue_audio(&demuxer,&packet)) { }
        while (div_mpeg1_dequeue_video(&demuxer,&packet)) {
            if (packet.offset > ps_size || packet.size > ps_size-packet.offset) { status = DIV_ERR_BOUNDS; break; }
            size_t count = packet.size < ES_LIMIT-length ? packet.size : ES_LIMIT-length;
            memcpy(es+length,ps_data+packet.offset,count); length += count;
            if (length == ES_LIMIT) break;
        }
        if (status != DIV_OK) break;
    }
    size_t pos = 0, seq_pos = 0, sh_len = 0; bool have_seq = false;
    uint32_t iframe_index = 0;
    div_mpeg1_video_frame_t best = {0};
    while ((pos = start_code(es,length,pos)) < length) {
        if (es[pos+3] == 0xb3) {
            seq_pos = pos; have_seq = true;
            sh_len = length-pos >= 12 && (es[pos+11] & 0x02u) ? 76u : 12u;
        } else if (es[pos+3] == 0 && length-pos >= 6 &&
                   ((es[pos+5] >> 3) & 7u) == 1u && have_seq && sh_len <= length-seq_pos) {
            size_t pic_end = pos + 4;
            while ((pic_end = start_code(es,length,pic_end)) < length) {
                uint8_t code = es[pic_end+3];
                if (code == 0x00 || code == 0xb3 || code == 0xb7 || code == 0xb8) break;
                pic_end += 4;
            }
            if (pic_end == length && !demuxer.at_end) break;
            size_t span = pic_end - pos;
            size_t tmp_len = sh_len + span;
            uint8_t *tmp = malloc(tmp_len);
            if (!tmp) { status = DIV_ERR_INTERNAL; break; }
            memcpy(tmp,es+seq_pos,sh_len); memcpy(tmp+sh_len,es+pos,span);
            div_mpeg1_video_frame_t candidate = {0};
            div_status_t decoded = div_mpeg1_video_decode_es_iframe(tmp,tmp_len,&candidate);
            free(tmp);
            if (decoded == DIV_OK && candidate.rgba) {
                candidate.frame_index = iframe_index++;
                if (!skip_dark) {
                    *out_frame = candidate;
                    free(es);
                    return DIV_OK;
                }
                uint8_t max_rgb = 0;
                for (size_t i = 0; i + 3 < candidate.rgba_size; i += 4)
                    for (size_t c = 0; c < 3; ++c)
                        if (candidate.rgba[i+c] > max_rgb) max_rgb = candidate.rgba[i+c];
                if (max_rgb > 16u) {
                    div_mpeg1_video_frame_free(&best);
                    *out_frame = candidate;
                    free(es);
                    return DIV_OK;
                }
                if (!best.rgba) best = candidate;
                else div_mpeg1_video_frame_free(&candidate);
            } else {
                div_mpeg1_video_frame_free(&candidate);
                status = decoded == DIV_OK ? DIV_ERR_INVALID : decoded;
            }
            pos = pic_end;
            continue;
        }
        pos += 4;
    }
    if (best.rgba) { *out_frame = best; free(es); return DIV_OK; }
    free(es); return status == DIV_OK ? DIV_ERR_INVALID : status;
}
div_status_t div_mpeg1_video_decode_first_iframe(const uint8_t *ps_data, size_t ps_size,
                                                div_mpeg1_video_frame_t *out_frame) {
    return decode_ps_iframe(ps_data, ps_size, false, out_frame);
}
div_status_t div_mpeg1_video_decode_preview_iframe(const uint8_t *ps_data, size_t ps_size,
                                                  div_mpeg1_video_frame_t *out_frame) {
    return decode_ps_iframe(ps_data, ps_size, true, out_frame);
}
div_status_t div_bink_probe_summary(const uint8_t *data, size_t data_size,
                                    div_bink_header_t *out_hdr, uint32_t *out_keyframes) {
    if (!out_hdr || !out_keyframes) return DIV_ERR_INVALID;
    memset(out_hdr, 0, sizeof *out_hdr);
    *out_keyframes = 0;
    div_bink_stream_t stream;
    div_status_t status = div_bink_open_memory(&stream, data, data_size);
    if (status != DIV_OK) return status;
    uint32_t count = 0;
    for (uint32_t i = 0; i < stream.header.frame_count; ++i) {
        div_bink_frame_entry_t entry;
        status = div_bink_get_frame_entry(&stream, i, &entry);
        if (status != DIV_OK) return status;
        if (entry.is_keyframe) ++count;
    }
    *out_hdr = stream.header;
    *out_keyframes = count;
    return DIV_OK;
}

/* --- Stateful ISO/IEC 11172-2 MPEG-1 I/P/B Video Decoder --- */

static const uint32_t k_mpeg1_fps_num[16] = {
    0, 24000, 24, 25, 30000, 30, 50, 60000, 60, 0, 0, 0, 0, 0, 0, 0
};
static const uint32_t k_mpeg1_fps_den[16] = {
    1, 1001, 1, 1, 1001, 1, 1, 1001, 1, 1, 1, 1, 1, 1, 1, 1
};

void div_mpeg1_video_decoder_init(div_mpeg1_video_decoder_t *dec)
{
    if (!dec) return;
    memset(dec, 0, sizeof *dec);
    for (unsigned i = 0; i < 64; ++i) {
        dec->intra_q[i] = q_def[zig[i]];
        dec->non_intra_q[i] = 16u;
    }
    for (int x = 0; x < 8; ++x)
        for (int u = 0; u < 8; ++u)
            dec->idct_c[x][u] = cos((2 * x + 1) * u * 3.14159265358979323846 / 16.0) *
                                (u == 0 ? 0.70710678118654752440 : 1.0) * 0.5;
    dec->fps_num = 25u;
    dec->fps_den = 1u;
}

void div_mpeg1_video_decoder_free(div_mpeg1_video_decoder_t *dec)
{
    if (!dec) return;
    free(dec->ref_fwd_y); free(dec->ref_fwd_cb); free(dec->ref_fwd_cr);
    free(dec->ref_bwd_y); free(dec->ref_bwd_cb); free(dec->ref_bwd_cr);
    free(dec->cur_y); free(dec->cur_cb); free(dec->cur_cr);
    memset(dec, 0, sizeof *dec);
}

void div_mpeg1_video_decoder_flush_refs(div_mpeg1_video_decoder_t *dec)
{
    if (!dec) return;
    dec->has_fwd = false;
    dec->has_bwd = false;
    dec->has_pending_bwd = false;
    dec->decoded_count = 0u;
}

static div_status_t alloc_decoder_planes(div_mpeg1_video_decoder_t *dec, uint32_t w, uint32_t h)
{
    if (dec->initialized && dec->width == w && dec->height == h) return DIV_OK;
    free(dec->ref_fwd_y); free(dec->ref_fwd_cb); free(dec->ref_fwd_cr);
    free(dec->ref_bwd_y); free(dec->ref_bwd_cb); free(dec->ref_bwd_cr);
    free(dec->cur_y); free(dec->cur_cb); free(dec->cur_cr);
    dec->ref_fwd_y = dec->ref_fwd_cb = dec->ref_fwd_cr = NULL;
    dec->ref_bwd_y = dec->ref_bwd_cb = dec->ref_bwd_cr = NULL;
    dec->cur_y = dec->cur_cb = dec->cur_cr = NULL;
    dec->width = w; dec->height = h;
    dec->mw = (w + 15u) / 16u; dec->mh = (h + 15u) / 16u;
    dec->ys = dec->mw * 16u; dec->cs = dec->mw * 8u;
    dec->yn = dec->ys * dec->mh * 16u; dec->cn = dec->cs * dec->mh * 8u;
    dec->ref_fwd_y = calloc(dec->yn, 1); dec->ref_fwd_cb = calloc(dec->cn, 1); dec->ref_fwd_cr = calloc(dec->cn, 1);
    dec->ref_bwd_y = calloc(dec->yn, 1); dec->ref_bwd_cb = calloc(dec->cn, 1); dec->ref_bwd_cr = calloc(dec->cn, 1);
    dec->cur_y = calloc(dec->yn, 1); dec->cur_cb = calloc(dec->cn, 1); dec->cur_cr = calloc(dec->cn, 1);
    if (!dec->ref_fwd_y || !dec->ref_fwd_cb || !dec->ref_fwd_cr ||
        !dec->ref_bwd_y || !dec->ref_bwd_cb || !dec->ref_bwd_cr ||
        !dec->cur_y || !dec->cur_cb || !dec->cur_cr) {
        div_mpeg1_video_decoder_free(dec);
        return DIV_ERR_INTERNAL;
    }
    memset(dec->ref_fwd_y, 16, dec->yn); memset(dec->ref_fwd_cb, 128, dec->cn); memset(dec->ref_fwd_cr, 128, dec->cn);
    memset(dec->ref_bwd_y, 16, dec->yn); memset(dec->ref_bwd_cb, 128, dec->cn); memset(dec->ref_bwd_cr, 128, dec->cn);
    dec->initialized = true;
    dec->has_fwd = dec->has_bwd = dec->has_pending_bwd = false;
    return DIV_OK;
}

div_status_t div_mpeg1_video_decode_seq_header(div_mpeg1_video_decoder_t *dec,
                                               const uint8_t *es_data, size_t es_size)
{
    if (!dec || !es_data || es_size < 12u) return DIV_ERR_INVALID;
    size_t seq = 0u;
    while ((seq = start_code(es_data, es_size, seq)) < es_size && es_data[seq + 3] != 0xB3u) seq += 4u;
    if (seq >= es_size || es_size - seq < 12u) return DIV_ERR_INVALID;
    const uint8_t *p = es_data + seq;
    uint32_t w = ((uint32_t)p[4] << 4) | (p[5] >> 4);
    uint32_t h = (((uint32_t)p[5] & 15u) << 8) | p[6];
    if (w < 16u || h < 16u || w > 1920u || h > 1088u) return DIV_ERR_INVALID;
    uint32_t pr_code = p[7] & 0x0Fu;
    if (k_mpeg1_fps_num[pr_code]) {
        dec->fps_num = k_mpeg1_fps_num[pr_code];
        dec->fps_den = k_mpeg1_fps_den[pr_code];
    }
    for (unsigned i = 0; i < 64; ++i) {
        dec->intra_q[i] = q_def[zig[i]];
        dec->non_intra_q[i] = 16u;
    }
    br_t br = { es_data, es_size, (seq + 11u) * 8u + 6u };
    if (bits_left(&br) >= 2u) {
        unsigned load_intra = get(&br, 1u);
        if (load_intra) {
            if (bits_left(&br) < 512u) return DIV_ERR_INVALID;
            for (unsigned i = 0; i < 64; ++i) {
                uint8_t v = (uint8_t)get(&br, 8u);
                dec->intra_q[i] = v ? v : 1u;
            }
        }
        if (bits_left(&br) >= 1u && get(&br, 1u)) {
            if (bits_left(&br) < 512u) return DIV_ERR_INVALID;
            for (unsigned i = 0; i < 64; ++i) {
                uint8_t v = (uint8_t)get(&br, 8u);
                dec->non_intra_q[i] = v ? v : 1u;
            }
        }
    }
    return alloc_decoder_planes(dec, w, h);
}

typedef struct { uint8_t quant, fwd, bwd, pat, intra; } mb_flags_t;

static bool decode_mb_type(br_t *br, uint32_t pic_type, mb_flags_t *out)
{
    memset(out, 0, sizeof *out);
    if (pic_type == 1u) {
        if (bits_left(br) >= 1u && peek(br, 1u) == 1u) { skip(br, 1u); out->intra = 1u; return true; }
        if (bits_left(br) >= 2u && peek(br, 2u) == 1u) { skip(br, 2u); out->intra = 1u; out->quant = 1u; return true; }
        return false;
    }
    if (pic_type == 2u) {
        if (bits_left(br) >= 1u && peek(br, 1u) == 1u) { skip(br, 1u); out->fwd = 1u; out->pat = 1u; return true; }
        if (bits_left(br) >= 2u && peek(br, 2u) == 1u) { skip(br, 2u); out->pat = 1u; return true; }
        if (bits_left(br) >= 3u && peek(br, 3u) == 1u) { skip(br, 3u); out->fwd = 1u; return true; }
        if (bits_left(br) >= 5u) {
            uint32_t v = peek(br, 5u);
            if (v == 3u) { skip(br, 5u); out->intra = 1u; return true; }
            if (v == 2u) { skip(br, 5u); out->quant = 1u; out->fwd = 1u; out->pat = 1u; return true; }
            if (v == 1u) { skip(br, 5u); out->quant = 1u; out->pat = 1u; return true; }
        }
        if (bits_left(br) >= 6u && peek(br, 6u) == 1u) { skip(br, 6u); out->quant = 1u; out->intra = 1u; return true; }
        return false;
    }
    /* B-picture */
    if (bits_left(br) >= 2u) {
        uint32_t v = peek(br, 2u);
        if (v == 2u) { skip(br, 2u); out->fwd = 1u; out->bwd = 1u; return true; }
        if (v == 3u) { skip(br, 2u); out->fwd = 1u; out->bwd = 1u; out->pat = 1u; return true; }
    }
    if (bits_left(br) >= 3u) {
        uint32_t v = peek(br, 3u);
        if (v == 2u) { skip(br, 3u); out->bwd = 1u; return true; }
        if (v == 3u) { skip(br, 3u); out->bwd = 1u; out->pat = 1u; return true; }
    }
    if (bits_left(br) >= 4u) {
        uint32_t v = peek(br, 4u);
        if (v == 2u) { skip(br, 4u); out->fwd = 1u; return true; }
        if (v == 3u) { skip(br, 4u); out->fwd = 1u; out->pat = 1u; return true; }
    }
    if (bits_left(br) >= 5u) {
        uint32_t v = peek(br, 5u);
        if (v == 3u) { skip(br, 5u); out->intra = 1u; return true; }
        if (v == 2u) { skip(br, 5u); out->quant = 1u; out->fwd = 1u; out->bwd = 1u; out->pat = 1u; return true; }
    }
    if (bits_left(br) >= 6u) {
        uint32_t v = peek(br, 6u);
        if (v == 3u) { skip(br, 6u); out->quant = 1u; out->fwd = 1u; out->pat = 1u; return true; }
        if (v == 2u) { skip(br, 6u); out->quant = 1u; out->bwd = 1u; out->pat = 1u; return true; }
        if (v == 1u) { skip(br, 6u); out->quant = 1u; out->intra = 1u; return true; }
    }
    return false;
}

static bool decode_motion_code(br_t *br, int *out_code)
{
    static const struct { uint16_t code; uint8_t bits; int8_t val; } tbl[] = {
        {1,1,0},{1,2,1},{1,3,2},{1,4,3},{3,6,4},{5,7,5},{4,7,6},{3,7,7},
        {11,9,8},{10,9,9},{9,9,10},{17,10,11},{16,10,12},{15,10,13},{14,10,14},{13,10,15},{12,10,16}
    };
    for (size_t i = 0; i < sizeof tbl / sizeof tbl[0]; ++i) {
        if (bits_left(br) >= tbl[i].bits && peek(br, tbl[i].bits) == tbl[i].code) {
            skip(br, tbl[i].bits);
            int val = tbl[i].val;
            if (val != 0) {
                if (!bits_left(br)) return false;
                if (get(br, 1u)) val = -val;
            }
            *out_code = val;
            return true;
        }
    }
    return false;
}

static bool update_mv(br_t *br, unsigned f_code, bool full_pel, int *pmv, int *out_hp_mv)
{
    int code = 0;
    if (!decode_motion_code(br, &code)) return false;
    unsigned r_size = f_code > 0u ? (f_code - 1u) : 0u;
    int f = 1 << r_size;
    int delta = code;
    if (f != 1 && code != 0) {
        if (bits_left(br) < r_size) return false;
        int resid = (int)get(br, r_size);
        delta = (abs(code) - 1) * f + resid + 1;
        if (code < 0) delta = -delta;
    }
    int mv = *pmv + delta;
    int lim = 16 * f;
    if (mv < -lim) mv += 32 * f;
    else if (mv >= lim) mv -= 32 * f;
    *pmv = mv;
    *out_hp_mv = full_pel ? (mv * 2) : mv;
    return true;
}

/* ISO/IEC 11172-2 Table B.5 complete 63-entry coded_block_pattern VLC table (Kraft sum = 1.0). */
static int decode_cbp(br_t *br)
{
    static const struct { uint16_t code; uint8_t bits; uint8_t cbp; } b5[63] = {
        {7,3,60},{13,4,4},{12,4,8},{11,4,16},{10,4,32},
        {19,5,12},{18,5,48},{17,5,20},{16,5,40},{15,5,28},{14,5,44},{13,5,52},{12,5,56},
        {11,5,1},{10,5,61},{9,5,2},{8,5,62},
        {15,6,24},{14,6,36},{13,6,3},{12,6,63},
        {23,7,5},{22,7,9},{21,7,17},{20,7,33},{19,7,6},{18,7,10},{17,7,18},{16,7,34},
        {0x1F,8,7},{0x1E,8,11},{0x1D,8,19},{0x1C,8,35},
        {0x1B,8,13},{0x1A,8,49},{0x19,8,21},{0x18,8,41},
        {0x17,8,14},{0x16,8,50},{0x15,8,22},{0x14,8,42},
        {0x13,8,15},{0x12,8,51},{0x11,8,23},{0x10,8,43},
        {0x0F,8,25},{0x0E,8,37},{0x0D,8,26},{0x0C,8,38},
        {0x0B,8,29},{0x0A,8,45},{0x09,8,53},{0x08,8,57},
        {0x07,8,30},{0x06,8,46},{0x05,8,54},{0x04,8,58},
        {7,9,31},{6,9,47},{5,9,55},{4,9,59},{3,9,27},{2,9,39}
    };
    for (size_t i = 0; i < sizeof b5 / sizeof b5[0]; ++i) {
        if (bits_left(br) >= b5[i].bits && peek(br, b5[i].bits) == b5[i].code) {
            skip(br, b5[i].bits);
            return b5[i].cbp;
        }
    }
    return -1;
}

static bool block_decode_non_intra(br_t *br, int32_t blk[64], unsigned qs, const uint8_t q[64])
{
    memset(blk, 0, 64 * sizeof(int32_t));
    int idx = -1;
    bool first = true;
    for (;;) {
        unsigned run = 0u;
        int level = 0;
        if (!first && bits_left(br) >= 2u && peek(br, 2u) == 2u) { skip(br, 2u); return true; }
        if (first && bits_left(br) >= 1u && peek(br, 1u) == 1u) {
            skip(br, 1u);
            if (!bits_left(br)) return false;
            level = get(br, 1u) ? -1 : 1;
            run = 0u;
        } else if (bits_left(br) >= 6u && peek(br, 6u) == 1u) {
            skip(br, 6u);
            if (bits_left(br) < 14u) return false;
            run = get(br, 6u);
            unsigned v = get(br, 8u);
            if (v == 0u || v == 128u) {
                if (bits_left(br) < 8u) return false;
                level = (int)get(br, 8u) - (v == 128u ? 256 : 0);
            } else {
                level = v >= 128u ? (int)v - 256 : (int)v;
            }
        } else {
            bool found = false;
            for (size_t i = 0; i < sizeof ac / sizeof ac[0]; ++i) {
                if (bits_left(br) >= ac[i].bits && peek(br, ac[i].bits) == ac[i].code) {
                    skip(br, ac[i].bits);
                    if (!bits_left(br)) return false;
                    run = ac[i].run;
                    level = ac[i].level;
                    if (get(br, 1u)) level = -level;
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
        first = false;
        idx += (int)run + 1;
        if (idx >= 64) return false;
        int32_t sgn = level > 0 ? 1 : (level < 0 ? -1 : 0);
        int32_t v = ((2 * level + sgn) * (int32_t)qs * (int32_t)q[idx]) / 16;
        if (v && (v & 1) == 0) v += v > 0 ? -1 : 1;
        if (v < -2048) v = -2048;
        if (v > 2047) v = 2047;
        blk[zig[idx]] = v;
    }
}

static uint8_t sample_hp(const uint8_t *plane, size_t stride, int h, int x_hp, int y_hp)
{
    int w = (int)stride;
    int ix = x_hp >> 1, iy = y_hp >> 1;
    int fx = x_hp & 1, fy = y_hp & 1;
    int x0 = ix < 0 ? 0 : (ix >= w ? w - 1 : ix);
    int y0 = iy < 0 ? 0 : (iy >= h ? h - 1 : iy);
    if (!fx && !fy) return plane[(size_t)y0 * stride + (size_t)x0];
    int x1 = ix + fx; x1 = x1 < 0 ? 0 : (x1 >= w ? w - 1 : x1);
    int y1 = iy + fy; y1 = y1 < 0 ? 0 : (y1 >= h ? h - 1 : y1);
    int a = plane[(size_t)y0 * stride + (size_t)x0];
    int b = plane[(size_t)y0 * stride + (size_t)x1];
    int c = plane[(size_t)y1 * stride + (size_t)x0];
    int d = plane[(size_t)y1 * stride + (size_t)x1];
    if (fx && fy) return (uint8_t)((a + b + c + d + 2) >> 2);
    if (fx) return (uint8_t)((a + b + 1) >> 1);
    return (uint8_t)((a + c + 1) >> 1);
}

static void mc_block(uint8_t *dst, size_t stride, int plane_h,
                     const uint8_t *fwd, const uint8_t *bwd,
                     int bx, int by, int bw, int bh,
                     bool use_fwd, int fmx_hp, int fmy_hp,
                     bool use_bwd, int bmx_hp, int bmy_hp)
{
    for (int y = 0; y < bh; ++y) {
        for (int x = 0; x < bw; ++x) {
            int val = 128;
            if (use_fwd && use_bwd && fwd && bwd) {
                int p0 = sample_hp(fwd, stride, plane_h, (bx + x) * 2 + fmx_hp, (by + y) * 2 + fmy_hp);
                int p1 = sample_hp(bwd, stride, plane_h, (bx + x) * 2 + bmx_hp, (by + y) * 2 + bmy_hp);
                val = (p0 + p1 + 1) >> 1;
            } else if (use_fwd && fwd) {
                val = sample_hp(fwd, stride, plane_h, (bx + x) * 2 + fmx_hp, (by + y) * 2 + fmy_hp);
            } else if (use_bwd && bwd) {
                val = sample_hp(bwd, stride, plane_h, (bx + x) * 2 + bmx_hp, (by + y) * 2 + bmy_hp);
            }
            dst[(size_t)(by + y) * stride + (size_t)(bx + x)] = (uint8_t)val;
        }
    }
}

static void idct_add(const int32_t *blk, uint8_t *dst, size_t stride, const double c[8][8])
{
    double tmp[8][8];
    for (int v = 0; v < 8; ++v)
        for (int x = 0; x < 8; ++x) {
            double s = 0.0;
            for (int u = 0; u < 8; ++u) s += c[x][u] * blk[v * 8 + u];
            tmp[v][x] = s;
        }
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            double s = 0.0;
            for (int v = 0; v < 8; ++v) s += c[y][v] * tmp[v][x];
            dst[(size_t)y * stride + (size_t)x] = clip((int)dst[(size_t)y * stride + (size_t)x] + (int)lround(s));
        }
}

static void copy_mb_mc(const div_mpeg1_video_decoder_t *dec, size_t row, size_t col,
                       bool use_fwd, int fx, int fy, bool use_bwd, int bx, int by)
{
    int cfx = fx / 2, cfy = fy / 2, cbx = bx / 2, cby = by / 2;
    mc_block(dec->cur_y, dec->ys, (int)(dec->mh * 16u), dec->ref_fwd_y, dec->ref_bwd_y,
             (int)(col * 16u), (int)(row * 16u), 16, 16, use_fwd, fx, fy, use_bwd, bx, by);
    mc_block(dec->cur_cb, dec->cs, (int)(dec->mh * 8u), dec->ref_fwd_cb, dec->ref_bwd_cb,
             (int)(col * 8u), (int)(row * 8u), 8, 8, use_fwd, cfx, cfy, use_bwd, cbx, cby);
    mc_block(dec->cur_cr, dec->cs, (int)(dec->mh * 8u), dec->ref_fwd_cr, dec->ref_bwd_cr,
             (int)(col * 8u), (int)(row * 8u), 8, 8, use_fwd, cfx, cfy, use_bwd, cbx, cby);
}

static div_status_t emit_yuv_to_rgba(const div_mpeg1_video_decoder_t *dec,
                                     const uint8_t *y, const uint8_t *cb, const uint8_t *cr,
                                     uint32_t pic_type, uint32_t idx,
                                     div_mpeg1_video_frame_t *out)
{
    size_t rgba_size = (size_t)dec->width * dec->height * 4u;
    uint8_t *rgba = malloc(rgba_size);
    if (!rgba) return DIV_ERR_INTERNAL;
    for (size_t j = 0; j < dec->height; ++j) {
        for (size_t i = 0; i < dec->width; ++i) {
            int a = (int)y[j * dec->ys + i] - 16;
            int d = (int)cb[(j >> 1) * dec->cs + (i >> 1)] - 128;
            int e = (int)cr[(j >> 1) * dec->cs + (i >> 1)] - 128;
            size_t o = (j * dec->width + i) * 4u;
            rgba[o]      = clip((298 * a + 409 * e + 128) >> 8);
            rgba[o + 1u] = clip((298 * a - 100 * d - 208 * e + 128) >> 8);
            rgba[o + 2u] = clip((298 * a + 516 * d + 128) >> 8);
            rgba[o + 3u] = 255u;
        }
    }
    out->width = dec->width;
    out->height = dec->height;
    out->rgba = rgba;
    out->rgba_size = rgba_size;
    out->picture_type = pic_type;
    out->frame_index = idx;
    return DIV_OK;
}

div_status_t div_mpeg1_video_decoder_drain(div_mpeg1_video_decoder_t *dec,
                                           div_mpeg1_video_frame_t *out_frame,
                                           bool *out_has_frame)
{
    if (out_has_frame) *out_has_frame = false;
    if (!dec || !out_frame || !dec->initialized) return DIV_ERR_INVALID;
    memset(out_frame, 0, sizeof *out_frame);
    if (!dec->has_pending_bwd) return DIV_OK;
    div_status_t st = emit_yuv_to_rgba(dec, dec->ref_bwd_y, dec->ref_bwd_cb, dec->ref_bwd_cr,
                                       dec->pending_bwd_type, dec->decoded_count++, out_frame);
    dec->has_pending_bwd = false;
    if (st == DIV_OK && out_has_frame) *out_has_frame = true;
    return st;
}

div_status_t div_mpeg1_video_decode_es_picture(div_mpeg1_video_decoder_t *dec,
                                               const uint8_t *pic_es, size_t pic_size,
                                               div_mpeg1_video_frame_t *out_frame,
                                               bool *out_has_frame)
{
    if (out_has_frame) *out_has_frame = false;
    if (!dec || !pic_es || !out_frame || pic_size < 8u) return DIV_ERR_INVALID;
    memset(out_frame, 0, sizeof *out_frame);
    if (!dec->initialized) return DIV_ERR_INVALID;
    size_t pic = start_code(pic_es, pic_size, 0u);
    if (pic >= pic_size || pic_size - pic < 8u || pic_es[pic + 3] != 0x00u) return DIV_ERR_INVALID;

    br_t ph = { pic_es + pic + 4u, pic_size - pic - 4u, 0u };
    skip(&ph, 10u); /* temporal_reference */
    uint32_t pic_type = get(&ph, 3u);
    skip(&ph, 16u); /* vbv_delay */
    if (pic_type < 1u || pic_type > 3u) return DIV_ERR_UNSUPPORTED;
    bool full_pel_fwd = false, full_pel_bwd = false;
    unsigned fwd_f_code = 1u, bwd_f_code = 1u;
    if (pic_type == 2u || pic_type == 3u) {
        full_pel_fwd = get(&ph, 1u) != 0u;
        fwd_f_code = get(&ph, 3u);
        if (fwd_f_code == 0u) fwd_f_code = 1u;
    }
    if (pic_type == 3u) {
        full_pel_bwd = get(&ph, 1u) != 0u;
        bwd_f_code = get(&ph, 3u);
        if (bwd_f_code == 0u) bwd_f_code = 1u;
    }

    if (pic_type == 1u) {
        memset(dec->cur_y, 16, dec->yn);
        memset(dec->cur_cb, 128, dec->cn);
        memset(dec->cur_cr, 128, dec->cn);
    } else if (pic_type == 2u && dec->has_pending_bwd) {
        /* While decoding P, the most recent I/P reference lives in ref_bwd. */
    }
    const uint8_t *fwd_y = (pic_type == 2u) ? dec->ref_bwd_y : dec->ref_fwd_y;
    const uint8_t *fwd_cb = (pic_type == 2u) ? dec->ref_bwd_cb : dec->ref_fwd_cb;
    const uint8_t *fwd_cr = (pic_type == 2u) ? dec->ref_bwd_cr : dec->ref_fwd_cr;

    size_t pos = pic + 4u;
    while ((pos = start_code(pic_es, pic_size, pos)) < pic_size) {
        unsigned sc = pic_es[pos + 3];
        if (sc == 0x00u || sc == 0xB3u || sc == 0xB7u || sc == 0xB8u) break;
        if (sc < 1u || sc > 0xAFu) { pos += 4u; continue; }
        size_t end = start_code(pic_es, pic_size, pos + 4u);
        br_t br = { pic_es + pos + 4u, end - pos - 4u, 0u };
        pos = end;
        if (sc - 1u >= dec->mh || bits_left(&br) < 6u) break;
        unsigned qs = get(&br, 5u);
        if (!qs) qs = 1u;
        while (bits_left(&br) && get(&br, 1u)) {
            if (bits_left(&br) < 8u) break;
            skip(&br, 8u);
        }
        int pred[3] = { 128, 128, 128 };
        int pmv_fx = 0, pmv_fy = 0, pmv_bx = 0, pmv_by = 0;
        int cur_fx = 0, cur_fy = 0, cur_bx = 0, cur_by = 0;
        bool last_fwd = true, last_bwd = false;
        bool first_mb = true;
        int col = -1;
        size_t row = (size_t)(sc - 1u);
        while (bits_left(&br)) {
            size_t rem = bits_left(&br);
            if (peek(&br, rem < 23u ? (unsigned)rem : 23u) == 0u) break;
            int inc = address_increment(&br);
            if (inc < 1) break;
            /* Handle skipped macroblocks between previous MB and current MB (never before slice's first MB). */
            if (!first_mb && inc > 1) {
                pred[0] = pred[1] = pred[2] = 128;
                if (pic_type == 2u) { pmv_fx = pmv_fy = 0; cur_fx = cur_fy = 0; }
                for (int s = 1; s < inc; ++s) {
                    int sc_col = col + s;
                    size_t s_row = row + (size_t)sc_col / dec->mw;
                    size_t s_col = (size_t)sc_col % dec->mw;
                    if (s_row >= dec->mh) break;
                    if (pic_type == 2u) {
                        mc_block(dec->cur_y, dec->ys, (int)(dec->mh * 16u), fwd_y, NULL, (int)(s_col * 16u), (int)(s_row * 16u), 16, 16, true, 0, 0, false, 0, 0);
                        mc_block(dec->cur_cb, dec->cs, (int)(dec->mh * 8u), fwd_cb, NULL, (int)(s_col * 8u), (int)(s_row * 8u), 8, 8, true, 0, 0, false, 0, 0);
                        mc_block(dec->cur_cr, dec->cs, (int)(dec->mh * 8u), fwd_cr, NULL, (int)(s_col * 8u), (int)(s_row * 8u), 8, 8, true, 0, 0, false, 0, 0);
                    } else if (pic_type == 3u) {
                        copy_mb_mc(dec, s_row, s_col, dec->has_fwd && last_fwd, cur_fx, cur_fy, dec->has_bwd && last_bwd, cur_bx, cur_by);
                    }
                }
            }
            first_mb = false;
            col += inc;
            row += (size_t)col / dec->mw;
            col %= (int)dec->mw;
            if (row >= dec->mh || !bits_left(&br)) break;
            mb_flags_t f;
            if (!decode_mb_type(&br, pic_type, &f)) break;
            if (f.quant) {
                if (bits_left(&br) < 5u) break;
                qs = get(&br, 5u);
                if (!qs) qs = 1u;
            }
            if (f.intra) {
                pmv_fx = pmv_fy = pmv_bx = pmv_by = 0;
                cur_fx = cur_fy = cur_bx = cur_by = 0;
                bool block_err = false;
                for (int b = 0; b < 6; ++b) {
                    int comp = b < 4 ? 0 : b - 3;
                    int32_t blk[64] = {0};
                    if (!block_decode(&br, blk, &pred[comp], qs, dec->intra_q, comp != 0)) { block_err = true; break; }
                    uint8_t *plane = comp == 0 ? dec->cur_y : comp == 1 ? dec->cur_cb : dec->cur_cr;
                    size_t stride = comp == 0 ? dec->ys : dec->cs;
                    size_t bx = comp == 0 ? (size_t)col * 16u + (size_t)(b & 1) * 8u : (size_t)col * 8u;
                    size_t by = comp == 0 ? row * 16u + (size_t)(b >> 1) * 8u : row * 8u;
                    idct_write(blk, plane + by * stride + bx, stride, dec->idct_c);
                }
                if (block_err) break;
            } else {
                pred[0] = pred[1] = pred[2] = 128;
                if (pic_type == 2u) {
                    if (f.fwd) {
                        if (!update_mv(&br, fwd_f_code, full_pel_fwd, &pmv_fx, &cur_fx) ||
                            !update_mv(&br, fwd_f_code, full_pel_fwd, &pmv_fy, &cur_fy)) break;
                    } else {
                        pmv_fx = pmv_fy = cur_fx = cur_fy = 0;
                    }
                    int cfx = cur_fx / 2, cfy = cur_fy / 2;
                    mc_block(dec->cur_y, dec->ys, (int)(dec->mh * 16u), fwd_y, NULL, (int)((size_t)col * 16u), (int)(row * 16u), 16, 16, true, cur_fx, cur_fy, false, 0, 0);
                    mc_block(dec->cur_cb, dec->cs, (int)(dec->mh * 8u), fwd_cb, NULL, (int)((size_t)col * 8u), (int)(row * 8u), 8, 8, true, cfx, cfy, false, 0, 0);
                    mc_block(dec->cur_cr, dec->cs, (int)(dec->mh * 8u), fwd_cr, NULL, (int)((size_t)col * 8u), (int)(row * 8u), 8, 8, true, cfx, cfy, false, 0, 0);
                } else {
                    if (f.fwd) {
                        if (!update_mv(&br, fwd_f_code, full_pel_fwd, &pmv_fx, &cur_fx) ||
                            !update_mv(&br, fwd_f_code, full_pel_fwd, &pmv_fy, &cur_fy)) break;
                    }
                    if (f.bwd) {
                        if (!update_mv(&br, bwd_f_code, full_pel_bwd, &pmv_bx, &cur_bx) ||
                            !update_mv(&br, bwd_f_code, full_pel_bwd, &pmv_by, &cur_by)) break;
                    }
                    last_fwd = f.fwd != 0u;
                    last_bwd = f.bwd != 0u;
                    copy_mb_mc(dec, row, (size_t)col, dec->has_fwd && last_fwd, cur_fx, cur_fy, dec->has_bwd && last_bwd, cur_bx, cur_by);
                }
                if (f.pat) {
                    int cbp = decode_cbp(&br);
                    if (cbp < 0) break;
                    bool block_err = false;
                    for (int b = 0; b < 6; ++b) {
                        if ((cbp & (1 << (5 - b))) == 0) continue;
                        int comp = b < 4 ? 0 : b - 3;
                        int32_t blk[64];
                        if (!block_decode_non_intra(&br, blk, qs, dec->non_intra_q)) { block_err = true; break; }
                        uint8_t *plane = comp == 0 ? dec->cur_y : comp == 1 ? dec->cur_cb : dec->cur_cr;
                        size_t stride = comp == 0 ? dec->ys : dec->cs;
                        size_t bx = comp == 0 ? (size_t)col * 16u + (size_t)(b & 1) * 8u : (size_t)col * 8u;
                        size_t by = comp == 0 ? row * 16u + (size_t)(b >> 1) * 8u : row * 8u;
                        idct_add(blk, plane + by * stride + bx, stride, dec->idct_c);
                    }
                    if (block_err) break;
                }
            }
        }
    }

    if (pic_type == 3u) {
        div_status_t st = emit_yuv_to_rgba(dec, dec->cur_y, dec->cur_cb, dec->cur_cr,
                                           pic_type, dec->decoded_count++, out_frame);
        if (st == DIV_OK && out_has_frame) *out_has_frame = true;
        return st;
    }

    /* I or P frame: emit pending ref_bwd (display order reordering), then rotate refs. */
    div_status_t st = DIV_OK;
    if (dec->has_pending_bwd) {
        st = emit_yuv_to_rgba(dec, dec->ref_bwd_y, dec->ref_bwd_cb, dec->ref_bwd_cr,
                              dec->pending_bwd_type, dec->decoded_count++, out_frame);
        if (st == DIV_OK && out_has_frame) *out_has_frame = true;
        uint8_t *ty = dec->ref_fwd_y, *tcb = dec->ref_fwd_cb, *tcr = dec->ref_fwd_cr;
        dec->ref_fwd_y = dec->ref_bwd_y; dec->ref_fwd_cb = dec->ref_bwd_cb; dec->ref_fwd_cr = dec->ref_bwd_cr;
        dec->ref_bwd_y = dec->cur_y; dec->ref_bwd_cb = dec->cur_cb; dec->ref_bwd_cr = dec->cur_cr;
        dec->cur_y = ty; dec->cur_cb = tcb; dec->cur_cr = tcr;
        dec->has_fwd = true;
    } else {
        uint8_t *ty = dec->ref_bwd_y, *tcb = dec->ref_bwd_cb, *tcr = dec->ref_bwd_cr;
        dec->ref_bwd_y = dec->cur_y; dec->ref_bwd_cb = dec->cur_cb; dec->ref_bwd_cr = dec->cur_cr;
        dec->cur_y = ty; dec->cur_cb = tcb; dec->cur_cr = tcr;
        dec->has_pending_bwd = true;
    }
    dec->has_bwd = true;
    dec->pending_bwd_type = pic_type;
    return st;
}

div_status_t div_mpeg1_video_decode_ps_frame_n(const uint8_t *ps_data, size_t ps_size,
                                               uint32_t target_frame,
                                               div_mpeg1_video_frame_t *out_frame)
{
    if (!ps_data || !out_frame) return DIV_ERR_INVALID;
    memset(out_frame, 0, sizeof *out_frame);
    div_mpeg1_demuxer_t demux;
    div_status_t st = div_mpeg1_init_memory(&demux, ps_data, ps_size);
    if (st != DIV_OK) return st;

    size_t es_cap = 1024u * 1024u, es_len = 0u;
    uint8_t *es = malloc(es_cap);
    if (!es) return DIV_ERR_INTERNAL;
    div_mpeg1_video_decoder_t dec;
    div_mpeg1_video_decoder_init(&dec);
    bool found = false;
    uint32_t cur_idx = 0u;

    while (!demux.at_end && !found) {
        st = div_mpeg1_step(&demux);
        if (st != DIV_OK) break;
        div_mpeg1_packet_t pkt;
        while (div_mpeg1_dequeue_audio(&demux, &pkt)) {}
        while (div_mpeg1_dequeue_video(&demux, &pkt)) {
            if (pkt.offset > ps_size || pkt.size > ps_size - pkt.offset) continue;
            if (es_len + pkt.size > es_cap) {
                size_t new_cap = es_cap;
                while (new_cap < es_len + pkt.size && new_cap < 8u * 1024u * 1024u) new_cap *= 2u;
                if (es_len + pkt.size > new_cap) { es_len = 0u; }
                else {
                    uint8_t *g = realloc(es, new_cap);
                    if (!g) { st = DIV_ERR_INTERNAL; break; }
                    es = g; es_cap = new_cap;
                }
            }
            memcpy(es + es_len, ps_data + pkt.offset, pkt.size);
            es_len += pkt.size;

            size_t pos = 0u;
            while (!found && (pos = start_code(es, es_len, pos)) < es_len) {
                uint8_t sc = es[pos + 3];
                if (sc == 0xB3u) {
                    size_t next = start_code(es, es_len, pos + 4u);
                    if (next >= es_len) break;
                    (void)div_mpeg1_video_decode_seq_header(&dec, es + pos, next - pos);
                    pos = next;
                } else if (sc == 0x00u && dec.initialized) {
                    size_t next = pos + 4u;
                    while ((next = start_code(es, es_len, next)) < es_len) {
                        uint8_t nsc = es[next + 3];
                        if (nsc == 0x00u || nsc == 0xB3u || nsc == 0xB7u || nsc == 0xB8u) break;
                        next += 4u;
                    }
                    if (next >= es_len) break;
                    div_mpeg1_video_frame_t tmp = {0};
                    bool has_frame = false;
                    div_status_t dst = div_mpeg1_video_decode_es_picture(&dec, es + pos, next - pos, &tmp, &has_frame);
                    if (dst == DIV_OK && has_frame) {
                        if (cur_idx == target_frame) { *out_frame = tmp; found = true; }
                        else div_mpeg1_video_frame_free(&tmp);
                        ++cur_idx;
                    } else {
                        div_mpeg1_video_frame_free(&tmp);
                    }
                    pos = next;
                } else {
                    pos += 4u;
                }
            }
            if (pos > 0u && pos <= es_len) {
                memmove(es, es + pos, es_len - pos);
                es_len -= pos;
            }
        }
        if (st != DIV_OK) break;
    }

    if (!found && dec.initialized) {
        size_t pos = start_code(es, es_len, 0u);
        if (pos < es_len && es[pos + 3] == 0x00u) {
            div_mpeg1_video_frame_t tmp = {0};
            bool has_frame = false;
            if (div_mpeg1_video_decode_es_picture(&dec, es + pos, es_len - pos, &tmp, &has_frame) == DIV_OK && has_frame) {
                if (cur_idx == target_frame) { *out_frame = tmp; found = true; }
                else div_mpeg1_video_frame_free(&tmp);
                ++cur_idx;
            } else {
                div_mpeg1_video_frame_free(&tmp);
            }
        }
    }
    if (!found && dec.initialized) {
        div_mpeg1_video_frame_t tmp = {0};
        bool has_frame = false;
        if (div_mpeg1_video_decoder_drain(&dec, &tmp, &has_frame) == DIV_OK && has_frame) {
            if (cur_idx == target_frame) { *out_frame = tmp; found = true; }
            else div_mpeg1_video_frame_free(&tmp);
        }
    }
    free(es);
    div_mpeg1_video_decoder_free(&dec);
    return found ? DIV_OK : DIV_ERR_BOUNDS;
}

div_status_t div_mpeg1_stream_init(div_mpeg1_stream_t *s, const uint8_t *ps_data, size_t ps_size)
{
    if (!s || !ps_data || ps_size == 0u) return DIV_ERR_INVALID;
    memset(s, 0, sizeof *s);
    div_status_t st = div_mpeg1_init_memory(&s->demux, ps_data, ps_size);
    if (st != DIV_OK) return st;
    s->es_cap = 65536u;
    s->es = malloc(s->es_cap);
    if (!s->es) return DIV_ERR_INTERNAL;
    div_mpeg1_video_decoder_init(&s->dec);
    s->ps_data = ps_data;
    s->ps_size = ps_size;
    s->initialized = true;
    return DIV_OK;
}

void div_mpeg1_stream_skip(div_mpeg1_stream_t *s)
{
    if (!s) return;
    s->skipped = true;
    s->finished = true;
}

void div_mpeg1_stream_free(div_mpeg1_stream_t *s)
{
    if (!s) return;
    free(s->es);
    div_mpeg1_video_decoder_free(&s->dec);
    memset(s, 0, sizeof *s);
}

static void stream_compact_es(div_mpeg1_stream_t *s, size_t pos)
{
    if (pos == 0u) return;
    if (pos >= s->es_len) {
        s->es_len = 0u;
    } else {
        memmove(s->es, s->es + pos, s->es_len - pos);
        s->es_len -= pos;
    }
}

div_status_t div_mpeg1_stream_next_frame(div_mpeg1_stream_t *s, div_mpeg1_video_frame_t *out_frame)
{
    if (!s || !out_frame) return DIV_ERR_INVALID;
    memset(out_frame, 0, sizeof *out_frame);
    if (!s->initialized || s->skipped || s->finished) return DIV_ERR_BOUNDS;

    for (;;) {
        size_t pos = 0u;
        while ((pos = start_code(s->es, s->es_len, pos)) < s->es_len) {
            uint8_t sc = s->es[pos + 3];
            if (sc == 0xB3u) {
                size_t next = start_code(s->es, s->es_len, pos + 4u);
                if (next >= s->es_len) break;
                (void)div_mpeg1_video_decode_seq_header(&s->dec, s->es + pos, next - pos);
                pos = next;
            } else if (sc == 0x00u && s->dec.initialized) {
                size_t next = pos + 4u;
                while ((next = start_code(s->es, s->es_len, next)) < s->es_len) {
                    uint8_t nsc = s->es[next + 3];
                    if (nsc == 0x00u || nsc == 0xB3u || nsc == 0xB7u || nsc == 0xB8u) break;
                    next += 4u;
                }
                if (next >= s->es_len && !s->demux.at_end) break;
                size_t unit_len = (next < s->es_len ? next : s->es_len) - pos;
                div_mpeg1_video_frame_t tmp = {0};
                bool has_frame = false;
                div_status_t dst = div_mpeg1_video_decode_es_picture(&s->dec, s->es + pos, unit_len, &tmp, &has_frame);
                pos = (next < s->es_len) ? next : s->es_len;
                stream_compact_es(s, pos);
                pos = 0u;
                if (dst == DIV_OK && has_frame) {
                    *out_frame = tmp;
                    ++s->frames_emitted;
                    return DIV_OK;
                }
                div_mpeg1_video_frame_free(&tmp);
            } else if (sc == 0xB7u) {
                pos += 4u;
            } else {
                size_t next = start_code(s->es, s->es_len, pos + 4u);
                if (next >= s->es_len && !s->demux.at_end) break;
                pos = (next < s->es_len) ? next : s->es_len;
            }
        }
        stream_compact_es(s, pos);

        if (!s->demux.at_end) {
            div_status_t st = div_mpeg1_step(&s->demux);
            if (st != DIV_OK) { s->finished = true; return st; }
            div_mpeg1_packet_t pkt;
            while (div_mpeg1_dequeue_audio(&s->demux, &pkt)) {}
            while (div_mpeg1_dequeue_video(&s->demux, &pkt)) {
                if (pkt.offset > s->ps_size || pkt.size > s->ps_size - pkt.offset) continue;
                if (s->es_len + pkt.size > s->es_cap) {
                    size_t new_cap = s->es_cap;
                    while (new_cap < s->es_len + pkt.size && new_cap < 8u * 1024u * 1024u) new_cap *= 2u;
                    if (s->es_len + pkt.size > new_cap) { s->es_len = 0u; continue; }
                    uint8_t *g = realloc(s->es, new_cap);
                    if (!g) { s->finished = true; return DIV_ERR_INTERNAL; }
                    s->es = g; s->es_cap = new_cap;
                }
                memcpy(s->es + s->es_len, s->ps_data + pkt.offset, pkt.size);
                s->es_len += pkt.size;
            }
            continue;
        }

        if (!s->drained && s->dec.initialized) {
            s->drained = true;
            div_mpeg1_video_frame_t tmp = {0};
            bool has_frame = false;
            if (div_mpeg1_video_decoder_drain(&s->dec, &tmp, &has_frame) == DIV_OK && has_frame) {
                *out_frame = tmp;
                ++s->frames_emitted;
                return DIV_OK;
            }
            div_mpeg1_video_frame_free(&tmp);
        }
        s->finished = true;
        return DIV_ERR_BOUNDS;
    }
}
