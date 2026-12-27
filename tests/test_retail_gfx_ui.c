/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "divinity/formats.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (i * 8)); }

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

    uint8_t rdat[4 + 24] = {0};
    put32(rdat, 1); put32(rdat + 4, 7); put32(rdat + 8, 11);
    put32(rdat + 12, 640); put32(rdat + 16, 480); put32(rdat + 20, 1000); put32(rdat + 24, 2000);
    div_roof_table_t rt = {0};
    CHECK(div_roof_dat_parse(rdat, sizeof rdat, &rt) == DIV_OK && rt.count == 1);
    CHECK(rt.entries[0].id == 7 && rt.entries[0].width == 640 && rt.entries[0].world_x == 1000);
    div_roof_table_free(&rt);

    uint8_t lzi[12] = {0}, lzb[16] = {0};
    put32(lzi, 16); put32(lzi + 4, 100); put32(lzi + 8, 250);
    put32(lzb, 1024); put32(lzb + 4, 2048); put32(lzb + 8, 1024); put32(lzb + 12, 2048);
    div_automap_index_t am = {0};
    CHECK(div_automap_parse_pair(lzi, sizeof lzi, lzb, sizeof lzb, &am) == DIV_OK);
    CHECK(am.width == 1024 && am.height == 2048 && am.strip_count == 2);
    div_automap_index_free(&am);
}

int main(void)
{
    test_ml_font();
    test_collide_roofs_automap();
    puts("test_retail_gfx_ui: PASS");
    return 0;
}
