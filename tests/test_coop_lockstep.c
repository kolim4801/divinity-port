#include "divinity/net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #cond); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static div_net_sim_t sim;
static div_net_udp_channel_t sender, receiver;
static div_net_lockstep_t ls;

static div_sha256_t digest(const uint8_t *bytes, size_t len)
{
    div_sha256_t result;
    CHECK(div_net_sha256(bytes, len, &result) == DIV_NET_OK);
    return result;
}

static const uint8_t *transfer(unsigned from, div_net_msg_type_t type,
    const uint8_t *payload, size_t len)
{
    static uint8_t wire[DIV_NET_MAX_FRAME_BYTES], received[DIV_NET_MAX_FRAME_BYTES];
    size_t written, n;
    div_net_header_t header;
    const uint8_t *decoded;
    CHECK(div_net_frame_encode(type, 0, payload, len, wire, sizeof wire, &written) == DIV_NET_OK);
    CHECK(written == DIV_NET_HEADER_BYTES + len + 32);
    CHECK(div_net_sim_send_tcp(&sim, from, wire, written) == DIV_NET_OK);
    div_net_sim_advance_time(&sim, 20);
    CHECK(div_net_sim_recv_tcp(&sim, 1 - from, received, sizeof received, &n) == DIV_NET_OK);
    CHECK(n == written);
    CHECK(div_net_frame_decode(received, n, &header, &decoded) == DIV_NET_OK);
    CHECK(header.msg_type == type && header.flags == 0);
    CHECK(header.payload_len == len && memcmp(decoded, payload, len) == 0);
    wire[DIV_NET_HEADER_BYTES] ^= 1;
    const uint8_t *ignored;
    CHECK(div_net_frame_decode(wire, n, &header, &ignored) == DIV_NET_ERR_CHECKSUM);
    return decoded;
}

static void test_handshake(void)
{
    static const uint8_t empty_hash[32] = {
        0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24,
        0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55
    };
    div_sha256_t vfs = digest((const uint8_t *)"", 0);
    CHECK(memcmp(vfs.bytes, empty_hash, sizeof empty_hash) == 0);
    div_net_handshake_t local, peer;
    uint8_t bytes[DIV_NET_HANDSHAKE_BYTES];
    CHECK(div_net_handshake_init(&local, 12, 34, &vfs, 5, UINT64_C(0x123456789abcdef0), 7)
          == DIV_NET_OK);
    CHECK(div_net_handshake_encode(&local, bytes, sizeof bytes) == DIV_NET_OK);
    const uint8_t *hello = transfer(0, DIV_NET_MSG_HELLO, bytes, sizeof bytes);
    CHECK(div_net_handshake_decode(hello, sizeof bytes, &peer) == DIV_NET_OK);
    CHECK(div_net_handshake_validate(&local, &peer) == DIV_NET_OK);
    CHECK(div_net_handshake_encode(&peer, bytes, sizeof bytes) == DIV_NET_OK);
    const uint8_t *ack = transfer(1, DIV_NET_MSG_HELLO_ACK, bytes, sizeof bytes);
    CHECK(div_net_handshake_decode(ack, sizeof bytes, &peer) == DIV_NET_OK);
    CHECK(div_net_handshake_validate(&local, &peer) == DIV_NET_OK);

#define MISMATCH(field, error) do { \
    peer = local; \
    peer.field ^= 1; \
    CHECK(div_net_handshake_validate(&local, &peer) == (error)); \
} while (0)
    MISMATCH(proto_version, DIV_NET_ERR_PROTO_MISMATCH);
    MISMATCH(build_id, DIV_NET_ERR_BUILD_MISMATCH);
    MISMATCH(campaign_id, DIV_NET_ERR_CAMPAIGN_MISMATCH);
    MISMATCH(vfs_digest.bytes[31], DIV_NET_ERR_VFS_MISMATCH);
    MISMATCH(rules_flags, DIV_NET_ERR_RULES_MISMATCH);
    MISMATCH(rng_seed, DIV_NET_ERR_SEED_MISMATCH);
    MISMATCH(state_schema, DIV_NET_ERR_SCHEMA_MISMATCH);
#undef MISMATCH
}

static void test_beacon(void)
{
    const div_net_beacon_t host = {DIV_NET_BEACON_MAGIC, DIV_NET_PROTO_VERSION,
                                   34, DIV_NET_DEFAULT_PORT, "loopback"};
    div_net_beacon_t peer;
    uint8_t bytes[DIV_NET_BEACON_BYTES];
    CHECK(div_net_beacon_encode(&host, bytes, sizeof bytes) == DIV_NET_OK);
    CHECK(div_net_beacon_decode(bytes, sizeof bytes, &peer) == DIV_NET_OK);
    CHECK(peer.magic == host.magic && peer.proto_version == host.proto_version);
    CHECK(peer.campaign_id == host.campaign_id && peer.tcp_port == host.tcp_port);
    CHECK(memcmp(peer.host_name, host.host_name, sizeof host.host_name) == 0);
    bytes[0] ^= 1;
    CHECK(div_net_beacon_decode(bytes, sizeof bytes, &peer) == DIV_NET_ERR_PROTO_MISMATCH);
}

static div_input_frame_t input(unsigned tick)
{
    return (div_input_frame_t){
        .move_x = (int16_t)(tick + 1), .move_y = (int16_t)(-100 - (int)tick),
        .buttons = UINT32_C(0xa5000000) | tick, .target_id = 1000 + tick
    };
}

static void send_packet(unsigned from, const div_net_input_pkt_t *pkt)
{
    uint8_t bytes[DIV_NET_INPUT_BYTES];
    CHECK(div_net_input_encode(pkt, bytes, sizeof bytes) == DIV_NET_OK);
    CHECK(div_net_sim_send_udp(&sim, from, bytes, sizeof bytes) == DIV_NET_OK);
}

static void drain(unsigned to)
{
    for (;;) {
        uint8_t bytes[DIV_NET_MAX_UDP_BYTES];
        size_t n;
        div_net_status_t status = div_net_sim_recv_udp(&sim, to, bytes, sizeof bytes, &n);
        if (status == DIV_NET_ERR_EMPTY)
            return;
        CHECK(status == DIV_NET_OK && n == DIV_NET_INPUT_BYTES);
        div_net_input_pkt_t pkt;
        CHECK(div_net_input_decode(bytes, n, &pkt) == DIV_NET_OK);
        CHECK(((pkt.flags & DIV_NET_PKT_NACK) != 0) == (to == 0));
        bool gap;
        uint32_t missing;
        status = div_net_udp_receive(to ? &receiver : &sender, &pkt, sim.now_ms,
                                     &missing, &gap);
        if (to && status == DIV_NET_ERR_DUPLICATE)
            continue;
        CHECK(status == DIV_NET_OK);
        if (to && gap) {
            div_net_input_pkt_t nack = {.seq = missing, .flags = DIV_NET_PKT_NACK};
            send_packet(1, &nack);
        } else if (!to) {
            CHECK(gap && missing == pkt.seq);
            div_net_input_pkt_t retry;
            status = div_net_udp_handle_nack(&sender, missing, &retry);
            if (status == DIV_NET_ERR_WOULD_BLOCK)
                continue;
            CHECK(status == DIV_NET_OK);
            send_packet(0, &retry);
        }
    }
}

static void deliver(unsigned first, unsigned end)
{
    for (unsigned tick = first; tick < end; ++tick) {
        div_input_frame_t frame = input(tick);
        div_net_input_pkt_t pkt;
        CHECK(div_net_udp_queue_send(&sender, tick, 0, &frame, &pkt) == DIV_NET_OK);
        send_packet(0, &pkt);
    }
    unsigned next = first;
    for (unsigned step = 0; step < 1000 && next < end; ++step) {
        div_net_sim_advance_time(&sim, 5);
        drain(1);
        drain(0);
        div_net_input_pkt_t retries[4];
        size_t count;
        CHECK(div_net_udp_build_retransmit(&sender, sim.now_ms, 40, retries, 4, &count)
              == DIV_NET_OK);
        CHECK(count <= 4);
        for (size_t i = 0; i < count; ++i)
            send_packet(0, &retries[i]);
        for (;;) {
            uint64_t tick;
            uint8_t slot;
            div_input_frame_t actual;
            div_net_status_t status = div_net_udp_pop_ordered(&receiver, &tick, &slot, &actual);
            if (status == DIV_NET_ERR_EMPTY)
                break;
            CHECK(status == DIV_NET_OK && next < end && tick == next && slot == 0);
            div_input_frame_t expected = input(next);
            CHECK(actual.move_x == expected.move_x && actual.move_y == expected.move_y);
            CHECK(actual.buttons == expected.buttons && actual.target_id == expected.target_id);
            ++next;
        }
    }
    CHECK(next == end);
}

static void test_udp(void)
{
    div_net_sim_cfg_t cfg = {
        .seed = 42, .base_latency_ms = 10, .jitter_ms = 8, .loss_permille = 250,
        .reorder_permille = 350, .duplicate_permille = 250
    };
    CHECK(div_net_sim_init(&sim, &cfg) == DIV_NET_OK);
    div_net_udp_channel_init(&sender);
    div_net_udp_channel_init(&receiver);
    deliver(0, 40);
    CHECK(receiver.duplicate_count > 0 || receiver.out_of_order_count > 0);

    cfg = (div_net_sim_cfg_t){.base_latency_ms = 10};
    CHECK(div_net_sim_set_config(&sim, &cfg) == DIV_NET_OK);
    uint8_t byte = 1;
    size_t n;
    CHECK(div_net_sim_send_udp(&sim, 0, &byte, 1) == DIV_NET_OK);
    CHECK(div_net_sim_send_tcp(&sim, 0, &byte, 1) == DIV_NET_OK);
    div_net_sim_set_disconnected(&sim, true);
    CHECK(div_net_sim_send_udp(&sim, 0, &byte, 1) == DIV_NET_ERR_DISCONNECTED);
    CHECK(div_net_sim_recv_udp(&sim, 1, &byte, 1, &n) == DIV_NET_ERR_DISCONNECTED);
    CHECK(div_net_sim_send_tcp(&sim, 0, &byte, 1) == DIV_NET_ERR_DISCONNECTED);
    CHECK(div_net_sim_recv_tcp(&sim, 1, &byte, 1, &n) == DIV_NET_ERR_DISCONNECTED);
    div_net_sim_set_disconnected(&sim, false);
    div_net_udp_reset_for_reconnect(&sender);
    div_net_udp_reset_for_reconnect(&receiver);
    receiver.expected_recv_seq = sender.next_send_seq;
    div_net_sim_advance_time(&sim, 50);
    CHECK(div_net_sim_recv_udp(&sim, 1, &byte, 1, &n) == DIV_NET_ERR_EMPTY);
    CHECK(div_net_sim_recv_tcp(&sim, 1, &byte, 1, &n) == DIV_NET_ERR_EMPTY);
    deliver(40, 50);
}

static void checkpoint(unsigned tick, const uint8_t *host, const uint8_t *guest,
    size_t size, bool expect_match)
{
    div_sha256_t local = digest(guest, size);
    div_sha256_t peer = digest(host, size);
    CHECK(div_net_lockstep_record(&ls, tick, &local) == DIV_NET_OK);
    bool matched = !expect_match;
    div_net_status_t status = div_net_lockstep_compare(&ls, tick, &peer, &matched);
    CHECK(status == (expect_match ? DIV_NET_OK : DIV_NET_ERR_DIVERGED));
    CHECK(matched == expect_match);
    CHECK(ls.paused == !expect_match && ls.diverged == !expect_match);
    if (!expect_match)
        CHECK(ls.first_divergent_tick == 90);
}

static void step(uint8_t state[16], unsigned tick)
{
    state[tick % 16] += (uint8_t)(tick + 1);
}

static void test_lockstep(void)
{
    uint8_t host[16] = {0}, guest[16] = {0}, snapshot[16] = {0};
    CHECK(div_net_lockstep_init(&ls, 30) == DIV_NET_OK);
    for (unsigned tick = 0; tick <= 120; ++tick) {
        step(host, tick);
        step(guest, tick);
        if (tick == 90) {
            memcpy(snapshot, host, sizeof snapshot);
            guest[0] ^= 0x80;
        }
        if (tick % 30 == 0)
            checkpoint(tick, host, guest, sizeof host, tick < 90);
    }

    const uint8_t request[8] = {90};
    const uint8_t *requested = transfer(1, DIV_NET_MSG_SNAPSHOT_REQ, request, sizeof request);
    CHECK(requested[0] == 90);
    div_sha256_t agreed = digest(snapshot, sizeof snapshot);
    CHECK(memcmp(agreed.bytes, ls.peer_digest.bytes, sizeof agreed.bytes) == 0);
    const uint8_t *received = transfer(0, DIV_NET_MSG_SNAPSHOT_DATA, snapshot, sizeof snapshot);
    div_sha256_t restored = digest(received, sizeof snapshot);
    CHECK(memcmp(restored.bytes, agreed.bytes, sizeof agreed.bytes) == 0);
    memcpy(guest, received, sizeof guest);
    memcpy(host, snapshot, sizeof host);
    div_net_lockstep_clear_after_resync(&ls, 90);
    CHECK(!ls.paused && !ls.diverged);
    for (unsigned tick = 91; tick <= 180; ++tick) {
        step(host, tick);
        step(guest, tick);
        if (tick % 30 == 0)
            checkpoint(tick, host, guest, sizeof host, true);
    }
}

int main(void)
{
    const div_net_sim_cfg_t cfg = {.base_latency_ms = 10, .jitter_ms = 8};
    CHECK(div_net_sim_init(&sim, &cfg) == DIV_NET_OK);
    test_handshake();
    test_beacon();
    test_udp();
    test_lockstep();
    puts("PASS: SHA-256, TCP handshake, LAN beacon, 40+10 UDP inputs, lockstep resync through tick 180");
    return EXIT_SUCCESS;
}
