#include "divinity/media.h"

#include <limits.h>
#include <string.h>

static uint16_t read_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool range_ok(size_t pos, size_t amount, size_t limit) {
    return pos <= limit && amount <= limit - pos;
}

static size_t index_pos(const div_bink_stream_t *stream, uint32_t index) {
    return stream->header.index_table_offset + (size_t)index * 4u;
}

static uint64_t frame_pts(const div_bink_header_t *h, uint32_t frame) {
    const uint64_t scale = UINT64_C(1000000);
    uint64_t denominator = h->fps_num;
#ifdef __SIZEOF_INT128__
    __uint128_t result = (__uint128_t)frame * scale * h->fps_den / denominator;
    return result > UINT64_MAX ? UINT64_MAX : (uint64_t)result;
#else
    uint64_t q = h->fps_den / denominator;
    uint64_t r = h->fps_den % denominator;
    uint64_t base = (uint64_t)frame * scale;
    if (q && base > UINT64_MAX / q) return UINT64_MAX;
    uint64_t whole = base * q;
    /* Compute floor(base * r / denominator) with binary multiply-add,
       keeping the remainder below denominator at every step. */
    uint64_t frac = 0;
    uint64_t rem = 0;
    for (int bit = 63; bit >= 0; --bit) {
        if (frac > (UINT64_MAX - 1u) / 2u) return UINT64_MAX;
        frac *= 2u;
        if (rem >= denominator - rem) {
            rem -= denominator - rem;
            ++frac;
        } else {
            rem *= 2u;
        }
        if ((base >> (unsigned)bit) & 1u) {
            if (rem >= denominator - r) {
                rem -= denominator - r;
                ++frac;
            } else {
                rem += r;
            }
        }
    }
    return whole > UINT64_MAX - frac ? UINT64_MAX : whole + frac;
#endif
}

div_status_t div_bink_open_memory(div_bink_stream_t *stream,
                                  const uint8_t *data, size_t data_size) {
    if (!stream || !data) return DIV_ERR_INVALID;
    if (data_size < 44u || data_size > (size_t)UINT32_MAX) return DIV_ERR_BOUNDS;
    div_bink_stream_t parsed = {0};
    div_bink_header_t *h = &parsed.header;
    memcpy(h->signature, data, 4);
    h->revision = (char)data[3];
    if (memcmp(data, "BIK", 3) != 0 ||
        (h->revision != 'b' && h->revision != 'd' && h->revision != 'f' &&
         h->revision != 'g' && h->revision != 'h' && h->revision != 'i'))
        return DIV_ERR_INVALID;
    h->video_supported = h->revision == 'i' || h->revision == 'f';
    h->file_size_field = read_u32(data + 4);
    h->total_file_size = (uint64_t)h->file_size_field + 8u;
    h->frame_count = read_u32(data + 8);
    h->max_frame_size = read_u32(data + 12);
    h->frame_count_dup = read_u32(data + 16);
    h->width = read_u32(data + 20);
    h->height = read_u32(data + 24);
    h->fps_num = read_u32(data + 28);
    h->fps_den = read_u32(data + 32);
    h->video_flags = read_u32(data + 36);
    h->audio_track_count = read_u32(data + 40);
    if (h->total_file_size > UINT32_MAX || h->total_file_size > data_size ||
        h->total_file_size < 44u ||
        !h->frame_count || h->frame_count > DIV_BINK_MAX_FRAMES ||
        !h->max_frame_size || h->max_frame_size > h->total_file_size ||
        h->frame_count_dup != h->frame_count || !h->width || h->width > 16384u ||
        !h->height || h->height > 16384u || !h->fps_num || !h->fps_den ||
        h->audio_track_count > DIV_BINK_MAX_AUDIO_TRACKS) return DIV_ERR_INVALID;

    size_t pos = 44u;
    size_t tracks = h->audio_track_count;
    size_t section_bytes = tracks * 12u;
    if (!range_ok(pos, section_bytes, (size_t)h->total_file_size)) return DIV_ERR_BOUNDS;
    for (size_t i = 0; i < tracks; ++i) {
        h->audio_tracks[i].max_in_buf = read_u32(data + pos + i * 4u);
    }
    pos += tracks * 4u;
    for (size_t i = 0; i < tracks; ++i) {
        div_bink_audio_track_t *t = &h->audio_tracks[i];
        t->sample_rate = read_u16(data + pos + i * 4u);
        t->flags = read_u16(data + pos + i * 4u + 2u);
        if (!t->sample_rate) return DIV_ERR_INVALID;
        t->channels = (t->flags & DIV_BINK_AUD_FLAG_STEREO) ? 2u : 1u;
        t->uses_dct = (t->flags & DIV_BINK_AUD_FLAG_DCT) != 0;
        t->supported = h->video_supported && (t->flags & 0x0fffu) == 0;
    }
    pos += tracks * 4u;
    for (size_t i = 0; i < tracks; ++i)
        h->audio_tracks[i].track_id = read_u32(data + pos + i * 4u);
    pos += tracks * 4u;
    h->index_table_offset = pos;
    size_t table_bytes_min = (size_t)h->frame_count * 4u;
    size_t table_bytes_sent = ((size_t)h->frame_count + 1u) * 4u;
    if (!range_ok(pos, table_bytes_min, (size_t)h->total_file_size))
        return DIV_ERR_BOUNDS;
    uint32_t first_off = read_u32(data + pos) & ~1u;
    bool has_sentinel = range_ok(pos, table_bytes_sent,
                                 (size_t)h->total_file_size) &&
                        (size_t)first_off == pos + table_bytes_sent &&
                        (read_u32(data + pos + table_bytes_min) & ~1u) ==
                            h->total_file_size;
    size_t table_end = pos + (has_sentinel ? table_bytes_sent : table_bytes_min);
    uint32_t prior = 0;
    for (uint32_t i = 0; i < h->frame_count; ++i) {
        uint32_t raw = read_u32(data + pos + (size_t)i * 4u);
        uint32_t off = raw & ~1u;
        uint64_t next = (has_sentinel || i + 1u < h->frame_count)
                            ? (read_u32(data + pos + ((size_t)i + 1u) * 4u) & ~1u)
                            : h->total_file_size;
        if ((size_t)off < table_end || next <= off || next > h->total_file_size ||
            next - off > h->max_frame_size ||
            (i && off < prior)) return DIV_ERR_INVALID;
        prior = off;
    }
    parsed.data = data;
    parsed.data_size = data_size;
    *stream = parsed;
    return DIV_OK;
}

div_status_t div_bink_get_frame_entry(const div_bink_stream_t *stream,
                                      uint32_t frame_index,
                                      div_bink_frame_entry_t *out_entry) {
    if (!stream || !out_entry || !stream->data) return DIV_ERR_INVALID;
    if (frame_index >= stream->header.frame_count) return DIV_ERR_BOUNDS;
    size_t table_pos = stream->header.index_table_offset;
    size_t table_bytes_sent = ((size_t)stream->header.frame_count + 1u) * 4u;
    size_t pos = index_pos(stream, frame_index);
    if (!range_ok(pos, 4u, stream->data_size) ||
        !range_ok(table_pos, 4u, stream->data_size)) return DIV_ERR_BOUNDS;
    uint32_t raw = read_u32(stream->data + pos);
    uint32_t off = raw & ~1u;
    uint32_t first_off = read_u32(stream->data + table_pos) & ~1u;
    bool has_sentinel = range_ok(table_pos, table_bytes_sent,
                                 stream->data_size) &&
                        (size_t)first_off == table_pos + table_bytes_sent &&
                        (read_u32(stream->data + table_pos +
                                  (size_t)stream->header.frame_count * 4u) &
                         ~1u) == stream->header.total_file_size;
    if (frame_index + 1u < stream->header.frame_count &&
        !range_ok(pos, 8u, stream->data_size)) return DIV_ERR_BOUNDS;
    if (has_sentinel &&
        !range_ok(table_pos + (size_t)stream->header.frame_count * 4u,
                  4u, stream->data_size)) return DIV_ERR_BOUNDS;
    uint64_t next = (has_sentinel || frame_index + 1u < stream->header.frame_count)
                        ? (read_u32(stream->data + pos + 4u) & ~1u)
                        : stream->header.total_file_size;
    if ((size_t)off > stream->data_size || next > stream->data_size ||
        off > next || next - off > UINT32_MAX) return DIV_ERR_BOUNDS;
    out_entry->offset = off;
    out_entry->size = (uint32_t)(next - off);
    out_entry->is_keyframe = (frame_index == 0u) || ((raw & 1u) != 0u);
    return DIV_OK;
}

div_status_t div_bink_read_frame(const div_bink_stream_t *stream, uint32_t frame_index,
                                 const uint8_t **out_data, size_t *out_size) {
    if (!out_data || !out_size) return DIV_ERR_INVALID;
    div_bink_frame_entry_t entry;
    div_status_t status = div_bink_get_frame_entry(stream, frame_index, &entry);
    if (status != DIV_OK) return status;
    if (!range_ok(entry.offset, entry.size, (size_t)stream->header.total_file_size))
        return DIV_ERR_BOUNDS;
    *out_data = stream->data + entry.offset;
    *out_size = entry.size;
    return DIV_OK;
}

div_status_t div_bink_seek_keyframe(div_bink_stream_t *stream, uint32_t frame_index) {
    if (!stream || !stream->data) return DIV_ERR_INVALID;
    if (frame_index >= stream->header.frame_count) return DIV_ERR_BOUNDS;
    div_bink_frame_entry_t entry;
    uint32_t chosen = frame_index;
    while (true) {
        if (div_bink_get_frame_entry(stream, chosen, &entry) != DIV_OK) return DIV_ERR_INVALID;
        if (entry.is_keyframe || !chosen) break;
        if (!chosen) return DIV_ERR_INVALID;
        --chosen;
    }
    stream->next_frame_index = chosen;
    stream->queue.head = 0;
    stream->queue.count = 0;
    return DIV_OK;
}

div_status_t div_bink_enqueue_next(div_bink_stream_t *stream) {
    if (!stream || !stream->data) return DIV_ERR_INVALID;
    if (stream->next_frame_index >= stream->header.frame_count) return DIV_ERR_BOUNDS;
    div_bink_frame_entry_t entry;
    div_status_t status = div_bink_get_frame_entry(stream, stream->next_frame_index, &entry);
    if (status != DIV_OK) return status;
    size_t frame_end = (size_t)entry.offset + entry.size;
    size_t pos = entry.offset;
    if (entry.offset > stream->data_size || frame_end > stream->data_size ||
        entry.offset > frame_end ||
        stream->header.audio_track_count > DIV_BINK_MAX_AUDIO_TRACKS)
        return DIV_ERR_BOUNDS;
    div_bink_packet_t packets[1u + DIV_BINK_MAX_AUDIO_TRACKS] = {0};
    packets[0].frame_index = stream->next_frame_index;
    packets[0].pts_us = frame_pts(&stream->header, stream->next_frame_index);
    packets[0].is_keyframe = entry.is_keyframe;
    packets[0].skipped_unsupported = !stream->header.video_supported;
    size_t needed = 1u;
    for (uint32_t i = 0; i < stream->header.audio_track_count; ++i) {
        if (pos > stream->data_size || frame_end > stream->data_size || pos > frame_end)
            return DIV_ERR_BOUNDS;
        if (!range_ok(pos, 4u, frame_end)) return DIV_ERR_BOUNDS;
        uint32_t len = read_u32(stream->data + pos);
        pos += 4u;
        if (pos > stream->data_size || len > stream->data_size - pos ||
            !range_ok(pos, len, frame_end)) return DIV_ERR_BOUNDS;
        if (pos > UINT32_MAX) return DIV_ERR_BOUNDS;
        if (len > 0) {
            packets[needed].frame_index = stream->next_frame_index;
            packets[needed].offset = (uint32_t)pos;
            packets[needed].size = len;
            packets[needed].pts_us = packets[0].pts_us;
            packets[needed].is_audio = true;
            packets[needed].audio_track_index = (uint8_t)i;
            packets[needed].skipped_unsupported = !stream->header.audio_tracks[i].supported;
            ++needed;
        }
        pos += len;
    }
    if (pos > UINT32_MAX || frame_end - pos > UINT32_MAX) return DIV_ERR_BOUNDS;
    packets[0].offset = (uint32_t)pos;
    packets[0].size = (uint32_t)(frame_end - pos);
    if (needed > DIV_BINK_QUEUE_CAP - stream->queue.count) return DIV_ERR_BOUNDS;
    size_t tail = (stream->queue.head + stream->queue.count) % DIV_BINK_QUEUE_CAP;
    for (size_t i = 0; i < needed; ++i) {
        stream->queue.packets[tail] = packets[i];
        tail = (tail + 1u) % DIV_BINK_QUEUE_CAP;
    }
    if (packets[0].skipped_unsupported) ++stream->skipped_frames;
    stream->queue.count += needed;
    ++stream->next_frame_index;
    return DIV_OK;
}

bool div_bink_dequeue_packet(div_bink_stream_t *stream, div_bink_packet_t *out_packet) {
    if (!stream || !out_packet || !stream->queue.count) return false;
    *out_packet = stream->queue.packets[stream->queue.head];
    stream->queue.head = (stream->queue.head + 1u) % DIV_BINK_QUEUE_CAP;
    --stream->queue.count;
    return true;
}

void div_bink_update_av_sync(div_bink_stream_t *stream, uint64_t audio_clock_us,
                             uint64_t video_pts_us) {
    if (!stream) return;
    stream->sync.audio_clock_us = audio_clock_us;
    stream->sync.video_pts_us = video_pts_us;
    if (video_pts_us >= audio_clock_us) {
        uint64_t delta = video_pts_us - audio_clock_us;
        stream->sync.video_minus_audio_us = delta > (uint64_t)INT64_MAX ? INT64_MAX : (int64_t)delta;
    } else {
        uint64_t delta = audio_clock_us - video_pts_us;
        stream->sync.video_minus_audio_us = delta > (uint64_t)INT64_MAX ? INT64_MIN : -(int64_t)delta;
    }
}
