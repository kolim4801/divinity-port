#ifndef DIVINITY_UI_H
#define DIVINITY_UI_H

#include "divinity/abi.h"
#include "divinity/formats.h"
#include "divinity/render.h"
#include "divinity/vfs.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_UI_SCALE_MIN 1.0f
#define DIV_UI_SCALE_MAX 2.0f
#define DIV_UI_FONT_BASE_W 5u
#define DIV_UI_FONT_BASE_H 7u
#define DIV_UI_FONT_HD_FACTOR 2u
#define DIV_UI_MAX_WHEEL_SECTORS 8u
#define DIV_UI_MAX_MOD_PREVIEWS 16u
#define DIV_UI_MAX_MOD_CONFLICTS 64u
#define DIV_UI_MAX_HINT_ITEMS 12u
#define DIV_UI_MAX_LABEL_LEN 64u
#define DIV_I18N_MAX_ENTRIES 512u
#define DIV_I18N_MAX_KEY_LEN 64u
#define DIV_I18N_MAX_TEXT_LEN 256u
#define DIV_JUKEBOX_MAX_TRACKS 128u
#define DIV_JUKEBOX_PATH_MAX 512u
#define DIV_JUKEBOX_TITLE_MAX 128u
#define DIV_LORE_MAX_DOCS 8u
#define DIV_LORE_TITLE_MAX 128u
#define DIV_LORE_PATH_MAX 512u

typedef struct {
    float scale;
    uint32_t font_scale_px, glyph_w, glyph_h, line_h, padding_px;
    uint32_t logical_w, logical_h, phys_w, phys_h;
} div_ui_layout_t;

float div_ui_clamp_scale(float scale);
div_status_t div_ui_layout_init(div_ui_layout_t *out, uint32_t phys_w, uint32_t phys_h, float requested_scale);
int32_t div_ui_scale_px(float scale, int32_t logical_px);
/* Draws a crisp built-in 5x7 ASCII font at an integer pixel scale. */
div_status_t div_ui_draw_text(div_framebuffer_t *fb, const div_ui_layout_t *layout, int32_t x, int32_t y, const char *text, uint32_t rgba, uint32_t pixel_scale);
uint32_t div_ui_measure_text_w(const char *text, uint32_t pixel_scale);

typedef uint32_t div_radial_kind_t;
enum { DIV_RADIAL_SPELL_POTION = 0, DIV_RADIAL_INTERACTION = 1, DIV_RADIAL_QUICK_OBJECT = 2 };
typedef struct {
    uint32_t id;
    char label[DIV_UI_MAX_LABEL_LEN];
    uint32_t action_kind, color_rgba;
    bool enabled;
} div_radial_sector_t;
typedef struct {
    div_radial_kind_t kind;
    bool visible;
    int32_t center_x, center_y, inner_radius, outer_radius;
    uint32_t sector_count;
    int32_t selected_index;
    div_radial_sector_t sectors[DIV_UI_MAX_WHEEL_SECTORS];
} div_radial_wheel_t;
div_status_t div_radial_init(div_radial_wheel_t *wheel, div_radial_kind_t kind, int32_t cx, int32_t cy, int32_t inner_r, int32_t outer_r);
div_status_t div_radial_add_sector(div_radial_wheel_t *wheel, uint32_t id, const char *label, uint32_t action_kind, uint32_t color_rgba, bool enabled);
/* Returns the sector index, or -1 for an outside or invalid point. */
int32_t div_radial_hit_test(const div_radial_wheel_t *wheel, int32_t px, int32_t py);
div_status_t div_radial_draw(const div_radial_wheel_t *wheel, const div_ui_layout_t *layout, div_framebuffer_t *fb);

typedef struct {
    char button[16];
    char action[DIV_UI_MAX_LABEL_LEN];
} div_controller_hint_t;
typedef struct {
    bool visible;
    char title[DIV_UI_MAX_LABEL_LEN];
    uint32_t count;
    div_controller_hint_t items[DIV_UI_MAX_HINT_ITEMS];
} div_controller_cheatsheet_t;
void div_cheatsheet_init_default(div_controller_cheatsheet_t *sheet, div_lang_code_t lang);
div_status_t div_cheatsheet_draw(const div_controller_cheatsheet_t *sheet, const div_ui_layout_t *layout, div_framebuffer_t *fb, int32_t x, int32_t y);

typedef struct {
    char label[DIV_VFS_MAX_LABEL];
    char root[DIV_VFS_MAX_PATH];
    char version[32];
    int32_t priority;
    bool is_mod;
    uint32_t conflicts_won, conflicts_lost;
} div_mod_layer_preview_t;
typedef struct {
    char relpath[DIV_VFS_MAX_PATH];
    char winner_label[DIV_VFS_MAX_LABEL];
    char overridden_label[DIV_VFS_MAX_LABEL];
    int32_t winner_priority, overridden_priority;
} div_mod_conflict_preview_t;
typedef struct {
    uint32_t layer_count, mod_count, total_conflicts, shown_conflicts;
    div_mod_layer_preview_t layers[DIV_UI_MAX_MOD_PREVIEWS];
    div_mod_conflict_preview_t conflicts[DIV_UI_MAX_MOD_CONFLICTS];
} div_mod_manager_preview_t;
div_status_t div_ui_build_mod_preview(const div_vfs_t *vfs, div_mod_manager_preview_t *out);
div_status_t div_ui_format_mod_preview(const div_mod_manager_preview_t *preview, char *out_buf, size_t out_cap);

typedef struct {
    uint32_t eax_preset_id;
    char preset_name[32];
    uint32_t active_voices, max_voices;
    float wet_mix, reverb_decay_s;
    bool hrtf_enabled, eax_active;
} div_eax_debug_stats_t;
typedef struct {
    float frame_ms, fps, min_frame_ms, max_frame_ms;
    uint32_t draw_calls, lights_active, lights_culled;
    div_eax_debug_stats_t eax;
} div_debug_hud_stats_t;
typedef struct {
    bool active, hide_hud;
    float zoom_override, exposure;
} div_photo_mode_t;
void div_photo_mode_init(div_photo_mode_t *pm);
void div_photo_mode_toggle_f10(div_photo_mode_t *pm);
bool div_ui_should_draw_hud(const div_photo_mode_t *pm, bool show_hud_setting);
div_status_t div_ui_format_debug_hud(const div_debug_hud_stats_t *stats, char *out_buf, size_t out_cap);
div_status_t div_ui_draw_debug_hud(const div_debug_hud_stats_t *stats, const div_photo_mode_t *pm, const div_ui_layout_t *layout, div_framebuffer_t *fb, int32_t x, int32_t y);

typedef struct {
    char key[DIV_I18N_MAX_KEY_LEN];
    char en[DIV_I18N_MAX_TEXT_LEN];
    char de[DIV_I18N_MAX_TEXT_LEN];
    bool has_en, has_de;
} div_i18n_entry_t;
typedef struct {
    div_lang_code_t active_lang;
    uint32_t count;
    div_i18n_entry_t entries[DIV_I18N_MAX_ENTRIES];
} div_i18n_table_t;
void div_i18n_init(div_i18n_table_t *table, div_lang_code_t lang);
void div_i18n_set_lang(div_i18n_table_t *table, div_lang_code_t lang);
div_status_t div_i18n_set(div_i18n_table_t *table, const char *key, div_lang_code_t lang, const char *text);
/* Returns the active translation, then English, then key itself. */
const char *div_i18n_get(const div_i18n_table_t *table, const char *key);
div_status_t div_i18n_load_json_str(div_i18n_table_t *table, div_lang_code_t lang, const char *json, size_t len, uint32_t *out_loaded);
div_status_t div_i18n_load_cmp_buf(div_i18n_table_t *table, div_lang_code_t lang, const uint8_t *buf, size_t len, uint32_t section, const char *key_prefix, uint32_t *out_loaded);
div_status_t div_i18n_load_gsm_buf(div_i18n_table_t *table, div_lang_code_t lang, const char *csv, size_t len, const char *key_prefix, uint32_t *out_loaded);

typedef uint32_t div_mastering_mode_t;
enum { DIV_MASTERING_CLASSIC = 0, DIV_MASTERING_REMASTERED = 1 };
typedef struct {
    div_mastering_mode_t mode;
    float gain_db, low_shelf_db, high_shelf_db, limiter_ceiling_db;
    bool stereo_widening;
} div_mastering_profile_t;
typedef struct {
    char title[DIV_JUKEBOX_TITLE_MAX];
    char path[DIV_JUKEBOX_PATH_MAX];
    char collection[32];
    char ext[8];
    uint64_t file_size;
} div_ost_track_t;
typedef struct {
    div_mastering_mode_t mastering;
    float gain;
    bool muted, playing;
    uint32_t track_count, current_index;
    div_ost_track_t tracks[DIV_JUKEBOX_MAX_TRACKS];
} div_jukebox_t;
void div_jukebox_init(div_jukebox_t *jb);
div_status_t div_jukebox_get_mastering_profile(div_mastering_mode_t mode, div_mastering_profile_t *out);
div_status_t div_jukebox_scan_dir(div_jukebox_t *jb, const char *dir_path, const char *collection_name);
div_status_t div_jukebox_select(div_jukebox_t *jb, uint32_t index);
div_status_t div_jukebox_next(div_jukebox_t *jb);
div_status_t div_jukebox_prev(div_jukebox_t *jb);
void div_jukebox_set_mute(div_jukebox_t *jb, bool muted);
/* Gain is clamped to 0.0 through 2.0. */
void div_jukebox_set_gain(div_jukebox_t *jb, float gain);
void div_jukebox_set_mastering(div_jukebox_t *jb, div_mastering_mode_t mode);
float div_jukebox_effective_gain(const div_jukebox_t *jb);
const div_ost_track_t *div_jukebox_current(const div_jukebox_t *jb);

typedef struct {
    char title[DIV_LORE_TITLE_MAX];
    char filename[DIV_LORE_TITLE_MAX];
    char path[DIV_LORE_PATH_MAX];
    bool exists, valid_pdf;
    uint64_t file_size;
    uint32_t page_count;
    char pdf_version[16];
    div_sha256_t sha256;
    bool has_sha256;
} div_lore_doc_t;
typedef struct {
    uint32_t count;
    div_lore_doc_t docs[DIV_LORE_MAX_DOCS];
} div_lore_index_t;
div_status_t div_lore_validate_pdf_bytes(const uint8_t *buf, size_t len, bool *out_valid, char out_version[16], uint32_t *out_pages);
div_status_t div_lore_probe_pdf_file(const char *path, const char *title, bool compute_sha256, div_lore_doc_t *out_doc);
/* Probes DD_TheProphecy.pdf and Novella_BeyondDivinity.pdf in extras_dir and its immediate subdirectories. */
div_status_t div_lore_scan_extras(const char *extras_dir, bool compute_sha256, div_lore_index_t *out_index);

#ifdef __cplusplus
}
#endif

#endif
