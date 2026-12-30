/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DIVINITY_FORMATS_H
#define DIVINITY_FORMATS_H

#include "divinity/abi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_MAX_ARCHIVE_ENTRIES 65536u
#define DIV_MAX_IMGLIST_ENTRIES 131072u
#define DIV_MAX_NAME_LEN 256u
#define DIV_MAX_IMAGE_DIM 4096u
#define DIV_MAX_PIXELS (4096u * 4096u)
#define DIV_MAX_TEXT_SECTIONS 16u
#define DIV_MAX_TEXT_ENTRIES 65536u
#define DIV_MAX_STRING_LEN 65536u
#define DIV_MAX_SECTOR_COUNT 65536u
#define DIV_SECTOR_CACHE_MAX 16u
#define DIV_MAX_REVERB_PRESETS 64u
#define DIV_MAX_REVERB_REGIONS 256u
#define DIV_MAX_QUEST_LEN 4096u
#define DIV_MAX_LZB_OUTPUT (16u * 1024u * 1024u)

/* These structs hold parsed values. Little-endian readers are private to each module. */

/* Audio and archive containers */

typedef enum div_audio_payload_kind {
    DIV_PAYLOAD_UNKNOWN = 0,
    DIV_PAYLOAD_OGG = 1,
    DIV_PAYLOAD_WAV = 2
} div_audio_payload_kind_t;

typedef struct {
    char raw_name[DIV_MAX_NAME_LEN];
    uint32_t name_len;
    uint32_t offset;
    uint32_t size;
    uint32_t reserved;
    div_audio_payload_kind_t format;
} div_cmp_entry_t;

typedef struct {
    uint32_t count;
    uint32_t data_start;
    div_cmp_entry_t *entries;
    size_t file_size;
} div_cmp_archive_t;

div_audio_payload_kind_t div_cmp_detect_format(const uint8_t *data, size_t size);
div_status_t div_cmp_parse(const uint8_t *buf, size_t len,
                           div_cmp_archive_t *out_archive);
void div_cmp_free(div_cmp_archive_t *archive);
div_status_t div_cmp_read_entry(const div_cmp_archive_t *archive,
                                const uint8_t *buf, size_t buf_len, uint32_t index,
                                uint8_t *out_buf, size_t out_cap, size_t *out_size);

/* Names are byte spans and may contain NUL bytes. The hook writes at most out_cap bytes. */
typedef div_status_t (*div_cmp_name_decode_fn)(const char *raw_name, size_t name_len,
                                               char *out_buf, size_t out_cap,
                                               size_t *out_size, void *context);

/* A NULL hook copies exactly name_len bytes. Entry storage stays intact. */
div_status_t div_cmp_read_name(const div_cmp_entry_t *entry,
                               div_cmp_name_decode_fn decode, void *context,
                               char *out_buf, size_t out_cap, size_t *out_size);
div_status_t div_cmp_decode_name_default(const char *raw_name, size_t raw_len,
                                         char *out_buf, size_t out_cap,
                                         size_t *out_len);
int32_t div_cmp_find_by_name(const div_cmp_archive_t *archive,
                             const char *target_name);

typedef struct {
    char cue[DIV_MAX_NAME_LEN];
    char file[DIV_MAX_NAME_LEN];
    uint32_t flag;
} div_music_entry_t;

typedef struct {
    uint32_t count;
    div_music_entry_t *entries;
} div_music_table_t;

div_status_t div_music_parse(const uint8_t *buf, size_t len, div_music_table_t *out_table);
void div_music_free(div_music_table_t *table);

typedef struct {
    char name[DIV_MAX_NAME_LEN];
    uint32_t eax_env_id;
    uint32_t property_words[12];
    uint32_t region_offset;
    uint32_t region_count;
} div_reverb_preset_t;

typedef struct {
    uint32_t preset_count;
    div_reverb_preset_t *presets;
    uint32_t region_count;
    char (*regions)[DIV_MAX_NAME_LEN];
} div_reverbs_t;

div_status_t div_reverbs_parse(const uint8_t *buf, size_t len, div_reverbs_t *out_reverbs);
void div_reverbs_free(div_reverbs_t *reverbs);

typedef struct {
    char name[DIV_MAX_NAME_LEN];
    int32_t index;
    float values[4];
} div_reverb_region_t;

typedef struct {
    uint32_t count;
    div_reverb_region_t *regions;
} div_reverb_region_list_t;

div_status_t div_reverb_regions_parse(const char *text, size_t len,
                                      div_reverb_region_list_t *out_list);
void div_reverb_regions_free(div_reverb_region_list_t *list);

typedef struct {
    char name[DIV_MAX_NAME_LEN];
    uint32_t offset;
    uint32_t size;
} div_sav_entry_t;

typedef struct {
    uint32_t entry_count;
    uint32_t payload_offset;
    uint32_t payload_size;
    uint32_t first_entry_count;
    div_sav_entry_t *entries;
} div_bd_sav_header_t;

div_status_t div_bd_sav_parse_header(const uint8_t *buf, size_t len,
                                     div_bd_sav_header_t *out_header);
void div_bd_sav_free(div_bd_sav_header_t *header);

/* Image lists and sprites */

typedef struct {
    uint32_t offset, width, height, flags;
    int32_t x_min, y_min, x_max, y_max;
    uint32_t packed_pivot;
    uint32_t reserved[5];
} div_cpacked_record_t;

typedef struct {
    uint32_t total_size;
    uint8_t tag;
    uint32_t payload_size;
    uint32_t unk;
    uint16_t w, h, x0, y0, w2, h2;
    size_t pixel_data_offset;
} div_cpacked_blob_header_t;

typedef struct {
    uint32_t width, height;
    int16_t pivot_x, pivot_y;
    int32_t x_min, y_min, x_max, y_max;
    uint8_t *rgba;
    size_t rgba_size;
} div_sprite_rgba_t;

div_status_t div_cpacked_read_index(const uint8_t *idx_buf, size_t idx_len,
                                    div_cpacked_record_t **out_records, uint32_t *out_count);
div_status_t div_cpacked_parse_blob_header(const uint8_t *blob_buf, size_t blob_len,
                                           uint32_t offset, div_cpacked_blob_header_t *out_hdr);
div_status_t div_cpacked_decode_rgba8(const div_cpacked_record_t *rec,
                                      const uint8_t *blob_buf, size_t blob_len,
                                      div_sprite_rgba_t *out_sprite);
void div_sprite_free(div_sprite_rgba_t *sprite);

/* Decode one complete LZO1X stream into a buffer of up to out_cap bytes.
 * out_written is zero on failure. Input and output must not overlap. */
div_status_t div_lzo1x_decompress(const uint8_t *in, size_t in_len,
                                 uint8_t *out, size_t out_cap, size_t *out_written);

/* The record offset is relative to blob_buf. compressed_len includes the
 * four-byte decoded-size prefix and the complete LZO1X stream. */
div_status_t div_cpacked_decode_lzo_rgba8(const div_cpacked_record_t *rec,
                                          const uint8_t *blob_buf, size_t blob_len,
                                          size_t compressed_len,
                                          div_sprite_rgba_t *out_sprite);

typedef struct div_cpacked_bank {
    struct div_cpacked_bank_state *state;
} div_cpacked_bank_t;

/* Open initializes bank, including on failure. Close before reopening.
 * A zero byte limit selects 32 MiB of RGBA data. Up to 512 sprites are cached. */
div_status_t div_cpacked_bank_open(div_cpacked_bank_t *bank, const char *idx_path,
                                   const char *blob_path, size_t cache_max_bytes);
void div_cpacked_bank_close(div_cpacked_bank_t *bank);
/* Borrowed until eviction or close. Returns NULL for missing, invalid, or
 * over-budget sprites. Calls on the same bank must be serialized. */
const div_sprite_rgba_t *div_cpacked_bank_get(div_cpacked_bank_t *bank, uint32_t index);
/* Read dimensions from the index. Either output may be NULL. */
bool div_cpacked_bank_get_dims(const div_cpacked_bank_t *bank, uint32_t index,
                               uint32_t *out_w, uint32_t *out_h);

typedef struct {
    uint32_t sprite_id;    /* (w1 >> 10) & 0x3FFFu, bank 0 sprite index */
    uint32_t instance_id;  /* w0 >> 12, objects.x0 28-byte record index */
    uint32_t w0, w1;
    int32_t tile_x, tile_y;
    int32_t z;             /* w1 & 0x3FFu */
    int16_t local_dx, local_dy;
    uint16_t flags;        /* w1 >> 24; hidden if w1 & 0x20000000u */
} div_world_obj_ref_t;

typedef struct {
    int16_t g0, g1;        /* Bank 2 ground tiles (-1 = empty). */
    uint16_t flags0;
    uint8_t obj_count;
    uint8_t flags1;
    uint16_t extra[4];
    div_world_obj_ref_t *objs;
} div_world_tile_t;

typedef struct {
    uint32_t sector_x, sector_y; /* 0..31 */
    div_world_tile_t tiles[512]; /* 16 columns x 32 rows of 64x64 tiles. */
    div_world_obj_ref_t *obj_pool;
    uint32_t obj_count;
    bool loaded;
} div_world_sector_t;

typedef struct div_world_scene {
    struct div_world_scene_state *state;
} div_world_scene_t;

typedef enum {
    DIV_OBJ_CLASS_PROP = 0,
    DIV_OBJ_CLASS_CONTAINER = 1,
    DIV_OBJ_CLASS_DOOR = 2,
    DIV_OBJ_CLASS_PORTAL = 3,
    DIV_OBJ_CLASS_BARREL = 4,
    DIV_OBJ_CLASS_PICKUP = 5,
    DIV_OBJ_CLASS_ACTOR_ANCHOR = 6
} div_world_obj_class_t;

typedef struct {
    uint32_t instance_id, static_def_id, sprite_id;
    int64_t world_x, world_y;
    int32_t tile_x, tile_y, z;
    uint32_t world_w0, world_w1;
    uint32_t static_w0, static_w1;
    uint32_t rec_w0, rec_w5, rec_w6;
    uint8_t obj_class;
} div_world_scene_object_record_t;

typedef struct {
    bool valid, is_bd;
    uint32_t act_or_map;
    uint32_t data000_size, items000_size, objects_count, mapflag_count;
    int32_t shroud_tx, shroud_ty;
    bool has_shroud_center;
    char banner[96];
} div_world_retail_save_info_t;

typedef struct {
    int64_t world_x, world_y, foot_sort_y;
    uint32_t bank, sprite_id;
    bool draw_ring;
    uint32_t ring_rgb;
    const div_sprite_rgba_t *custom_sprite;
} div_world_actor_overlay_t;
typedef void (*div_world_bd_actor_draw_fn)(void *user, int64_t actor_idx, uint8_t *fb_rgba, uint32_t fb_w, uint32_t fb_h, size_t fb_stride, int64_t cam_x, int64_t cam_y);
uint32_t div_dd1_sprite_for_agent(const char *name, bool is_hostile, bool is_merchant);

/* Open initializes scene, including on failure. Close before reopening.
 * save_dir may be NULL. Calls on the same scene must be serialized. */
div_status_t div_world_scene_open(div_world_scene_t *scene, const char *data_dir,
                                   bool is_beyond_divinity, const char *save_dir);
div_status_t div_world_scene_open_map(div_world_scene_t *scene, const char *data_dir,
                                      bool is_bd, uint32_t map_or_act, const char *save_dir);
/* Load a bitset of DIV_OBJ_CLASS_DOOR instance IDs for map_or_act (caller frees *out_bits). */
bool div_world_scene_load_door_bitset(const char *data_dir, bool is_bd, uint32_t map_or_act,
                                      const char *save_dir, uint8_t **out_bits, uint32_t *out_count);
void div_world_scene_close(div_world_scene_t *scene);
uint32_t div_world_scene_current_map(const div_world_scene_t *scene);
size_t div_world_scene_object_count(const div_world_scene_t *scene);
size_t div_world_scene_collect_dynamic_objects(div_world_scene_t *scene,
    int64_t center_wx, int64_t center_wy, int64_t radius_px, bool is_bd,
    div_world_scene_object_record_t *out_objs, size_t max_objs);
div_status_t div_world_retail_save_load(const char *save_dir, bool is_bd,
                                        div_world_retail_save_info_t *out_info);
/* Borrowed until eviction from the twelve-sector LRU or scene close. */
const div_world_sector_t *div_world_scene_get_sector(div_world_scene_t *scene,
                                                      uint32_t sx, uint32_t sy);
/* Borrowed until eviction or close. Banks 0, 1, 2, 3, 8 and 12 are supported. */
const div_sprite_rgba_t *div_world_scene_sprite(div_world_scene_t *scene,
                                                 uint32_t bank_idx, uint32_t sprite_id);
uint32_t div_world_scene_dd1_anim_sprite(div_world_scene_t *scene, uint32_t base_sprite_id,
                                        uint8_t dir8, uint8_t anim_state, float anim_time);
bool div_world_scene_find_densest_sector(div_world_scene_t *scene, uint32_t *out_sx,
                                         uint32_t *out_sy, uint32_t *out_obj_count);
bool div_world_scene_find_shroud_center(div_world_scene_t *scene, int32_t *out_tx, int32_t *out_ty);
bool div_world_scene_is_marker_object(div_world_scene_t *scene, uint32_t sprite_id);
/* Draw the world into an RGBA8 framebuffer centered on the given tile.
 * HD-2D adds lighting and contrast. The optional HUD shows showcase portraits and bars. */
div_status_t div_world_scene_render(div_world_scene_t *scene, uint8_t *fb_rgba,
                                     uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                     int32_t cam_tx, int32_t cam_ty,
                                     bool hd2d, bool draw_hud, bool is_bd);

div_status_t div_world_scene_render_px(div_world_scene_t *scene, uint8_t *fb_rgba,
                                       uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                       int64_t cam_x, int64_t cam_y,
                                       bool hd2d, bool draw_hud, bool is_bd,
                                       const div_world_actor_overlay_t *actors, size_t actor_count);
div_status_t div_world_scene_render_px_ex(div_world_scene_t *scene, uint8_t *fb, uint32_t w, uint32_t h, size_t stride, int64_t cam_x, int64_t cam_y, bool hd2d, bool draw_hud, bool is_bd, const div_world_actor_overlay_t *actors, size_t actor_count, div_world_bd_actor_draw_fn bd_draw_cb, void *bd_draw_user);

#define DIV_DD1_HERO_KEY_MAX 1024u
typedef struct { char tag[32]; uint32_t start, end; } div_dd1_hero_key_t;
typedef struct { div_dd1_hero_key_t keys[DIV_DD1_HERO_KEY_MAX]; size_t count; } div_dd1_hero_bank_t;
div_status_t div_dd1_hero_key_parse(div_dd1_hero_bank_t *bank, const char *text, size_t len);
/* Loads one raw 40-byte index entry and the corresponding bounded blob span.
 * The caller owns *data and must free it. */
div_status_t div_dd1_hero_sprite_load(const char *prefix, char part, uint32_t index, uint8_t record[40], uint8_t **data, size_t *data_size);
div_status_t div_dd1_hero_decode_frame_rgba(const uint8_t *frame, size_t len, div_sprite_rgba_t *out_sprite);
const div_sprite_rgba_t *div_world_scene_dd1_hero_sprite(div_world_scene_t *scene, uint8_t hero_class, bool is_female, uint8_t anim_state, uint8_t dir8, float anim_time);
const div_sprite_rgba_t *div_world_scene_dd1_hero_sprite_ex(
    div_world_scene_t *scene, uint8_t hero_class, bool is_female,
    uint8_t anim_state, bool running, float yaw_rad,
    uint8_t armor_tier, uint8_t weapon_class, bool has_shield, float anim_time);
bool div_world_scene_is_walkable(div_world_scene_t *scene, int64_t world_x,
                                 int64_t world_y, bool is_bd);
bool div_world_scene_is_indoor_tile(div_world_scene_t *scene, int64_t wx, int64_t wy);
uint8_t div_world_scene_shroud_vis_at(const div_world_scene_t *scene, int64_t wx, int64_t wy);
bool div_world_scene_has_los(div_world_scene_t *scene, int64_t x0, int64_t y0,
                             int64_t x1, int64_t y1, bool is_bd);
void div_world_scene_render_roof_overlay(div_world_scene_t *scene, uint8_t *fb,
                                        uint32_t w, uint32_t h, size_t stride,
                                        int64_t cam_x, int64_t cam_y, float roof_alpha);
void div_world_scene_find_default_spawn(div_world_scene_t *scene, bool is_bd,
                                       int64_t *out_wx, int64_t *out_wy);

void div_world_scene_render_hud(div_world_scene_t *scene, uint8_t *fb_rgba,
                                uint32_t fb_w, uint32_t fb_h, size_t fb_stride,
                                bool is_bd, int32_t cam_ty);
void div_world_scene_render_hud_vitals(div_world_scene_t *scene, uint8_t *fb,
                                       uint32_t w, uint32_t h, size_t stride,
                                       bool bd, int32_t cam_ty, float hp_ratio,
                                       float mp_ratio, float xp_ratio);
void div_world_scene_render_hud_vitals_party(div_world_scene_t *scene, uint8_t *fb,
    uint32_t w, uint32_t h, size_t stride, bool bd, int32_t cam_ty,
    float hp0, float mp0, float xp0, float hp1, float mp1, float xp1);

typedef struct {
    uint32_t offset, size, flags, reserved;
} div_apacked_record_t;

div_status_t div_apacked_read_index(const uint8_t *idx_buf, size_t idx_len,
                                    div_apacked_record_t **out_records, uint32_t *out_count);

typedef struct {
    uint32_t offset, size, width, height;
} div_hero_record_t;

div_status_t div_hero_read_index(const uint8_t *idx_buf, size_t idx_len,
                                 div_hero_record_t **out_records, uint32_t *out_count);
/* The returned span borrows storage from blob_buf. */
div_status_t div_hero_read_blob(const uint8_t *blob_buf, size_t blob_len,
                                const div_hero_record_t *rec, const uint8_t **out_data,
                                size_t *out_size);

typedef struct {
    uint32_t id;
    int32_t x_min, y_min, x_max, y_max;
    uint32_t flags;
} div_collide_box_t;

div_status_t div_collide_read(const uint8_t *buf, size_t len,
                              div_collide_box_t **out_boxes, uint32_t *out_count);

typedef struct {
    uint32_t count;
    uint32_t *offsets;
    uint32_t *sizes;
    size_t file_size;
} div_roof_index_t;

div_status_t div_roofs_parse_index(const uint8_t *buf, size_t len, uint32_t max_entries,
                                   div_roof_index_t *out_index);
void div_roofs_free(div_roof_index_t *index);

/* Text, dialogs, and quests */

typedef struct {
    uint32_t id;
    char *text;
    uint32_t text_len;
    uint8_t *meta;
    uint32_t meta_len;
} div_text_entry_t;

typedef struct {
    uint32_t section_id;
    uint32_t count;
    div_text_entry_t *entries;
} div_text_section_t;

typedef struct {
    uint32_t version;
    uint32_t section_count;
    div_text_section_t *sections;
} div_text_cmp_t;

div_status_t div_text_cmp_parse(const uint8_t *buf, size_t len, div_text_cmp_t *out_table);
void div_text_cmp_free(div_text_cmp_t *table);
/* section matches the stored on-disk section_id. */
const char *div_text_cmp_lookup(const div_text_cmp_t *table, uint32_t section, uint32_t id);

typedef struct {
    uint32_t dialog_id;
    uint32_t text_offset;
    uint32_t text_len;
    uint32_t flags;
} div_dialog_id_entry_t;

typedef struct {
    uint32_t version;
    uint32_t count;
    div_dialog_id_entry_t *entries;
} div_dialog_ids_t;

typedef struct {
    uint32_t version;
    uint32_t node_count;
    uint32_t link_count;
    uint32_t payload_offset;
} div_dialogs_div_header_t;

div_status_t div_dialog_ids_parse(const uint8_t *buf, size_t len, div_dialog_ids_t *out_ids);
void div_dialog_ids_free(div_dialog_ids_t *ids);
div_status_t div_dialog_txt_read(const uint8_t *buf, size_t len, uint32_t offset,
                                 uint32_t text_len, char *out_buf, size_t out_cap);
div_status_t div_dialogs_div_parse_header(const uint8_t *buf, size_t len,
                                          div_dialogs_div_header_t *out_hdr);

typedef struct {
    uint32_t quest_id;
    char name[DIV_MAX_NAME_LEN];
    char status[64];
    char title[DIV_MAX_NAME_LEN];
    char description[DIV_MAX_QUEST_LEN];
    int32_t deed_morality;
    char reward[DIV_MAX_NAME_LEN];
    bool has_id, has_name, has_status, has_title, has_description, has_morality, has_reward;
} div_qst_quest_t;

div_status_t div_qst_parse(const char *text, size_t len, div_qst_quest_t *out_quest);

typedef struct {
    uint32_t kind;
    uint32_t quest_id;
    char text[DIV_MAX_QUEST_LEN];
} div_gsm_row_t;

typedef struct {
    uint32_t count;
    div_gsm_row_t *rows;
} div_gsm_table_t;

div_status_t div_gsm_parse(const char *csv, size_t len, div_gsm_table_t *out_table);
void div_gsm_free(div_gsm_table_t *table);

typedef enum div_lang_code {
    DIV_LANG_EN = 0,
    DIV_LANG_DE = 1
} div_lang_code_t;

const char *div_text_fallback(div_lang_code_t lang, const char *localized,
                              const char *en_fallback);

typedef struct { uint32_t id; char name[DIV_MAX_NAME_LEN]; } div_dd1_named_id_t;
typedef struct {
    uint32_t version, flag_count;
    div_dd1_named_id_t *flags;
    uint32_t dialog_count;
    div_dd1_named_id_t *dialogs;
} div_dd1_dialog_ids_t;
/* Pass an uninitialized or zeroed output; free it before reuse. Errors zero it. */
div_status_t div_dd1_dialog_ids_parse(const uint8_t *buf, size_t len, div_dd1_dialog_ids_t *out_ids);
void div_dd1_dialog_ids_free(div_dd1_dialog_ids_t *ids);
/* Return the first matching name, or NULL. */
const char *div_dd1_dialog_ids_find_dialog(const div_dd1_dialog_ids_t *ids, uint32_t dialog_id);
const char *div_dd1_dialog_ids_find_flag(const div_dd1_dialog_ids_t *ids, uint32_t flag_id);

typedef struct { uint32_t byte_offset, byte_length; } div_dd1_dialog_txt_entry_t;
typedef struct {
    uint32_t version, language, count;
    div_dd1_dialog_txt_entry_t *entries;
    uint8_t *pool;
    size_t pool_size;
} div_dd1_dialog_txt_t;
/* Pass an uninitialized or zeroed output; free it before reuse. Errors zero it. */
div_status_t div_dd1_dialog_txt_parse(const uint8_t *buf, size_t len, div_dd1_dialog_txt_t *out_txt);
void div_dd1_dialog_txt_free(div_dd1_dialog_txt_t *txt);
/* Decode UTF-16LE raw-minus-one into NUL-terminated UTF-8. */
div_status_t div_dd1_dialog_txt_get(const div_dd1_dialog_txt_t *txt, uint32_t global_node_idx,
                                     char *out_utf8, size_t out_cap);

typedef struct { uint32_t offset, count; } div_dd1_u32_span_t;
typedef struct { uint32_t kind, target_tag; } div_dd1_dialog_link_t;
typedef struct {
    uint32_t tag, global_index, is_root;
    char label[16];
    div_dd1_u32_span_t cond_flags, set_flags, clear_flags, action_ids;
    uint32_t flag7, z1, z2, text_or_voice_id, mode, link_offset, link_count;
} div_dd1_dialog_node_t;
typedef struct { uint32_t dialog_id, node_offset, node_count; } div_dd1_dialog_tree_t;
typedef struct {
    uint32_t version, h1, h2, dialog_count, node_count, link_count, flag_pool_count;
    div_dd1_dialog_tree_t *dialogs;
    div_dd1_dialog_node_t *nodes;
    div_dd1_dialog_link_t *links;
    uint32_t *flag_pool;
} div_dd1_dialogs_div_t;
/* Pass an uninitialized or zeroed output; free it before reuse. Errors zero it. */
div_status_t div_dd1_dialogs_div_parse(const uint8_t *buf, size_t len, div_dd1_dialogs_div_t *out_div);
void div_dd1_dialogs_div_free(div_dd1_dialogs_div_t *div);

/* World, sectors, and persistent state */

typedef struct {
    char magic[64];
    uint32_t version;
    uint32_t payload_offset;
    uint32_t payload_size;
} div_data000_header_t;

typedef struct {
    uint32_t sector_count;
    uint32_t grid_w;
    uint32_t grid_h;
    uint32_t *offsets;
    uint32_t *sizes;
    size_t file_size;
} div_sector_table_t;

typedef struct {
    uint32_t object_id;
    int32_t x;
    int32_t y;
    uint32_t sector_index;
    uint32_t data_offset;
    uint32_t data_size;
} div_object_entry_t;

typedef struct {
    uint32_t count;
    div_object_entry_t *entries;
} div_object_index_t;

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t row_bytes;
    size_t data_offset;
    size_t data_size;
} div_shroud_header_t;

typedef struct {
    int32_t x;
    int32_t y;
    uint32_t flags;
    char note[DIV_MAX_NAME_LEN];
} div_mapflag_entry_t;

typedef struct {
    uint32_t count;
    div_mapflag_entry_t *entries;
} div_mapflag_list_t;

typedef struct {
    char magic[6];
    uint32_t version;
    uint32_t entry_count;
    size_t data_offset;
    size_t data_size;
} div_quest_log_header_t;

typedef struct {
    uint32_t version;
    uint32_t entry_count;
    uint32_t flags;
    size_t payload_offset;
    size_t payload_size;
} div_world_meta_header_t;

div_status_t div_data000_parse_header(const uint8_t *buf, size_t len,
                                      div_data000_header_t *out_hdr);
div_status_t div_world_parse_sector_table(const uint8_t *buf, size_t len,
                                          uint32_t grid_w, uint32_t grid_h,
                                          div_sector_table_t *out_table);
void div_sector_table_free(div_sector_table_t *table);
div_status_t div_objects_parse_index(const uint8_t *buf, size_t len,
                                     div_object_index_t *out_index);
void div_object_index_free(div_object_index_t *index);
div_status_t div_shroud_parse_header(const uint8_t *buf, size_t len,
                                     div_shroud_header_t *out_hdr);
div_status_t div_mapflags_parse(const uint8_t *buf, size_t len,
                                div_mapflag_list_t *out_list);
void div_mapflags_free(div_mapflag_list_t *list);
div_status_t div_quest_log_parse_header(const uint8_t *buf, size_t len,
                                        div_quest_log_header_t *out_hdr);
div_status_t div_world_meta_parse_header(const uint8_t *buf, size_t len,
                                         div_world_meta_header_t *out_hdr);

typedef struct {
    uint32_t act_id;
    uint32_t layer_id;
    uint32_t sector_index;
    uint64_t last_used;
    uint32_t byte_size;
    bool valid;
    bool pinned;
} div_sector_cache_slot_t;

typedef struct {
    div_sector_cache_slot_t slots[DIV_SECTOR_CACHE_MAX];
    uint64_t clock;
    uint32_t count;
} div_sector_cache_t;

void div_sector_cache_init(div_sector_cache_t *cache);
div_status_t div_sector_cache_touch(div_sector_cache_t *cache, uint32_t act_id,
                                    uint32_t layer_id, uint32_t sector_index,
                                    uint32_t byte_size, bool pinned, uint32_t *out_slot,
                                    bool *out_evicted, uint32_t *out_evicted_sector);
div_status_t div_sector_cache_unpin(div_sector_cache_t *cache, uint32_t act_id,
                                    uint32_t layer_id, uint32_t sector_index);

/* TGA and automap LZI/LZB */

typedef struct {
    uint32_t width;
    uint32_t height;
    uint8_t bpp;
    bool top_origin;
    uint8_t *rgba;
    size_t rgba_size;
} div_tga_image_t;

div_status_t div_tga_decode_rgba8(const uint8_t *buf, size_t len, div_tga_image_t *out_img);
void div_tga_free(div_tga_image_t *img);

typedef struct {
    uint32_t count;
    uint32_t *offsets;
    uint32_t *compressed_sizes;
    size_t lzb_size;
} div_lzi_index_t;

div_status_t div_lzi_parse_index(const uint8_t *lzi_buf, size_t lzi_len, size_t lzb_len,
                                 div_lzi_index_t *out_index);
void div_lzi_free(div_lzi_index_t *index);
/* out_compressed is false when LZBR output was decoded, true for opaque passthrough bytes. */
div_status_t div_lzb_read_tile(const div_lzi_index_t *index,
                               const uint8_t *lzb_buf, size_t lzb_len, uint32_t tile_index,
                               uint8_t *out_buf, size_t out_cap, size_t *out_size,
                               bool *out_compressed);

/* Clean-room retail data tables (telpstates, quest_log, props, osiobjects, locations, regions, Traps.dat, itemgen, books) */

typedef struct {
    uint32_t id;
    uint32_t state;
} div_telpstate_t;

typedef struct {
    uint32_t count;
    div_telpstate_t *entries;
} div_telpstate_table_t;

typedef struct {
    uint32_t id;
    uint32_t state;
    uint32_t aux0;
    uint16_t aux1;
    int32_t parent;
    int32_t marker;
} div_quest_log_entry_t;

typedef struct {
    uint32_t version;
    uint32_t count;
    div_quest_log_entry_t *entries;
} div_quest_log_table_t;

#define DIV_PROP_MAX_VALS 16u
typedef struct {
    char name[64];
    uint32_t value_count;
    int32_t values[DIV_PROP_MAX_VALS];
} div_skill_prop_entry_t;

typedef struct {
    uint32_t count;
    div_skill_prop_entry_t *entries;
} div_skill_prop_table_t;

typedef struct {
    uint32_t index;
    uint32_t object_id;
} div_osiobject_entry_t;

typedef struct {
    uint32_t count;
    div_osiobject_entry_t *entries;
} div_osiobject_table_t;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t z;
    char name[64];
} div_location_entry_t;

typedef struct {
    uint32_t version;
    uint32_t count;
    div_location_entry_t *entries;
} div_location_table_t;

typedef struct {
    char name[64];
    int32_t min_x, min_y, max_x, max_y;
    uint32_t vertex_count;
} div_region_entry_t;

typedef struct {
    uint32_t version;
    uint32_t count;
    div_region_entry_t *entries;
} div_region_table_t;

typedef struct {
    uint32_t trap_id;
    char teleport_target[64];
} div_trap_entry_t;

typedef struct {
    uint32_t count;
    div_trap_entry_t *entries;
} div_trap_table_t;

typedef struct {
    char stat_name[40];
    char affix[40];
    int32_t min_level;
    int32_t chance;
    int32_t min_val;
    int32_t max_val;
    int32_t charm_id;
    int32_t gold;
    uint32_t unique_id;
    uint8_t slot_mask; /* bit0=weapon bit1=armor bit2=ring bit3=amulet */
} div_itemgen_entry_t;

typedef struct {
    uint32_t count;
    div_itemgen_entry_t *entries;
} div_itemgen_table_t;

typedef struct {
    int32_t id;
    int32_t aux0;
    int32_t aux1;
    char title[96];
    char text[512];
    char *full_text; /* Owned by the book table; may be NULL. */
} div_book_entry_t;

typedef struct {
    uint32_t count;
    div_book_entry_t *entries;
} div_book_table_t;

typedef struct {
    uint32_t count;
    uint32_t *dialog_ids;
} div_dialogs000_table_t;

typedef struct {
    int32_t id, min_level, max_level, cast_frames, connect_frames, exec_frames, after_frames;
} div_magic_timing_t;
typedef struct { uint32_t count; div_magic_timing_t *entries; } div_magic_table_t;
typedef struct {
    char id[64], name[96], description[256];
    int32_t cost, min_level, level_step, group_cat, group_sub;
    bool passive;
} div_bd_skill_entry_t;
typedef struct { uint32_t count; div_bd_skill_entry_t *entries; } div_bd_skill_table_t;
typedef struct { char name[64]; int32_t default_rel; uint32_t entity_count; } div_alignment_entry_t;
typedef struct { uint32_t count; div_alignment_entry_t *entries; } div_alignment_table_t;

typedef struct { char name[48]; uint32_t kind; } div_treasure_item_t;
typedef struct { uint32_t count; div_treasure_item_t *items; } div_treasure_table_t;
typedef struct { char name[48]; char value_type[32]; char group[24]; } div_modifier_def_t;
typedef struct { uint32_t count; div_modifier_def_t *defs; } div_modifier_table_t;
typedef struct {
    char id[24], style[40], monster_region[32];
    int32_t x0, y0, x1, y1;
} div_bf_dungeon_t;
typedef struct {
    char map_file[64], layout_file[96], story_file[96];
    int32_t start_x, start_y;
    uint32_t dungeon_count;
    div_bf_dungeon_t *dungeons;
} div_bf_config_t;
typedef struct { char group[24], cls[32]; int32_t prob; } div_monstergen_entry_t;
typedef struct { uint32_t count; div_monstergen_entry_t *entries; } div_monstergen_table_t;

typedef struct {
    bool is_bd;
    div_telpstate_table_t telpstates;
    div_quest_log_table_t quest_log;
    div_skill_prop_table_t props;
    div_osiobject_table_t osiobjects;
    div_location_table_t locations;
    div_region_table_t regions;
    div_trap_table_t traps;
    div_itemgen_table_t itemgen;
    div_book_table_t books;
    div_dialogs000_table_t dialogs000;
    div_magic_table_t magic;
    div_bd_skill_table_t bd_skills;
    div_skill_prop_table_t skillprops;
    div_alignment_table_t alignments;
    div_treasure_table_t treasure;
    div_modifier_table_t modifiers;
    div_bf_config_t bf_config;
    div_monstergen_table_t monstergen;
} div_retail_data_t;

div_status_t div_treasure_cmp_parse(const uint8_t *buf, size_t len, div_treasure_table_t *out);
void div_treasure_free(div_treasure_table_t *t);
div_status_t div_modifiers_parse(const char *text, size_t len, div_modifier_table_t *out);
void div_modifiers_free(div_modifier_table_t *t);
div_status_t div_bf_config_parse(const char *text, size_t len, div_bf_config_t *out);
/* Replaces only the dungeon list on success. Initialize out to zero or parse the config first. */
div_status_t div_bf_dgen_parse(const char *text, size_t len, div_bf_config_t *out);
void div_bf_config_free(div_bf_config_t *t);
div_status_t div_monstergen_parse(const char *text, size_t len, div_monstergen_table_t *out);
void div_monstergen_free(div_monstergen_table_t *t);

div_status_t div_magic_cmp_parse(const uint8_t *buf, size_t len, div_magic_table_t *out);
div_status_t div_magic_dat_parse(const char *text, size_t len, div_magic_table_t *out);
void div_magic_free(div_magic_table_t *t);
div_status_t div_bd_skills_parse(const char *text, size_t len, div_bd_skill_table_t *out);
void div_bd_skills_free(div_bd_skill_table_t *t);
div_status_t div_skillprops_parse(const char *text, size_t len, div_skill_prop_table_t *out);
div_status_t div_alignment_parse(const char *text, size_t len, div_alignment_table_t *out);
void div_alignment_free(div_alignment_table_t *t);
div_status_t div_telpstates_parse(const uint8_t *buf, size_t len, div_telpstate_table_t *out);
void div_telpstates_free(div_telpstate_table_t *t);
div_status_t div_quest_log_parse_full(const uint8_t *buf, size_t len, div_quest_log_table_t *out);
void div_quest_log_free(div_quest_log_table_t *t);
div_status_t div_props_parse(const uint8_t *buf, size_t len, div_skill_prop_table_t *out);
void div_props_free(div_skill_prop_table_t *t);
const div_skill_prop_entry_t *div_props_find(const div_skill_prop_table_t *t, const char *name);
div_status_t div_osiobjects_parse(const uint8_t *buf, size_t len, div_osiobject_table_t *out);
void div_osiobjects_free(div_osiobject_table_t *t);
div_status_t div_locations_parse(const uint8_t *buf, size_t len, div_location_table_t *out);
void div_locations_free(div_location_table_t *t);
const div_location_entry_t *div_locations_find(const div_location_table_t *t, const char *name);
div_status_t div_regions_parse(const uint8_t *buf, size_t len, div_region_table_t *out);
void div_regions_free(div_region_table_t *t);
const div_region_entry_t *div_regions_find_at(const div_region_table_t *t, int32_t wx, int32_t wy);
div_status_t div_traps_dat_parse(const char *text, size_t len, div_trap_table_t *out);
void div_traps_free(div_trap_table_t *t);
div_status_t div_itemgen_parse(const char *text, size_t len, div_itemgen_table_t *out);
void div_itemgen_free(div_itemgen_table_t *t);
div_status_t div_books_parse(const char *text, size_t len, div_book_table_t *out);
div_status_t div_books000_parse(const uint8_t *buf, size_t len, div_book_table_t *out);
void div_books_free(div_book_table_t *t);
div_status_t div_dialogs000_parse(const uint8_t *buf, size_t len, div_dialogs000_table_t *out);
void div_dialogs000_free(div_dialogs000_table_t *t);
div_status_t div_retail_data_load(div_retail_data_t *out, const char *data_dir, bool is_bd, uint32_t act_or_map);
void div_retail_data_free(div_retail_data_t *data);

/* --- Retail GFX: ML_FONT_01, Collide.*, roofs.dat/000, automap_*.lzi/lzb --- */

typedef struct {
    uint16_t code;
    uint16_t width;
    uint16_t height;
    uint32_t total_bytes;
    uint32_t px_offset;
    uint32_t file_offset;
} div_ml_glyph_t;

typedef struct {
    uint32_t version;
    uint32_t line_height;
    uint32_t glyph_count;
    uint32_t glyph_offsets[256];
    div_ml_glyph_t glyphs[256];
    uint8_t *raw;
    size_t raw_size;
} div_ml_font_t;

typedef struct {
    uint16_t min_x, max_x, min_y, max_y, width, height;
    uint32_t flag;
} div_collide_entry_t;

typedef struct {
    uint32_t count;
    div_collide_entry_t *entries;
} div_collide_table_t;

typedef struct {
    uint32_t id, flags, width, height, world_x, world_y;
    uint32_t list_id, offset_x, offset_y, world_height, map_id;
} div_roof_entry_t;

typedef struct {
    uint32_t count;
    div_roof_entry_t *entries;
    uint32_t blob_count;
} div_roof_table_t;

typedef struct {
    uint32_t tx, ty, file_off, tlen, tab_end;
    uint16_t tw, th;
    uint16_t min_x, min_y, max_x, max_y; /* Tile-local span bounds, maxima exclusive. */
    bool validated;
} div_roof_tile_desc_t;

typedef struct {
    uint32_t offset, id, flags, width, height, tile_count;
    div_roof_tile_desc_t *tiles;
    uint64_t index_last_used;
    bool indexed, failed;
} div_roof_blob_dir_t;

#define DIV_ROOF_CACHE_MAX_BYTES (16u * 1024u * 1024u)
#define DIV_ROOF_INDEX_CACHE_BYTES (2u * 1024u * 1024u)
#define DIV_ROOF_TILE_CACHE_SLOTS 2304u
#define DIV_ROOF_TILE_CACHE_BYTES (16u * 1024u * 1024u)

typedef struct {
    uint32_t roof_id, tile_idx, tlen;
    uint64_t last_used;
    uint8_t *raw;
    bool used;
} div_roof_tile_slot_t;

typedef struct {
    bool is_bd;
    uint32_t count, file_size;
    void *fp;
    div_roof_blob_dir_t *dir;
    div_roof_tile_slot_t *tile_cache;
    size_t tile_cache_bytes;
    size_t index_cache_bytes;
    uint64_t clock;
} div_roof_stream_t;

typedef struct {
    uint32_t width, height, orig_width, orig_height;
    uint32_t strip_count;
    uint32_t offset_count;
    uint32_t *strip_offsets;
} div_automap_index_t;

typedef struct {
    uint32_t width, height;
    uint16_t *rgb565; /* width * height pixels, ~4 MiB for 1024x2048 */
} div_automap_img_t;

typedef struct {
    int32_t x, y;
    uint32_t flags;
    char text[256];
} div_usernote_entry_t;

typedef struct {
    uint32_t count;
    div_usernote_entry_t *entries;
} div_usernote_table_t;

typedef struct {
    char name[48];
    float r, g, b;
    float radius;
    bool has_power;
} div_light_def_t;

typedef struct {
    uint32_t count;
    div_light_def_t *defs;
} div_light_lib_t;

typedef struct {
    uint32_t width, height; /* 512 x 1024 */
    int8_t *elev;           /* 512 KiB */
} div_height_map_t;

typedef struct {
    div_ml_font_t font;
    div_collide_table_t collide;
    div_collide_table_t collide_world;
    div_collide_table_t collide_extra[13];
    uint32_t collide_loaded_mask;
    div_roof_table_t roofs;
    div_roof_stream_t roof_stream;
    div_automap_index_t automap;
    div_automap_img_t automap_img;
    div_usernote_table_t usernotes;
    div_light_lib_t lights;
    div_height_map_t heightmap;
    bool has_font, has_collide, has_collide_world, has_roofs, has_roof_stream;
    bool has_automap, has_automap_img, has_usernotes, has_lights, has_heightmap;
} div_retail_gfx_t;

div_status_t div_ml_font_parse(const uint8_t *buf, size_t len, div_ml_font_t *out);
void div_ml_font_free(div_ml_font_t *f);
int32_t div_ml_font_measure(const div_ml_font_t *f, const char *text);
div_status_t div_ml_font_draw_rgba(const div_ml_font_t *f, uint8_t *rgba, uint32_t fb_w,
                                   uint32_t fb_h, uint32_t stride, int32_t x, int32_t y,
                                   const char *text, uint32_t rgb);
div_status_t div_collide_parse(const uint8_t *buf, size_t len, div_collide_table_t *out);
bool div_collide_hits_box(const div_collide_table_t *t, uint32_t entry_idx, int32_t px, int32_t py);
void div_collide_free(div_collide_table_t *t);
div_status_t div_roof_dat_parse(const uint8_t *buf, size_t len, div_roof_table_t *out);
void div_roof_table_free(div_roof_table_t *t);
div_status_t div_roof_stream_open(div_roof_stream_t *st, const char *path, bool is_bd);
bool div_roof_stream_get_dims(const div_roof_stream_t *st, uint32_t roof_id, uint32_t *out_w, uint32_t *out_h);
div_status_t div_roof_stream_blit(div_roof_stream_t *st, uint32_t roof_id, uint8_t *fb,
                                  uint32_t fb_w, uint32_t fb_h, size_t stride,
                                  int64_t rx0, int64_t ry0, int64_t cam_x, int64_t cam_y, unsigned alpha,
                                  uint32_t max_w, uint32_t max_h);
div_status_t div_roof_stream_blit_shrouded(div_roof_stream_t *st, uint32_t roof_id, uint8_t *fb,
                                          uint32_t fb_w, uint32_t fb_h, size_t stride,
                                          int64_t rx0, int64_t ry0, int64_t cam_x, int64_t cam_y,
                                          unsigned alpha, uint32_t roof_w, uint32_t roof_h,
                                          const uint8_t *shroud, size_t shroud_len);
div_status_t div_roof_decode_entry_rgba(const uint8_t *buf, size_t sz, bool is_bd,
                                        uint32_t *out_w, uint32_t *out_h, uint8_t **out_rgba);
void div_roof_stream_close(div_roof_stream_t *st);
div_status_t div_automap_parse_pair(const uint8_t *lzi_buf, size_t lzi_len,
                                    const uint8_t *lzb_hdr, size_t lzb_hdr_len,
                                    div_automap_index_t *out);
div_status_t div_automap_decode_rgb565(const div_automap_index_t *idx,
                                       const uint8_t *lzb_buf, size_t lzb_len,
                                       div_automap_img_t *out);
void div_automap_img_free(div_automap_img_t *img);
void div_automap_index_free(div_automap_index_t *idx);
div_status_t div_usernotes_parse(const uint8_t *buf, size_t len, div_usernote_table_t *out);
void div_usernotes_free(div_usernote_table_t *t);
div_status_t div_light_lib_parse(const char *text, size_t len, div_light_lib_t *out);
void div_light_lib_free(div_light_lib_t *lib);
div_status_t div_heightmap_parse(const uint8_t *buf, size_t len, div_height_map_t *out);
void div_heightmap_free(div_height_map_t *hm);
void div_world_scene_set_retail_gfx(div_world_scene_t *scene, div_retail_gfx_t *gfx);
void div_world_scene_set_player_pos(div_world_scene_t *scene, int64_t wx, int64_t wy);
div_status_t div_retail_gfx_load(div_retail_gfx_t *out, const char *data_dir, bool is_bd, uint32_t map_idx);
void div_retail_gfx_free(div_retail_gfx_t *gfx);

/* --- Retail world population (DD1 data.000 V0.935 & BD data.000 V1.0) --- */
typedef struct {
    uint32_t kind;
    uint32_t world_x;
    uint32_t world_y;
    uint32_t max_hp;
    uint32_t level;
    uint32_t osiris_id;
    char unique_name[48];
    char display_name[48];
    char creature_hint[32];
    bool is_hero;
    bool is_dk;
    bool is_merchant;
    bool is_hostile;
} div_retail_agent_t;

typedef struct {
    uint32_t id;
    char name[32];
} div_retail_osiris_name_t;

typedef struct {
    char name[48];
    uint32_t kind;
    int32_t value;
    int32_t qty;
} div_retail_item_rec_t;

typedef struct {
    bool is_bd;
    uint32_t agent_count;
    div_retail_agent_t *agents;
    uint32_t osiris_name_count;
    div_retail_osiris_name_t *osiris_names;
    uint32_t osiris_obj_count;
    div_osiobject_entry_t *osiris_objs;
    uint32_t item_count;
    div_retail_item_rec_t *items;
    bool has_hero;
    uint32_t hero_x;
    uint32_t hero_y;
    uint32_t hero_level;
    uint32_t hero_hp;
    uint32_t hero_max_hp;
    uint32_t hero_mp;
    uint32_t hero_max_mp;
    uint32_t hero_gold;
} div_retail_world_pop_t;

div_status_t div_retail_world_pop_parse_data000(const uint8_t *buf, size_t len,
                                                bool is_bd, div_retail_world_pop_t *out);
div_status_t div_retail_world_pop_parse_items000(const uint8_t *buf, size_t len,
                                                 div_retail_world_pop_t *out);
div_status_t div_retail_world_pop_load(div_retail_world_pop_t *out, const char *data_dir,
                                       bool is_bd, uint32_t act_or_map, const char *save_dir);
const char *div_retail_world_pop_find_osiris_name(const div_retail_world_pop_t *pop, uint32_t obj_id);
const char *div_bd_creature_dir_for_name(const char *name);
void div_retail_world_pop_free(div_retail_world_pop_t *pop);
void div_world_scene_reveal_shroud(div_world_scene_t *scene, int64_t wx, int64_t wy, int32_t radius_tiles);
void div_world_scene_reset_shroud(div_world_scene_t *scene);
const uint8_t *div_world_scene_get_shroud(const div_world_scene_t *scene, size_t *out_len);
bool div_world_scene_set_shroud(div_world_scene_t *scene, const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif
