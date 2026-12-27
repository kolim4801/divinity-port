#ifndef DIVINITY_SETUP_H
#define DIVINITY_SETUP_H

#include "divinity/abi.h"
#include "divinity/vfs.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    div_sha256_t sha256;
    uint64_t size;
    char relpath[DIV_VFS_MAX_PATH];
} div_manifest_entry_t;

typedef struct {
    div_manifest_entry_t *entries;
    size_t count;
} div_manifest_t;

typedef struct {
    size_t checked;
    size_t valid;
    size_t missing;
    size_t mismatched;
    size_t copied;
    size_t repaired;
    size_t skipped;
    uint64_t total_bytes;
    char message[256];
} div_setup_report_t;

/* Parse into a fresh output object. Release a successful result with free. */
int32_t div_manifest_parse_file(const char *path, div_manifest_t *out_manifest);
int32_t div_manifest_parse_string(const char *text, div_manifest_t *out_manifest);
void div_manifest_free(div_manifest_t *manifest);

int32_t div_setup_preflight_space(const char *target_dir, uint64_t required_bytes);
int32_t div_setup_verify_manifest(const char *source_dir, const char *manifest_path,
                                  bool require_all, div_setup_report_t *out_report);
int32_t div_setup_stage_copy(const char *source_dir, const char *target_dir,
                             const char *manifest_path, bool repair_mode,
                             div_setup_report_t *out_report);
int32_t div_setup_verify_optional_extras(const char *source_dir,
                                         const char *manifest_path,
                                         div_setup_report_t *out_report);

#ifdef __cplusplus
}
#endif

#endif
