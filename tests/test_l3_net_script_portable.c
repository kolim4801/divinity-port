/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "divinity/net.h"
#include "divinity/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
static void wait_brief(void) { Sleep(1); }
#else
#include <time.h>
static void wait_brief(void) { struct timespec ts = {0, 1000000L}; (void)nanosleep(&ts, NULL); }
#endif

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__); \
        g_failures++; \
    } \
} while (0)

static void test_loopback_udp_coop(void)
{
    CHECK(div_net_platform_init() == DIV_NET_OK, "net platform init");

    div_net_socket_t sock_host = {0}, sock_join = {0};
    uint16_t host_port = 29341u;
    uint16_t join_port = 29342u;
    CHECK(div_net_udp_open(&sock_host, "127.0.0.1", host_port, true) == DIV_NET_OK, "open host UDP");
    CHECK(div_net_udp_open(&sock_join, "127.0.0.1", join_port, true) == DIV_NET_OK, "open join UDP");

    div_sha256_t vfs = {0};
    const char *tag = "synthetic-coop-test";
    CHECK(div_net_sha256((const uint8_t *)tag, strlen(tag), &vfs) == DIV_NET_OK, "sha256 vfs");

    div_net_handshake_t hs_a = {0}, hs_b = {0}, hs_rx = {0};
    CHECK(div_net_handshake_init(&hs_a, DIV_ABI_VERSION, DIV_CAMPAIGN_DD1, &vfs, 0u, 12345u, 1u) == DIV_NET_OK, "hs_a init");
    CHECK(div_net_handshake_init(&hs_b, DIV_ABI_VERSION, DIV_CAMPAIGN_DD1, &vfs, 0u, 12345u, 1u) == DIV_NET_OK, "hs_b init");

    uint8_t raw_hs[DIV_NET_HANDSHAKE_BYTES];
    CHECK(div_net_handshake_encode(&hs_a, raw_hs, sizeof(raw_hs)) == DIV_NET_OK, "hs encode");
    CHECK(div_net_udp_send_to(&sock_join, "127.0.0.1", host_port, raw_hs, sizeof(raw_hs)) == DIV_NET_OK, "udp send hs");

    uint8_t rx[128]; size_t rlen = 0; char rip[64] = {0}; uint16_t rport = 0;
    div_net_status_t st = DIV_NET_ERR_WOULD_BLOCK;
    for (int i = 0; i < 500 && st == DIV_NET_ERR_WOULD_BLOCK; ++i) {
        st = div_net_udp_recv_from(&sock_host, rx, sizeof(rx), &rlen, rip, sizeof(rip), &rport);
        if (st == DIV_NET_ERR_WOULD_BLOCK) wait_brief();
    }
    CHECK(st == DIV_NET_OK && rlen == DIV_NET_HANDSHAKE_BYTES && rport == join_port, "udp recv hs");
    CHECK(div_net_handshake_decode(rx, rlen, &hs_rx) == DIV_NET_OK, "hs decode");
    CHECK(div_net_handshake_validate(&hs_b, &hs_rx) == DIV_NET_OK, "hs validate match");

    /* Verify input frame round-trip over real UDP sockets. */
    div_net_input_pkt_t ipkt = {
        .seq = 1u, .tick = 60u, .player_slot = 1u,
        .frame = { .move_x = 100, .move_y = -50, .buttons = 0x3u, .active = 1u }
    };
    uint8_t raw_in[DIV_NET_INPUT_BYTES];
    CHECK(div_net_input_encode(&ipkt, raw_in, sizeof(raw_in)) == DIV_NET_OK, "input encode");
    CHECK(div_net_udp_send_to(&sock_join, "127.0.0.1", host_port, raw_in, sizeof(raw_in)) == DIV_NET_OK, "udp send input");
    st = DIV_NET_ERR_WOULD_BLOCK;
    for (int i = 0; i < 500 && st == DIV_NET_ERR_WOULD_BLOCK; ++i) {
        st = div_net_udp_recv_from(&sock_host, rx, sizeof(rx), &rlen, rip, sizeof(rip), &rport);
        if (st == DIV_NET_ERR_WOULD_BLOCK) wait_brief();
    }
    div_net_input_pkt_t in_rx = {0};
    CHECK(st == DIV_NET_OK && rlen == DIV_NET_INPUT_BYTES, "udp recv input");
    CHECK(div_net_input_decode(rx, rlen, &in_rx) == DIV_NET_OK, "input decode");
    CHECK(in_rx.tick == 60u && in_rx.player_slot == 1u &&
          in_rx.frame.move_x == 100 && in_rx.frame.move_y == -50, "input payload intact");

    /* Verify lockstep checkpoint match and divergence detection. */
    div_net_lockstep_t ls = {0};
    div_sha256_t d1 = {0}, d2 = {0};
    d1.bytes[0] = 0xAAu;
    d2.bytes[0] = 0xBBu;
    bool matched = false;
    CHECK(div_net_lockstep_init(&ls, 60u) == DIV_NET_OK, "lockstep init");
    CHECK(div_net_lockstep_record(&ls, 60u, &d1) == DIV_NET_OK, "lockstep record 60");
    CHECK(div_net_lockstep_compare(&ls, 60u, &d1, &matched) == DIV_NET_OK && matched, "lockstep match 60");
    CHECK(div_net_lockstep_record(&ls, 120u, &d1) == DIV_NET_OK, "lockstep record 120");
    CHECK(div_net_lockstep_compare(&ls, 120u, &d2, &matched) == DIV_NET_ERR_DIVERGED && !matched && ls.diverged,
          "lockstep detects divergence at 120");

    div_net_socket_close(&sock_join);
    div_net_socket_close(&sock_host);
    div_net_platform_cleanup();
}

static void test_portable_platform_backend(void)
{
    CHECK(strcmp(div_platform_backend_name(DIV_PLATFORM_HEADLESS), "headless") == 0, "backend headless");
    CHECK(strcmp(div_platform_backend_name(DIV_PLATFORM_SDL2), "sdl2") == 0, "backend sdl2");
    CHECK(strcmp(div_platform_backend_name(DIV_PLATFORM_SDL3), "sdl3") == 0, "backend sdl3");
    CHECK(strcmp(div_platform_backend_name(DIV_PLATFORM_X11), "x11") == 0, "backend x11");

    div_platform_t p = {0};
    div_platform_config_t cfg = { .title = "test", .width = 320u, .height = 240u, .headless = true };
    CHECK(div_platform_init(&p, &cfg) == DIV_OK, "headless platform init");
    CHECK(p.backend == DIV_PLATFORM_HEADLESS && p.initialized, "headless backend set");

    div_platform_event_t inj = { .kind = DIV_EVENT_KEY_DOWN, .key = DIV_KEY_F12 };
    CHECK(div_platform_inject_event(&p, &inj) == DIV_OK, "inject F12");
    inj.kind = DIV_EVENT_WINDOW_RESIZED; inj.width = 640u; inj.height = 480u;
    CHECK(div_platform_inject_event(&p, &inj) == DIV_OK, "inject resize");

    div_platform_event_t ev = {0};
    CHECK(div_platform_poll_event(&p, &ev) && p.screenshot_requested, "poll F12 sets screenshot");
    CHECK(div_platform_poll_event(&p, &ev) && p.width == 640u && p.height == 480u, "poll resize updates dims");

    uint8_t rgba[16 * 16 * 4];
    memset(rgba, 0x7Fu, sizeof(rgba));
    CHECK(div_platform_present_rgba(&p, rgba, 16u, 16u, 64u) == DIV_OK, "headless present rgba");
    div_platform_shutdown(&p);
    CHECK(!p.initialized, "platform shutdown clears state");
}

int main(void)
{
    test_loopback_udp_coop();
    test_portable_platform_backend();
    if (g_failures != 0) {
        fprintf(stderr, "test_l3_net_script_portable: %d failures\n", g_failures);
        return 1;
    }
    puts("test_l3_net_script_portable: PASS");
    return 0;
}
