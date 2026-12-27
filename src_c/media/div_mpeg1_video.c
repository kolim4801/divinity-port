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
