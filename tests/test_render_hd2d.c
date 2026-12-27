#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "divinity/platform.h"
#include "divinity/render.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <unistd.h>
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define OK(x) CHECK((x) == DIV_OK)

static void send_event(div_platform_t *p, div_platform_event_t e)
{
    div_platform_event_t out;
    OK(div_platform_inject_event(p, &e));
    CHECK(div_platform_poll_event(p, &out));
}

static void test_platform(void)
{
    div_platform_t p;
    div_platform_config_t cfg = {.width = 640, .height = 360, .headless = true};
    OK(div_platform_init(&p, &cfg));
    CHECK(p.backend == DIV_PLATFORM_HEADLESS);
    div_platform_set_dpi_scale(&p, .1f); CHECK(p.dpi_scale == 1.f);
    div_platform_set_dpi_scale(&p, 9.f); CHECK(p.dpi_scale == 2.f);
    send_event(&p, (div_platform_event_t){.kind=DIV_EVENT_KEY_DOWN, .key=DIV_KEY_F10, .key_repeat=true});
    CHECK(!p.photo_mode_requested);
    send_event(&p, (div_platform_event_t){.kind=DIV_EVENT_KEY_DOWN, .key=DIV_KEY_F10});
    send_event(&p, (div_platform_event_t){.kind=DIV_EVENT_KEY_DOWN, .key=DIV_KEY_F11});
    send_event(&p, (div_platform_event_t){.kind=DIV_EVENT_KEY_DOWN, .key=DIV_KEY_F12});
    CHECK(p.photo_mode_requested && p.render_toggle_requested && p.screenshot_requested);
    send_event(&p, (div_platform_event_t){.kind=DIV_EVENT_GAMEPAD_ADDED, .gamepad_id=42});
    CHECK(p.active_gamepad_count == 1 && div_platform_get_gamepad(&p, 42));
    for (uint8_t i=0; i<6; ++i)
        send_event(&p, (div_platform_event_t){.kind=DIV_EVENT_GAMEPAD_AXIS, .gamepad_id=42, .axis=i, .axis_value=(i & 1) ? -3.f : 3.f});
    send_event(&p, (div_platform_event_t){.kind=DIV_EVENT_GAMEPAD_BUTTON_DOWN, .gamepad_id=42, .button=3});
    const div_gamepad_state_t *pad = div_platform_get_gamepad(&p, 42);
    CHECK(pad && pad->left_x == 1 && pad->left_y == -1 && pad->right_x == 1 && pad->right_y == -1);
    CHECK(pad->left_trigger == 1 && pad->right_trigger == 0 && (pad->buttons & 8));
    send_event(&p, (div_platform_event_t){.kind=DIV_EVENT_GAMEPAD_REMOVED, .gamepad_id=42});
    CHECK(p.active_gamepad_count == 0 && !div_platform_get_gamepad(&p, 42));
    div_platform_shutdown(&p);
}

static void test_camera(void)
{
    div_camera_t c; float x, y;
    div_camera_init(&c, 4, 8);
    div_camera_set_zoom(&c, .1f); CHECK(c.zoom == .5f);
    div_camera_set_zoom(&c, 9.f); CHECK(c.zoom == 3.f);
    div_camera_set_zoom(&c, NAN); CHECK(c.zoom == .5f);
    c.prev_x=0; c.prev_y=4; c.x=8; c.y=12; c.interp_alpha=.25f;
    c.photo_offset_x=3; c.photo_offset_y=-2;
    div_camera_set_photo_mode(&c, true);
    div_camera_get_interpolated(&c, &x, &y); CHECK(x == 5 && y == 4);
    div_camera_set_photo_mode(&c, false);
    CHECK(c.photo_offset_x == 0 && c.photo_offset_y == 0);
    div_camera_get_interpolated(&c, &x, &y); CHECK(x == 2 && y == 6);
}

static void test_scene(void)
{
    div_renderer_t r; div_framebuffer_t fb;
    div_render_config_t cfg = {.mode=DIV_RENDER_MODE_CLASSIC};
    OK(div_renderer_init(&r, &cfg)); div_renderer_load_aleroth_demo_scene(&r);
    CHECK(!div_renderer_is_rain_visible_at(&r, 8, 9));
    CHECK(div_renderer_is_rain_visible_at(&r, 12, 15));
    size_t i = 13 * DIV_RENDER_MAP_W + 8;
    float closed = r.light_grid.r[i] + r.light_grid.g[i] + r.light_grid.b[i];
    uint32_t version = r.light_grid.version, rebuilds = r.light_grid.dirty_rebuilds;
    OK(div_renderer_set_door_state(&r, 0, true)); div_renderer_update_light_grid(&r);
    CHECK(r.light_grid.r[i] + r.light_grid.g[i] + r.light_grid.b[i] > closed);
    CHECK(r.light_grid.version > version && r.light_grid.dirty_rebuilds > rebuilds);
    r.current_tick=123; r.prev_tick=122;
    r.camera.x=7; r.camera.y=9; r.camera.prev_x=3; r.camera.prev_y=4; r.camera.zoom=1.5f;
    OK(div_fb_init(&fb, 64, 64));
    for (int n=0; n<2; ++n) {
        div_render_mode_t before=r.config.mode;
        div_renderer_request_mode_toggle(&r); CHECK(r.config.mode == before);
        OK(div_renderer_render_frame(&r, &fb, .25f, 0));
        CHECK(r.config.mode != before && r.current_tick == 123 && r.prev_tick == 122);
        CHECK(r.camera.x == 7 && r.camera.y == 9 && r.camera.prev_x == 3 && r.camera.prev_y == 4 && r.camera.zoom == 1.5f);
        CHECK(r.camera.interp_alpha == .25f);
    }
    div_fb_free(&fb); div_renderer_shutdown(&r);
}

static void test_upscale(void)
{
    div_framebuffer_t src, a, b; div_upscale_cache_t cache;
    OK(div_fb_init(&src, 8, 8)); OK(div_fb_init(&a, 16, 16)); OK(div_fb_init(&b, 16, 16));
    for (unsigned y=0; y<8; ++y) for (unsigned x=0; x<8; ++x) {
        uint8_t *p=src.rgba+y*src.stride_bytes+x*4;
        p[0]=p[1]=p[2]=x <= y ? 255 : 0; p[3]=255;
    }
    OK(div_upscale_scale2x(&src, &a)); OK(div_upscale_xbrz2x(&src, &b));
    CHECK(a.width == 16 && a.height == 16 && b.width == 16 && b.height == 16);
    bool different_a=false, different_b=false;
    for (unsigned y=0; y<16; ++y) for (unsigned x=0; x<16; ++x) {
        const uint8_t *p=src.rgba+(y/2)*src.stride_bytes+(x/2)*4;
        different_a |= memcmp(p, a.rgba+y*a.stride_bytes+x*4, 4) != 0;
        different_b |= memcmp(p, b.rgba+y*b.stride_bytes+x*4, 4) != 0;
    }
    CHECK(different_a && different_b);
    OK(div_upscale_cache_init(&cache, 2, 1536));
    const div_framebuffer_t *image;
    OK(div_upscale_cache_get_or_queue(&cache, 1, &src, DIV_UPSCALE_SCALE2X, &image));
    CHECK(image->width == 8 && memcmp(image->rgba, src.rgba, 256) == 0 && cache.entries[0].upgrade_pending);
    CHECK(cache.used_bytes <= cache.max_bytes);
    OK(div_upscale_cache_step_upgrade(&cache)); CHECK(cache.used_bytes <= cache.max_bytes);
    OK(div_upscale_cache_get_or_queue(&cache, 1, &src, DIV_UPSCALE_SCALE2X, &image));
    CHECK(image->width == 16 && image->height == 16);
    OK(div_upscale_cache_get_or_queue(&cache, 2, &src, DIV_UPSCALE_SCALE2X, &image)); CHECK(cache.used_bytes <= cache.max_bytes);
    OK(div_upscale_cache_get_or_queue(&cache, 3, &src, DIV_UPSCALE_SCALE2X, &image)); CHECK(cache.used_bytes <= cache.max_bytes && cache.evictions > 0);
    div_upscale_cache_free(&cache); div_fb_free(&src); div_fb_free(&a); div_fb_free(&b);
}

static uint32_t be32(const uint8_t *p)
{ return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3]; }

static void test_render(void)
{
    div_framebuffer_t fb; div_renderer_t r; uint64_t hashes[2]; div_sha256_t digests[2];
    bool fb_initialized = false, renderer_initialized = false, directory_created = false;
    int test_failed = 0;
    char directory[4096] = {0}, path[4096], created_paths[2][4096] = {{0}};
    div_weather_state_t weather = {0};
    if (!(div_water_sample_classic(2, 3, 0) != div_water_sample_hd2d(2, 3, &weather))) goto failed;
    weather.anim_time=1;
    if (!(div_water_sample_classic(2, 3, 1) != div_water_sample_hd2d(2, 3, &weather))) goto failed;
    const char *tmpdir=getenv("TMPDIR");
    if (!tmpdir || !*tmpdir) {
#ifdef _WIN32
        tmpdir=".";
#else
        tmpdir = "/tmp";
        if (access(tmpdir, F_OK) != 0) tmpdir=".";
#endif
    }
#ifdef _WIN32
    char temp_path[MAX_PATH];
    DWORD temp_length=GetTempPathA((DWORD)sizeof temp_path, temp_path);
    if (!(temp_length > 0 && temp_length < sizeof temp_path)) goto failed;
    DWORD tick=GetTickCount();
    int length=snprintf(directory, sizeof directory, "%sdivinity-visual-%lu-%lu", temp_path,
                        (unsigned long)GetCurrentProcessId(), (unsigned long)tick);
    if (!(length >= 0 && (size_t)length < sizeof directory)) goto failed;
    if (!CreateDirectoryA(directory, NULL)) goto failed;
    directory_created = true;
#else
    int length=snprintf(directory, sizeof directory, "%s/divinity-visual-XXXXXX", tmpdir);
    if (!(length >= 0 && (size_t)length < sizeof directory)) goto failed;
    if (!mkdtemp(directory)) goto failed;
    directory_created = true;
#endif
    if (div_fb_init(&fb, 640, 360) != DIV_OK) goto failed;
    fb_initialized = true;
    for (unsigned mode=0; mode<2; ++mode) {
        div_render_config_t cfg = {.mode=mode, .profile=DIV_RENDER_PROFILE_DESKTOP,
            .show_hud=true, .bloom_enabled=true, .bloom_intensity=.72f};
        if (div_renderer_init(&r, &cfg) != DIV_OK) goto failed;
        renderer_initialized = true;
        div_renderer_load_aleroth_demo_scene(&r);
        for (int n=0; n<2; ++n) {
            if (div_renderer_render_frame(&r, &fb, .5f, 0) != DIV_OK) goto failed;
            uint64_t h=div_render_hash_fnv1a64(fb.rgba, fb.stride_bytes*fb.height);
            div_sha256_t d; div_render_hash_sha256(fb.rgba, fb.stride_bytes*fb.height, &d);
            if (!n) { hashes[mode]=h; digests[mode]=d; }
            else if (!(h == hashes[mode] && memcmp(&d, &digests[mode], sizeof d) == 0)) goto failed;
        }
        size_t size=0;
        if (div_render_encode_png_memory(&fb, NULL, 0, &size) != DIV_OK) goto failed;
        uint8_t *png=malloc(size);
        if (!png) goto failed;
        size_t written=0;
        if (div_render_encode_png_memory(&fb, png, size, &written) != DIV_OK || !(written == size && size >= 45)) {
            free(png); goto failed;
        }
        const uint8_t sig[8]={137,80,78,71,13,10,26,10};
        if (!(memcmp(png, sig, 8) == 0 && be32(png+8) == 13 && memcmp(png+12, "IHDR", 4) == 0 &&
              be32(png+16) == 640 && be32(png+20) == 360 && png[24] == 8 && png[25] == 6 &&
              be32(png+size-12) == 0 && memcmp(png+size-8, "IEND", 4) == 0)) {
            free(png); goto failed;
        }
        length=snprintf(path, sizeof path, "%s/%s", directory, mode ? "dd1_hd2d.png" : "dd1_classic.png");
        if (!(length >= 0 && (size_t)length < sizeof path)) { free(png); goto failed; }
        FILE *f=fopen(path, "wbx");
        if (!f) { free(png); goto failed; }
        bool write_ok = fwrite(png, 1, size, f) == size;
        bool close_ok = fclose(f) == 0;
        if (!write_ok || !close_ok) { memcpy(created_paths[mode], path, (size_t)length + 1); free(png); goto failed; }
        memcpy(created_paths[mode], path, (size_t)length + 1);
        free(png); div_renderer_shutdown(&r); renderer_initialized = false;
    }
    if (!(hashes[0] != hashes[1] && memcmp(&digests[0], &digests[1], sizeof digests[0]) != 0)) goto failed;
    div_fb_free(&fb); fb_initialized = false;
    goto cleanup;
failed:
    fprintf(stderr, "%s:%d: test_render failure\n", __FILE__, __LINE__);
    test_failed = 1;
cleanup:
    if (renderer_initialized) div_renderer_shutdown(&r);
    if (fb_initialized) div_fb_free(&fb);
    for (unsigned mode=0; mode<2; ++mode) {
        if (!created_paths[mode][0]) continue;
#ifdef _WIN32
        (void)DeleteFileA(created_paths[mode]);
#else
        (void)unlink(created_paths[mode]);
#endif
    }
    if (directory_created) {
#ifdef _WIN32
        (void)RemoveDirectoryA(directory);
#else
        (void)rmdir(directory);
#endif
    }
    CHECK(!test_failed);
}

int main(void)
{
    test_platform(); test_camera(); test_scene(); test_upscale(); test_render();
    puts("test_render_hd2d: all tests passed");
    return 0;
}
