#ifndef DIVINITY_EDITOR_H
#define DIVINITY_EDITOR_H

#include "divinity/abi.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_EDITOR_PATH_MAX 512u
#define DIV_EDITOR_ID_MAX 64u
#define DIV_EDITOR_TEXT_MAX 256u
#define DIV_EDITOR_MAX_DELTAS 256u

typedef uint32_t div_editor_delta_kind_t;
enum { DIV_EDITOR_DELTA_WORLD = 0, DIV_EDITOR_DELTA_DIALOGUE = 1 };
typedef struct {
    div_editor_delta_kind_t kind;
    char id[DIV_EDITOR_ID_MAX]; /* Stable caller-authored ID. */
    int32_t x, y;
    uint32_t flags;
    char text[DIV_EDITOR_TEXT_MAX]; /* Original authored text or note. */
} div_editor_delta_t;
typedef struct {
    char workspace_dir[DIV_EDITOR_PATH_MAX];
    char game_root[DIV_EDITOR_PATH_MAX]; /* Read-only protected root; empty if unset. */
    bool initialized;
    uint32_t delta_count;
    div_editor_delta_t deltas[DIV_EDITOR_MAX_DELTAS];
} div_editor_workspace_t;

/* Rejects empty paths, traversal, symlinks, and overlap with game_root. */
div_status_t div_editor_validate_path(const char *workspace_dir, const char *game_root);
div_status_t div_editor_init(div_editor_workspace_t *ws, const char *workspace_dir, const char *game_root);
div_status_t div_editor_add_world_delta(div_editor_workspace_t *ws, const char *id, int32_t x, int32_t y, uint32_t flags, const char *note);
div_status_t div_editor_add_dialogue_delta(div_editor_workspace_t *ws, const char *id, uint32_t flags, const char *text);
/* Produces deterministic JSON. */
div_status_t div_editor_serialize_json(const div_editor_workspace_t *ws, char *out_buf, size_t out_cap, size_t *out_len);
div_status_t div_editor_load_json(div_editor_workspace_t *ws, const char *json, size_t len);
/* Rejects separators, traversal, symlinks, and overlap with game_root. */
div_status_t div_editor_save_overlay(const div_editor_workspace_t *ws, const char *filename);
div_status_t div_editor_load_overlay(div_editor_workspace_t *ws, const char *filename);
/* Exports authored deltas to exports/ or a validated relative workspace path. */
div_status_t div_editor_export_deltas(const div_editor_workspace_t *ws, const char *export_filename);

#ifdef __cplusplus
}
#endif

#endif
