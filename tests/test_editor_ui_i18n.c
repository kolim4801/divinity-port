#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#endif
#include "divinity/ui.h"
#include "divinity/editor.h"
#include "divinity/museum.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static const char *temp_root(void)
{
    const char *names[] = {"TMPDIR", "TEMP", "TMP"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        const char *value = getenv(names[i]);
        if (value != NULL && value[0] != '\0') return value;
    }
#ifdef _WIN32
    return ".";
#else
    return "/tmp";
#endif
}

static bool changed(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i) if (p[i] != 0) return true;
    return false;
}

static size_t make_valid_pdf(char *pdf, size_t cap)
{
    size_t offsets[5] = {0};
    size_t used = 0;
    int n = snprintf(pdf, cap, "%%PDF-1.7\n");
    if (n < 0 || (size_t)n >= cap) return 0;
    used = (size_t)n;
    const char *objects[] = {
        "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n",
        "2 0 obj << /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 /MediaBox [0 0 612 792] /Resources << >> >> endobj\n",
        "3 0 obj << /Type /Page /Parent 2 0 R >> endobj\n",
        "4 0 obj << /Type /Page /Parent 2 0 R >> endobj\n"
    };
    for (size_t i = 0; i < 4; ++i) {
        offsets[i + 1] = used;
        n = snprintf(pdf + used, cap - used, "%s", objects[i]);
        if (n < 0 || (size_t)n >= cap - used) return 0;
        used += (size_t)n;
    }
    size_t xref_offset = used;
    n = snprintf(pdf + used, cap - used, "xref\n0 5\n0000000000 65535 f \n");
    if (n < 0 || (size_t)n >= cap - used) return 0;
    used += (size_t)n;
    for (size_t i = 1; i <= 4; ++i) {
        n = snprintf(pdf + used, cap - used, "%010zu 00000 n \n", offsets[i]);
        if (n != 20 || (size_t)n >= cap - used) return 0;
        used += (size_t)n;
    }
    n = snprintf(pdf + used, cap - used,
                 "trailer << /Root 1 0 R /Size 5 >>\nstartxref\n%zu\n%%%%EOF\n", xref_offset);
    if (n < 0 || (size_t)n >= cap - used) return 0;
    used += (size_t)n;
    return used;
}

static void test_ui(void)
{
    static uint8_t pixels[320u * 240u * 4u];
    div_framebuffer_t fb = {320, 240, 320u * 4u, pixels, sizeof pixels, false};
    div_ui_layout_t layout;
    CHECK(div_ui_clamp_scale(NAN) == 1.0f);
    CHECK(div_ui_clamp_scale(0.2f) == 1.0f);
    CHECK(div_ui_clamp_scale(1.5f) == 1.5f);
    CHECK(div_ui_clamp_scale(3.0f) == 2.0f);
    CHECK(div_ui_layout_init(&layout, 320, 240, 2.0f) == DIV_OK);
    CHECK(layout.font_scale_px == 2 && layout.logical_w == 160);
    CHECK(div_ui_scale_px(1.5f, 10) == 15);
    CHECK(div_ui_measure_text_w("AB", 2) == 22);
    CHECK(div_ui_draw_text(&fb, &layout, 0, 0, "A", 0xffffffffu, 2) == DIV_OK);
    CHECK(changed(pixels, sizeof pixels));
    CHECK(pixels[8] != 0 && pixels[12] != 0 && pixels[320u * 4u + 8] != 0);

    div_radial_wheel_t wheel;
    CHECK(div_radial_init(&wheel, DIV_RADIAL_INTERACTION, 100, 100, 10, 40) == DIV_OK);
    CHECK(div_radial_add_sector(&wheel, 1, "A", 0, 0xff0000ffu, true) == DIV_OK);
    CHECK(div_radial_add_sector(&wheel, 2, "B", 0, 0x00ff00ffu, true) == DIV_OK);
    CHECK(div_radial_add_sector(&wheel, 3, "C", 0, 0x0000ffffu, false) == DIV_OK);
    CHECK(div_radial_add_sector(&wheel, 4, "D", 0, 0xffffffffu, true) == DIV_OK);
    wheel.visible = true;
    CHECK(div_radial_hit_test(&wheel, 115, 85) == 0);
    CHECK(div_radial_hit_test(&wheel, 115, 115) == 1);
    CHECK(div_radial_hit_test(&wheel, 85, 115) == -1);
    CHECK(div_radial_hit_test(&wheel, 85, 85) == 3);
    CHECK(div_radial_hit_test(&wheel, 100, 100) == -1);
    CHECK(div_radial_hit_test(&wheel, 160, 100) == -1);
    wheel.visible = false;
    CHECK(div_radial_hit_test(&wheel, 115, 85) == -1);
    memset(pixels, 0, sizeof pixels);
    wheel.visible = true;
    CHECK(div_radial_draw(&wheel, &layout, &fb) == DIV_OK);
    CHECK(changed(pixels, sizeof pixels));

    div_controller_cheatsheet_t en, de;
    div_cheatsheet_init_default(&en, DIV_LANG_EN);
    div_cheatsheet_init_default(&de, DIV_LANG_DE);
    CHECK(en.count > 0 && de.count == en.count && strcmp(en.title, de.title) != 0);
    en.visible = true; memset(pixels, 0, sizeof pixels);
    CHECK(div_cheatsheet_draw(&en, &layout, &fb, 0, 0) == DIV_OK);
    CHECK(changed(pixels, sizeof pixels));
    de.visible = true;
    CHECK(div_cheatsheet_draw(&de, &layout, &fb, 0, 0) == DIV_OK);

    div_photo_mode_t pm;
    div_debug_hud_stats_t stats = {0};
    char text[1024];
    stats.frame_ms = 16.25f;
    (void)snprintf(stats.eax.preset_name, sizeof stats.eax.preset_name, "TESTPRESET");
    div_photo_mode_init(&pm);
    CHECK(div_ui_should_draw_hud(&pm, true));
    CHECK(!div_ui_should_draw_hud(&pm, false));
    CHECK(div_ui_format_debug_hud(&stats, text, sizeof text) == DIV_OK);
    CHECK(strstr(text, "16.25") != NULL && strstr(text, "TESTPRESET") != NULL);
    div_photo_mode_toggle_f10(&pm);
    CHECK(!div_ui_should_draw_hud(&pm, true));
    memset(pixels, 0, sizeof pixels);
    CHECK(div_ui_draw_debug_hud(&stats, &pm, &layout, &fb, 0, 0) == DIV_OK);
    CHECK(!changed(pixels, sizeof pixels));
    div_photo_mode_toggle_f10(&pm);
    CHECK(div_ui_draw_debug_hud(&stats, &pm, &layout, &fb, 0, 0) == DIV_OK);
    CHECK(changed(pixels, sizeof pixels));
}

static void test_i18n(void)
{
    static div_i18n_table_t table;
    const char json[] = "{\"quote\":\"say \\\"hi\\\"\"}";
    const char csv[] = "1,42,First\n2,43,Second\n";
    const uint8_t cmp[] = {1,0,0,0, 0,0,0,0, 1,0,0,0,
                           7,0,0,0, 5,0,0,0, 'H','e','l','l','o', 0, 0,0,0,0};
    uint32_t loaded = 0;
    div_i18n_init(&table, DIV_LANG_EN);
    CHECK(div_i18n_set(&table, "greet", DIV_LANG_EN, "Hello") == DIV_OK);
    CHECK(div_i18n_set(&table, "greet", DIV_LANG_DE, "Hallo") == DIV_OK);
    CHECK(div_i18n_set(&table, "only", DIV_LANG_EN, "Fallback") == DIV_OK);
    CHECK(strcmp(div_i18n_get(&table, "greet"), "Hello") == 0);
    div_i18n_set_lang(&table, DIV_LANG_DE);
    CHECK(strcmp(div_i18n_get(&table, "greet"), "Hallo") == 0);
    CHECK(strcmp(div_i18n_get(&table, "only"), "Fallback") == 0);
    CHECK(strcmp(div_i18n_get(&table, "absent"), "absent") == 0);
    CHECK(div_i18n_load_json_str(&table, DIV_LANG_EN, json, strlen(json), &loaded) == DIV_OK && loaded == 1);
    CHECK(strcmp(div_i18n_get(&table, "quote"), "say \"hi\"") == 0);
    CHECK(div_i18n_load_json_str(&table, DIV_LANG_EN, "{bad}", 5, &loaded) != DIV_OK);
    CHECK(div_i18n_load_cmp_buf(&table, DIV_LANG_EN, cmp, sizeof cmp, 0, "cmp_", &loaded) == DIV_OK && loaded == 1);
    CHECK(strcmp(div_i18n_get(&table, "cmp_7"), "Hello") == 0);
    CHECK(div_i18n_load_gsm_buf(&table, DIV_LANG_EN, csv, strlen(csv), "gsm_", &loaded) == DIV_OK && loaded == 2);
    CHECK(strcmp(div_i18n_get(&table, "gsm_1_42"), "First") == 0);
    /* UTF-8 German localization round-trip and EN fallback guard. */
    const char de_json[] = "{\"umlaut\":\"Uebung \xC3\xA4\xC3\xB6\xC3\xBC\"}";
    CHECK(div_i18n_load_json_str(&table, DIV_LANG_DE, de_json, strlen(de_json), &loaded) == DIV_OK && loaded == 1);
    div_i18n_set_lang(&table, DIV_LANG_DE);
    CHECK(strcmp(div_i18n_get(&table, "umlaut"), "Uebung \xC3\xA4\xC3\xB6\xC3\xBC") == 0);
    div_i18n_set_lang(&table, DIV_LANG_EN);
    CHECK(strcmp(div_i18n_get(&table, "umlaut"), "umlaut") == 0);
}

static void test_jukebox(void)
{
    static div_jukebox_t jb;
    div_mastering_profile_t a, b;
    div_jukebox_init(&jb);
    CHECK(div_jukebox_current(&jb) == NULL);
    CHECK(div_jukebox_get_mastering_profile(DIV_MASTERING_CLASSIC, &a) == DIV_OK);
    CHECK(div_jukebox_get_mastering_profile(DIV_MASTERING_REMASTERED, &b) == DIV_OK);
    CHECK(a.gain_db != b.gain_db && a.stereo_widening != b.stereo_widening);
    div_jukebox_set_mastering(&jb, DIV_MASTERING_REMASTERED);
    CHECK(jb.mastering == DIV_MASTERING_REMASTERED);
    div_jukebox_set_gain(&jb, -1.0f); CHECK(div_jukebox_effective_gain(&jb) == 0.0f);
    div_jukebox_set_gain(&jb, 3.0f); CHECK(div_jukebox_effective_gain(&jb) == 2.0f);
    div_jukebox_set_mute(&jb, true); CHECK(div_jukebox_effective_gain(&jb) == 0.0f);
    div_jukebox_set_mute(&jb, false); CHECK(div_jukebox_effective_gain(&jb) == 2.0f);
}

static void test_lore(void)
{
    char pdf[512];
    size_t pdf_len = make_valid_pdf(pdf, sizeof pdf);
    CHECK(pdf_len > 0);
    bool valid = false; char version[16]; uint32_t pages = 0;
    CHECK(div_lore_validate_pdf_bytes((const uint8_t *)pdf, pdf_len, &valid, version, &pages) == DIV_OK);
    CHECK(valid && strcmp(version, "1.7") == 0 && pages == 2);
    CHECK(div_lore_validate_pdf_bytes((const uint8_t *)"bad", 3, &valid, version, &pages) == DIV_OK && !valid);
}

#ifndef _WIN32
static bool path_join(char *out, size_t cap, const char *dir, const char *name)
{
    int n = snprintf(out, cap, "%s/%s", dir, name);
    bool ok = n >= 0 && (size_t)n < cap;
    CHECK(ok);
    return ok;
}
static void make_file(const char *dir, const char *name, const void *data, size_t len)
{
    char path[1024]; path_join(path, sizeof path, dir, name);
    FILE *f = fopen(path, "wb"); CHECK(f != NULL);
    if (f != NULL) { CHECK(fwrite(data, 1, len, f) == len); CHECK(fclose(f) == 0); }
}
static void remove_file(const char *dir, const char *name)
{
    char path[1024]; path_join(path, sizeof path, dir, name);
    CHECK(remove(path) == 0);
}
static void live_probes(void)
{
    const char *root = getenv("DIV_TEST_LMK_DIR");
    const char *extras = getenv("DIV_TEST_EXTRAS_DIR");
    struct stat st;
    static div_lmk_museum_report_t report;
    static div_jukebox_t jb;
    div_lore_index_t index;
    if (root && *root && stat(root, &st) == 0 && S_ISDIR(st.st_mode)) {
        CHECK(div_lmk_museum_probe(root, &report) == DIV_OK);
        printf("%s\napackedb=%u apackedi=%u tga=%u wav=%u data000=%u dia=%u fnt=%u other=%u dirs=%u files=%u\n",
               report.summary, report.apackedb.count, report.apackedi.count, report.tga.count,
               report.wav.count, report.data000.count, report.dia.count, report.fnt.count,
               report.other.count, report.dirs_scanned, report.files_scanned);
    }
    if (extras && *extras && stat(extras, &st) == 0 && S_ISDIR(st.st_mode)) {
        CHECK(div_lore_scan_extras(extras, false, &index) == DIV_OK);
        printf("extras docs=%u\n", index.count);
        const char *dirs[] = {"dd1_ost", "bd_ost"};
        for (size_t i = 0; i < 2; ++i) {
            char path[1024]; if (!path_join(path, sizeof path, extras, dirs[i])) continue;
            if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
                div_jukebox_init(&jb);
                CHECK(div_jukebox_scan_dir(&jb, path, dirs[i]) == DIV_OK);
                printf("%s tracks=%u\n", dirs[i], jb.track_count);
            }
        }
    }
}
static void test_files(void)
{
    char root[512], base[512], mod[512], wsdir[512], game[512], linkpath[512], path[1024];
    int n = snprintf(root, sizeof root, "%s/div-ui-test-XXXXXX", temp_root());
    CHECK(n >= 0 && (size_t)n < sizeof root);
    if (n < 0 || (size_t)n >= sizeof root || mkdtemp(root) == NULL) { CHECK(false); return; }
#ifndef _WIN32
    char resolved[PATH_MAX];
    if (realpath(root, resolved) != NULL && strlen(resolved) < sizeof root) {
        memcpy(root, resolved, strlen(resolved) + 1);
    }
#endif
    if (!path_join(base, sizeof base, root, "base") || !path_join(mod, sizeof mod, root, "mod") ||
        !path_join(wsdir, sizeof wsdir, root, "workspace") || !path_join(game, sizeof game, root, "game") ||
        !path_join(linkpath, sizeof linkpath, root, "link")) goto cleanup_root;
    CHECK(mkdir(base, 0700) == 0); CHECK(mkdir(mod, 0700) == 0);
    CHECK(mkdir(wsdir, 0700) == 0); CHECK(mkdir(game, 0700) == 0);
    make_file(base, "shared.dat", "a", 1); make_file(mod, "shared.dat", "b", 1);
    static div_vfs_t vfs; static div_mod_manager_preview_t preview;
    char report_text[2048];
    div_vfs_init(&vfs);
    CHECK(div_vfs_mount(&vfs, base, "base", 0, false) == DIV_OK);
    CHECK(div_vfs_mount(&vfs, mod, "mod", 10, true) == DIV_OK);
    CHECK(div_ui_build_mod_preview(&vfs, &preview) == DIV_OK);
    CHECK(preview.layer_count == 2 && preview.mod_count == 1 && preview.total_conflicts >= 1);
    CHECK(div_ui_format_mod_preview(&preview, report_text, sizeof report_text) == DIV_OK);
    CHECK(strstr(report_text, "shared.dat") != NULL);

    const char *tracks[] = {"c.mp3", "a.wav", "b.ogg", "ignored.txt"};
    for (size_t i = 0; i < 4; ++i) make_file(mod, tracks[i], "x", 1);
    static div_jukebox_t jb;
    div_jukebox_init(&jb);
    CHECK(div_jukebox_scan_dir(&jb, mod, "test") == DIV_OK && jb.track_count == 3);
    if (jb.track_count == 3) {
        CHECK(strcmp(jb.tracks[0].title, "a") == 0 && strcmp(jb.tracks[1].title, "b") == 0 && strcmp(jb.tracks[2].title, "c") == 0);
        CHECK(div_jukebox_select(&jb, 2) == DIV_OK && div_jukebox_current(&jb) == &jb.tracks[2]);
        CHECK(div_jukebox_next(&jb) == DIV_OK && jb.current_index == 0);
        CHECK(div_jukebox_prev(&jb) == DIV_OK && jb.current_index == 2);
    }
    char pdf[512];
    size_t pdf_len = make_valid_pdf(pdf, sizeof pdf);
    CHECK(pdf_len > 0);
    make_file(base, "sample.pdf", pdf, pdf_len);
    if (!path_join(path, sizeof path, base, "sample.pdf")) goto cleanup_root;
    div_lore_doc_t doc;
    CHECK(div_lore_probe_pdf_file(path, "Sample", true, &doc) == DIV_OK);
    CHECK(doc.exists && doc.valid_pdf && doc.has_sha256 && doc.page_count == 2);

    static div_editor_workspace_t ws, loaded;
    CHECK(div_editor_validate_path("../escape", game) != DIV_OK);
    CHECK(div_editor_validate_path(game, game) != DIV_OK);
    if (!path_join(path, sizeof path, game, "child")) goto cleanup_root;
    CHECK(div_editor_validate_path(path, game) != DIV_OK);
    CHECK(div_editor_validate_path(root, game) != DIV_OK);
    CHECK(symlink(wsdir, linkpath) == 0);
    CHECK(div_editor_validate_path(linkpath, game) != DIV_OK);
    CHECK(div_editor_init(&ws, wsdir, game) == DIV_OK);
    CHECK(div_editor_add_world_delta(&ws, "world1", 1, -2, 3, "note") == DIV_OK);
    CHECK(div_editor_add_dialogue_delta(&ws, "dialog1", 4, "text") == DIV_OK);
    CHECK(div_editor_add_world_delta(&ws, "world1", 0, 0, 0, "") != DIV_OK);
    char json1[4096] = {0}, json2[4096] = {0}; size_t len = 0, len2 = 0;
    CHECK(div_editor_serialize_json(&ws, NULL, 0, &len) == DIV_OK);
    CHECK(div_editor_serialize_json(&ws, json1, sizeof json1, &len2) == DIV_OK && len == len2);
    div_status_t serialize_status = div_editor_serialize_json(&ws, json2, sizeof json2, NULL);
    CHECK(serialize_status == DIV_OK);
    if (serialize_status == DIV_OK) CHECK(strcmp(json1, json2) == 0);
    CHECK(div_editor_init(&loaded, wsdir, game) == DIV_OK);
    CHECK(div_editor_load_json(&loaded, json1, len) == DIV_OK && loaded.delta_count == 2);
    serialize_status = div_editor_serialize_json(&loaded, json2, sizeof json2, NULL);
    CHECK(serialize_status == DIV_OK);
    if (serialize_status == DIV_OK) CHECK(strcmp(json1, json2) == 0);
    CHECK(div_editor_save_overlay(&ws, "overlay.json") == DIV_OK);
    CHECK(div_editor_load_overlay(&loaded, "overlay.json") == DIV_OK && loaded.delta_count == 2);
    CHECK(div_editor_export_deltas(&ws, "delta.json") == DIV_OK);
    CHECK(div_editor_save_overlay(&ws, "bad/name") != DIV_OK);
    CHECK(div_editor_export_deltas(&ws, "bad..name") != DIV_OK);

    const char *museum_files[] = {"APACKEDB", "APACKEDI", "a.tga", "bad.wav", "a.000", "a.dia", "a.fnt"};
    for (size_t i = 0; i < 7; ++i) make_file(base, museum_files[i], "bad!", 4);
    div_lmk_museum_descriptor_t descriptor;
    static div_lmk_museum_report_t museum;
    div_lmk_museum_init_descriptor(&descriptor);
    CHECK(descriptor.campaign_id == DIV_CAMPAIGN_LMK_MUSEUM && descriptor.isolated_saves && strcmp(descriptor.save_namespace, "lmk_museum") == 0);
    CHECK(div_lmk_museum_probe(base, &museum) == DIV_OK);
    CHECK(museum.apackedb.count == 1 && museum.apackedi.count == 1 && museum.tga.count == 1 && museum.wav.count == 1);
    CHECK(museum.data000.count == 1 && museum.dia.count == 1 && museum.fnt.count == 1 && museum.wav.invalid == 1);
    CHECK(div_lmk_museum_format_report(&museum, report_text, sizeof report_text) == DIV_OK);
    CHECK(strstr(report_text, "APACKEDB") != NULL && strstr(report_text, "APACKEDI") != NULL);
    CHECK(strstr(report_text, "TGA") != NULL && strstr(report_text, "WAV") != NULL);
    CHECK(strstr(report_text, "000") != NULL && strstr(report_text, "DIA") != NULL && strstr(report_text, "FNT") != NULL);
    CHECK(strstr(report_text, "dirs=") != NULL && strstr(report_text, "files=") != NULL && strstr(report_text, "pair=") != NULL);
    char tiny_buf[8];
    CHECK(div_lmk_museum_format_report(&museum, tiny_buf, sizeof tiny_buf) != DIV_OK);
    for (size_t i = 0; i < 7; ++i) remove_file(base, museum_files[i]);
    for (size_t i = 0; i < 4; ++i) remove_file(mod, tracks[i]);
    remove_file(base, "sample.pdf"); remove_file(base, "shared.dat"); remove_file(mod, "shared.dat");
    remove_file(wsdir, "overlay.json");
    if (!path_join(path, sizeof path, wsdir, "exports")) goto cleanup_root;
    remove_file(path, "delta.json"); CHECK(rmdir(path) == 0);
    CHECK(unlink(linkpath) == 0);
    CHECK(rmdir(base) == 0); CHECK(rmdir(mod) == 0); CHECK(rmdir(wsdir) == 0); CHECK(rmdir(game) == 0); CHECK(rmdir(root) == 0);
    const char *run_live_probes = getenv("DIV_RUN_LIVE_PROBES");
    if (run_live_probes != NULL && strcmp(run_live_probes, "1") == 0) live_probes();
    return;
cleanup_root:
    CHECK(rmdir(root) == 0);
}
#else
static void test_files(void)
{
    div_lmk_museum_descriptor_t descriptor;
    (void)temp_root();
    div_lmk_museum_init_descriptor(&descriptor);
    CHECK(descriptor.campaign_id == DIV_CAMPAIGN_LMK_MUSEUM && descriptor.isolated_saves && strcmp(descriptor.save_namespace, "lmk_museum") == 0);
}
#endif

int main(void)
{
    test_ui(); test_i18n(); test_jukebox(); test_lore(); test_files();
    if (failures != 0) fprintf(stderr, "%d checks failed\n", failures);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
