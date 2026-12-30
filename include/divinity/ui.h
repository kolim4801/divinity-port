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

/* --- Retail UI screens, character creation, skills, paper-doll inventory & barter --- */

#define DIV_RETAIL_SKILL_MAX 96u
#define DIV_RETAIL_CHARSEL_MAX 8u
#define DIV_RETAIL_HEADPIC_MAX 128u
#define DIV_RETAIL_MAX_ITEMS 64u
#define DIV_RETAIL_NUMBERED_SAVES 8u
#define DIV_RETAIL_MAX_SAVES (DIV_RETAIL_NUMBERED_SAVES + 1u)
#define DIV_SAVE_THUMB_W 160u
#define DIV_SAVE_THUMB_H 120u
#define DIV_SAVE_THUMB_BYTES (DIV_SAVE_THUMB_W * DIV_SAVE_THUMB_H * 3u)
#define DIV_RETAIL_EQUIP_SLOTS 10u

typedef enum {
    DIV_UI_SCREEN_GAMEPLAY = 0,
    DIV_UI_SCREEN_TITLE = 1,
    DIV_UI_SCREEN_CHARGEN = 2,
    DIV_UI_SCREEN_LOAD = 3,
    DIV_UI_SCREEN_OPTIONS = 4,
    DIV_UI_SCREEN_INVENTORY = 5,
    DIV_UI_SCREEN_SKILLS = 6,
    DIV_UI_SCREEN_TRADE = 7
} div_ui_screen_t;

typedef enum {
    DIV_EQ_HEAD = 0,
    DIV_EQ_NECK = 1,
    DIV_EQ_CHEST = 2,
    DIV_EQ_BELT = 3,
    DIV_EQ_GLOVES = 4,
    DIV_EQ_BOOTS = 5,
    DIV_EQ_RING_L = 6,
    DIV_EQ_RING_R = 7,
    DIV_EQ_MAIN_HAND = 8,
    DIV_EQ_OFF_HAND = 9
} div_equip_slot_t;

typedef enum {
    DIV_UI_ACT_NONE = 0,
    DIV_UI_ACT_CLOSE = 1,
    DIV_UI_ACT_NEW_GAME = 2,
    DIV_UI_ACT_OPEN_LOAD = 3,
    DIV_UI_ACT_OPEN_OPTIONS = 4,
    DIV_UI_ACT_OPEN_CHARGEN = 5,
    DIV_UI_ACT_QUIT = 6,
    DIV_UI_ACT_TOGGLE_CAMPAIGN = 7,
    DIV_UI_ACT_CONFIRM_CHARGEN = 8,
    DIV_UI_ACT_SELECT_PRESET = 9,
    DIV_UI_ACT_STAT_INC = 10,
    DIV_UI_ACT_STAT_DEC = 11,
    DIV_UI_ACT_NEXT_LOOK = 12,
    DIV_UI_ACT_NEXT_HEADPIC = 13,
    DIV_UI_ACT_LOAD_SLOT = 14,
    DIV_UI_ACT_OPT_TOGGLE_ASPECT = 15,
    DIV_UI_ACT_OPT_TOGGLE_HD2D = 16,
    DIV_UI_ACT_OPT_CYCLE_BORDERS = 17,
    DIV_UI_ACT_OPT_MUSIC_DELTA = 18,
    DIV_UI_ACT_OPT_SFX_DELTA = 19,
    DIV_UI_ACT_OPT_SCALE_DELTA = 20,
    DIV_UI_ACT_INV_USE_OR_EQUIP = 21,
    DIV_UI_ACT_INV_UNEQUIP = 22,
    DIV_UI_ACT_INV_REPAIR_ALL = 23,
    DIV_UI_ACT_SKILL_CATEGORY = 24,
    DIV_UI_ACT_SKILL_LEARN = 25,
    DIV_UI_ACT_SKILL_SUMMON_DOLL = 26,
    DIV_UI_ACT_TRADE_BUY = 27,
    DIV_UI_ACT_TRADE_SELL = 28,
    DIV_UI_ACT_TRADE_REPAIR = 29,
    DIV_UI_ACT_ALCHEMY = 30,
    DIV_UI_ACT_ENCHANT = 31,
    DIV_UI_ACT_SKILL_USE = 32,
    DIV_UI_ACT_BATTLEFIELD_TOGGLE = 33,
    DIV_UI_ACT_INV_PAGE = 34,
    DIV_UI_ACT_ALCHEMY_RECIPE = 35,
    DIV_UI_ACT_SOCKET_CHARM = 36,
    DIV_UI_ACT_DOLL_CLASS = 37,
    DIV_UI_ACT_INV_IDENTIFY = 38,
    DIV_UI_ACT_INV_SPLIT = 39,
    DIV_UI_ACT_DK_STANCE = 40,
    DIV_UI_ACT_TRADE_GIFT = 41,
    DIV_UI_ACT_DOLL_EQUIP = 42
} div_retail_ui_action_t;

typedef struct {
    char name[64];
    char desc[160];
    char level_text[5][128];
    uint32_t icon_id;
    uint8_t category; /* 0=Warrior, 1=Survivor, 2=Mage */
    int32_t level_cost[5];
    int32_t level_req[5];
} div_retail_skill_t;

typedef struct {
    uint32_t count;
    bool has_costs;
    div_retail_skill_t skills[DIV_RETAIL_SKILL_MAX];
} div_retail_skill_db_t;

typedef struct {
    char name[32];
    int32_t points_left;
    int32_t stats[6]; /* STR, CON, AGI, SPD, SURV, INT */
} div_charsel_stat_preset_t;

typedef struct {
    char name[32];
    int32_t gender, body, head, hairstyle, hair_color;
} div_charsel_look_preset_t;

typedef struct {
    uint32_t stat_count;
    div_charsel_stat_preset_t stat_presets[DIV_RETAIL_CHARSEL_MAX];
    uint32_t look_count;
    div_charsel_look_preset_t look_presets[DIV_RETAIL_CHARSEL_MAX];
    char allowed_chars[128];
    char disallowed_chars[128];
    bool has_allowed, has_disallowed;
    uint32_t headpic_count;
    uint32_t headpic_ids[DIV_RETAIL_HEADPIC_MAX];
} div_charsel_db_t;

typedef struct {
    char name[32];
    uint8_t kind;
    int32_t qty, value, durability, max_durability, power, weight;
    bool equipped;
    uint8_t slot, charm_bonus;
} div_retail_ui_item_t;

typedef struct {
    char hero_name[32];
    int32_t hp, max_hp, mp, max_mp, level, xp, xp_next, gold;
    int32_t str, con, agi, spd, surv, intel, atk, def, stat_points;
    int32_t weight, max_weight;
    int32_t barter_buy_pct, barter_sell_pct, repair_all_cost;
    bool doll_active;
    uint8_t doll_class;
    int32_t doll_hp, doll_max_hp;
    bool in_battlefield;
    uint32_t bf_floor;
    uint32_t book_count, active_book_id;
    char equip_names[DIV_RETAIL_EQUIP_SLOTS][32];
    int32_t equip_dur[DIV_RETAIL_EQUIP_SLOTS];
    int32_t equip_max_dur[DIV_RETAIL_EQUIP_SLOTS];
    uint32_t item_count;
    div_retail_ui_item_t items[DIV_RETAIL_MAX_ITEMS];
    char merchant_name[40];
    uint32_t merchant_count;
    div_retail_ui_item_t merchant_items[DIV_RETAIL_MAX_ITEMS];
    char status_line[96];
    const uint8_t *load_thumb_rgb;
    bool has_load_thumb;
    uint8_t dk_stance;
    int32_t doll_atk, doll_def;
    int32_t merchant_gold, merchant_attitude;
    bool item_unidentified[DIV_RETAIL_MAX_ITEMS];
    uint8_t item_rarity[DIV_RETAIL_MAX_ITEMS];
    char hover_tooltip[128];
} div_retail_ui_view_t;

typedef struct {
    div_ui_screen_t screen;
    bool is_bd;
    uint32_t selected_idx, scroll_offset, inv_page;
    uint8_t skill_category;
    uint8_t skill_levels[DIV_RETAIL_SKILL_MAX];
    int32_t skill_points;
    char char_name[32];
    uint32_t preset_stat_idx, preset_look_idx, headpic_idx;
    int32_t alloc_stats[6];
    int32_t stat_points_left;
    bool opt_aspect_4_3, opt_hd2d;
    uint8_t opt_borders_mode;
    uint8_t opt_music_vol, opt_sfx_vol; /* 0..100 */
    float opt_ui_scale;
    uint32_t save_slot_count;
    char save_slots[DIV_RETAIL_MAX_SAVES][64];
    div_retail_skill_db_t skills;
    div_charsel_db_t charsel;
    div_tga_image_t bg_menu;
    bool has_bg_menu;
    div_ml_font_t font_title, font_body;
    bool has_font_title, has_font_body;
    div_cpacked_bank_t portrait_bank;
    bool has_portrait_bank;
} div_retail_ui_t;

bool div_ui_valid_save_name(const char *name);
/* Atomic create-only: existing paths return DIV_ERR_INVALID and are never modified. */
bool div_ui_capture_thumb_rgb(const div_framebuffer_t *fb, uint8_t out_rgb[DIV_SAVE_THUMB_BYTES]);


/* Caller owns *ui and must initialize with div_retail_ui_init() before use. */
void div_retail_ui_init(div_retail_ui_t *ui, bool is_bd);
void div_retail_ui_free(div_retail_ui_t *ui);
/* All parse functions expect zeroed or initialized *out; on error *out is left unchanged or zeroed cleanly. */
div_status_t div_retail_skills_parse_dd1(const char *text, size_t len, div_retail_skill_db_t *out);
div_status_t div_retail_skills_parse_bd(const char *text, size_t len, div_retail_skill_db_t *out);
div_status_t div_retail_charsel_parse_stats(const char *text, size_t len, div_charsel_db_t *out);
div_status_t div_retail_charsel_parse_looks(const char *text, size_t len, div_charsel_db_t *out);
div_status_t div_retail_charsel_parse_misc(const char *text, size_t len, div_charsel_db_t *out);
div_status_t div_retail_charsel_parse_headpics(const char *text, size_t len, div_charsel_db_t *out);
bool div_retail_name_allowed(const div_charsel_db_t *db, const char *name);
/* Append printable ASCII up to capacity, applying Chargen rules when supplied. */
void div_ui_text_append(char *buf, size_t cap, const char *text, const div_charsel_db_t *name_rules);
void div_ui_text_backspace(char *buf, size_t cap);
div_status_t div_retail_ui_load_dir(div_retail_ui_t *ui, const char *data_dir, bool is_bd);
void div_retail_ui_set_screen(div_retail_ui_t *ui, div_ui_screen_t screen);
void div_ui_blit_sprite_fit(const div_sprite_rgba_t *sp, div_framebuffer_t *fb,
                           int32_t x, int32_t y, int32_t w, int32_t h);
div_status_t div_retail_ui_draw(const div_retail_ui_t *ui, const div_retail_ui_view_t *view,
                                div_framebuffer_t *fb, const div_ui_layout_t *layout);
div_retail_ui_action_t div_retail_ui_hit_test(const div_retail_ui_t *ui, const div_retail_ui_view_t *view,
                                              uint32_t fb_w, uint32_t fb_h, int32_t px, int32_t py,
                                              int32_t *out_index);

#ifdef __cplusplus
}
#endif

#endif
