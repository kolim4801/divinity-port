#include "divinity/media.h"

#include <ctype.h>
#include <string.h>

static uint64_t read_pts(const uint8_t *p) {
    return ((uint64_t)(p[0] & 0x0Eu) << 29) |
           ((uint64_t)p[1] << 22) |
           ((uint64_t)(p[2] & 0xFEu) << 14) |
           ((uint64_t)p[3] << 7) |
           ((uint64_t)p[4] >> 1);
}

static bool pts_markers_valid(const uint8_t *p) {
    return (p[0] & 1u) != 0u && (p[2] & 1u) != 0u && (p[4] & 1u) != 0u;
}

static void queue_push(div_mpeg1_queue_t *queue, const div_mpeg1_packet_t *packet) {
    size_t tail = (queue->head + queue->count) % DIV_MPEG1_QUEUE_CAP;
    queue->packets[tail] = *packet;
    ++queue->count;
}

static bool dequeue(div_mpeg1_queue_t *queue, div_mpeg1_packet_t *out) {
    if (!queue || !out || queue->count == 0u) return false;
    *out = queue->packets[queue->head];
    queue->head = (queue->head + 1u) % DIV_MPEG1_QUEUE_CAP;
    --queue->count;
    return true;
}

div_status_t div_mpeg1_init_memory(div_mpeg1_demuxer_t *demuxer,
                                   const uint8_t *data, size_t data_size) {
    if (!demuxer || !data || data_size == 0u) return DIV_ERR_INVALID;
    memset(demuxer, 0, sizeof *demuxer);
    demuxer->data = data;
    demuxer->data_size = data_size;
    return DIV_OK;
}

div_status_t div_mpeg1_step(div_mpeg1_demuxer_t *demuxer) {
    if (!demuxer || !demuxer->data) return DIV_ERR_INVALID;
    if (demuxer->at_end) return DIV_OK;
    if (demuxer->cursor >= demuxer->data_size) return DIV_ERR_BOUNDS;
    size_t pos = demuxer->cursor;
    if (demuxer->data_size - pos < 4u) return DIV_ERR_BOUNDS;
    const uint8_t *d = demuxer->data;
    if (d[pos] != 0u || d[pos + 1u] != 0u || d[pos + 2u] != 1u) return DIV_ERR_INVALID;
    uint8_t id = d[pos + 3u];
    if (id == 0xBAu) {
        if (d[pos + 0u] != 0u || d[pos + 1u] != 0u || d[pos + 2u] != 1u ||
            demuxer->data_size - pos < 12u) return DIV_ERR_BOUNDS;
        if ((d[pos + 4u] & 0xF0u) != 0x20u || !(d[pos + 4u] & 1u) ||
            !(d[pos + 6u] & 1u) || !(d[pos + 8u] & 1u) ||
            !(d[pos + 9u] & 0x80u) || !(d[pos + 11u] & 1u)) return DIV_ERR_INVALID;
        uint32_t mux_rate = ((uint32_t)d[pos + 9u] & 0x7Fu) << 15 |
                            (uint32_t)d[pos + 10u] << 7 |
                            (uint32_t)d[pos + 11u] >> 1;
        if (mux_rate == 0u) return DIV_ERR_INVALID;
        demuxer->cursor += 12u;
        return DIV_OK;
    }
    if (id == 0xBBu) {
        if (demuxer->data_size - pos < 6u) return DIV_ERR_BOUNDS;
        size_t len = ((size_t)d[pos + 4u] << 8) | d[pos + 5u];
        if (len < 6u || len > demuxer->data_size - pos - 6u) return DIV_ERR_BOUNDS;
        if ((len - 6u) % 3u != 0u) return DIV_ERR_INVALID;
        if ((d[pos + 6u] & 0x80u) == 0u || (d[pos + 8u] & 0x01u) == 0u ||
            (d[pos + 10u] & 0x20u) == 0u || d[pos + 11u] != 0xFFu) {
            return DIV_ERR_INVALID;
        }
        for (size_t entry = pos + 12u; entry < pos + 6u + len; entry += 3u) {
            if ((d[entry] & 0x80u) == 0u || (d[entry + 1u] & 0xC0u) != 0xC0u) {
                return DIV_ERR_INVALID;
            }
        }
        demuxer->cursor += 6u + len;
        return DIV_OK;
    }
    if (id == 0xB9u) {
        demuxer->at_end = true;
        demuxer->cursor += 4u;
        return DIV_OK;
    }
    bool video = id >= 0xE0u && id <= 0xEFu;
    bool audio = id >= 0xC0u && id <= 0xDFu;
    bool pes = (id >= 0xBCu && id <= 0xEFu) || id == 0xBEu || id == 0xBFu;
    if (!pes) return DIV_ERR_INVALID;
    if (demuxer->data_size - pos < 6u) return DIV_ERR_BOUNDS;
    size_t packet_length = ((size_t)d[pos + 4u] << 8) | d[pos + 5u];
    if (packet_length == 0u || packet_length > demuxer->data_size - pos - 6u) return DIV_ERR_BOUNDS;
    size_t end = pos + 6u + packet_length;
    if (!video && !audio) {
        demuxer->cursor = end;
        return DIV_OK;
    }
    div_mpeg1_queue_t *queue = video ? &demuxer->video_queue : audio ? &demuxer->audio_queue : NULL;
    if (queue && queue->count >= DIV_MPEG1_QUEUE_CAP) return DIV_ERR_BOUNDS;
    size_t p = pos + 6u;
    size_t stuffing = 0u;
    while (p < end && d[p] == 0xFFu && stuffing < 16u) { ++p; ++stuffing; }
    if (p >= end) return DIV_ERR_BOUNDS;
    if ((d[p] & 0xC0u) == 0x40u) {
        if (end - p < 3u) return DIV_ERR_BOUNDS;
        p += 2u;
    }
    div_mpeg1_packet_t packet = {0};
    packet.stream_id = id;
    packet.kind = video ? DIV_MPEG1_STREAM_VIDEO : audio ? DIV_MPEG1_STREAM_AUDIO : DIV_MPEG1_STREAM_OTHER;
    if (p >= end) return DIV_ERR_BOUNDS;
    uint8_t marker = d[p];
    if ((marker & 0xF0u) == 0x20u) {
        if (end - p < 5u) return DIV_ERR_BOUNDS;
        if (!pts_markers_valid(d + p)) return DIV_ERR_INVALID;
        packet.pts_90khz = read_pts(d + p);
        packet.has_pts = true;
        p += 5u;
    } else if ((marker & 0xF0u) == 0x30u) {
        if (end - p < 10u) return DIV_ERR_BOUNDS;
        if (!pts_markers_valid(d + p) || (d[p + 5u] & 0xF0u) != 0x10u ||
            !pts_markers_valid(d + p + 5u)) return DIV_ERR_INVALID;
        packet.pts_90khz = read_pts(d + p);
        packet.dts_90khz = read_pts(d + p + 5u);
        packet.has_pts = true;
        packet.has_dts = true;
        p += 10u;
    } else if (marker == 0x0Fu) {
        ++p;
    } else {
        return DIV_ERR_INVALID;
    }
    packet.offset = p;
    packet.size = end - p;
    if (queue) queue_push(queue, &packet);
    demuxer->cursor = end;
    return DIV_OK;
}

/* A full fixed queue returns DIV_ERR_BOUNDS; drain packets and call again to finish. */
div_status_t div_mpeg1_demux_all(div_mpeg1_demuxer_t *demuxer) {
    if (!demuxer) return DIV_ERR_INVALID;
    while (!demuxer->at_end) {
        div_status_t status = div_mpeg1_step(demuxer);
        if (status != DIV_OK) return status;
    }
    return DIV_OK;
}

bool div_mpeg1_dequeue_video(div_mpeg1_demuxer_t *demuxer, div_mpeg1_packet_t *out_packet) {
    return demuxer && dequeue(&demuxer->video_queue, out_packet);
}

bool div_mpeg1_dequeue_audio(div_mpeg1_demuxer_t *demuxer, div_mpeg1_packet_t *out_packet) {
    return demuxer && dequeue(&demuxer->audio_queue, out_packet);
}

bool div_mpeg1_cutscene_name_valid(const char *name) {
    if (!name) return false;
    const char *base = name;
    for (const char *p = name; *p; ++p) if (*p == '/' || *p == '\\') base = p + 1;
    static const char *const names[] = {"intro.mpg", "Act2.mpg", "Act3.mpg", "Act4.mpg", "outro.mpg"};
    for (size_t i = 0u; i < sizeof names / sizeof names[0]; ++i) {
        const unsigned char *a = (const unsigned char *)base;
        const unsigned char *b = (const unsigned char *)names[i];
        while (*a && *b && tolower(*a) == tolower(*b)) { ++a; ++b; }
        if (*a == '\0' && *b == '\0') return true;
    }
    return false;
}
