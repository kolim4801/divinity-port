#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "divinity/net.h"

#include <limits.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#endif

/* Private SHA-256 core from src_c/setup/div_sha256.c, with no file I/O. */
typedef struct {
    uint32_t state[8];
    uint64_t total;
    size_t used;
    uint8_t block[64];
} sha_ctx;

static const uint32_t round_constants[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

static uint32_t rotate_right(uint32_t word, unsigned count)
{
    return (word >> count) | (word << (32 - count));
}

static void compress(sha_ctx *ctx)
{
    uint32_t words[64];
    for (size_t i = 0; i < 16; ++i) {
        const uint8_t *p = ctx->block + i * 4;
        words[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
                   (uint32_t)p[2] << 8 | (uint32_t)p[3];
    }
    for (size_t i = 16; i < 64; ++i) {
        uint32_t x = words[i - 15];
        uint32_t y = words[i - 2];
        uint32_t s0 = rotate_right(x, 7) ^ rotate_right(x, 18) ^ (x >> 3);
        uint32_t s1 = rotate_right(y, 17) ^ rotate_right(y, 19) ^ (y >> 10);
        words[i] = words[i - 16] + s0 + words[i - 7] + s1;
    }

    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];

    for (size_t i = 0; i < 64; ++i) {
        uint32_t s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        uint32_t choose = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + choose + round_constants[i] + words[i];
        uint32_t s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + s0 + majority;
    }

    const uint32_t result[] = {a, b, c, d, e, f, g, h};
    for (size_t i = 0; i < 8; ++i)
        ctx->state[i] += result[i];
}

static void sha_init(sha_ctx *ctx)
{
    *ctx = (sha_ctx){
        .state = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}
    };
}

static void sha_update(sha_ctx *ctx, const uint8_t *data, size_t len)
{
    ctx->total += len;
    while (len != 0) {
        size_t count = sizeof(ctx->block) - ctx->used;
        if (count > len)
            count = len;
        memcpy(ctx->block + ctx->used, data, count);
        ctx->used += count;
        data += count;
        len -= count;
        if (ctx->used == sizeof(ctx->block)) {
            compress(ctx);
            ctx->used = 0;
        }
    }
}

static void sha_final(sha_ctx *ctx, div_sha256_t *out_digest)
{
    uint64_t bits = ctx->total << 3;
    ctx->block[ctx->used++] = 0x80;
    if (ctx->used > 56) {
        memset(ctx->block + ctx->used, 0, sizeof(ctx->block) - ctx->used);
        compress(ctx);
        ctx->used = 0;
    }
    memset(ctx->block + ctx->used, 0, 56 - ctx->used);
    for (unsigned i = 0; i < 8; ++i)
        ctx->block[63 - i] = (uint8_t)(bits >> (i * 8));
    compress(ctx);

    for (size_t i = 0; i < 8; ++i) {
        for (unsigned j = 0; j < 4; ++j)
            out_digest->bytes[i * 4 + j] = (uint8_t)(ctx->state[i] >> (24 - j * 8));
    }
}

div_net_status_t div_net_sha256(const uint8_t *data, size_t len, div_sha256_t *out)
{
    if (!out || (!data && len))
        return DIV_NET_ERR_INVALID;
    if (len > UINT64_MAX / 8)
        return DIV_NET_ERR_BOUNDS;
    sha_ctx ctx;
    sha_init(&ctx);
    sha_update(&ctx, data, len);
    sha_final(&ctx, out);
    return DIV_NET_OK;
}

static void put16(uint8_t *p, uint16_t n)
{
    p[0] = (uint8_t)n;
    p[1] = (uint8_t)(n >> 8);
}

static void put32(uint8_t *p, uint32_t n)
{
    put16(p, (uint16_t)n);
    put16(p + 2, (uint16_t)(n >> 16));
}

static void put64(uint8_t *p, uint64_t n)
{
    put32(p, (uint32_t)n);
    put32(p + 4, (uint32_t)(n >> 32));
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t get32(const uint8_t *p)
{
    return get16(p) | (uint32_t)get16(p + 2) << 16;
}

static uint64_t get64(const uint8_t *p)
{
    return get32(p) | (uint64_t)get32(p + 4) << 32;
}

div_net_status_t div_net_handshake_init(div_net_handshake_t *h, uint32_t build_id,
    uint32_t campaign_id, const div_sha256_t *vfs_digest, uint32_t rules_flags,
    uint64_t rng_seed, uint32_t state_schema)
{
    if (!h || !vfs_digest)
        return DIV_NET_ERR_INVALID;
    *h = (div_net_handshake_t){DIV_NET_MAGIC, DIV_NET_PROTO_VERSION, build_id,
        campaign_id, *vfs_digest, rules_flags, rng_seed, state_schema};
    return DIV_NET_OK;
}

div_net_status_t div_net_handshake_validate(const div_net_handshake_t *local,
    const div_net_handshake_t *remote)
{
    if (!local || !remote)
        return DIV_NET_ERR_INVALID;
    if (local->magic != DIV_NET_MAGIC || remote->magic != DIV_NET_MAGIC ||
        local->proto_version != DIV_NET_PROTO_VERSION ||
        local->proto_version != remote->proto_version)
        return DIV_NET_ERR_PROTO_MISMATCH;
    if (local->build_id != remote->build_id)
        return DIV_NET_ERR_BUILD_MISMATCH;
    if (local->campaign_id != remote->campaign_id)
        return DIV_NET_ERR_CAMPAIGN_MISMATCH;
    if (memcmp(local->vfs_digest.bytes, remote->vfs_digest.bytes, 32))
        return DIV_NET_ERR_VFS_MISMATCH;
    if (local->rules_flags != remote->rules_flags)
        return DIV_NET_ERR_RULES_MISMATCH;
    if (local->rng_seed != remote->rng_seed)
        return DIV_NET_ERR_SEED_MISMATCH;
    if (local->state_schema != remote->state_schema)
        return DIV_NET_ERR_SCHEMA_MISMATCH;
    return DIV_NET_OK;
}

div_net_status_t div_net_handshake_encode(const div_net_handshake_t *h,
    uint8_t *out, size_t capacity)
{
    if (!h || !out)
        return DIV_NET_ERR_INVALID;
    if (capacity < DIV_NET_HANDSHAKE_BYTES)
        return DIV_NET_ERR_BOUNDS;
    put32(out, h->magic);
    put32(out + 4, h->proto_version);
    put32(out + 8, h->build_id);
    put32(out + 12, h->campaign_id);
    memcpy(out + 16, h->vfs_digest.bytes, 32);
    put32(out + 48, h->rules_flags);
    put64(out + 52, h->rng_seed);
    put32(out + 60, h->state_schema);
    return DIV_NET_OK;
}

div_net_status_t div_net_handshake_decode(const uint8_t *data, size_t len,
    div_net_handshake_t *out)
{
    if (!data || !out)
        return DIV_NET_ERR_INVALID;
    if (len != DIV_NET_HANDSHAKE_BYTES)
        return DIV_NET_ERR_BOUNDS;
    if (get32(data) != DIV_NET_MAGIC || get32(data + 4) != DIV_NET_PROTO_VERSION)
        return DIV_NET_ERR_PROTO_MISMATCH;
    out->magic = get32(data);
    out->proto_version = get32(data + 4);
    out->build_id = get32(data + 8);
    out->campaign_id = get32(data + 12);
    memcpy(out->vfs_digest.bytes, data + 16, 32);
    out->rules_flags = get32(data + 48);
    out->rng_seed = get64(data + 52);
    out->state_schema = get32(data + 60);
    return DIV_NET_OK;
}

#define FRAME_MAGIC UINT32_C(0x46564944)
#define INPUT_MAGIC UINT32_C(0x49564944)

static bool valid_type(unsigned type)
{
    return type >= DIV_NET_MSG_HELLO && type <= DIV_NET_MSG_DISCONNECT;
}

div_net_status_t div_net_frame_encode(div_net_msg_type_t type, uint16_t flags,
    const uint8_t *payload, size_t len, uint8_t *out, size_t capacity, size_t *written)
{
    if (!out || !written || (!payload && len) || !valid_type(type))
        return DIV_NET_ERR_INVALID;
    if (len > DIV_NET_MAX_SNAPSHOT_BYTES || capacity < DIV_NET_HEADER_BYTES + len + 32)
        return DIV_NET_ERR_BOUNDS;
    if (len)
        memmove(out + DIV_NET_HEADER_BYTES, payload, len);
    put32(out, FRAME_MAGIC);
    put16(out + 4, (uint16_t)type);
    put16(out + 6, flags);
    put32(out + 8, (uint32_t)len);
    div_sha256_t digest;
    div_net_sha256(out, DIV_NET_HEADER_BYTES + len, &digest);
    memcpy(out + DIV_NET_HEADER_BYTES + len, digest.bytes, 32);
    *written = DIV_NET_HEADER_BYTES + len + 32;
    return DIV_NET_OK;
}

div_net_status_t div_net_frame_decode(const uint8_t *data, size_t len,
    div_net_header_t *header, const uint8_t **payload)
{
    if (!data || !header || !payload)
        return DIV_NET_ERR_INVALID;
    if (len < DIV_NET_HEADER_BYTES + 32 || len > DIV_NET_MAX_FRAME_BYTES ||
        get32(data + 8) != len - DIV_NET_HEADER_BYTES - 32)
        return DIV_NET_ERR_BOUNDS;
    if (get32(data) != FRAME_MAGIC || !valid_type(get16(data + 4)))
        return DIV_NET_ERR_PROTO_MISMATCH;
    div_sha256_t digest;
    div_net_sha256(data, len - 32, &digest);
    if (memcmp(digest.bytes, data + len - 32, 32))
        return DIV_NET_ERR_CHECKSUM;
    *header = (div_net_header_t){FRAME_MAGIC, get16(data + 4), get16(data + 6),
                                get32(data + 8)};
    *payload = data + DIV_NET_HEADER_BYTES;
    return DIV_NET_OK;
}

static bool valid_input(uint8_t slot, uint8_t flags)
{
    uint8_t allowed = DIV_NET_PKT_RETRANSMIT | DIV_NET_PKT_NACK | DIV_NET_PKT_ACK_VALID |
                      DIV_NET_PKT_RECONNECT_START;
    if (flags & DIV_NET_PKT_RECONNECT_START)
        allowed |= DIV_NET_PKT_EPOCH_MASK;
    return slot < DIV_MAX_PLAYERS && !(flags & ~allowed);
}

div_net_status_t div_net_input_encode(const div_net_input_pkt_t *pkt,
    uint8_t *out, size_t capacity)
{
    if (!pkt || !out || !valid_input(pkt->player_slot, pkt->flags))
        return DIV_NET_ERR_INVALID;
    if (capacity < DIV_NET_INPUT_BYTES)
        return DIV_NET_ERR_BOUNDS;
    put32(out, INPUT_MAGIC);
    put32(out + 4, pkt->seq);
    put32(out + 8, pkt->ack_seq);
    put32(out + 12, pkt->ack_bits);
    put64(out + 16, pkt->tick);
    out[24] = pkt->player_slot;
    out[25] = pkt->flags;
    const div_input_frame_t *f = &pkt->frame;
    put16(out + 26, (uint16_t)f->move_x);
    put16(out + 28, (uint16_t)f->move_y);
    put32(out + 30, f->buttons);
    put32(out + 34, (uint32_t)f->target_x);
    put32(out + 38, (uint32_t)f->target_y);
    put32(out + 42, f->target_id);
    out[46] = f->action_kind;
    out[47] = f->active;
    put16(out + 48, f->reserved);
    div_sha256_t digest;
    div_net_sha256(out, 50, &digest);
    memcpy(out + 50, digest.bytes, 8);
    return DIV_NET_OK;
}

div_net_status_t div_net_input_decode(const uint8_t *data, size_t len,
    div_net_input_pkt_t *out)
{
    if (!data || !out)
        return DIV_NET_ERR_INVALID;
    if (len != DIV_NET_INPUT_BYTES)
        return DIV_NET_ERR_BOUNDS;
    if (get32(data) != INPUT_MAGIC)
        return DIV_NET_ERR_PROTO_MISMATCH;
    div_sha256_t digest;
    div_net_sha256(data, 50, &digest);
    if (memcmp(digest.bytes, data + 50, 8))
        return DIV_NET_ERR_CHECKSUM;
    if (!valid_input(data[24], data[25]))
        return DIV_NET_ERR_INVALID;
    *out = (div_net_input_pkt_t){
        .seq = get32(data + 4), .ack_seq = get32(data + 8), .ack_bits = get32(data + 12),
        .tick = get64(data + 16), .player_slot = data[24], .flags = data[25],
        .frame = {(int16_t)get16(data + 26), (int16_t)get16(data + 28),
                  get32(data + 30), (int32_t)get32(data + 34), (int32_t)get32(data + 38),
                  get32(data + 42), data[46], data[47], get16(data + 48)}
    };
    return DIV_NET_OK;
}

div_net_status_t div_net_beacon_encode(const div_net_beacon_t *beacon,
    uint8_t *out, size_t capacity)
{
    if (!beacon || !out || !beacon->tcp_port)
        return DIV_NET_ERR_INVALID;
    if (capacity < DIV_NET_BEACON_BYTES)
        return DIV_NET_ERR_BOUNDS;
    put32(out, beacon->magic);
    put32(out + 4, beacon->proto_version);
    put32(out + 8, beacon->campaign_id);
    put16(out + 12, beacon->tcp_port);
    memcpy(out + 14, beacon->host_name, 32);
    return DIV_NET_OK;
}

div_net_status_t div_net_beacon_decode(const uint8_t *data, size_t len,
    div_net_beacon_t *out)
{
    if (!data || !out)
        return DIV_NET_ERR_INVALID;
    if (len != DIV_NET_BEACON_BYTES)
        return DIV_NET_ERR_BOUNDS;
    if (get32(data) != DIV_NET_BEACON_MAGIC || get32(data + 4) != DIV_NET_PROTO_VERSION)
        return DIV_NET_ERR_PROTO_MISMATCH;
    if (!get16(data + 12))
        return DIV_NET_ERR_INVALID;
    out->magic = get32(data);
    out->proto_version = get32(data + 4);
    out->campaign_id = get32(data + 8);
    out->tcp_port = get16(data + 12);
    memcpy(out->host_name, data + 14, 32);
    return DIV_NET_OK;
}

void div_net_udp_channel_init(div_net_udp_channel_t *ch)
{
    if (ch)
        *ch = (div_net_udp_channel_t){.next_send_seq = 1, .expected_recv_seq = 1,
                                      .max_retransmits_per_tick = 4};
}

static bool newer(uint32_t seq, uint32_t previous);

void div_net_udp_reset_for_reconnect(div_net_udp_channel_t *ch)
{
    if (!ch)
        return;
    bool have_pre_reconnect = ch->have_pre_reconnect;
    uint32_t pre_reconnect_max_seq = ch->pre_reconnect_max_seq;
    bool have_reconnect_start = ch->have_reconnect_start;
    uint32_t last_reconnect_start_seq = ch->last_reconnect_start_seq;
    if (!ch->awaiting_reconnect_sync) {
        pre_reconnect_max_seq = ch->have_recv ? ch->last_recv_seq : ch->expected_recv_seq - 1u;
        have_pre_reconnect = ch->have_recv || ch->expected_recv_seq > 1u;
    }
    uint32_t max_retx = ch->max_retransmits_per_tick;
    uint32_t next_send_seq = ch->next_send_seq + DIV_NET_RING_SIZE;
    uint32_t recv_base = ch->expected_recv_seq;
    if (ch->have_recv && newer(ch->last_recv_seq + 1u, recv_base))
        recv_base = ch->last_recv_seq + 1u;
    uint32_t expected_recv_seq = recv_base + DIV_NET_RING_SIZE;
    *ch = (div_net_udp_channel_t){
        .next_send_seq = next_send_seq, .expected_recv_seq = expected_recv_seq,
        .max_retransmits_per_tick = max_retx ? max_retx : 4,
        .send_reconnect_start = true, .awaiting_reconnect_sync = true,
        .have_pre_reconnect = have_pre_reconnect,
        .pre_reconnect_max_seq = pre_reconnect_max_seq,
        .have_reconnect_start = have_reconnect_start,
        .last_reconnect_start_seq = last_reconnect_start_seq,
        .send_reconnect_epoch = (uint8_t)((ch->send_reconnect_epoch + 1u) & 0x0Fu),
        .recv_reconnect_epoch = ch->recv_reconnect_epoch,
        .has_recv_reconnect_epoch = ch->has_recv_reconnect_epoch
    };
}

static void attach_ack(const div_net_udp_channel_t *ch, div_net_input_pkt_t *pkt)
{
    pkt->ack_seq = ch->last_recv_seq;
    pkt->ack_bits = ch->recv_bits;
    if (ch->have_recv)
        pkt->flags |= DIV_NET_PKT_ACK_VALID;
}

div_net_status_t div_net_udp_queue_send(div_net_udp_channel_t *ch, uint64_t tick,
    uint8_t player_slot, const div_input_frame_t *frame, div_net_input_pkt_t *out_pkt)
{
    if (!ch || !frame || !out_pkt || player_slot >= DIV_MAX_PLAYERS)
        return DIV_NET_ERR_INVALID;
    div_net_sent_t *slot = &ch->sent_ring[ch->next_send_seq % DIV_NET_RING_SIZE];
    if (slot->valid && !slot->acked)
        return DIV_NET_ERR_FULL;
    uint32_t seq = ch->next_send_seq++;
    div_net_input_pkt_t pkt = {.seq = seq, .tick = tick, .player_slot = player_slot,
                               .frame = *frame};
    if (ch->send_reconnect_start) {
        pkt.flags |= DIV_NET_PKT_RECONNECT_START;
        pkt.flags |= (uint8_t)((ch->send_reconnect_epoch & 0x0Fu) << DIV_NET_PKT_EPOCH_SHIFT);
        ch->send_reconnect_start = false;
    }
    attach_ack(ch, &pkt);
    ch->sent_ring[seq % DIV_NET_RING_SIZE] = (div_net_sent_t){
        .pkt = pkt, .sent_ms = ch->now_ms, .valid = true
    };
    *out_pkt = pkt;
    return DIV_NET_OK;
}

/* Within a bounded window, unsigned differences also work across wrap. */
static bool newer(uint32_t seq, uint32_t previous)
{
    return seq != previous && seq - previous < UINT32_C(0x80000000);
}

static bool epoch_newer(uint8_t a, uint8_t b)
{
    uint8_t d = (uint8_t)((a - b) & 0x0Fu);
    return d >= 1u && d <= 7u;
}

static bool epoch_at_least(uint8_t a, uint8_t b)
{
    return (a & 0x0Fu) == (b & 0x0Fu) || epoch_newer(a, b);
}

static void remember_seq(uint32_t seq, uint32_t *latest, uint32_t *bits)
{
    if (newer(seq, *latest)) {
        uint32_t delta = seq - *latest;
        *bits = delta < 32 ? *bits << delta : 0;
        if (delta <= 32)
            *bits |= UINT32_C(1) << (delta - 1);
        *latest = seq;
    } else {
        uint32_t age = *latest - seq;
        if (age && age <= 32)
            *bits |= UINT32_C(1) << (age - 1);
    }
}

static void process_ack(div_net_udp_channel_t *ch, const div_net_input_pkt_t *pkt)
{
    if (!(pkt->flags & DIV_NET_PKT_ACK_VALID) && !pkt->ack_seq && !pkt->ack_bits)
        return;
    if (!ch->have_ack) {
        ch->have_ack = true;
        ch->remote_ack_seq = pkt->ack_seq;
    }
    for (unsigned i = 0; i <= 32; ++i) {
        if (i && !(pkt->ack_bits & (UINT32_C(1) << (i - 1))))
            continue;
        uint32_t seq = pkt->ack_seq - i;
        div_net_sent_t *sent = &ch->sent_ring[seq % DIV_NET_RING_SIZE];
        if (sent->valid && sent->pkt.seq == seq)
            sent->acked = true;
        remember_seq(seq, &ch->remote_ack_seq, &ch->remote_ack_bits);
    }
}

static void update_clock(div_net_udp_channel_t *ch, uint64_t now_ms)
{
    if (now_ms > ch->now_ms) {
        ch->now_ms = now_ms;
        ch->retries_used = 0;
    }
}

div_net_status_t div_net_udp_receive(div_net_udp_channel_t *ch,
    const div_net_input_pkt_t *pkt, uint64_t now_ms, uint32_t *out_nack_seq,
    bool *out_has_nack)
{
    if (!ch || !pkt || !out_nack_seq || !out_has_nack ||
        !valid_input(pkt->player_slot, pkt->flags))
        return DIV_NET_ERR_INVALID;
    *out_has_nack = false;
    *out_nack_seq = 0;
    update_clock(ch, now_ms);
    bool reconnect_start = (pkt->flags & DIV_NET_PKT_RECONNECT_START) != 0;
    uint8_t pkt_epoch = (uint8_t)((pkt->flags & DIV_NET_PKT_EPOCH_MASK) >> DIV_NET_PKT_EPOCH_SHIFT);
    if (reconnect_start && ch->has_recv_reconnect_epoch &&
        !epoch_at_least(pkt_epoch, ch->recv_reconnect_epoch)) {
        ++ch->duplicate_count;
        return DIV_NET_ERR_DUPLICATE;
    }
    process_ack(ch, pkt);
    if (reconnect_start && ch->has_recv_reconnect_epoch &&
        pkt_epoch == ch->recv_reconnect_epoch) {
        ++ch->duplicate_count;
        return DIV_NET_ERR_DUPLICATE;
    }
    if (reconnect_start &&
        (!ch->have_reconnect_start || newer(pkt->seq, ch->last_reconnect_start_seq)) &&
        (!ch->have_pre_reconnect || newer(pkt->seq, ch->pre_reconnect_max_seq)) &&
        (ch->awaiting_reconnect_sync || newer(pkt->seq, ch->expected_recv_seq))) {
        for (unsigned i = 0; i < DIV_NET_RING_SIZE; ++i) {
            div_net_received_t *slot = &ch->recv_ring[i];
            if (slot->valid && newer(pkt->seq, slot->pkt.seq))
                slot->valid = false;
        }
        ch->expected_recv_seq = pkt->seq;
        ch->have_reconnect_start = true;
        ch->last_reconnect_start_seq = pkt->seq;
        ch->recv_reconnect_epoch = pkt_epoch;
        ch->has_recv_reconnect_epoch = true;
        ch->awaiting_reconnect_sync = false;
        ch->have_pre_reconnect = false;
    }
    if (pkt->flags & DIV_NET_PKT_NACK) {
        *out_has_nack = true;
        *out_nack_seq = pkt->seq;
        return DIV_NET_OK;
    }

    if (pkt->seq == ch->expected_recv_seq) {
        ch->awaiting_reconnect_sync = false;
        ch->have_pre_reconnect = false;
    }
    uint32_t delta = pkt->seq - ch->expected_recv_seq;
    div_net_received_t *slot = &ch->recv_ring[pkt->seq % DIV_NET_RING_SIZE];
    if (newer(ch->expected_recv_seq, pkt->seq) ||
        (slot->valid && slot->pkt.seq == pkt->seq)) {
        ++ch->duplicate_count;
        return DIV_NET_ERR_DUPLICATE;
    }
    uint32_t missing = ch->expected_recv_seq;
    for (unsigned i = 0; i < DIV_NET_RING_SIZE && i < delta; ++i) {
        if (!ch->recv_ring[missing % DIV_NET_RING_SIZE].valid) {
            *out_has_nack = true;
            *out_nack_seq = missing;
            ++ch->out_of_order_count;
            break;
        }
        ++missing;
    }
    if (delta >= DIV_NET_RING_SIZE)
        return DIV_NET_ERR_FULL;
    *slot = (div_net_received_t){.pkt = *pkt, .valid = true};
    if (ch->have_recv)
        remember_seq(pkt->seq, &ch->last_recv_seq, &ch->recv_bits);
    else {
        ch->last_recv_seq = pkt->seq;
        ch->have_recv = true;
    }
    return DIV_NET_OK;
}

div_net_status_t div_net_udp_pop_ordered(div_net_udp_channel_t *ch,
    uint64_t *out_tick, uint8_t *out_slot, div_input_frame_t *out_frame)
{
    if (!ch || !out_tick || !out_slot || !out_frame)
        return DIV_NET_ERR_INVALID;
    div_net_received_t *slot = &ch->recv_ring[ch->expected_recv_seq % DIV_NET_RING_SIZE];
    if (!slot->valid || slot->pkt.seq != ch->expected_recv_seq)
        return DIV_NET_ERR_EMPTY;
    *out_tick = slot->pkt.tick;
    *out_slot = slot->pkt.player_slot;
    *out_frame = slot->pkt.frame;
    slot->valid = false;
    ++ch->expected_recv_seq;
    return DIV_NET_OK;
}

static void retry(div_net_udp_channel_t *ch, div_net_sent_t *sent, div_net_input_pkt_t *out)
{
    *out = sent->pkt;
    out->flags |= DIV_NET_PKT_RETRANSMIT;
    attach_ack(ch, out);
    sent->sent_ms = ch->now_ms;
    ++ch->retries_used;
}

div_net_status_t div_net_udp_handle_nack(div_net_udp_channel_t *ch,
    uint32_t missing_seq, div_net_input_pkt_t *out_pkt)
{
    if (!ch || !out_pkt)
        return DIV_NET_ERR_INVALID;
    div_net_sent_t *sent = &ch->sent_ring[missing_seq % DIV_NET_RING_SIZE];
    if (!sent->valid || sent->pkt.seq != missing_seq)
        return DIV_NET_ERR_EMPTY;
    if (ch->retries_used >= ch->max_retransmits_per_tick)
        return DIV_NET_ERR_WOULD_BLOCK;
    retry(ch, sent, out_pkt);
    return DIV_NET_OK;
}

div_net_status_t div_net_udp_build_retransmit(div_net_udp_channel_t *ch,
    uint64_t now_ms, uint64_t rto_ms, div_net_input_pkt_t *out_pkts,
    size_t max_out, size_t *out_count)
{
    if (!ch || (!out_pkts && max_out) || !out_count)
        return DIV_NET_ERR_INVALID;
    update_clock(ch, now_ms);
    *out_count = 0;
    for (unsigned i = 0; i < DIV_NET_RING_SIZE && *out_count < max_out &&
         ch->retries_used < ch->max_retransmits_per_tick; ++i) {
        div_net_sent_t *sent = &ch->sent_ring[ch->retry_cursor++ % DIV_NET_RING_SIZE];
        if (sent->valid && !sent->acked && ch->now_ms - sent->sent_ms >= rto_ms) {
            retry(ch, sent, &out_pkts[*out_count]);
            ++*out_count;
        }
    }
    return DIV_NET_OK;
}

#ifdef _WIN32
typedef SOCKET net_fd;
#define NET_BAD INVALID_SOCKET
#define net_close closesocket
#else
typedef int net_fd;
#define NET_BAD (-1)
#define net_close close
#endif

static div_net_status_t net_error(void)
{
#ifdef _WIN32
    int e = WSAGetLastError();
    if (e == WSAEMSGSIZE) return DIV_NET_ERR_BOUNDS;
    if (e == WSAEWOULDBLOCK) return DIV_NET_ERR_WOULD_BLOCK;
    if (e == WSAECONNRESET || e == WSAECONNABORTED || e == WSAENOTCONN || e == WSAESHUTDOWN)
        return DIV_NET_ERR_DISCONNECTED;
#else
    int e = errno;
    if (e == EAGAIN || e == EWOULDBLOCK) return DIV_NET_ERR_WOULD_BLOCK;
    if (e == ECONNRESET || e == ECONNABORTED || e == ENOTCONN || e == EPIPE)
        return DIV_NET_ERR_DISCONNECTED;
#endif
    return DIV_NET_ERR_IO;
}

static bool net_address(struct sockaddr_in *addr, const char *ip, uint16_t port)
{
    memset(addr, 0, sizeof(*addr));
    addr->sin_family = AF_INET;
    addr->sin_port = htons(port);
    if (!ip) { addr->sin_addr.s_addr = htonl(INADDR_ANY); return true; }
    return inet_pton(AF_INET, ip, &addr->sin_addr) == 1;
}

div_net_status_t div_net_platform_init(void)
{
#ifdef _WIN32
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data) == 0 ? DIV_NET_OK : DIV_NET_ERR_IO;
#else
    return DIV_NET_OK;
#endif
}

void div_net_platform_cleanup(void)
{
#ifdef _WIN32
    (void)WSACleanup();
#endif
}

void div_net_socket_close(div_net_socket_t *s)
{
    if (s && s->open) { (void)net_close((net_fd)s->handle); s->open = false; s->handle = 0; }
}

static void disable_sigpipe(net_fd fd)
{
#if !defined(_WIN32) && defined(SO_NOSIGPIPE)
    int enabled = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled));
#else
    (void)fd;
#endif
}

static div_net_status_t net_open_bound(div_net_socket_t *s, const char *ip, uint16_t port, int type)
{
    struct sockaddr_in addr;
    if (!s || !net_address(&addr, ip, port)) return DIV_NET_ERR_INVALID;
    net_fd fd = socket(AF_INET, type, 0);
    if (fd == NET_BAD) return net_error();
    if (type == SOCK_STREAM) disable_sigpipe(fd);
    if (bind(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
        div_net_status_t status = net_error(); (void)net_close(fd); return status;
    }
    s->handle = (uintptr_t)fd; s->open = true;
    return DIV_NET_OK;
}

div_net_status_t div_net_tcp_listen(div_net_socket_t *s, const char *ip, uint16_t port)
{
    div_net_status_t status = net_open_bound(s, ip, port, SOCK_STREAM);
    if (status != DIV_NET_OK) return status;
    if (listen((net_fd)s->handle, SOMAXCONN) != 0) {
        status = net_error(); div_net_socket_close(s); return status;
    }
    return DIV_NET_OK;
}

div_net_status_t div_net_tcp_accept(const div_net_socket_t *listener, div_net_socket_t *out)
{
    if (!listener || !listener->open || !out || listener == out) return DIV_NET_ERR_INVALID;
    net_fd fd = accept((net_fd)listener->handle, NULL, NULL);
    if (fd == NET_BAD) return net_error();
    disable_sigpipe(fd);
    out->handle = (uintptr_t)fd; out->open = true; return DIV_NET_OK;
}

div_net_status_t div_net_tcp_connect(div_net_socket_t *s, const char *ip, uint16_t port)
{
    struct sockaddr_in addr;
    if (!s || !ip || !net_address(&addr, ip, port)) return DIV_NET_ERR_INVALID;
    net_fd fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == NET_BAD) return net_error();
    disable_sigpipe(fd);
    if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
        div_net_status_t status = net_error(); (void)net_close(fd); return status;
    }
    s->handle = (uintptr_t)fd; s->open = true; return DIV_NET_OK;
}

static div_net_status_t net_transfer(const div_net_socket_t *s, uint8_t *data, size_t len, bool sending)
{
    if (!s || !s->open || (!data && len)) return DIV_NET_ERR_INVALID;
    while (len) {
        int chunk = len > INT_MAX ? INT_MAX : (int)len;
#ifdef _WIN32
        int n = sending ? send((net_fd)s->handle, (const char *)data, chunk, 0)
                        : recv((net_fd)s->handle, (char *)data, chunk, 0);
#else
#ifdef MSG_NOSIGNAL
        int flags = sending ? MSG_NOSIGNAL : 0;
#else
        int flags = 0;
#endif
        ssize_t n = sending ? send((net_fd)s->handle, data, (size_t)chunk, flags)
                            : recv((net_fd)s->handle, data, (size_t)chunk, flags);
#endif
        if (n < 0) {
#ifndef _WIN32
            if (errno == EINTR) continue;
#endif
            return net_error();
        }
        if (n == 0) return DIV_NET_ERR_DISCONNECTED;
        data += (size_t)n; len -= (size_t)n;
    }
    return DIV_NET_OK;
}

div_net_status_t div_net_tcp_send_all(const div_net_socket_t *s, const uint8_t *data, size_t len)
{ return net_transfer(s, (uint8_t *)data, len, true); }
div_net_status_t div_net_tcp_recv_all(const div_net_socket_t *s, uint8_t *data, size_t len)
{ return net_transfer(s, data, len, false); }

div_net_status_t div_net_udp_open(div_net_socket_t *s, const char *ip, uint16_t port, bool nonblocking)
{
    div_net_status_t status = net_open_bound(s, ip, port, SOCK_DGRAM);
    if (status != DIV_NET_OK || !nonblocking) return status;
#ifdef _WIN32
    u_long mode = 1;
    if (ioctlsocket((net_fd)s->handle, FIONBIO, &mode) != 0) {
#else
    int flags = fcntl((net_fd)s->handle, F_GETFL, 0);
    if (flags < 0 || fcntl((net_fd)s->handle, F_SETFL, flags | O_NONBLOCK) < 0) {
#endif
        status = net_error(); div_net_socket_close(s); return status;
    }
    return DIV_NET_OK;
}

div_net_status_t div_net_udp_enable_broadcast(const div_net_socket_t *s, bool enabled)
{
    if (!s || !s->open) return DIV_NET_ERR_INVALID;
    int value = enabled ? 1 : 0;
    if (setsockopt((net_fd)s->handle, SOL_SOCKET, SO_BROADCAST, (const char *)&value, sizeof(value)) != 0)
        return net_error();
    return DIV_NET_OK;
}

div_net_status_t div_net_udp_send_to(const div_net_socket_t *s, const char *ip,
    uint16_t port, const uint8_t *data, size_t len)
{
    struct sockaddr_in addr;
    if (!s || !s->open || !ip || (!data && len) || !net_address(&addr, ip, port)) return DIV_NET_ERR_INVALID;
    if (len > INT_MAX) return DIV_NET_ERR_BOUNDS;
#ifdef _WIN32
    int n = sendto((net_fd)s->handle, (const char *)data, (int)len, 0, (const struct sockaddr *)&addr, sizeof(addr));
#else
    ssize_t n = sendto((net_fd)s->handle, data, len, 0, (const struct sockaddr *)&addr, sizeof(addr));
#endif
    if (n < 0) return net_error();
    return (size_t)n == len ? DIV_NET_OK : DIV_NET_ERR_IO;
}

div_net_status_t div_net_udp_recv_from(const div_net_socket_t *s, uint8_t *data,
    size_t capacity, size_t *len, char *ip, size_t ip_capacity, uint16_t *port)
{
    if (!s || !s->open || !data || !len || !ip || !ip_capacity || !port) return DIV_NET_ERR_INVALID;
    if (capacity > INT_MAX || ip_capacity > INT_MAX) return DIV_NET_ERR_BOUNDS;
    struct sockaddr_in addr;
#ifdef _WIN32
    int addr_len = sizeof(addr);
    int n = recvfrom((net_fd)s->handle, (char *)data, (int)capacity, 0, (struct sockaddr *)&addr, &addr_len);
#else
    struct iovec iov = { .iov_base = data, .iov_len = capacity };
    struct msghdr msg = { .msg_name = &addr, .msg_namelen = sizeof(addr), .msg_iov = &iov, .msg_iovlen = 1 };
    ssize_t n = recvmsg((net_fd)s->handle, &msg, 0);
    if (n < 0) return net_error();
    if ((msg.msg_flags & MSG_TRUNC) != 0 || (size_t)n > capacity) return DIV_NET_ERR_BOUNDS;
    if (msg.msg_namelen < sizeof(struct sockaddr_in)) return DIV_NET_ERR_IO;
#endif
#ifdef _WIN32
    if (n < 0) return net_error();
    if ((size_t)n > capacity) return DIV_NET_ERR_BOUNDS;
#endif
    if (!inet_ntop(AF_INET, &addr.sin_addr, ip, ip_capacity)) return DIV_NET_ERR_BOUNDS;
    *len = (size_t)n; *port = ntohs(addr.sin_port); return DIV_NET_OK;
}

static uint64_t sim_random(div_net_sim_t *sim)
{
    uint64_t x = sim->rng ? sim->rng : UINT64_C(0x9e3779b97f4a7c15);
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    return sim->rng = x;
}

static uint64_t sim_add(uint64_t a, uint64_t b)
{ return UINT64_MAX - a < b ? UINT64_MAX : a + b; }

static uint64_t sim_due(div_net_sim_t *sim)
{
    uint64_t jitter = sim->cfg.jitter_ms;
    uint64_t sample = jitter ? sim_random(sim) % (jitter * 2 + 1) : 0;
    uint64_t base = sim->cfg.base_latency_ms;
    uint64_t delay = sample < jitter && jitter - sample > base ? 0 : base + sample - jitter;
    return sim_add(sim->now_ms, delay);
}

static bool sim_config_valid(const div_net_sim_cfg_t *cfg)
{ return cfg && cfg->loss_permille <= 1000 && cfg->reorder_permille <= 1000 && cfg->duplicate_permille <= 1000; }

div_net_status_t div_net_sim_init(div_net_sim_t *sim, const div_net_sim_cfg_t *cfg)
{
    if (!sim || !sim_config_valid(cfg)) return DIV_NET_ERR_INVALID;
    *sim = (div_net_sim_t){.cfg = *cfg, .rng = cfg->seed ? cfg->seed : UINT64_C(0x9e3779b97f4a7c15)};
    return DIV_NET_OK;
}

div_net_status_t div_net_sim_set_config(div_net_sim_t *sim, const div_net_sim_cfg_t *cfg)
{
    if (!sim || !sim_config_valid(cfg)) return DIV_NET_ERR_INVALID;
    sim->cfg = *cfg;
    sim->rng = cfg->seed ? cfg->seed : UINT64_C(0x9e3779b97f4a7c15);
    if (cfg->disconnected) sim->udp_count = sim->tcp_count = 0;
    return DIV_NET_OK;
}

void div_net_sim_set_disconnected(div_net_sim_t *sim, bool disconnected)
{
    if (!sim) return;
    sim->cfg.disconnected = disconnected;
    if (disconnected) sim->udp_count = sim->tcp_count = 0;
}
void div_net_sim_advance_time(div_net_sim_t *sim, uint64_t elapsed_ms)
{ if (sim) sim->now_ms = sim_add(sim->now_ms, elapsed_ms); }

static div_net_status_t sim_send(div_net_sim_t *sim, unsigned from, const uint8_t *data, size_t len, bool tcp)
{
    if (!sim || from > 1 || (!data && len)) return DIV_NET_ERR_INVALID;
    if (sim->cfg.disconnected) return DIV_NET_ERR_DISCONNECTED;
    if (len > (tcp ? DIV_NET_MAX_FRAME_BYTES : DIV_NET_MAX_UDP_BYTES)) return DIV_NET_ERR_BOUNDS;
    if (!tcp && sim_random(sim) % 1000 < sim->cfg.loss_permille) return DIV_NET_OK;
    size_t *count = tcp ? &sim->tcp_count : &sim->udp_count;
    size_t cap = tcp ? DIV_NET_SIM_TCP_CAP : DIV_NET_SIM_UDP_CAP;
    bool duplicate = !tcp && sim_random(sim) % 1000 < sim->cfg.duplicate_permille;
    if (*count >= cap || (duplicate && *count + 1 >= cap)) return DIV_NET_ERR_FULL;
    div_net_delivery_t *queue = tcp ? sim->tcp : sim->udp;
    uint64_t due = sim_due(sim);
    if (tcp) {
        for (size_t i = 0; i < *count; ++i)
            if (queue[i].dst == 1U - from && queue[i].due_ms > due) due = queue[i].due_ms;
    } else if (sim_random(sim) % 1000 < sim->cfg.reorder_permille) {
        due = sim_add(due, (uint64_t)sim->cfg.base_latency_ms + sim->cfg.jitter_ms + 1);
    }
    size_t copies = duplicate ? 2 : 1;
    for (size_t i = 0; i < copies; ++i) {
        size_t pos = (*count)++;
        queue[pos] = (div_net_delivery_t){.due_ms = due, .len = (uint16_t)len, .dst = (uint8_t)(1U - from)};
        if (len) memcpy(tcp ? sim->frames[pos] : sim->datagrams[pos], data, len);
    }
    return DIV_NET_OK;
}

static div_net_status_t sim_recv(div_net_sim_t *sim, unsigned to, uint8_t *data, size_t capacity, size_t *len, bool tcp)
{
    if (!sim || to > 1 || !len || (!data && capacity)) return DIV_NET_ERR_INVALID;
    if (sim->cfg.disconnected) return DIV_NET_ERR_DISCONNECTED;
    size_t *count = tcp ? &sim->tcp_count : &sim->udp_count;
    div_net_delivery_t *queue = tcp ? sim->tcp : sim->udp;
    size_t chosen = *count;
    for (size_t i = 0; i < *count; ++i)
        if (queue[i].dst == to && queue[i].due_ms <= sim->now_ms &&
            (chosen == *count || queue[i].due_ms < queue[chosen].due_ms)) chosen = i;
    if (chosen == *count) return DIV_NET_ERR_EMPTY;
    if (capacity < queue[chosen].len) return DIV_NET_ERR_BOUNDS;
    *len = queue[chosen].len;
    if (*len) memcpy(data, tcp ? sim->frames[chosen] : sim->datagrams[chosen], *len);
    for (size_t i = chosen + 1; i < *count; ++i) {
        queue[i - 1] = queue[i];
        if (tcp) memcpy(sim->frames[i - 1], sim->frames[i], queue[i].len);
        else memcpy(sim->datagrams[i - 1], sim->datagrams[i], queue[i].len);
    }
    --*count; return DIV_NET_OK;
}

div_net_status_t div_net_sim_send_udp(div_net_sim_t *sim, unsigned from, const uint8_t *data, size_t len)
{ return sim_send(sim, from, data, len, false); }
div_net_status_t div_net_sim_recv_udp(div_net_sim_t *sim, unsigned to, uint8_t *data, size_t capacity, size_t *len)
{ return sim_recv(sim, to, data, capacity, len, false); }
div_net_status_t div_net_sim_send_tcp(div_net_sim_t *sim, unsigned from, const uint8_t *data, size_t len)
{ return sim_send(sim, from, data, len, true); }
div_net_status_t div_net_sim_recv_tcp(div_net_sim_t *sim, unsigned to, uint8_t *data, size_t capacity, size_t *len)
{ return sim_recv(sim, to, data, capacity, len, true); }

div_net_status_t div_net_lockstep_init(div_net_lockstep_t *ls, uint64_t interval_ticks)
{
    if (!ls || !interval_ticks) return DIV_NET_ERR_INVALID;
    *ls = (div_net_lockstep_t){.interval_ticks = interval_ticks}; return DIV_NET_OK;
}

div_net_status_t div_net_lockstep_record(div_net_lockstep_t *ls, uint64_t tick, const div_sha256_t *local_digest)
{
    if (!ls || !local_digest || !ls->interval_ticks || tick % ls->interval_ticks) return DIV_NET_ERR_INVALID;
    if (ls->has_min_valid_tick && tick <= ls->min_valid_tick) return DIV_NET_ERR_INVALID;
    for (size_t i = 0; i < ls->count; ++i)
        if (ls->checkpoints[(ls->oldest + i) % DIV_NET_MAX_CHECKPOINTS].tick == tick) return DIV_NET_ERR_DUPLICATE;
    if (ls->count == DIV_NET_MAX_CHECKPOINTS) {
        ls->oldest = (ls->oldest + 1) % DIV_NET_MAX_CHECKPOINTS; --ls->count;
    }
    size_t pos = (ls->oldest + ls->count++) % DIV_NET_MAX_CHECKPOINTS;
    ls->checkpoints[pos] = (div_net_checkpoint_t){.tick = tick, .local_digest = *local_digest};
    return DIV_NET_OK;
}

div_net_status_t div_net_lockstep_compare(div_net_lockstep_t *ls, uint64_t tick,
    const div_sha256_t *peer_digest, bool *out_matched)
{
    if (!ls || !peer_digest || !out_matched) return DIV_NET_ERR_INVALID;
    if (ls->has_min_valid_tick && tick <= ls->min_valid_tick) return DIV_NET_ERR_EMPTY;
    for (size_t i = 0; i < ls->count; ++i) {
        div_net_checkpoint_t *cp = &ls->checkpoints[(ls->oldest + i) % DIV_NET_MAX_CHECKPOINTS];
        if (cp->tick != tick) continue;
        cp->peer_checked = true;
        cp->matched = memcmp(cp->local_digest.bytes, peer_digest->bytes, sizeof(peer_digest->bytes)) == 0;
        *out_matched = cp->matched;
        if (!cp->matched) {
            if (!ls->diverged || tick < ls->first_divergent_tick) {
                ls->first_divergent_tick = tick; ls->local_digest = cp->local_digest; ls->peer_digest = *peer_digest;
            }
            ls->diverged = true; ls->paused = true;
            return DIV_NET_ERR_DIVERGED;
        }
        return DIV_NET_OK;
    }
    return DIV_NET_ERR_EMPTY;
}

void div_net_lockstep_clear_after_resync(div_net_lockstep_t *ls, uint64_t resync_tick)
{
    if (!ls) return;
    ls->oldest = 0; ls->count = 0;
    ls->has_min_valid_tick = true; ls->min_valid_tick = resync_tick;
    ls->diverged = false; ls->paused = false; ls->first_divergent_tick = 0;
    memset(&ls->local_digest, 0, sizeof(ls->local_digest)); memset(&ls->peer_digest, 0, sizeof(ls->peer_digest));
}
