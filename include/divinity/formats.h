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

#ifdef __cplusplus
}
#endif

#endif
