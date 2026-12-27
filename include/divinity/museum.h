#ifndef DIVINITY_MUSEUM_H
#define DIVINITY_MUSEUM_H

#include "divinity/abi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_LMK_SAVE_NAMESPACE "lmk_museum"
#define DIV_LMK_MAX_PATH 512u
#define DIV_LMK_MAX_DEPTH 8u
#define DIV_LMK_MAX_FILES 16384u

typedef struct {
    div_campaign_id_t campaign_id;
    char save_namespace[32];
    bool isolated_saves;
    bool read_only_source;
} div_lmk_museum_descriptor_t;

typedef struct {
    uint32_t count;
    uint32_t valid;
    uint32_t invalid;
    uint64_t total_bytes;
} div_lmk_bucket_stats_t;

typedef struct {
    div_lmk_museum_descriptor_t descriptor;
    char root[DIV_LMK_MAX_PATH];
    uint32_t dirs_scanned;
    uint32_t files_scanned;
    bool truncated;
    bool has_apacked_pair;
    div_lmk_bucket_stats_t apackedb;
    div_lmk_bucket_stats_t apackedi;
    div_lmk_bucket_stats_t tga;
    div_lmk_bucket_stats_t wav;
    div_lmk_bucket_stats_t data000;
    div_lmk_bucket_stats_t dia;
    div_lmk_bucket_stats_t fnt;
    div_lmk_bucket_stats_t other;
    char summary[256];
} div_lmk_museum_report_t;

void div_lmk_museum_init_descriptor(div_lmk_museum_descriptor_t *out);
div_status_t div_lmk_museum_probe(const char *root, div_lmk_museum_report_t *out);
div_status_t div_lmk_museum_format_report(const div_lmk_museum_report_t *report,
                                          char *out_buf, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif
