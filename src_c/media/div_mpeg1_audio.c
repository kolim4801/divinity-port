/* SPDX-License-Identifier: GPL-3.0-or-later
 * Clean-room ISO/IEC 11172-3 MPEG-1 Layer II (MP2) audio decoder. */
#include "divinity/media.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t bit_pos;
} mp2_br_t;

static size_t mp2_left(const mp2_br_t *b)
{
    size_t total = b->size * 8u;
    return b->bit_pos <= total ? total - b->bit_pos : 0u;
}

static uint32_t mp2_get(mp2_br_t *b, unsigned n)
{
    uint32_t v = 0u;
    if (n == 0u || n > 32u || mp2_left(b) < n) {
        b->bit_pos = b->size * 8u;
        return 0u;
    }
    for (unsigned i = 0; i < n; ++i) {
        size_t p = b->bit_pos + i;
        v = (v << 1) | ((b->data[p >> 3] >> (7u - (p & 7u))) & 1u);
    }
    b->bit_pos += n;
    return v;
}

static double bessel_i0(double x)
{
    double sum = 1.0, term = 1.0, y = x * x * 0.25;
    for (int k = 1; k < 25; ++k) {
        term *= y / ((double)k * (double)k);
        sum += term;
        if (term < 1e-12 * sum) break;
    }
    return sum;
}

void div_mp2_decoder_init(div_mp2_decoder_t *dec)
{
    if (!dec) return;
    memset(dec, 0, sizeof *dec);
    /* Clean-room PQMF 512-tap Kaiser-windowed sinc synthesis prototype filter. */
    const double beta = 6.5;
    const double i0_beta = bessel_i0(beta);
    for (int i = 0; i < 512; ++i) {
        double t = (double)i - 255.5;
        double sinc = (fabs(t) < 1e-9) ? (1.0 / 32.0) : (sin(M_PI * t / 32.0) / (M_PI * t));
        double r = ((double)i - 255.5) / 255.5;
        double arg = 1.0 - r * r;
        double win = (arg > 0.0) ? (bessel_i0(beta * sqrt(arg)) / i0_beta) : 0.0;
        double c = sinc * win * 2.0;
        /* Alternate sign of odd 64-tap blocks for ISO 11172-3 matrixing convention. */
        if (((i >> 6) & 1) != 0) c = -c;
        dec->proto_win[i] = c;
    }
    for (int i = 0; i < 64; ++i) {
        for (int k = 0; k < 32; ++k) {
            dec->synth_cos[k][i] = cos((double)(16 + i) * (double)(2 * k + 1) * (M_PI / 64.0));
        }
    }
    dec->initialized = true;
}

static const uint16_t k_mp2_bitrate_kbps[16] = {
    0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0
};
static const uint32_t k_mp2_sr[4] = { 44100u, 48000u, 32000u, 0u };

/* ISO/IEC 11172-3 Table B.2a..d quantization step counts (1..15) and grouping flag. */
static const uint16_t k_q_levels[16] = {
    3, 5, 7, 9, 15, 31, 63, 127, 255, 511, 1023, 2047, 4095, 8191, 16383, 65535
};
static const uint8_t k_q_bits[16] = {
    5, 7, 3, 10, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 16
};
static const uint8_t k_q_grouped[16] = {
    1, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

/* Maps (table_id, subband, alloc_idx) -> index into k_q_levels[] (0..15) or -1 if unused.
 * table_id: 0=B.2a (27), 1=B.2b (30), 2=B.2c (8), 3=B.2d (12). */
static uint8_t mp2_nbal(int table_id, int sb)
{
    if (table_id == 0 || table_id == 1) {
        if (sb < 3) return 4u;
        if (sb < 11) return 4u;
        if (sb < 23) return 3u;
        return 2u;
    }
    if (sb < 2) return 4u;
    return 3u;
}

static int mp2_q_index(int table_id, int sb, unsigned idx)
{
    if (idx == 0u) return -1;
    if (table_id == 0 || table_id == 1) {
        if (sb < 3) {
            static const int8_t m[16] = {-1, 0, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, -1};
            return idx < 16u ? m[idx] : -1;
        }
        if (sb < 11) {
            static const int8_t m[16] = {-1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15};
            return idx < 16u ? m[idx] : -1;
        }
        if (sb < 23) {
            static const int8_t m[8] = {-1, 0, 1, 2, 3, 4, 5, 15};
            return idx < 8u ? m[idx] : -1;
        }
        static const int8_t m[4] = {-1, 0, 1, 15};
        return idx < 4u ? m[idx] : -1;
    }
    if (sb < 2) {
        static const int8_t m[16] = {-1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};
        return idx < 16u ? m[idx] : -1;
    }
    static const int8_t m[8] = {-1, 0, 1, 2, 3, 4, 5, 6};
    return idx < 8u ? m[idx] : -1;
}

static int mp2_select_table(uint32_t sr, uint32_t bitrate_per_ch, uint32_t *out_sblimit)
{
    if (sr == 48000u) {
        if (bitrate_per_ch >= 56u) { *out_sblimit = 27u; return 0; }
        *out_sblimit = 8u; return 2;
    }
    if (bitrate_per_ch <= 48u) {
        *out_sblimit = (sr == 32000u) ? 12u : 8u;
        return (sr == 32000u) ? 3 : 2;
    }
    if (bitrate_per_ch <= 80u) {
        *out_sblimit = 27u; return 0;
    }
    *out_sblimit = 30u; return 1;
}

static void mp2_synth_subband(div_mp2_decoder_t *dec, int ch, const double sb_samples[32],
                              int16_t *out_pcm, size_t out_stride, size_t sample_idx)
{
    double *buf = dec->synth_buf[ch];
    uint32_t pos = dec->synth_pos[ch];
    pos = (pos + 1024u - 64u) & 1023u;
    dec->synth_pos[ch] = pos;
    for (int i = 0; i < 64; ++i) {
        double sum = 0.0;
        for (int k = 0; k < 32; ++k) sum += dec->synth_cos[k][i] * sb_samples[k];
        buf[(pos + (uint32_t)i) & 1023u] = sum;
    }
    double u[512];
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 32; ++j) {
            u[i * 64 + j]      = buf[(pos + (uint32_t)(i * 128 + j)) & 1023u];
            u[i * 64 + 32 + j] = buf[(pos + (uint32_t)(i * 128 + 96 + j)) & 1023u];
        }
    }
    for (int j = 0; j < 32; ++j) {
        double acc = 0.0;
        for (int i = 0; i < 16; ++i) {
            acc += u[j + i * 32] * dec->proto_win[j + i * 32];
        }
        double scaled = acc * 32767.0;
        if (scaled > 32767.0) scaled = 32767.0;
        if (scaled < -32768.0) scaled = -32768.0;
        out_pcm[(sample_idx + (size_t)j) * out_stride + (size_t)ch] = (int16_t)llround(scaled);
    }
}

div_status_t div_mp2_decode_frame(div_mp2_decoder_t *dec, const uint8_t *data, size_t len,
                                  size_t *out_consumed, int16_t *out_pcm,
                                  size_t max_frames, size_t *out_frames)
{
    if (out_consumed) *out_consumed = 0u;
    if (out_frames) *out_frames = 0u;
    if (!dec || !data || len < 4u) return DIV_ERR_INVALID;
    if (!dec->initialized) div_mp2_decoder_init(dec);

    /* Find MPEG-1 Layer II syncword (11 ones + ID=1 + Layer=10 -> b0=0xFF, (b1&0xFE)==0xFC). */
    size_t sync = 0u;
    while (sync + 4u <= len) {
        if (data[sync] == 0xFFu && (data[sync + 1u] & 0xFEu) == 0xFCu) break;
        ++sync;
    }
    if (sync + 4u > len) {
        if (out_consumed) *out_consumed = len > 3u ? len - 3u : 0u;
        return DIV_ERR_BOUNDS;
    }
    const uint8_t *hdr = data + sync;
    bool has_crc = (hdr[1] & 1u) == 0u;
    uint32_t br_idx = (hdr[2] >> 4) & 0x0Fu;
    uint32_t sr_idx = (hdr[2] >> 2) & 0x03u;
    uint32_t padding = (hdr[2] >> 1) & 0x01u;
    uint32_t mode = (hdr[3] >> 6) & 0x03u;
    uint32_t mode_ext = (hdr[3] >> 4) & 0x03u;
    if (br_idx == 0u || br_idx == 15u || sr_idx == 3u) {
        if (out_consumed) *out_consumed = sync + 1u;
        return DIV_ERR_INVALID;
    }
    uint32_t bitrate = k_mp2_bitrate_kbps[br_idx];
    uint32_t sr = k_mp2_sr[sr_idx];
    uint32_t channels = (mode == 3u) ? 1u : 2u;
    size_t frame_bytes = (size_t)(144u * bitrate * 1000u / sr + padding);
    if (frame_bytes < 8u || sync + frame_bytes > len) {
        if (out_consumed) *out_consumed = sync;
        return DIV_ERR_BOUNDS;
    }
    if (max_frames < 1152u) return DIV_ERR_BOUNDS;

    uint32_t sblimit = 27u;
    int table_id = mp2_select_table(sr, bitrate / channels, &sblimit);
    uint32_t jsbound = (mode == 1u) ? (uint32_t)(4u + 4u * mode_ext) : sblimit;
    if (jsbound > sblimit) jsbound = sblimit;

    mp2_br_t br = { hdr + 4u, frame_bytes - 4u, has_crc ? 16u : 0u };
    uint8_t alloc[2][32];
    uint8_t scfsi[2][32];
    double sf[2][32][3];
    memset(alloc, 0, sizeof alloc);
    memset(scfsi, 0, sizeof scfsi);
    memset(sf, 0, sizeof sf);

    double sf_lut[64];
    for (int i = 0; i < 63; ++i) sf_lut[i] = pow(2.0, (3.0 - (double)i) / 3.0);
    sf_lut[63] = 0.0;

    for (uint32_t sb = 0; sb < jsbound; ++sb) {
        uint8_t nb = mp2_nbal(table_id, (int)sb);
        for (uint32_t ch = 0; ch < channels; ++ch) alloc[ch][sb] = (uint8_t)mp2_get(&br, nb);
    }
    for (uint32_t sb = jsbound; sb < sblimit; ++sb) {
        uint8_t nb = mp2_nbal(table_id, (int)sb);
        uint8_t v = (uint8_t)mp2_get(&br, nb);
        alloc[0][sb] = v;
        if (channels == 2u) alloc[1][sb] = v;
    }
    for (uint32_t sb = 0; sb < sblimit; ++sb) {
        for (uint32_t ch = 0; ch < channels; ++ch) {
            if (alloc[ch][sb]) scfsi[ch][sb] = (uint8_t)mp2_get(&br, 2u);
        }
    }
    for (uint32_t sb = 0; sb < sblimit; ++sb) {
        for (uint32_t ch = 0; ch < channels; ++ch) {
            if (!alloc[ch][sb]) continue;
            uint32_t s0, s1, s2;
            switch (scfsi[ch][sb]) {
            case 0:
                s0 = mp2_get(&br, 6u); s1 = mp2_get(&br, 6u); s2 = mp2_get(&br, 6u);
                sf[ch][sb][0] = sf_lut[s0 & 63u]; sf[ch][sb][1] = sf_lut[s1 & 63u]; sf[ch][sb][2] = sf_lut[s2 & 63u];
                break;
            case 1:
                s0 = mp2_get(&br, 6u); s2 = mp2_get(&br, 6u);
                sf[ch][sb][0] = sf_lut[s0 & 63u]; sf[ch][sb][1] = sf_lut[s0 & 63u]; sf[ch][sb][2] = sf_lut[s2 & 63u];
                break;
            case 2:
                s0 = mp2_get(&br, 6u);
                sf[ch][sb][0] = sf[ch][sb][1] = sf[ch][sb][2] = sf_lut[s0 & 63u];
                break;
            default:
                s0 = mp2_get(&br, 6u); s1 = mp2_get(&br, 6u);
                sf[ch][sb][0] = sf_lut[s0 & 63u]; sf[ch][sb][1] = sf_lut[s1 & 63u]; sf[ch][sb][2] = sf_lut[s1 & 63u];
                break;
            }
        }
    }

    dec->sample_rate = sr;
    dec->bitrate_kbps = bitrate;
    dec->channels = channels;
    double samples[2][3][32];
    for (uint32_t part = 0; part < 3u; ++part) {
        for (uint32_t gr = 0; gr < 4u; ++gr) {
            memset(samples, 0, sizeof samples);
            for (uint32_t sb = 0; sb < jsbound; ++sb) {
                for (uint32_t ch = 0; ch < channels; ++ch) {
                    int qi = mp2_q_index(table_id, (int)sb, alloc[ch][sb]);
                    if (qi < 0) continue;
                    uint32_t nl = k_q_levels[qi];
                    uint8_t nb = k_q_bits[qi];
                    if (k_q_grouped[qi]) {
                        uint32_t c = mp2_get(&br, nb);
                        uint32_t s0 = c % nl; c /= nl;
                        uint32_t s1 = c % nl; c /= nl;
                        uint32_t s2 = c % nl;
                        double sfc = sf[ch][sb][part];
                        samples[ch][0][sb] = ((2.0 * (double)s0 + 1.0) / (double)nl - 1.0) * sfc;
                        samples[ch][1][sb] = ((2.0 * (double)s1 + 1.0) / (double)nl - 1.0) * sfc;
                        samples[ch][2][sb] = ((2.0 * (double)s2 + 1.0) / (double)nl - 1.0) * sfc;
                    } else {
                        double sfc = sf[ch][sb][part];
                        for (uint32_t j = 0; j < 3u; ++j) {
                            uint32_t code = mp2_get(&br, nb);
                            samples[ch][j][sb] = ((2.0 * (double)code + 1.0) / (double)nl - 1.0) * sfc;
                        }
                    }
                }
            }
            for (uint32_t sb = jsbound; sb < sblimit; ++sb) {
                int qi = mp2_q_index(table_id, (int)sb, alloc[0][sb]);
                if (qi < 0) continue;
                uint32_t nl = k_q_levels[qi];
                uint8_t nb = k_q_bits[qi];
                if (k_q_grouped[qi]) {
                    uint32_t c = mp2_get(&br, nb);
                    uint32_t s0 = c % nl; c /= nl;
                    uint32_t s1 = c % nl; c /= nl;
                    uint32_t s2 = c % nl;
                    uint32_t codes[3] = { s0, s1, s2 };
                    for (uint32_t j = 0; j < 3u; ++j) {
                        double v = (2.0 * (double)codes[j] + 1.0) / (double)nl - 1.0;
                        samples[0][j][sb] = v * sf[0][sb][part];
                        if (channels == 2u) samples[1][j][sb] = v * sf[1][sb][part];
                    }
                } else {
                    for (uint32_t j = 0; j < 3u; ++j) {
                        uint32_t code = mp2_get(&br, nb);
                        double v = (2.0 * (double)code + 1.0) / (double)nl - 1.0;
                        samples[0][j][sb] = v * sf[0][sb][part];
                        if (channels == 2u) samples[1][j][sb] = v * sf[1][sb][part];
                    }
                }
            }
            if (out_pcm) {
                size_t base = (size_t)(part * 384u + gr * 96u);
                for (uint32_t j = 0; j < 3u; ++j) {
                    for (uint32_t ch = 0; ch < channels; ++ch) {
                        mp2_synth_subband(dec, (int)ch, samples[ch][j], out_pcm, channels, base + (size_t)(j * 32u));
                    }
                }
            }
        }
    }
    dec->frames_decoded += 1152u;
    if (out_consumed) *out_consumed = sync + frame_bytes;
    if (out_frames) *out_frames = 1152u;
    return DIV_OK;
}

div_status_t div_mp2_decode_ps_audio(const uint8_t *ps_data, size_t ps_size,
                                     size_t max_out_frames,
                                     int16_t **out_pcm, size_t *out_frames,
                                     uint32_t *out_sample_rate, uint32_t *out_channels)
{
    if (!ps_data || !out_pcm || !out_frames) return DIV_ERR_INVALID;
    *out_pcm = NULL;
    *out_frames = 0u;
    if (out_sample_rate) *out_sample_rate = 0u;
    if (out_channels) *out_channels = 0u;
    if (max_out_frames == 0u) max_out_frames = 48000u * 10u;

    div_mpeg1_demuxer_t demux;
    div_status_t st = div_mpeg1_init_memory(&demux, ps_data, ps_size);
    if (st != DIV_OK) return st;

    uint8_t *es = malloc(256u * 1024u);
    int16_t *pcm = malloc(max_out_frames * 2u * sizeof(int16_t));
    if (!es || !pcm) { free(es); free(pcm); return DIV_ERR_INTERNAL; }
    size_t es_len = 0u, es_cap = 256u * 1024u, produced = 0u;
    uint32_t first_channels = 0u;
    div_mp2_decoder_t dec;
    div_mp2_decoder_init(&dec);
    int16_t frame_buf[1152u * 2u];

    while (!demux.at_end && produced + 1152u <= max_out_frames) {
        st = div_mpeg1_step(&demux);
        if (st != DIV_OK) break;
        div_mpeg1_packet_t pkt;
        while (div_mpeg1_dequeue_video(&demux, &pkt)) {}
        while (div_mpeg1_dequeue_audio(&demux, &pkt)) {
            if (pkt.offset > ps_size || pkt.size > ps_size - pkt.offset) continue;
            if (pkt.size > es_cap - es_len) {
                size_t keep = es_len > 4096u ? 4096u : es_len;
                memmove(es, es + (es_len - keep), keep);
                es_len = keep;
                if (pkt.size > es_cap - es_len) continue;
            }
            memcpy(es + es_len, ps_data + pkt.offset, pkt.size);
            es_len += pkt.size;
            size_t pos = 0u;
            while (pos + 4u <= es_len && produced + 1152u <= max_out_frames) {
                size_t consumed = 0u, got = 0u;
                div_status_t dst = div_mp2_decode_frame(&dec, es + pos, es_len - pos,
                                                        &consumed, frame_buf, 1152u, &got);
                if (dst == DIV_OK && consumed > 0u) {
                    if (first_channels == 0u) first_channels = dec.channels;
                    if (dec.channels != first_channels) { st = DIV_ERR_INVALID; break; }
                    memcpy(pcm + produced * first_channels, frame_buf, got * first_channels * sizeof(int16_t));
                    produced += got;
                    pos += consumed;
                } else if (dst == DIV_ERR_BOUNDS) {
                    if (consumed > 0u) pos += consumed;
                    break;
                } else {
                    pos += consumed ? consumed : 1u;
                }
            }
            if (pos > 0u) {
                memmove(es, es + pos, es_len - pos);
                es_len -= pos;
            }
            if (st != DIV_OK) break;
        }
    }
    free(es);
    if (st != DIV_OK || produced == 0u || dec.sample_rate == 0u || first_channels == 0u) {
        free(pcm);
        return st != DIV_OK ? st : DIV_ERR_INVALID;
    }
    *out_pcm = pcm;
    *out_frames = produced;
    if (out_sample_rate) *out_sample_rate = dec.sample_rate;
    if (out_channels) *out_channels = first_channels;
    return DIV_OK;
}
