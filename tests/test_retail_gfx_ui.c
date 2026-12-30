/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/formats.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(path) _mkdir(path)
#define remove_dir(path) _rmdir(path)
#else
#include <unistd.h>
#define make_dir(path) mkdir(path, 0700)
#define remove_dir(path) rmdir(path)
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (i * 8)); }

static void test_partial_roof_coverage(const char *path, div_retail_gfx_t *gfx)
{
    /* Row zero shares an indoor record except for the object attached at x=0. */
    char root[1040], assets[1060], banks[1080], files[11][1120], shroud_path[1120];
    snprintf(root, sizeof root, "%s.scene", path);
    snprintf(assets, sizeof assets, "%s/static", root);
    snprintf(banks, sizeof banks, "%s/imagelists", assets);
    CHECK(make_dir(root) == 0 && make_dir(assets) == 0 && make_dir(banks) == 0);
    uint8_t world[4096 + 1024 + 16 + 24] = {0};
    put32(world, 4096u);
    world[4096 + 1024 + 7] = 0x04u;
    put16(world + 4096, 16u);
    world[4096 + 1024 + 16 + 6] = 1u;
    world[4096 + 1024 + 16 + 7] = 0x04u;
    /* Sprite zero is a 2x2 RGB565 literal frame so the object passes the marker filter. */
    const uint8_t index[56] = {[4] = 2, [8] = 2};
    const uint8_t frame[16] = {[0] = 8, [4] = 17 + 8, [13] = 17};
    snprintf(files[0], sizeof files[0], "%s/world.x0", root);
    const unsigned ids[] = {0, 2, 3, 8, 12};
    for (size_t i = 0; i < 10; ++i)
        snprintf(files[i + 1], sizeof files[0], "%s/CPacked%c.%uc", banks, "ib"[i % 2], ids[i / 2]);
    for (size_t i = 0; i < 11; ++i) {
        FILE *f = fopen(files[i], "wbx");
        CHECK(f);
        if (i == 0) CHECK(fwrite(world, 1, sizeof world, f) == sizeof world);
        if (i == 1) CHECK(fwrite(index, 1, sizeof index, f) == sizeof index);
        if (i == 2) CHECK(fwrite(frame, 1, sizeof frame, f) == sizeof frame);
        CHECK(fclose(f) == 0);
    }

    snprintf(shroud_path, sizeof shroud_path, "%s/shroud.x0", root);
    FILE *shroud_file = fopen(shroud_path, "wbx");
    CHECK(shroud_file);
    static uint8_t shroud[1 + 1025 * 513];
    shroud[0] = 1u;
    memset(shroud + 1, 15, sizeof shroud - 1);
    CHECK(fwrite(shroud, 1, sizeof shroud, shroud_file) == sizeof shroud);
    CHECK(fclose(shroud_file) == 0);

    div_world_scene_t scene = {0};
    CHECK(div_world_scene_open(&scene, root, false, root) == DIV_OK);
    int32_t tx, ty;
    CHECK(!div_world_scene_find_shroud_center(&scene, &tx, &ty));
    div_world_scene_reveal_shroud(&scene, 10 * 64 + 32, 10 * 64 + 32, 2);
    CHECK(div_world_scene_find_shroud_center(&scene, &tx, &ty) && tx == 10 && ty == 10);
    size_t snapshot_len = 0u;
    const uint8_t *view = div_world_scene_get_shroud(&scene, &snapshot_len);
    CHECK(view && snapshot_len == sizeof shroud);
    memcpy(shroud, view, snapshot_len);
    div_world_scene_reveal_shroud(&scene, 25 * 64 + 32, 25 * 64 + 32, 2);
    CHECK(div_world_scene_find_shroud_center(&scene, &tx, &ty) && (tx != 10 || ty != 10));
    CHECK(div_world_scene_set_shroud(&scene, shroud, snapshot_len));
    CHECK(div_world_scene_find_shroud_center(&scene, &tx, &ty) && tx == 10 && ty == 10);
    shroud[0] = 0u;
    CHECK(!div_world_scene_set_shroud(&scene, shroud, snapshot_len));
    shroud[0] = 1u;
    CHECK(!div_world_scene_set_shroud(&scene, shroud, snapshot_len - 1u));
    div_world_scene_reset_shroud(&scene);
    CHECK(!div_world_scene_find_shroud_center(&scene, &tx, &ty));
    const int far_x = 40 * 64 + 32;
    CHECK(div_world_scene_is_walkable(&scene, far_x, 32, false));
    div_collide_entry_t box = {.max_x = far_x, .max_y = 63, .width = far_x + 1, .height = 64, .flag = 1};
    gfx->collide_world = (div_collide_table_t){.entries = &box, .count = 1u};
    gfx->has_collide_world = true;
    div_world_scene_set_retail_gfx(&scene, gfx);
    CHECK(!div_world_scene_is_walkable(&scene, far_x, 32, false));
    CHECK(div_world_scene_is_walkable(&scene, far_x + 13, 32, false));
    gfx->has_collide_world = false;
    gfx->collide_world = (div_collide_table_t){0};
    static uint8_t open_shroud[sizeof shroud];
    open_shroud[0] = 1u;
    memset(open_shroud + 1, 0, sizeof open_shroud - 1);
    CHECK(div_world_scene_set_shroud(&scene, open_shroud, sizeof open_shroud));
    div_roof_entry_t roofs[] = {
        {.id = 42u, .world_x = 128u, .width = 4u, .height = 1u},
        {.id = 42u, .world_x = 64u, .world_y = 0u, .world_height = 64u,
         .offset_x = 8u, .offset_y = 8u, .width = 4u, .height = 1u}
    };
    gfx->roofs = (div_roof_table_t){.entries = roofs, .count = 2u};
    gfx->has_roofs = gfx->has_roof_stream = true;
    div_world_scene_set_retail_gfx(&scene, gfx);
    uint8_t fb[128 * 64 * 4] = {0};
    static const uint8_t clear[sizeof fb] = {0};
    static const uint8_t red[] = {255u, 0u, 0u, 255u};
    CHECK(div_world_scene_is_indoor_tile(&scene, 0, 0));
    CHECK(div_world_scene_is_indoor_tile(&scene, 68, 32));
    CHECK(!div_world_scene_is_indoor_tile(&scene, 68, 64));

    /* Indoor outside the placement and outdoor inside it both keep full opacity. */
    const int player[][2] = {{69, 32}, {68, 64}};
    for (size_t i = 0; i < sizeof player / sizeof player[0]; ++i) {
        div_world_scene_set_player_pos(&scene, player[i][0], player[i][1]);
        memset(fb, 0, sizeof fb);
        div_world_scene_render_roof_overlay(&scene, fb, 128, 64, 128 * 4, 0, 0, 0.1f);
        CHECK(memcmp(fb, clear, 65 * 4) == 0);
        CHECK(memcmp(fb + 65 * 4, red, sizeof red) == 0);
        CHECK(memcmp(fb + 67 * 4, clear, sizeof fb - 67 * 4) == 0);
    }

    /* The inclusive right edge and the world-height extension are inside. */
    div_world_scene_set_player_pos(&scene, 68, 32);
    memset(fb, 0, sizeof fb);
    div_world_scene_render_roof_overlay(&scene, fb, 128, 64, 128 * 4, 0, 0, 0.1f);
    CHECK(fb[65 * 4] == 26u && fb[65 * 4 + 3] == 255u);
    memset(fb, 0, sizeof fb);
    div_world_scene_render_roof_overlay(&scene, fb, 128, 64, 128 * 4, 0, 0, 0.0f);
    CHECK(memcmp(fb, clear, sizeof fb) == 0);

    /* Missing, malformed and empty placements leave the framebuffer clear. */
    const uint32_t invalid_ids[] = {99u, 43u, 44u, 45u, 46u, 47u};
    roofs[1].width = 8u;
    for (size_t i = 0; i < sizeof invalid_ids / sizeof invalid_ids[0]; ++i) {
        roofs[1].id = invalid_ids[i];
        if (roofs[1].id == 47u) roofs[1].width = 2u;
        memset(fb, 0, sizeof fb);
        div_world_scene_render_roof_overlay(&scene, fb, 128, 64, 128 * 4, 0, 0, 0.1f);
        CHECK(memcmp(fb, clear, sizeof fb) == 0);
    }

    /* A missing blob over the outdoor second row must preserve the world pixels. */
    CHECK(!div_world_scene_is_indoor_tile(&scene, 0, 64));
    roofs[0] = (div_roof_entry_t){.id = 99u, .world_y = 64u, .width = 128u, .height = 64u};
    memset(fb, 0x5a, sizeof fb);
    div_world_scene_render_roof_overlay(&scene, fb, 128, 64, 128 * 4, 0, 64, 1.0f);
    for (size_t i = 0; i < sizeof fb; ++i) CHECK(fb[i] == 0x5a);

    gfx->has_roofs = false;
    memset(fb, 0, sizeof fb);
    div_world_scene_render_roof_overlay(&scene, fb, 128, 64, 128 * 4, 0, 0, 1.0f);
    CHECK(fb[3] == 255u && fb[64 * 4 + 3] == 255u);
    gfx->has_roofs = true;
    div_world_scene_close(&scene);
    CHECK(remove(shroud_path) == 0);
    CHECK(div_world_scene_open(&scene, root, false, root) == DIV_OK);
    CHECK(div_world_scene_get_shroud(&scene, &snapshot_len) == NULL && snapshot_len == 0u);
    CHECK(div_world_scene_set_shroud(&scene, shroud, sizeof shroud));
    CHECK(div_world_scene_find_shroud_center(&scene, &tx, &ty) && tx == 10 && ty == 10);
    div_world_scene_reset_shroud(&scene);
    CHECK(div_world_scene_get_shroud(&scene, &snapshot_len) == NULL && snapshot_len == 0u);
    div_world_scene_close(&scene);
    gfx->roofs = (div_roof_table_t){0};
    for (size_t i = 0; i < 11; ++i) CHECK(remove(files[i]) == 0);
    CHECK(remove_dir(banks) == 0 && remove_dir(assets) == 0 && remove_dir(root) == 0);
}

static void test_roof_stream(const uint8_t *blob, size_t len, const uint8_t *overlap, size_t overlap_len)
{
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !*tmp) tmp = ".";
    char path[1024];
    FILE *f = NULL;
    for (unsigned i = 0u; i < 100u && !f; ++i) {
        int n = snprintf(path, sizeof path, "%s/div-test-%u-roofs.000", tmp, i);
        CHECK(n > 0 && (size_t)n < sizeof path);
        f = fopen(path, "wbx");
    }
    CHECK(f);
    /* Roof 45 has a valid visible tile and an overlapping span in the clipped tile. */
    enum { second_tile = 28 + 8 + 28 };
    uint8_t clipped[second_tile + 8 + 36];
    CHECK(len >= second_tile && overlap_len == 28u + sizeof clipped - second_tile);
    memcpy(clipped, blob, second_tile);
    put32(clipped + 8u, 2u);
    put32(clipped + 20u, 68u);
    memcpy(clipped + second_tile, overlap + 28u, sizeof clipped - second_tile);
    put32(clipped + second_tile, 64u);

    uint8_t shifted[second_tile];
    memcpy(shifted, blob, sizeof shifted);
    put32(shifted + 20u, 32u);
    put32(shifted + 28u, 16u);

    uint8_t corners[28 + 8 + 40] = {0};
    put32(corners + 8, 1);
    put32(corners + 20, 3);
    put32(corners + 24, 2);
    uint8_t *tile = corners + 28;
    put32(tile + 8, 40);
    put32(tile + 12, 36);
    put16(tile + 16, 3);
    put16(tile + 18, 2);
    for (unsigned y = 0; y < 2; ++y) {
        uint8_t *row = tile + 20 + y * 12;
        put16(row, 1);
        put32(row + 2, y * 2);
        put16(row + 6, y == 0 ? 2 : 0);
        put16(row + 8, 1);
    }

    uint8_t directory[76] = {0}, empty[28] = {0};
    put32(directory, 6u);
    put32(directory + 4u, sizeof directory);
    put32(directory + 8u, 42u);
    put32(directory + 16u, (uint32_t)(sizeof directory + len));
    put32(directory + 20u, 43u);
    put32(directory + 28u, (uint32_t)(sizeof directory + len + sizeof empty));
    put32(directory + 32u, 44u);
    put32(directory + 40u, (uint32_t)(sizeof directory + len + sizeof empty + overlap_len));
    put32(directory + 44u, 45u);
    put32(directory + 52u, (uint32_t)(sizeof directory + len + sizeof empty + overlap_len + sizeof clipped));
    put32(directory + 56u, 46u);
    put32(directory + 64u, (uint32_t)(sizeof directory + len + sizeof empty + overlap_len +
                                      sizeof clipped + sizeof shifted));
    put32(directory + 68u, 47u);
    put32(empty + 20u, 64u);
    put32(empty + 24u, 64u);
    bool written = fwrite(directory, 1, sizeof directory, f) == sizeof directory &&
                   fwrite(blob, 1, len, f) == len &&
                   fwrite(empty, 1, sizeof empty, f) == sizeof empty &&
                   fwrite(overlap, 1, overlap_len, f) == overlap_len &&
                   fwrite(clipped, 1, sizeof clipped, f) == sizeof clipped &&
                   fwrite(shifted, 1, sizeof shifted, f) == sizeof shifted &&
                   fwrite(corners, 1, sizeof corners, f) == sizeof corners;
    int closed = fclose(f);
    div_retail_gfx_t gfx = {0};
    uint8_t fb[16] = {0};
    div_status_t status = DIV_ERR_INTERNAL;
    if (written && closed == 0 && div_roof_stream_open(&gfx.roof_stream, path, false) == DIV_OK) {
        CHECK(div_roof_stream_blit(&gfx.roof_stream, 43u, fb, 4u, 1u, sizeof fb,
                                   0, 0, 0, 0, 0u, 4u, 1u) == DIV_ERR_BOUNDS);
        status = div_roof_stream_blit(&gfx.roof_stream, 42u, fb, 4u, 1u, sizeof fb, 0, 0, 0, 0, 255u, 4u, 1u);
        test_partial_roof_coverage(path, &gfx);
    }
    div_roof_stream_close(&gfx.roof_stream);
    CHECK(status == DIV_OK);
    CHECK(fb[4] == 255u && fb[5] == 0u && fb[6] == 0u && fb[7] == 255u);
    CHECK(fb[3] == 0u && fb[15] == 0u);

    /* Reopen to exercise span validation on a fresh directory entry. */
    CHECK(div_roof_stream_open(&gfx.roof_stream, path, false) == DIV_OK);
    memset(fb, 0x5a, sizeof fb);
    CHECK(div_roof_stream_blit(&gfx.roof_stream, 44u, fb, 4u, 1u, sizeof fb,
                               0, 0, 0, 0, 0u, 4u, 1u) == DIV_ERR_BOUNDS);
    CHECK(!gfx.roof_stream.dir[2].indexed && gfx.roof_stream.dir[2].failed);
    for (size_t i = 0; i < sizeof fb; ++i) CHECK(fb[i] == 0x5a);
    CHECK(div_roof_stream_blit(&gfx.roof_stream, 45u, fb, 4u, 1u, sizeof fb,
                               0, 0, 0, 0, 255u, 4u, 1u) == DIV_ERR_BOUNDS);
    CHECK(!gfx.roof_stream.dir[3].indexed && gfx.roof_stream.dir[3].failed);
    for (size_t i = 0; i < sizeof fb; ++i) CHECK(fb[i] == 0x5a);
    uint32_t bw, bh;
    CHECK(!div_roof_stream_get_dims(&gfx.roof_stream, 46u, &bw, &bh));
    CHECK(div_roof_stream_blit(&gfx.roof_stream, 46u, fb, 4u, 1u, sizeof fb,
                               0, 0, 0, 0, 0u, 8u, 1u) == DIV_ERR_BOUNDS);
    CHECK(div_roof_stream_get_dims(&gfx.roof_stream, 46u, &bw, &bh) && bw == 32u && bh == 1u);
    /* The tile starts at 16, but its first drawn pixel is at 17. */
    CHECK(div_roof_stream_blit(&gfx.roof_stream, 46u, fb, 4u, 1u, sizeof fb,
                               0, 0, 16, 0, 255u, 17u, 1u) == DIV_ERR_BOUNDS);
    for (size_t i = 0; i < sizeof fb; ++i) CHECK(fb[i] == 0x5a);
    CHECK(div_roof_stream_blit(&gfx.roof_stream, 46u, fb, 4u, 1u, sizeof fb,
                               0, 0, 16, 0, 255u, 32u, 1u) == DIV_OK);
    CHECK(fb[4] == 255u && fb[7] == 255u);

    /* Force eviction of roof 46 when indexing the next single-tile roof. */
    gfx.roof_stream.index_cache_bytes = DIV_ROOF_INDEX_CACHE_BYTES;
    CHECK(div_roof_stream_blit(&gfx.roof_stream, 47u, fb, 4u, 1u, sizeof fb,
                               0, 0, 0, 0, 0u, 2u, 1u) == DIV_ERR_BOUNDS);
    CHECK(!gfx.roof_stream.dir[4].indexed);
    CHECK(div_roof_stream_get_dims(&gfx.roof_stream, 46u, &bw, &bh) && bw == 32u && bh == 1u);
    CHECK(div_roof_stream_blit(&gfx.roof_stream, 47u, fb, 4u, 1u, sizeof fb,
                               0, 0, 0, 0, 255u, 3u, 1u) == DIV_OK);
    CHECK(fb[2 * 4 + 3] == 255u);
    div_roof_stream_close(&gfx.roof_stream);
    CHECK(remove(path) == 0);

    /* The same empty intersection is invalid as the full blob extent. */
    put32(corners + 20, 2);
    put32(corners + 24, 1);
    uint8_t *rgba = NULL;
    CHECK(div_roof_decode_entry_rgba(corners, sizeof corners, false, &bw, &bh, &rgba) == DIV_ERR_BOUNDS);
}

static void test_ml_font(void)
{
    uint8_t buf[1200] = {0};
    memcpy(buf, "ML_FONT_01\0", 11);
    buf[11] = 1;
    put32(buf + 14, 12); /* line height */
    put32(buf + 18, 1);  /* count */
    uint32_t off = 0x400;
    put32(buf + 22 + 'A' * 4, off);
    size_t g = off + 0x26;
    put32(buf + g, 11);
    put16(buf + g + 4, 'A');
    put32(buf + g + 6, 40);
    put32(buf + g + 10, 32);
    put16(buf + g + 14, 6);
    put16(buf + g + 16, 2);
    /* Row 0: 1 run (x0=2, cnt=2) */
    size_t p = g + 18;
    put16(buf + p, 1); put32(buf + p + 2, 0); put16(buf + p + 6, 2); put16(buf + p + 8, 2); put16(buf + p + 10, 1);
    p += 12;
    /* Row 1: 1 run (x0=1, cnt=4) */
    put16(buf + p, 1); put32(buf + p + 2, 4); put16(buf + p + 6, 1); put16(buf + p + 8, 4); put16(buf + p + 10, 1);

    div_ml_font_t f = {0};
    CHECK(div_ml_font_parse(buf, sizeof buf, &f) == DIV_OK);
    CHECK(f.line_height == 12 && f.glyphs['A'].width == 6 && f.glyphs['A'].height == 2);
    CHECK(div_ml_font_measure(&f, "A A") > 6);
    uint8_t rgba[32 * 16 * 4] = {0};
    CHECK(div_ml_font_draw_rgba(&f, rgba, 32, 16, 32 * 4, 2, 2, "A", 0xffd080u) == DIV_OK);
    /* Pixel (2+2, 2) must be drawn */
    uint8_t *px = rgba + (2 * 32 + 4) * 4;
    CHECK(px[0] == 0xff && px[1] == 0xd0 && px[2] == 0x80 && px[3] == 255);
    div_ml_font_free(&f);

    /* Bad signature rejected */
    buf[0] = 'X';
    CHECK(div_ml_font_parse(buf, sizeof buf, &f) == DIV_ERR_INVALID);
}

static void test_collide_roofs_automap(void)
{
    uint8_t col[32] = {0};
    put16(col, 0); put16(col + 2, 179); put16(col + 4, 0); put16(col + 6, 229);
    put16(col + 8, 179); put16(col + 10, 99); put32(col + 12, 2);
    div_collide_table_t ct = {0};
    CHECK(div_collide_parse(col, sizeof col, &ct) == DIV_OK && ct.count == 2);
    CHECK(ct.entries[0].max_x == 179 && ct.entries[0].flag == 2);
    CHECK(div_collide_hits_box(&ct, 0u, 100, 100));
    CHECK(div_collide_hits_box(&ct, 0u, 0, 229));
    CHECK(!div_collide_hits_box(&ct, 0u, 180, 100));
    CHECK(!div_collide_hits_box(&ct, 2u, 10, 10));
    CHECK(!div_collide_hits_box(NULL, 0u, 10, 10));
    div_collide_free(&ct);
    CHECK(div_collide_parse(col, 15, &ct) == DIV_ERR_BOUNDS);

    /* Reject the unverified pre-RE 24-byte placeholder. It matched no retail roofs.dat.
       A u32 count precedes records with a 48-byte header and (ea + eb) * 4 bytes of
       extra arrays. Verified bytes consumed/file size for DD1 and BD Acts 1-4 in order
       were 7188/7188, 52/52, 340/340, 1252/1252 and 4/4. */
    uint8_t rdat[4 + 48 + 8] = {0};
    put32(rdat, 1);
    put32(rdat + 4, 7); put32(rdat + 8, 11);
    put32(rdat + 12, 100); put32(rdat + 16, 50);
    put32(rdat + 20, 1000); put32(rdat + 24, 2000);
    put32(rdat + 28, 150); put32(rdat + 32, 0);
    put32(rdat + 36, 640); put32(rdat + 40, 480);
    put32(rdat + 44, 1); put32(rdat + 48, 1);
    put32(rdat + 52, 0); put32(rdat + 56, 320);
    div_roof_table_t rt = {0};
    CHECK(div_roof_dat_parse(rdat, sizeof rdat, &rt) == DIV_OK && rt.count == 1);
    CHECK(rt.entries[0].id == 7 && rt.entries[0].width == 640 && rt.entries[0].world_x == 1000 &&
          rt.entries[0].offset_x == 100 && rt.entries[0].world_height == 150);
    div_roof_table_free(&rt);

    /* Synthetic roofs.000 entry decode (both RGB565 DD1 and RGB555 BD) */
    uint8_t roof_blob[28 + 20 + 2 * 8 + 4] = {0};
    put32(roof_blob + 8, 1);   /* 1 tile */
    put32(roof_blob + 20, 4);  /* w=4 */
    put32(roof_blob + 24, 2);  /* h=2 */
    /* Tile at (0,0): tlen=12+16+4=32, tab_end=12+16=28, tw=4, th=2 */
    uint8_t *t = roof_blob + 28;
    put32(t + 8, 32); put32(t + 12, 28); put16(t + 16, 4); put16(t + 18, 2);
    /* Row 0: 1 span (x=1, n=2) -> ppos=0 */
    uint8_t *r0 = t + 8 + 12;
    put16(r0, 1); put32(r0 + 2, 0); put16(r0 + 6, 1); put16(r0 + 8, 2); put16(r0 + 10, 0);
    /* Actually row 0 takes 12B, row 1 takes 4B? Use simple 1-row tile (th=1) for exact bounds. */
    put32(roof_blob + 24, 1);
    put32(t + 8, 28); put32(t + 12, 24); put16(t + 16, 4); put16(t + 18, 1);
    put16(t + 8 + 24, 0xF800u); /* pure red in RGB565 */
    put16(t + 8 + 26, 0x7C00u); /* pure red in RGB555 */
    uint32_t rw = 0, rh = 0; uint8_t *rgba = NULL;
    CHECK(div_roof_decode_entry_rgba(roof_blob, sizeof roof_blob, false, &rw, &rh, &rgba) == DIV_OK);
    CHECK(rw == 4 && rh == 1 && rgba[1 * 4 + 0] == 255 && rgba[1 * 4 + 3] == 255 && rgba[0 * 4 + 3] == 0);
    free(rgba); rgba = NULL;
    CHECK(div_roof_decode_entry_rgba(roof_blob, sizeof roof_blob, true, &rw, &rh, &rgba) == DIV_OK);
    CHECK(rw == 4 && rh == 1 && rgba[2 * 4 + 0] == 255 && rgba[2 * 4 + 3] == 255);
    free(rgba);

    /* Synthetic light.lib parser */
    const char *ll = "BEGIN POINT\nNAME \"Torch\"\nCOLOR 1.0 0.5 0.2\nRADIUS 180\nPOWER\nEND\n";
    div_light_lib_t llib = {0};
    CHECK(div_light_lib_parse(ll, strlen(ll), &llib) == DIV_OK && llib.count == 1);
    CHECK(strcmp(llib.defs[0].name, "Torch") == 0 && llib.defs[0].has_power && llib.defs[0].radius > 179.0f);
    div_light_lib_free(&llib);

    /* Empty retail roofs.dat (BD Act 4) must be exactly 4 bytes */
    uint8_t empty_rdat[4] = {0};
    div_roof_table_t lrt = {0};
    CHECK(div_roof_dat_parse(empty_rdat, sizeof empty_rdat, &lrt) == DIV_OK && lrt.count == 0);
    uint8_t bad_empty[8] = {0};
    CHECK(div_roof_dat_parse(bad_empty, sizeof bad_empty, &lrt) == DIV_ERR_BOUNDS);

    /* Truncated extended 48-byte roofs.dat record must fail in retail parser */
    uint8_t trunc_ext[4 + 48] = {0};
    put32(trunc_ext, 1); put32(trunc_ext + 4, 7); put32(trunc_ext + 36, 640); put32(trunc_ext + 40, 320);
    put32(trunc_ext + 44, 5); put32(trunc_ext + 48, 0);
    CHECK(div_roof_dat_parse(trunc_ext, sizeof trunc_ext, &lrt) == DIV_ERR_BOUNDS);

    /* Truncated roof tile (missing span pixel bytes, truncated row table, & overlapping spans) must fail */
    CHECK(div_roof_decode_entry_rgba(roof_blob, 28 + 8 + 26, false, &rw, &rh, &rgba) != DIV_OK);
    uint8_t bad_roof[sizeof roof_blob];
    memcpy(bad_roof, roof_blob, sizeof roof_blob);
    put32(bad_roof + 8, 0);
    CHECK(div_roof_decode_entry_rgba(bad_roof, 28u, false, &rw, &rh, &rgba) == DIV_ERR_BOUNDS);
    put32(bad_roof + 8, 1);
    uint8_t *empty_row = bad_roof + 28 + 20;
    put16(empty_row, 0);
    /* A valid empty tile needs another tile with drawn pixels. */
    CHECK(div_roof_decode_entry_rgba(bad_roof, sizeof bad_roof, false, &rw, &rh, &rgba) == DIV_ERR_BOUNDS);
    uint8_t sparse[28 + 2 * (8 + 28)];
    memcpy(sparse, bad_roof, 28 + 8 + 28);
    memcpy(sparse + 28 + 8 + 28, roof_blob + 28, 8 + 28);
    put32(sparse + 8, 2);
    CHECK(div_roof_decode_entry_rgba(sparse, sizeof sparse, false, &rw, &rh, &rgba) == DIV_OK);
    free(rgba);
    put32(sparse + 28 + 20 + 2, 5); /* Retail empty rows may carry an unused pixel offset. */
    CHECK(div_roof_decode_entry_rgba(sparse, sizeof sparse, false, &rw, &rh, &rgba) == DIV_OK);
    free(rgba);
    put32(r0 + 2, 5); /* A non-empty row must stay within its four-byte pixel payload. */
    CHECK(div_roof_decode_entry_rgba(roof_blob, sizeof roof_blob, false, &rw, &rh, &rgba) == DIV_ERR_BOUNDS);
    put32(r0 + 2, 0);
    memcpy(bad_roof, roof_blob, sizeof roof_blob);
    put32(bad_roof + 28 + 12, 20); /* tab_end too small for row table + span */
    CHECK(div_roof_decode_entry_rgba(bad_roof, sizeof bad_roof, false, &rw, &rh, &rgba) != DIV_OK);
    uint8_t ov_roof[28 + 20 + 12 + 4 + 8] = {0};
    put32(ov_roof + 8, 1); put32(ov_roof + 20, 4); put32(ov_roof + 24, 1);
    put32(ov_roof + 28 + 8, 36); put32(ov_roof + 28 + 12, 28); put16(ov_roof + 28 + 16, 4); put16(ov_roof + 28 + 18, 1);
    uint8_t *ovr = ov_roof + 28 + 8 + 12;
    put16(ovr, 2); put32(ovr + 2, 0);
    put16(ovr + 6, 1); put16(ovr + 8, 2); /* [1..3) */
    put16(ovr + 10, 2); put16(ovr + 12, 2); /* overlaps at x=2 */
    CHECK(div_roof_decode_entry_rgba(ov_roof, sizeof ov_roof, false, &rw, &rh, &rgba) == DIV_ERR_BOUNDS);
    test_roof_stream(roof_blob, sizeof roof_blob, ov_roof, sizeof ov_roof);

    /* Synthetic retail chunked usernotes.bin parser (including 1-char note & truncated rejection) */
    uint8_t notes[8 + 24 + 10 + 4 + 8] = {0};
    put32(notes, 1); put32(notes + 4, 24 + 10 + 4);
    put16(notes + 8, 120); put16(notes + 10, 240); put32(notes + 12, 1);
    put32(notes + 28, 10); memcpy(notes + 32, "Test Note", 10);
    div_usernote_table_t ut = {0};
    CHECK(div_usernotes_parse(notes, sizeof notes, &ut) == DIV_OK && ut.count == 1);
    CHECK(ut.entries[0].x == 120 && ut.entries[0].y == 240 && strcmp(ut.entries[0].text, "Test Note") == 0);
    div_usernotes_free(&ut);
    CHECK(div_usernotes_parse(notes, 8 + 20, &ut) == DIV_ERR_BOUNDS);

    uint8_t note1[8 + 24 + 2 + 4] = {0};
    put32(note1, 1); put32(note1 + 4, 24 + 2 + 4);
    put16(note1 + 8, 50); put16(note1 + 10, 60); put32(note1 + 28, 2);
    note1[32] = 'X'; note1[33] = '\0';
    CHECK(div_usernotes_parse(note1, sizeof note1, &ut) == DIV_OK && ut.count == 1);
    CHECK(strcmp(ut.entries[0].text, "X") == 0);
    div_usernotes_free(&ut);

    uint8_t lzi[12] = {0}, lzb[16] = {0};
    put32(lzi, 16); put32(lzi + 4, 100); put32(lzi + 8, 250);
    put32(lzb, 1024); put32(lzb + 4, 2048); put32(lzb + 8, 1024); put32(lzb + 12, 2048);
    div_automap_index_t am = {0};
    CHECK(div_automap_parse_pair(lzi, sizeof lzi, lzb, sizeof lzb, &am) == DIV_OK);
    CHECK(am.width == 1024 && am.height == 2048 && am.strip_count == 2 && am.offset_count == 3);
    div_automap_index_free(&am);

    /* Reject automap index missing sentinel offset (offset_count == expected) and header/zero offsets */
    uint32_t bad_offs[1] = {0};
    div_automap_index_t bad_am = { .width = 64, .height = 64, .strip_count = 1, .offset_count = 1, .strip_offsets = bad_offs };
    div_automap_img_t bad_img = {0};
    CHECK(div_automap_decode_rgb565(&bad_am, lzb, sizeof lzb, &bad_img) == DIV_ERR_BOUNDS);
    uint32_t zero_offs[2] = {0, 0};
    div_automap_index_t zero_am = { .width = 64, .height = 64, .strip_count = 1, .offset_count = 2, .strip_offsets = zero_offs };
    CHECK(div_automap_decode_rgb565(&zero_am, lzb, sizeof lzb, &bad_img) == DIV_ERR_BOUNDS);
    uint32_t empty_offs[2] = {16, 16};
    div_automap_index_t empty_am = { .width = 64, .height = 64, .strip_count = 1, .offset_count = 2, .strip_offsets = empty_offs };
    CHECK(div_automap_decode_rgb565(&empty_am, lzb, sizeof lzb, &bad_img) == DIV_ERR_INVALID);
}

int main(void)
{
    test_ml_font();
    test_collide_roofs_automap();
    puts("test_retail_gfx_ui: PASS");
    return 0;
}
