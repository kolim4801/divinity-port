#ifndef DIVINITY_VFS_H
#define DIVINITY_VFS_H

#include "divinity/abi.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_VFS_MAX_LAYERS 16
#define DIV_VFS_MAX_PATH 512
#define DIV_VFS_MAX_CONFLICTS 256
#define DIV_VFS_MAX_LABEL 64

typedef struct {
    char root[DIV_VFS_MAX_PATH];
    char label[DIV_VFS_MAX_LABEL];
    int32_t priority;
    bool is_mod;
} div_vfs_layer_t;

typedef struct {
    char relpath[DIV_VFS_MAX_PATH];
    char winner_label[DIV_VFS_MAX_LABEL];
    char overridden_label[DIV_VFS_MAX_LABEL];
    int32_t winner_priority;
    int32_t overridden_priority;
    size_t winner_layer_index;
    size_t overridden_layer_index;
} div_vfs_conflict_t;

typedef struct {
    div_vfs_layer_t layers[DIV_VFS_MAX_LAYERS];
    size_t layer_count;
    div_vfs_conflict_t conflicts[DIV_VFS_MAX_CONFLICTS];
    size_t conflict_count;
    size_t total_conflict_count;
    uint32_t layer_conflicts_won[DIV_VFS_MAX_LAYERS];
    uint32_t layer_conflicts_lost[DIV_VFS_MAX_LAYERS];
} div_vfs_t;

void div_vfs_init(div_vfs_t *vfs);
int32_t div_vfs_mount(div_vfs_t *vfs, const char *root_path,
                      const char *label, int32_t priority, bool is_mod);
int32_t div_vfs_unmount(div_vfs_t *vfs, const char *label);
int32_t div_vfs_resolve(const div_vfs_t *vfs, const char *rel_path,
                        char *out_abs_path, size_t out_cap,
                        char *out_layer_label, size_t label_cap);
int32_t div_vfs_read_file(const div_vfs_t *vfs, const char *rel_path,
                          uint8_t *out_buf, size_t max_bytes, size_t *out_size);
bool div_vfs_exists(const div_vfs_t *vfs, const char *rel_path);
size_t div_vfs_conflict_count(const div_vfs_t *vfs);
int32_t div_vfs_get_conflict(const div_vfs_t *vfs, size_t index,
                             div_vfs_conflict_t *out_conflict);
int32_t div_vfs_digest(const div_vfs_t *vfs, div_sha256_t *out_digest);

#ifdef DIV_VFS_INTERNAL
/* Shared filesystem operations for the C VFS and setup implementations. */
typedef enum {
    DIV_FS_MISSING, DIV_FS_FILE, DIV_FS_DIR, DIV_FS_LINK, DIV_FS_OTHER, DIV_FS_ERROR
} div_fs_kind_t;

typedef int32_t (*div_fs_visit_t)(const char *name, void *context);

int32_t div_path_normalize(const char *path, size_t len, char *out, bool fold_case);
int32_t div_path_join(const char *parent, const char *name, char *out);
int32_t div_path_canonical(const char *path, char *out);
bool div_path_inside(const char *root, const char *path);
/* A missing relative file returns DIV_OK with an empty output path. */
int32_t div_path_find(const char *root, const char *relative, char *out);
div_fs_kind_t div_fs_kind(const char *path);
int32_t div_fs_list(const char *path, div_fs_visit_t visit, void *context);
#endif

#ifdef __cplusplus
}
#endif

#endif
