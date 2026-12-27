#ifndef DIVINITY_NET_H
#define DIVINITY_NET_H

#include "divinity/abi.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DIV_NET_OK = 0,
    DIV_NET_ERR_INVALID, DIV_NET_ERR_BOUNDS, DIV_NET_ERR_IO,
    DIV_NET_ERR_WOULD_BLOCK, DIV_NET_ERR_DISCONNECTED, DIV_NET_ERR_CHECKSUM,
    DIV_NET_ERR_DUPLICATE, DIV_NET_ERR_FULL, DIV_NET_ERR_EMPTY,
    DIV_NET_ERR_PROTO_MISMATCH, DIV_NET_ERR_BUILD_MISMATCH,
    DIV_NET_ERR_CAMPAIGN_MISMATCH, DIV_NET_ERR_VFS_MISMATCH,
    DIV_NET_ERR_RULES_MISMATCH, DIV_NET_ERR_SEED_MISMATCH,
    DIV_NET_ERR_SCHEMA_MISMATCH, DIV_NET_ERR_DIVERGED
} div_net_status_t;

enum {
    DIV_NET_PROTO_VERSION = 1,
    DIV_NET_DEFAULT_PORT = 27770,
    DIV_NET_HANDSHAKE_BYTES = 64,
    DIV_NET_HEADER_BYTES = 12,
    DIV_NET_MAX_SNAPSHOT_BYTES = 4096,
    DIV_NET_MAX_FRAME_BYTES = DIV_NET_HEADER_BYTES + DIV_NET_MAX_SNAPSHOT_BYTES + 32,
    DIV_NET_RING_SIZE = 64,
    DIV_NET_MAX_UDP_BYTES = 128,
    DIV_NET_INPUT_BYTES = 58,
    DIV_NET_BEACON_BYTES = 46,
    DIV_NET_MAX_CHECKPOINTS = 128,
    DIV_NET_SIM_UDP_CAP = 128,
    DIV_NET_SIM_TCP_CAP = 16
};

#define DIV_NET_MAGIC UINT32_C(0x4e564944)
#define DIV_NET_BEACON_MAGIC UINT32_C(0x42495644)

div_net_status_t div_net_sha256(const uint8_t *data, size_t len, div_sha256_t *out);

typedef struct {
    uint32_t magic, proto_version, build_id, campaign_id;
    div_sha256_t vfs_digest;
    uint32_t rules_flags;
    uint64_t rng_seed;
    uint32_t state_schema;
} div_net_handshake_t;

div_net_status_t div_net_handshake_init(div_net_handshake_t *h, uint32_t build_id,
    uint32_t campaign_id, const div_sha256_t *vfs_digest, uint32_t rules_flags,
    uint64_t rng_seed, uint32_t state_schema);
div_net_status_t div_net_handshake_validate(const div_net_handshake_t *local,
    const div_net_handshake_t *remote);
div_net_status_t div_net_handshake_encode(const div_net_handshake_t *h,
    uint8_t *out, size_t capacity);
div_net_status_t div_net_handshake_decode(const uint8_t *data, size_t len,
    div_net_handshake_t *out);

typedef enum {
    DIV_NET_MSG_HELLO = 1, DIV_NET_MSG_HELLO_ACK, DIV_NET_MSG_HASH_CHECK,
    DIV_NET_MSG_SNAPSHOT_REQ, DIV_NET_MSG_SNAPSHOT_DATA, DIV_NET_MSG_DISCONNECT
} div_net_msg_type_t;

typedef struct {
    uint32_t magic;
    uint16_t msg_type, flags;
    uint32_t payload_len;
} div_net_header_t;

/* SHA-256 covers header and payload. The decoded payload borrows data. */
div_net_status_t div_net_frame_encode(div_net_msg_type_t type, uint16_t flags,
    const uint8_t *payload, size_t len, uint8_t *out, size_t capacity, size_t *written);
div_net_status_t div_net_frame_decode(const uint8_t *data, size_t len,
    div_net_header_t *header, const uint8_t **payload);

enum {
    DIV_NET_PKT_RETRANSMIT = 1, DIV_NET_PKT_NACK = 2,
    DIV_NET_PKT_ACK_VALID = 4, DIV_NET_PKT_RECONNECT_START = 8,
    DIV_NET_PKT_EPOCH_SHIFT = 4, DIV_NET_PKT_EPOCH_MASK = 0xF0
};

typedef struct {
    uint32_t seq, ack_seq, ack_bits;
    uint64_t tick;
    uint8_t player_slot, flags;
    div_input_frame_t frame;
} div_net_input_pkt_t;

div_net_status_t div_net_input_encode(const div_net_input_pkt_t *pkt,
    uint8_t *out, size_t capacity);
div_net_status_t div_net_input_decode(const uint8_t *data, size_t len,
    div_net_input_pkt_t *out);

typedef struct {
    div_net_input_pkt_t pkt;
    uint64_t sent_ms;
    bool valid, acked;
} div_net_sent_t;

typedef struct {
    div_net_input_pkt_t pkt;
    bool valid;
} div_net_received_t;

typedef struct {
    div_net_sent_t sent_ring[DIV_NET_RING_SIZE];
    uint32_t next_send_seq, remote_ack_seq, remote_ack_bits;
    div_net_received_t recv_ring[DIV_NET_RING_SIZE];
    uint32_t expected_recv_seq, last_recv_seq, recv_bits;
    uint32_t duplicate_count, out_of_order_count, max_retransmits_per_tick;
    uint32_t retry_cursor, retries_used;
    uint64_t now_ms, retry_ms;
    bool have_recv, have_ack;
    bool send_reconnect_start, awaiting_reconnect_sync;
    bool have_pre_reconnect;
    uint32_t pre_reconnect_max_seq;
    bool have_reconnect_start;
    uint32_t last_reconnect_start_seq;
    uint8_t send_reconnect_epoch, recv_reconnect_epoch;
    bool has_recv_reconnect_epoch;
} div_net_udp_channel_t;

/* Sequence numbers start at 1. ACK bit i covers ack_seq - 1 - i.
   Receive and build_retransmit advance the channel clock (initially zero).
   NACK control packets carry the missing sequence in seq, without input. */
void div_net_udp_channel_init(div_net_udp_channel_t *ch);
div_net_status_t div_net_udp_queue_send(div_net_udp_channel_t *ch, uint64_t tick,
    uint8_t player_slot, const div_input_frame_t *frame, div_net_input_pkt_t *out_pkt);
div_net_status_t div_net_udp_build_retransmit(div_net_udp_channel_t *ch,
    uint64_t now_ms, uint64_t rto_ms, div_net_input_pkt_t *out_pkts,
    size_t max_out, size_t *out_count);
/* Same-epoch reconnect retries update ACK state before returning duplicate.
   Older reconnect epochs are ignored for ACK and receive-state updates. */
div_net_status_t div_net_udp_receive(div_net_udp_channel_t *ch,
    const div_net_input_pkt_t *pkt, uint64_t now_ms, uint32_t *out_nack_seq,
    bool *out_has_nack);
div_net_status_t div_net_udp_pop_ordered(div_net_udp_channel_t *ch,
    uint64_t *out_tick, uint8_t *out_slot, div_input_frame_t *out_frame);
div_net_status_t div_net_udp_handle_nack(div_net_udp_channel_t *ch,
    uint32_t missing_seq, div_net_input_pkt_t *out_pkt);
/* Local reset advances the send epoch and preserves the last peer epoch.
   After reset, set expected_recv_seq to the peer's negotiated next_send_seq
   if reconnect discarded any input that was still in flight. */
void div_net_udp_reset_for_reconnect(div_net_udp_channel_t *ch);

typedef struct {
    uint32_t magic, proto_version, campaign_id;
    uint16_t tcp_port;
    char host_name[32];
} div_net_beacon_t;

div_net_status_t div_net_beacon_encode(const div_net_beacon_t *beacon,
    uint8_t *out, size_t capacity);
div_net_status_t div_net_beacon_decode(const uint8_t *data, size_t len,
    div_net_beacon_t *out);

/* Numeric IPv4, host-order ports. NULL bind address means all interfaces.
   TCP transfers block until complete. UDP can be opened nonblocking. */
typedef struct { uintptr_t handle; bool open; } div_net_socket_t;
div_net_status_t div_net_platform_init(void);
void div_net_platform_cleanup(void);
div_net_status_t div_net_tcp_listen(div_net_socket_t *s, const char *ip, uint16_t port);
div_net_status_t div_net_tcp_accept(const div_net_socket_t *listener, div_net_socket_t *out);
div_net_status_t div_net_tcp_connect(div_net_socket_t *s, const char *ip, uint16_t port);
div_net_status_t div_net_tcp_send_all(const div_net_socket_t *s, const uint8_t *data, size_t len);
div_net_status_t div_net_tcp_recv_all(const div_net_socket_t *s, uint8_t *data, size_t len);
div_net_status_t div_net_udp_open(div_net_socket_t *s, const char *ip, uint16_t port,
    bool nonblocking);
div_net_status_t div_net_udp_enable_broadcast(const div_net_socket_t *s, bool enabled);
div_net_status_t div_net_udp_send_to(const div_net_socket_t *s, const char *ip,
    uint16_t port, const uint8_t *data, size_t len);
div_net_status_t div_net_udp_recv_from(const div_net_socket_t *s, uint8_t *data,
    size_t capacity, size_t *len, char *ip, size_t ip_capacity, uint16_t *port);
void div_net_socket_close(div_net_socket_t *s);

typedef struct {
    uint64_t seed;
    uint32_t base_latency_ms, jitter_ms;
    uint16_t loss_permille, reorder_permille, duplicate_permille;
    bool disconnected;
} div_net_sim_cfg_t;

typedef struct {
    uint64_t due_ms;
    uint16_t len;
    uint8_t dst;
} div_net_delivery_t;

typedef struct {
    div_net_sim_cfg_t cfg;
    uint64_t now_ms, rng;
    size_t udp_count, tcp_count;
    div_net_delivery_t udp[DIV_NET_SIM_UDP_CAP], tcp[DIV_NET_SIM_TCP_CAP];
    uint8_t datagrams[DIV_NET_SIM_UDP_CAP][DIV_NET_MAX_UDP_BYTES];
    uint8_t frames[DIV_NET_SIM_TCP_CAP][DIV_NET_MAX_FRAME_BYTES];
} div_net_sim_t;

/* Endpoint IDs are 0 and 1. Latency and jitter affect both transports.
   Loss, duplication and reordering affect UDP only. Disconnect flushes queues. */
div_net_status_t div_net_sim_init(div_net_sim_t *sim, const div_net_sim_cfg_t *cfg);
div_net_status_t div_net_sim_set_config(div_net_sim_t *sim, const div_net_sim_cfg_t *cfg);
void div_net_sim_set_disconnected(div_net_sim_t *sim, bool disconnected);
void div_net_sim_advance_time(div_net_sim_t *sim, uint64_t elapsed_ms);
div_net_status_t div_net_sim_send_udp(div_net_sim_t *sim, unsigned from,
    const uint8_t *data, size_t len);
div_net_status_t div_net_sim_recv_udp(div_net_sim_t *sim, unsigned to,
    uint8_t *data, size_t capacity, size_t *len);
div_net_status_t div_net_sim_send_tcp(div_net_sim_t *sim, unsigned from,
    const uint8_t *data, size_t len);
div_net_status_t div_net_sim_recv_tcp(div_net_sim_t *sim, unsigned to,
    uint8_t *data, size_t capacity, size_t *len);

typedef struct {
    uint64_t tick;
    div_sha256_t local_digest;
    bool peer_checked, matched;
} div_net_checkpoint_t;

typedef struct {
    uint64_t interval_ticks, first_divergent_tick;
    bool has_min_valid_tick;
    uint64_t min_valid_tick;
    bool diverged, paused;
    div_sha256_t local_digest, peer_digest;
    size_t oldest, count;
    div_net_checkpoint_t checkpoints[DIV_NET_MAX_CHECKPOINTS];
} div_net_lockstep_t;

div_net_status_t div_net_lockstep_init(div_net_lockstep_t *ls, uint64_t interval_ticks);
div_net_status_t div_net_lockstep_record(div_net_lockstep_t *ls, uint64_t tick,
    const div_sha256_t *local_digest);
div_net_status_t div_net_lockstep_compare(div_net_lockstep_t *ls, uint64_t tick,
    const div_sha256_t *peer_digest, bool *out_matched);
void div_net_lockstep_clear_after_resync(div_net_lockstep_t *ls, uint64_t resync_tick);

#ifdef __cplusplus
}
#endif

#endif
