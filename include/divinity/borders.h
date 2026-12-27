#ifndef DIVINITY_BORDERS_H
#define DIVINITY_BORDERS_H

#include "divinity/abi.h"
#include "divinity/render.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_BORDER_MAX_BUTTONS 12u
#define DIV_UI_WINDOW_STACK_MAX 16u

#define DIV_PAD_BTN_A (UINT32_C(1) << 0)
#define DIV_PAD_BTN_B (UINT32_C(1) << 1)
#define DIV_PAD_BTN_X (UINT32_C(1) << 2)
#define DIV_PAD_BTN_Y (UINT32_C(1) << 3)
#define DIV_PAD_BTN_LB (UINT32_C(1) << 4)
#define DIV_PAD_BTN_RB (UINT32_C(1) << 5)
#define DIV_PAD_BTN_START (UINT32_C(1) << 6)
#define DIV_PAD_BTN_SELECT (UINT32_C(1) << 7)
#define DIV_PAD_BTN_LT (UINT32_C(1) << 8)
#define DIV_PAD_BTN_RT (UINT32_C(1) << 9)
#define DIV_PAD_BTN_DUP (UINT32_C(1) << 10)
#define DIV_PAD_BTN_DDOWN (UINT32_C(1) << 11)
#define DIV_PAD_BTN_DLEFT (UINT32_C(1) << 12)
#define DIV_PAD_BTN_DRIGHT (UINT32_C(1) << 13)

typedef uint32_t div_aspect_mode_t;
enum {
    DIV_ASPECT_WIDESCREEN = 0,
    DIV_ASPECT_4_3_BORDERS = 1
};

typedef uint32_t div_border_mode_t;
enum {
    DIV_BORDERS_TOUCH = 0,
    DIV_BORDERS_CONTROLLER = 1,
    DIV_BORDERS_ART = 2,
    DIV_BORDERS_OFF = 3
};

typedef uint32_t div_border_context_t;
enum {
    DIV_BORDER_CTX_GAMEPLAY = 0,
    DIV_BORDER_CTX_MODAL = 1,
    DIV_BORDER_CTX_CUTSCENE = 2,
    DIV_BORDER_CTX_FRONTEND = 3
};

typedef uint32_t div_display_region_t;
enum {
    DIV_REGION_NONE = 0,
    DIV_REGION_LEFT = 1,
    DIV_REGION_GAME = 2,
    DIV_REGION_RIGHT = 3
};

typedef uint32_t div_border_action_t;
enum {
    DIV_BORDER_ACT_NONE = 0,
    DIV_BORDER_ACT_TOGGLE_PAUSE,
    DIV_BORDER_ACT_LOOT_ALL,
    DIV_BORDER_ACT_PYRAMID_WARP,
    DIV_BORDER_ACT_TOGGLE_HD2D,
    DIV_BORDER_ACT_TOGGLE_RADIAL,
    DIV_BORDER_ACT_OPEN_INVENTORY,
    DIV_BORDER_ACT_OPEN_JOURNAL,
    DIV_BORDER_ACT_QUICKSAVE,
    DIV_BORDER_ACT_ZOOM_IN,
    DIV_BORDER_ACT_ZOOM_OUT,
    DIV_BORDER_ACT_PHOTO_MODE,
    DIV_BORDER_ACT_ESC_CLOSE,
    DIV_BORDER_ACT_NEXT_TAB,
    DIV_BORDER_ACT_SCROLL_UP,
    DIV_BORDER_ACT_SCROLL_DOWN,
    DIV_BORDER_ACT_SKIP_CUTSCENE,
    DIV_BORDER_ACT_TOGGLE_MUTE,
    DIV_BORDER_ACT_CYCLE_BORDERS,
    DIV_BORDER_ACT_CYCLE_ASPECT
};

typedef struct {
    int32_t x, y, w, h;
} div_rect_t;

typedef struct {
    uint32_t win_w, win_h;
    div_aspect_mode_t aspect;
    div_border_mode_t borders;
    div_rect_t game, left, right;
    bool borders_visible;
} div_display_layout_t;

typedef struct {
    /* Coordinates are local to the pillar: [0, pillar_w) x [0, win_h). */
    int32_t x, y, w, h;
    div_border_action_t action;
    char label[16];
    char badge[12];
    bool lit;
    bool focused;
} div_border_button_t;

typedef struct {
    div_border_mode_t mode;
    div_border_context_t ctx;
    div_border_button_t left_buttons[DIV_BORDER_MAX_BUTTONS];
    uint32_t left_count;
    div_border_button_t right_buttons[DIV_BORDER_MAX_BUTTONS];
    uint32_t right_count;
    bool has_stick;
    int32_t stick_cx, stick_cy, stick_r;
    bool stick_active;
    uint64_t stick_touch_id;
    float stick_dx, stick_dy, stick_nx, stick_ny;
    bool pressed_active;
    bool stick_is_mouse, pressed_is_mouse;
    uint64_t pressed_touch_id;
    int32_t pressed_side, pressed_idx; /* side: 0 = left, 1 = right */
    int32_t focus_side, focus_idx; /* side: 0 = left, 1 = right */
    bool paused, hd2d_active, muted;
    uint32_t win_w, win_h, pillar_w;
} div_side_borders_t;

typedef struct {
    uint32_t ids[DIV_UI_WINDOW_STACK_MAX];
    uint32_t depth;
} div_ui_window_stack_t;

void div_ui_window_init(div_ui_window_stack_t *stack);
div_status_t div_ui_window_push(div_ui_window_stack_t *stack, uint32_t window_id);
div_status_t div_ui_window_pop(div_ui_window_stack_t *stack, uint32_t *out_id);
bool div_ui_window_handle_esc(div_ui_window_stack_t *stack, bool esc_closes_enabled,
                              uint32_t *out_closed_id);
/* pan_speed_pct is clamped to 50..300. */
void div_camera_apply_pan(div_camera_t *cam, float dx, float dy, float dt,
                          uint32_t pan_speed_pct);
div_status_t div_display_layout_compute(uint32_t win_w, uint32_t win_h,
                                         div_aspect_mode_t aspect, div_border_mode_t borders,
                                         div_display_layout_t *out);
void div_side_borders_init(div_side_borders_t *sb);
div_status_t div_side_borders_update(div_side_borders_t *sb, const div_display_layout_t *layout,
                                      div_border_context_t ctx);
div_status_t div_side_borders_compose(const div_side_borders_t *sb, div_framebuffer_t *full_fb,
                                       const div_framebuffer_t *game_fb,
                                       const div_display_layout_t *layout);
/* lx and ly are local to region. */
div_status_t div_side_borders_pointer_mouse(div_side_borders_t *sb, div_display_region_t region,
                                             float lx, float ly, bool down, bool up,
                                             div_border_action_t *out_action,
                                             bool *out_stick_changed);
/* lx and ly are local to region; phase is 0 = down, 1 = move, 2 = up. */
div_status_t div_side_borders_pointer_touch(div_side_borders_t *sb, uint64_t touch_id,
                                             div_display_region_t region, float lx, float ly,
                                             uint32_t phase, div_border_action_t *out_action,
                                             bool *out_stick_changed);
div_status_t div_side_borders_controller_input(div_side_borders_t *sb, uint32_t prev_buttons,
                                                 uint32_t curr_buttons, int32_t nav_dir,
                                                 div_border_action_t *out_action);
void div_side_borders_cancel(div_side_borders_t *sb, bool *out_stick_changed);

#ifdef __cplusplus
}
#endif

#endif
