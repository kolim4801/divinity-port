#include "divinity/audio.h"

#include <math.h>
#include <string.h>

static uint16_t read_u16_le(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_u32_le(const uint8_t *p)
{
    return read_u16_le(p) | ((uint32_t)read_u16_le(p + 2) << 16);
}

static uint32_t ogg_crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = 0;
    for (size_t i = 0; i < size; ++i) {
        uint8_t byte = (i >= 22 && i < 26) ? 0 : data[i];
        crc ^= (uint32_t)byte << 24;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04c11db7u : crc << 1;
    }
    return crc;
}

static bool valid_rate(uint32_t rate)
{
    return rate >= 8000u && rate <= 192000u;
}

static bool valid_format(uint16_t channels, uint16_t bits)
{
    return (channels == 1 || channels == 2) && (bits == 8 || bits == 16 || bits == 24);
}

div_status_t div_wav_parse_header(const uint8_t *data, size_t size, div_wav_pcm_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    *out = (div_wav_pcm_t){0};
    if (!data || size < 12 || memcmp(data, "RIFF", 4) || memcmp(data + 8, "WAVE", 4))
        return DIV_ERR_INVALID;
    size_t riff = read_u32_le(data + 4);
    if (riff < 4 || riff > size - 8) return DIV_ERR_BOUNDS;
    size_t end = riff + 8;
    div_wav_pcm_t pcm = {0};
    uint16_t align = 0;
    for (size_t pos = 12; pos < end;) {
        if (end - pos < 8) return DIV_ERR_BOUNDS;
        const uint8_t *tag = data + pos;
        size_t len = read_u32_le(tag + 4);
        pos += 8;
        if (len > end - pos) return DIV_ERR_BOUNDS;
        const uint8_t *body = data + pos;
        if (!memcmp(tag, "fmt ", 4)) {
            if (align || len < 16) return DIV_ERR_INVALID;
            pcm.channels = read_u16_le(body + 2);
            pcm.sample_rate = read_u32_le(body + 4);
            align = read_u16_le(body + 12);
            pcm.bits_per_sample = read_u16_le(body + 14);
            if (read_u16_le(body) != 1 || !valid_rate(pcm.sample_rate) ||
                !valid_format(pcm.channels, pcm.bits_per_sample)) return DIV_ERR_UNSUPPORTED;
            if (align != pcm.channels * (pcm.bits_per_sample / 8)) return DIV_ERR_INVALID;
        } else if (!memcmp(tag, "data", 4)) {
            if (pcm.pcm_bytes || !len) return DIV_ERR_INVALID;
            pcm.pcm_bytes = body;
            pcm.data_offset = pos;
            pcm.data_size = len;
        }
        pos += len;
        if (len & 1u) {
            if (pos == end) return DIV_ERR_BOUNDS;
            ++pos;
        }
    }
    if (!align || !pcm.pcm_bytes || pcm.data_size % align) return DIV_ERR_INVALID;
    pcm.frame_count = pcm.data_size / align;
    pcm.is_valid = true;
    *out = pcm;
    return DIV_OK;
}

static int16_t decode_sample(const uint8_t *p, size_t bytes)
{
    if (bytes == 1) return (int16_t)(((int)p[0] - 128) * 256);
    int value = read_u16_le(p + bytes - 2);
    return (int16_t)(value >= 32768 ? value - 65536 : value);
}

div_status_t div_wav_decode_i16_stereo(const div_wav_pcm_t *pcm, int16_t *out,
                                       size_t capacity, size_t *frames)
{
    if (!frames) return DIV_ERR_INVALID;
    *frames = 0;
    if (!pcm || !pcm->is_valid || !pcm->pcm_bytes || !out ||
        !valid_format(pcm->channels, pcm->bits_per_sample)) return DIV_ERR_INVALID;
    size_t bytes = pcm->bits_per_sample / 8;
    size_t stride = bytes * pcm->channels;
    if (pcm->frame_count > capacity || pcm->frame_count > SIZE_MAX / sizeof(*out) / 2 ||
        pcm->frame_count > pcm->data_size / stride) return DIV_ERR_BOUNDS;
    for (size_t n = 0; n < pcm->frame_count; ++n) {
        size_t i = stride >= 4 ? n : pcm->frame_count - 1 - n;
        const uint8_t *p = pcm->pcm_bytes + i * stride;
        int16_t left = decode_sample(p, bytes);
        int16_t right = pcm->channels == 1 ? left : decode_sample(p + bytes, bytes);
        out[2*i] = left;
        out[2*i+1] = right;
    }
    *frames = pcm->frame_count;
    return DIV_OK;
}

div_status_t div_ogg_verify_header(const uint8_t *data, size_t size, div_ogg_info_t *out)
{
    if (!out) return DIV_ERR_INVALID;
    *out = (div_ogg_info_t){0};
    if (!data || size < 27 || memcmp(data, "OggS", 4) || data[4] || (data[5] & 0xf9u) || !(data[5] & 0x02u))
        return DIV_ERR_INVALID;
    if (data[5] & 0x04u) return DIV_ERR_INVALID;
    if (read_u32_le(data + 6) || read_u32_le(data + 10)) return DIV_ERR_INVALID;
    size_t segments = data[26];
    if (!segments || segments > size - 27) return DIV_ERR_BOUNDS;
    if (segments != 1u || data[27] != 30u) return DIV_ERR_INVALID;
    size_t offset = 27 + segments;
    size_t payload = 0;
    for (size_t i = 0; i < segments; ++i) payload += data[27+i];
    if (payload > size - offset || data[27] < 30) return DIV_ERR_BOUNDS;
    if (ogg_crc32(data, offset + payload) != read_u32_le(data + 22)) return DIV_ERR_INVALID;
    const uint8_t *id = data + offset;
    if (data[27] == 255 || memcmp(id, "\x01vorbis", 7) || read_u32_le(id + 7))
        return DIV_ERR_UNSUPPORTED;
    if (!id[11] || !read_u32_le(id + 12) || !(id[29] & 1u)) return DIV_ERR_INVALID;
    unsigned blocksize_0 = 1u << (id[28] & 0x0fu);
    unsigned blocksize_1 = 1u << (id[28] >> 4);
    if (blocksize_0 < 64u || blocksize_0 > 8192u ||
        blocksize_1 < 64u || blocksize_1 > 8192u || blocksize_0 > blocksize_1)
        return DIV_ERR_INVALID;
    *out = (div_ogg_info_t){
        .serial_number = read_u32_le(data + 14), .version = data[4],
        .channels = id[11], .sample_rate = read_u32_le(id + 12),
        .is_vorbis = true, .is_valid = true
    };
    return DIV_OK;
}

/* Explicit OST track IDs shared by acts 1 through 4. */
#define DD(n, name) {n, "DD_game_OST_MP3.zip", "Divine Divinity in-game OST MP3/" name ".mp3"}
#define BD(n, name) {n, "BG_ingame_soundtrack.zip", name ".mp3"}
static const div_music_cue_entry_t dd_tracks[] = {
    DD(1, "01 - Warrior"), DD(2, "02 - Dwarven Clockwork"),
    DD(3, "03 - Sorching Wind"), DD(4, "04 - Tangible Suspense"),
    DD(5, "05 - The Garden at the Edge of Nowhere"),
    DD(6, "06 - Roads Shaded by Green Eaves"),
    DD(7, "07 - Those who roam in the sewers"), DD(8, "08 - Halls Beneath the Ground")
};
static const div_music_cue_entry_t bd_tracks[] = {
    BD(1, "01 - 17cAmMix2"), BD(2, "02 - 18wizardMC"),
    BD(3, "03 - after grate war"), BD(4, "04 - amb creepP"),
    BD(5, "05 - ambiant1"), BD(6, "06 - ambiant2"),
    BD(7, "07 - ambiantStounage"), BD(8, "08 - beyond divinity")
};
#undef DD
#undef BD

const div_music_cue_entry_t *div_soundtrack_lookup_cue(div_campaign_id_t campaign,
                                                       uint32_t act, uint16_t cue_id)
{
    if (!act || act > 4 || !cue_id || cue_id > 8) return NULL;
    if (campaign == DIV_CAMPAIGN_DD1) return &dd_tracks[cue_id-1];
    if (campaign == DIV_CAMPAIGN_BD) return &bd_tracks[cue_id-1];
    return NULL;
}

div_status_t div_soundtrack_init(div_soundtrack_mixer_t *m, uint32_t rate, uint32_t ms)
{
    if (!m) return DIV_ERR_INVALID;
    *m = (div_soundtrack_mixer_t){0};
    if (!valid_rate(rate)) return DIV_ERR_INVALID;
    m->sample_rate = rate;
    m->crossfade_ms = ms ? ms : 300u;
    m->master_gain = 1.0f;
    m->mastering = DIV_MUSIC_MASTER_CLASSIC;
    return DIV_OK;
}

void div_soundtrack_set_mastering(div_soundtrack_mixer_t *m, div_music_mastering_mode_t mode)
{
    if (!m || (mode != DIV_MUSIC_MASTER_CLASSIC && mode != DIV_MUSIC_MASTER_REMASTERED))
        return;
    if (m->mastering != mode) {
        memset(m->eq_low_state, 0, sizeof(m->eq_low_state));
        memset(m->eq_high_state, 0, sizeof(m->eq_high_state));
        m->mastering = mode;
    }
}

void div_soundtrack_set_vorbis_hook(div_soundtrack_mixer_t *m, div_vorbis_hook_t hook)
{
    if (m) m->vorbis_hook = hook;
}

void div_soundtrack_set_mp3_hook(div_soundtrack_mixer_t *m, div_vorbis_hook_t hook)
{
    if (m) m->mp3_hook = hook;
}

uint64_t div_soundtrack_underruns(const div_soundtrack_mixer_t *m)
{
    return m ? m->underrun_count : 0;
}

static bool pcm_overlaps_slot(const int16_t *pcm, size_t capacity,
                              const div_music_slot_t *slot)
{
    if (!pcm || !slot->active || !slot->pcm_stereo) return false;
    uintptr_t a = (uintptr_t)pcm, b = (uintptr_t)slot->pcm_stereo;
    size_t bytes = capacity * sizeof(*pcm) * 2u;
    if (slot->frame_count > SIZE_MAX / sizeof(*pcm) / 2u) return true;
    size_t slot_bytes = slot->frame_count * sizeof(*pcm) * 2u;
    return a <= b ? b - a < bytes : a - b < slot_bytes;
}

static div_status_t load_slot(div_soundtrack_mixer_t *m, div_music_slot_t *slot,
                              uint16_t cue, const uint8_t *data, size_t size,
                              int16_t *pcm, size_t capacity, float gain, bool looping)
{
    if (!valid_rate(m->sample_rate) || !data || size < 4 || !pcm ||
        !isfinite(gain) || gain < 0 || gain > 16.0f) return DIV_ERR_INVALID;
    if (!capacity || capacity > SIZE_MAX / sizeof(*pcm) / 2) return DIV_ERR_BOUNDS;
    if (pcm_overlaps_slot(pcm, capacity, &m->current) ||
        pcm_overlaps_slot(pcm, capacity, &m->incoming)) return DIV_ERR_INVALID;
    for (size_t k = 0; k < 4; ++k)
        if (pcm_overlaps_slot(pcm, capacity, &m->retiring[k])) return DIV_ERR_INVALID;
    size_t frames = 0;
    div_status_t status;
    if (!memcmp(data, "RIFF", 4)) {
        div_wav_pcm_t wav;
        status = div_wav_parse_header(data, size, &wav);
        if (status != DIV_OK) return status;
        if (wav.sample_rate != m->sample_rate) return DIV_ERR_UNSUPPORTED;
        status = div_wav_decode_i16_stereo(&wav, pcm, capacity, &frames);
    } else if (!memcmp(data, "OggS", 4)) {
#ifdef DIV_HAVE_VORBISFILE
        /* The host supplies its vorbisfile adapter through the same hook. */
#endif
        if (!m->vorbis_hook.decode_i16_stereo) return DIV_ERR_UNSUPPORTED;
        uint32_t rate = 0;
        status = m->vorbis_hook.decode_i16_stereo(data, size, pcm, capacity, &frames, &rate);
        if (status == DIV_OK && rate != m->sample_rate) return DIV_ERR_UNSUPPORTED;
    } else if (!memcmp(data, "ID3", 3) ||
               (data[0] == 0xffu && (data[1] & 0xe0u) == 0xe0u)) {
        if (!m->mp3_hook.decode_i16_stereo) return DIV_ERR_UNSUPPORTED;
        uint32_t rate = 0;
        status = m->mp3_hook.decode_i16_stereo(data, size, pcm, capacity, &frames, &rate);
        if (status == DIV_OK && rate != m->sample_rate) return DIV_ERR_UNSUPPORTED;
    } else {
        return DIV_ERR_UNSUPPORTED;
    }
    if (status != DIV_OK) return status;
    if (!frames || frames > capacity) return DIV_ERR_BOUNDS;
    *slot = (div_music_slot_t){
        .pcm_stereo = pcm, .frame_count = frames, .sample_rate = m->sample_rate,
        .cue_id = cue, .gain = gain, .active = true, .looping = looping
    };
    return DIV_OK;
}

div_status_t div_soundtrack_start_cue(div_soundtrack_mixer_t *m, uint16_t cue,
                                      const uint8_t *data, size_t size, int16_t *pcm,
                                      size_t capacity, float gain, bool looping)
{
    if (!m) return DIV_ERR_INVALID;
    div_status_t status = load_slot(m, &m->current, cue, data, size, pcm, capacity, gain, looping);
    if (status != DIV_OK) return status;
    m->incoming = (div_music_slot_t){0};
    memset(m->retiring, 0, sizeof(m->retiring));
    memset(m->retiring_pos, 0, sizeof(m->retiring_pos));
    memset(m->retiring_total, 0, sizeof(m->retiring_total));
    memset(m->retiring_start_gain, 0, sizeof(m->retiring_start_gain));
    m->current_fade_start_weight = 1.0f;
    m->crossfading = false;
    m->crossfade_total_frames = m->crossfade_pos_frames = 0;
    return DIV_OK;
}

div_status_t div_soundtrack_crossfade_to(div_soundtrack_mixer_t *m, uint16_t cue,
                                         const uint8_t *data, size_t size, int16_t *pcm,
                                         size_t capacity, float gain, bool looping)
{
    if (!m) return DIV_ERR_INVALID;
    if ((!m->current.active && !m->crossfading) || !m->crossfade_ms)
        return div_soundtrack_start_cue(m, cue, data, size, pcm, capacity, gain, looping);
    div_music_slot_t next_slot = {0};
    div_status_t status = load_slot(m, &next_slot, cue, data, size, pcm, capacity, gain, looping);
    if (status != DIV_OK) return status;
    uint64_t duration = (uint64_t)m->sample_rate * m->crossfade_ms / 1000u;
    size_t total = duration > UINT32_MAX ? UINT32_MAX : (size_t)duration;
    total = total ? total : 1;
    if (!looping && next_slot.frame_count < total) total = next_slot.frame_count;
    const div_music_slot_t *outgoing = m->crossfading ? &m->incoming : &m->current;
    if (outgoing->active && !outgoing->looping) {
        size_t rem = outgoing->frame_pos < outgoing->frame_count
            ? outgoing->frame_count - outgoing->frame_pos : 0;
        if (rem > 0 && rem < total) total = rem;
    }
    for (size_t k = 0; k < 4; ++k) {
        if (!m->retiring[k].active) continue;
        float rem_w = m->retiring_total[k]
            ? 1.0f - (float)m->retiring_pos[k] / (float)m->retiring_total[k] : 0.0f;
        float cur_g = m->retiring_start_gain[k] * fmaxf(0.0f, rem_w);
        if (cur_g <= 1e-6f) {
            m->retiring[k].active = false;
        } else {
            m->retiring_start_gain[k] = cur_g;
            m->retiring_pos[k] = 0;
            m->retiring_total[k] = total;
        }
    }
    if (m->crossfading) {
        double ratio = m->crossfade_total_frames
                           ? (double)m->crossfade_pos_frames / (double)m->crossfade_total_frames
                           : 1.0;
        if (ratio < 0.0) ratio = 0.0;
        if (ratio > 1.0) ratio = 1.0;
        float current_effective = m->current.gain * m->current_fade_start_weight *
                                  (float)(1.0 - ratio);
        if (m->current.active && current_effective > 1e-6f) {
            size_t chosen = 0;
            float quietest = INFINITY;
            for (size_t k = 0; k < 4; ++k) {
                if (!m->retiring[k].active) { chosen = k; break; }
                if (m->retiring_start_gain[k] < quietest) {
                    quietest = m->retiring_start_gain[k];
                    chosen = k;
                }
            }
            if (!m->retiring[chosen].active || current_effective >= quietest) {
                m->retiring[chosen] = m->current;
                m->retiring_pos[chosen] = 0;
                m->retiring_total[chosen] = total;
                m->retiring_start_gain[chosen] = current_effective;
            }
        }
        m->current = m->incoming;
        m->current_fade_start_weight = (float)ratio;
    } else {
        m->current_fade_start_weight = 1.0f;
    }
    m->incoming = next_slot;
    m->crossfade_total_frames = total;
    m->crossfade_pos_frames = 0;
    m->crossfading = true;
    return DIV_OK;
}

static const int16_t *next_frame(div_soundtrack_mixer_t *m, div_music_slot_t *slot)
{
    if (!slot->active) return NULL;
    if (!slot->pcm_stereo || !slot->frame_count ||
        slot->frame_count > SIZE_MAX / sizeof(int16_t) / 2) {
        ++m->underrun_count;
        slot->active = false;
        return NULL;
    }
    if (slot->frame_pos >= slot->frame_count) {
        if (!slot->looping) {
            slot->active = false;
            return NULL;
        }
        slot->frame_pos = 0;
    }
    const int16_t *frame = slot->pcm_stereo + 2 * slot->frame_pos;
    if (++slot->frame_pos == slot->frame_count) {
        if (slot->looping) slot->frame_pos = 0;
        else slot->active = false;
    }
    return frame;
}

static void promote(div_soundtrack_mixer_t *m)
{
    m->current = m->incoming;
    m->incoming = (div_music_slot_t){0};
    m->crossfading = false;
    m->current_fade_start_weight = 1.0f;
}

static void render(div_soundtrack_mixer_t *m, float *f32, int16_t *i16, size_t frames)
{
    if (!m || (!f32 && !i16) || frames > SIZE_MAX / 2 / (f32 ? sizeof(*f32) : sizeof(*i16)))
        return;
    bool remaster = m->mastering == DIV_MUSIC_MASTER_REMASTERED;
    float low = 0, high = 0;
    if (remaster && m->sample_rate) {
        low = 1.0f - expf(-6.2831853f * 180.0f / m->sample_rate);
        high = 1.0f - expf(-6.2831853f * 6000.0f / m->sample_rate);
    }
    for (size_t i = 0; i < frames; ++i) {
        if (m->crossfading && m->crossfade_pos_frames >= m->crossfade_total_frames)
            promote(m);
        const int16_t *a = next_frame(m, &m->current);
        const int16_t *b = m->crossfading ? next_frame(m, &m->incoming) : NULL;
        const int16_t *retiring[4];
        float retiring_gain[4];
        for (size_t k = 0; k < 4; ++k) {
            retiring[k] = next_frame(m, &m->retiring[k]);
            float weight = m->retiring_total[k]
                ? 1.0f - (float)(m->retiring_pos[k] + 1u) / (float)m->retiring_total[k] : 0.0f;
            retiring_gain[k] = m->retiring_start_gain[k] * fmaxf(0.0f, weight);
            if (m->retiring[k].active && ++m->retiring_pos[k] >= m->retiring_total[k])
                m->retiring[k].active = false;
        }
        /* Even at 192 kHz and UINT32_MAX ms, sample * weight fits in int64_t. */
        int64_t total = m->crossfading ? (int64_t)m->crossfade_total_frames : 1;
        int64_t in = m->crossfading ? (int64_t)(m->crossfade_pos_frames + 1u) : 0;
        if (in > total) in = total;
        int64_t out = total - in;
        for (size_t c = 0; c < 2; ++c) {
            int64_t left_slot = a ? a[c] * out : 0;
            int64_t right_slot = b ? b[c] * in : 0;
            double sum = left_slot * (double)m->current.gain *
                             (m->crossfading ? m->current_fade_start_weight : 1.0f) +
                         right_slot * (double)m->incoming.gain;
            for (size_t k = 0; k < 4; ++k)
                if (retiring[k]) sum += retiring[k][c] * (double)retiring_gain[k] * total;
            float x = (float)(sum / (32768.0 * total));
            if (!isfinite(x)) x = 0.0f;
            else if (x > 16.0f) x = 16.0f;
            else if (x < -16.0f) x = -16.0f;
            if (remaster) {
                if (!isfinite(m->eq_low_state[c])) m->eq_low_state[c] = 0.0f;
                if (!isfinite(m->eq_high_state[c])) m->eq_high_state[c] = 0.0f;
                m->eq_low_state[c] += low * (x - m->eq_low_state[c]);
                m->eq_high_state[c] += high * (x - m->eq_high_state[c]);
                if (!isfinite(m->eq_low_state[c])) m->eq_low_state[c] = 0.0f;
                if (!isfinite(m->eq_high_state[c])) m->eq_high_state[c] = 0.0f;
                x = 1.08f * (x + 0.10f * m->eq_low_state[c] +
                             0.06f * (x - m->eq_high_state[c]));
            }
            float sample = div_audio_soft_limit(x * m->master_gain);
            if (fabsf(sample) > m->peak_out) m->peak_out = fabsf(sample);
            if (f32) f32[2*i+c] = sample;
            else i16[2*i+c] = (int16_t)lroundf(fmaxf(-32767.0f,
                                                fminf(32767.0f, sample * 32768.0f)));
        }
        if (m->crossfading && ++m->crossfade_pos_frames >= m->crossfade_total_frames)
            promote(m);
    }
}

void div_soundtrack_render_f32_stereo(div_soundtrack_mixer_t *m, float *out, size_t frames)
{
    render(m, out, NULL, frames);
}

void div_soundtrack_render_i16_stereo(div_soundtrack_mixer_t *m, int16_t *out, size_t frames)
{
    render(m, NULL, out, frames);
}
