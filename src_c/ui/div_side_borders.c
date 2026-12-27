#include "divinity/borders.h"
#include "divinity/ui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>

void div_ui_window_init(div_ui_window_stack_t *s) { if (s) memset(s, 0, sizeof(*s)); }
div_status_t div_ui_window_push(div_ui_window_stack_t *s, uint32_t id) {
    if (!s) return DIV_ERR_INVALID;
    if (s->depth >= DIV_UI_WINDOW_STACK_MAX) return DIV_ERR_BOUNDS;
    s->ids[s->depth++] = id; return DIV_OK;
}
div_status_t div_ui_window_pop(div_ui_window_stack_t *s, uint32_t *id) {
    if (!s) return DIV_ERR_INVALID;
    if (!s->depth || s->depth > DIV_UI_WINDOW_STACK_MAX) return DIV_ERR_BOUNDS;
    uint32_t v = s->ids[--s->depth]; if (id) *id = v; return DIV_OK;
}
bool div_ui_window_handle_esc(div_ui_window_stack_t *s, bool enabled, uint32_t *id) {
    return enabled && div_ui_window_pop(s, id) == DIV_OK;
}
void div_camera_apply_pan(div_camera_t *c, float dx, float dy, float dt, uint32_t pct) {
    if (!c || !isfinite(dx) || !isfinite(dy) || !isfinite(dt) || dt <= 0 ||
        !isfinite(c->x) || !isfinite(c->y) || !isfinite(c->photo_offset_x) || !isfinite(c->photo_offset_y)) return;
    if (pct < 50) pct = 50;
    if (pct > 300) pct = 300;
    float *x = c->photo_mode ? &c->photo_offset_x : &c->x;
    float *y = c->photo_mode ? &c->photo_offset_y : &c->y;
    float factor = dt * ((float)pct / 100.0f), nx = *x + dx * factor, ny = *y + dy * factor;
    if (isfinite(nx) && isfinite(ny)) { *x = nx; *y = ny; }
}
div_status_t div_display_layout_compute(uint32_t w, uint32_t h, div_aspect_mode_t a, div_border_mode_t b, div_display_layout_t *o) {
    if (!o || w > INT32_MAX || h > INT32_MAX) return DIV_ERR_INVALID;
    memset(o, 0, sizeof(*o)); o->win_w = w; o->win_h = h; o->aspect = a; o->borders = b;
    o->game = (div_rect_t){0, 0, (int32_t)w, (int32_t)h};
    uint64_t gw = (uint64_t)h * 4u / 3u;
    if (a == DIV_ASPECT_4_3_BORDERS && gw < w && w - gw >= 2u) {
        uint32_t l = (w - (uint32_t)gw) / 2u, r = w - (uint32_t)gw - l;
        o->left = (div_rect_t){0, 0, (int32_t)l, (int32_t)h};
        o->game = (div_rect_t){(int32_t)l, 0, (int32_t)gw, (int32_t)h};
        o->right = (div_rect_t){(int32_t)(l + gw), 0, (int32_t)r, (int32_t)h}; o->borders_visible = true;
    } return DIV_OK;
}
void div_side_borders_init(div_side_borders_t *s) { if (s) { memset(s, 0, sizeof(*s)); s->hd2d_active = true; } }
void div_side_borders_cancel(div_side_borders_t *s, bool *changed) {
    if (changed) *changed = s && s->stick_active;
    if (!s) return;
    s->stick_active = false; s->pressed_active = false; s->stick_dx = s->stick_dy = s->stick_nx = s->stick_ny = 0;
}
typedef struct { const char *label, *badge; div_border_action_t action; } button_def;
static const button_def gameplay_l[] = {{"LOOT ALL","LB+X",DIV_BORDER_ACT_LOOT_ALL},{"RADIAL","LB+A",DIV_BORDER_ACT_TOGGLE_RADIAL},{"INV","D-UP",DIV_BORDER_ACT_OPEN_INVENTORY},{"JOURNAL","SEL",DIV_BORDER_ACT_OPEN_JOURNAL},{"SAVE","D-DN",DIV_BORDER_ACT_QUICKSAVE}};
static const button_def gameplay_r[] = {{"PAUSE","START",DIV_BORDER_ACT_TOGGLE_PAUSE},{"PYRAMID","LB+Y",DIV_BORDER_ACT_PYRAMID_WARP},{"HD-2D","LB+B",DIV_BORDER_ACT_TOGGLE_HD2D},{"ZOOM +","RT",DIV_BORDER_ACT_ZOOM_IN},{"ZOOM -","LT",DIV_BORDER_ACT_ZOOM_OUT},{"PHOTO","RB",DIV_BORDER_ACT_PHOTO_MODE},{"MUTE","D-L",DIV_BORDER_ACT_TOGGLE_MUTE},{"MODE","D-R",DIV_BORDER_ACT_CYCLE_BORDERS}};
static const button_def modal_l[] = {{"CLOSE","B",DIV_BORDER_ACT_ESC_CLOSE},{"TAB","RB",DIV_BORDER_ACT_NEXT_TAB}};
static const button_def modal_r[] = {{"UP","LT",DIV_BORDER_ACT_SCROLL_UP},{"DOWN","RT",DIV_BORDER_ACT_SCROLL_DOWN}};
static const button_def cut_l[] = {{"SKIP","A",DIV_BORDER_ACT_SKIP_CUTSCENE}};
static const button_def cut_r[] = {{"MUTE","Y",DIV_BORDER_ACT_TOGGLE_MUTE},{"MODE","SEL",DIV_BORDER_ACT_CYCLE_BORDERS}};
static const button_def front_l[] = {{"HD-2D","LB+B",DIV_BORDER_ACT_TOGGLE_HD2D},{"ASPECT","RB",DIV_BORDER_ACT_CYCLE_ASPECT}};
static const button_def front_r[] = {{"MODE","SEL",DIV_BORDER_ACT_CYCLE_BORDERS},{"MUTE","Y",DIV_BORDER_ACT_TOGGLE_MUTE}};
static void make_buttons(div_side_borders_t *s, div_border_button_t *b, const button_def *d, uint32_t n, int32_t w, int32_t h) {
    int32_t margin = w / 12; if (margin > 12) margin = 12;
    int32_t gap = h / 100; if (gap > 8) gap = 8;
    int32_t pad = h / 40; if (pad > 20) pad = 20;
    int32_t available = h - 2 * pad - gap * ((int32_t)n - 1);
    if (available < (int32_t)n) { pad = 0; gap = 0; available = h; }
    int32_t bh = available / (int32_t)n; if (bh > 56) bh = 56;
    int32_t total_h = (int32_t)n * bh + ((int32_t)n - 1) * gap;
    int32_t start_y = total_h < h ? (h - total_h) / 2 : 0;
    for (uint32_t i = 0; i < n; ++i) {
        b[i].x = margin; b[i].y = start_y + (int32_t)i * (bh + gap);
        if (w > 2 * margin) b[i].w = w - 2 * margin; else b[i].w = w;
        b[i].h = bh;
        b[i].action = d[i].action; (void)snprintf(b[i].label, sizeof(b[i].label), "%s", d[i].label); (void)snprintf(b[i].badge, sizeof(b[i].badge), "%s", d[i].badge);
        b[i].lit = (d[i].action == DIV_BORDER_ACT_TOGGLE_PAUSE && s->paused) || (d[i].action == DIV_BORDER_ACT_TOGGLE_HD2D && s->hd2d_active) || (d[i].action == DIV_BORDER_ACT_TOGGLE_MUTE && s->muted);
    }
}
div_status_t div_side_borders_update(div_side_borders_t *s, const div_display_layout_t *l, div_border_context_t ctx) {
    if (!s || !l || l->win_h > INT32_MAX || l->left.w < 0 || l->right.w < 0) return DIV_ERR_INVALID;
    if (ctx != s->ctx) div_side_borders_cancel(s, NULL);
    s->mode = l->borders; s->ctx = ctx; s->win_w = l->win_w; s->win_h = l->win_h; s->pillar_w = (uint32_t)l->left.w;
    s->left_count = s->right_count = 0; s->has_stick = false;
    memset(s->left_buttons, 0, sizeof(s->left_buttons)); memset(s->right_buttons, 0, sizeof(s->right_buttons));
    if (!l->borders_visible || s->mode == DIV_BORDERS_ART || s->mode == DIV_BORDERS_OFF) { div_side_borders_cancel(s, NULL); return DIV_OK; }
    const button_def *a, *b; uint32_t na, nb;
    switch (ctx) {
    case DIV_BORDER_CTX_GAMEPLAY: a = gameplay_l; b = gameplay_r; na = 5; nb = 8; break;
    case DIV_BORDER_CTX_MODAL: a = modal_l; b = modal_r; na = nb = 2; break;
    case DIV_BORDER_CTX_CUTSCENE: a = cut_l; b = cut_r; na = 1; nb = 2; break;
    case DIV_BORDER_CTX_FRONTEND: a = front_l; b = front_r; na = nb = 2; break;
    default: div_side_borders_cancel(s, NULL); return DIV_ERR_INVALID;
    }
    int32_t h = (int32_t)l->win_h, lw = l->left.w, rw = l->right.w;
    if (lw > 0 && h >= (int32_t)na) s->left_count = na;
    if (rw > 0 && h >= (int32_t)nb) s->right_count = nb;
    int32_t left_h = h;
    if (ctx == DIV_BORDER_CTX_GAMEPLAY && s->mode == DIV_BORDERS_TOUCH && s->left_count) {
        int32_t r = (int32_t)((double)lw * 0.34); if (r < 20) r = 20; if (r > 64) r = 64;
        int32_t min_btn_h = 1;
        int32_t button_gap = h / 100; if (button_gap > 8) button_gap = 8;
        int32_t button_pad = h / 40; if (button_pad > 20) button_pad = 20;
        int32_t max_r = (h - (int32_t)na * min_btn_h - button_gap * ((int32_t)na - 1) - 2 * button_pad - 8) / 2;
        if (max_r < 0) max_r = 0;
        if (r > max_r) r = max_r;
        if (lw >= 2*r && h >= 2*r + (int32_t)na * min_btn_h + button_gap * ((int32_t)na - 1) + 2 * button_pad + 8) {
            s->has_stick = true; s->stick_r = r; s->stick_cx = lw / 2; s->stick_cy = h >= 2*r + (int32_t)na + 26 ? h - r - 18 : h - r; left_h = s->stick_cy - r - 8; if (left_h < 0) left_h = 0;
        }
    }
    if (s->stick_r < 1) { s->has_stick = false; s->stick_r = 0; }
    if (s->left_count) make_buttons(s, s->left_buttons, a, na, lw, left_h);
    if (s->right_count) make_buttons(s, s->right_buttons, b, nb, rw, h);
    if (!s->has_stick && s->stick_active) { s->stick_active = false; s->stick_dx = s->stick_dy = s->stick_nx = s->stick_ny = 0; }
    if (s->pressed_active && (s->pressed_side < 0 || s->pressed_side > 1 || s->pressed_idx < 0 || (uint32_t)s->pressed_idx >= (s->pressed_side ? s->right_count : s->left_count))) s->pressed_active = false;
    if (s->focus_side < 0 || s->focus_side > 1 || !(s->focus_side ? s->right_count : s->left_count)) s->focus_side = s->left_count ? 0 : 1;
    uint32_t count = s->focus_side ? s->right_count : s->left_count;
    if (s->focus_idx < 0 || (uint32_t)s->focus_idx >= count) s->focus_idx = 0;
    if (count && s->mode == DIV_BORDERS_CONTROLLER) (s->focus_side ? s->right_buttons : s->left_buttons)[s->focus_idx].focused = true;
    return DIV_OK;
}
static bool hit(const div_border_button_t *b, float x, float y) { return x >= b->x && y >= b->y && x < (double)b->x + b->w && y < (double)b->y + b->h; }
static void stick_move(div_side_borders_t *s, float x, float y) {
    const double dz = 0.15;
    double dx = (double)x - s->stick_cx, dy = (double)y - s->stick_cy, len = hypot(dx, dy);
    if (len > s->stick_r && len > 0) { dx *= s->stick_r / len; dy *= s->stick_r / len; len = s->stick_r; }
    s->stick_dx = (float)dx; s->stick_dy = (float)dy;
    double nlen = s->stick_r > 0 ? len / s->stick_r : 0.0;
    if (nlen < dz || len <= 0.0) {
        s->stick_nx = 0.0f; s->stick_ny = 0.0f;
    } else {
        double scaled = (nlen - dz) / (1.0 - dz);
        if (scaled > 1.0) scaled = 1.0;
        s->stick_nx = (float)((dx / len) * scaled);
        s->stick_ny = (float)((dy / len) * scaled);
    }
}
static div_status_t pointer_input(div_side_borders_t *s, bool is_mouse, uint64_t id,
                                  div_display_region_t region, float x, float y,
                                  uint32_t phase, div_border_action_t *out, bool *changed) {
    if (out) *out = DIV_BORDER_ACT_NONE;
    if (changed) *changed = false;
    if (!s || !isfinite(x) || !isfinite(y) || phase > 2) return DIV_ERR_INVALID;
    bool owns_stick = s->stick_active && s->stick_is_mouse == is_mouse && s->stick_touch_id == id;
    if (phase == 0) {
        if (s->has_stick && !s->stick_active && region == DIV_REGION_LEFT && hypot((double)x-s->stick_cx, (double)y-s->stick_cy) <= s->stick_r) {
            s->stick_active = true;
            s->stick_is_mouse = is_mouse;
            s->stick_touch_id = id;
            stick_move(s, x, y);
            if (changed) *changed = true;
            return DIV_OK;
        }
        if (!s->pressed_active && !owns_stick && (region == DIV_REGION_LEFT || region == DIV_REGION_RIGHT)) {
            int side = region == DIV_REGION_RIGHT; div_border_button_t *b = side ? s->right_buttons : s->left_buttons; uint32_t n = side ? s->right_count : s->left_count;
            if (n > DIV_BORDER_MAX_BUTTONS) n = DIV_BORDER_MAX_BUTTONS;
            for (uint32_t i = 0; i < n; ++i) {
                if (!hit(&b[i], x, y)) continue;
                s->pressed_active = true;
                s->pressed_is_mouse = is_mouse;
                s->pressed_touch_id = id;
                s->pressed_side = side;
                s->pressed_idx = (int32_t)i;
                break;
            }
        }
    } else {
        if (owns_stick) {
            if (phase == 2) { s->stick_active = false; s->stick_dx = s->stick_dy = s->stick_nx = s->stick_ny = 0; } else stick_move(s,x,y);
            if (changed) *changed = true;
        }
        if (phase == 2 && s->pressed_active && s->pressed_is_mouse == is_mouse && s->pressed_touch_id == id) {
            int side = s->pressed_side, idx = s->pressed_idx; uint32_t n = side == 1 ? s->right_count : s->left_count;
            if ((side == 0 || side == 1) && idx >= 0 && (uint32_t)idx < n && (uint32_t)idx < DIV_BORDER_MAX_BUTTONS && region == (side ? DIV_REGION_RIGHT : DIV_REGION_LEFT)) {
                div_border_button_t *b = side ? s->right_buttons : s->left_buttons; if (hit(&b[idx],x,y) && out) *out = b[idx].action;
            } s->pressed_active = false;
        }
    } return DIV_OK;
}
div_status_t div_side_borders_pointer_touch(div_side_borders_t *s, uint64_t id, div_display_region_t region, float x, float y, uint32_t phase, div_border_action_t *out, bool *changed) {
    return pointer_input(s, false, id, region, x, y, phase, out, changed);
}
div_status_t div_side_borders_pointer_mouse(div_side_borders_t *s, div_display_region_t r, float x, float y, bool down, bool up, div_border_action_t *a, bool *c) {
    return pointer_input(s, true, 0, r, x, y, up ? 2u : down ? 0u : 1u, a, c);
}
div_status_t div_side_borders_controller_input(div_side_borders_t *s, uint32_t prev, uint32_t curr, int32_t nav, div_border_action_t *out) {
    if (out) *out = DIV_BORDER_ACT_NONE;
    if (!s) return DIV_ERR_INVALID;
    uint32_t l = s->left_count > DIV_BORDER_MAX_BUTTONS ? DIV_BORDER_MAX_BUTTONS : s->left_count, r = s->right_count > DIV_BORDER_MAX_BUTTONS ? DIV_BORDER_MAX_BUTTONS : s->right_count, n = l+r;
    if (n) {
        uint32_t pos = s->focus_side == 1 && s->focus_idx >= 0 && (uint32_t)s->focus_idx < r ? l+(uint32_t)s->focus_idx : s->focus_side == 0 && s->focus_idx >= 0 && (uint32_t)s->focus_idx < l ? (uint32_t)s->focus_idx : 0;
        if (nav > 0) pos = (pos+1)%n;
        else if (nav < 0) pos = (pos+n-1)%n;
        s->focus_side = pos >= l; s->focus_idx = (int32_t)(pos >= l ? pos-l : pos);
        for (uint32_t i=0;i<l;i++) s->left_buttons[i].focused = s->mode == DIV_BORDERS_CONTROLLER && pos == i;
        for (uint32_t i=0;i<r;i++) s->right_buttons[i].focused = s->mode == DIV_BORDERS_CONTROLLER && pos == l+i;
    }
    uint32_t edge = curr & ~prev; div_border_action_t action = DIV_BORDER_ACT_NONE;
    if (s->ctx == DIV_BORDER_CTX_MODAL) {
        if (edge & DIV_PAD_BTN_B) action = DIV_BORDER_ACT_ESC_CLOSE;
        else if (edge & DIV_PAD_BTN_RB) action = DIV_BORDER_ACT_NEXT_TAB;
        else if (edge & DIV_PAD_BTN_LT) action = DIV_BORDER_ACT_SCROLL_UP;
        else if (edge & DIV_PAD_BTN_RT) action = DIV_BORDER_ACT_SCROLL_DOWN;
        else if ((edge & DIV_PAD_BTN_A) && s->mode == DIV_BORDERS_CONTROLLER && n) action = (s->focus_side ? s->right_buttons : s->left_buttons)[s->focus_idx].action;
    } else if (s->ctx == DIV_BORDER_CTX_CUTSCENE) {
        if ((edge & DIV_PAD_BTN_A) && s->mode == DIV_BORDERS_CONTROLLER && n) action = (s->focus_side ? s->right_buttons : s->left_buttons)[s->focus_idx].action;
        else if ((edge & DIV_PAD_BTN_A) && s->mode != DIV_BORDERS_CONTROLLER) action = DIV_BORDER_ACT_SKIP_CUTSCENE;
        else if (edge & DIV_PAD_BTN_Y) action = DIV_BORDER_ACT_TOGGLE_MUTE;
        else if (edge & DIV_PAD_BTN_SELECT) action = DIV_BORDER_ACT_CYCLE_BORDERS;
    } else if (s->ctx == DIV_BORDER_CTX_FRONTEND) {
        if ((curr & DIV_PAD_BTN_LB) && (edge & DIV_PAD_BTN_B)) action = DIV_BORDER_ACT_TOGGLE_HD2D;
        else if (edge & DIV_PAD_BTN_RB) action = DIV_BORDER_ACT_CYCLE_ASPECT;
        else if (edge & DIV_PAD_BTN_Y) action = DIV_BORDER_ACT_TOGGLE_MUTE;
        else if (edge & DIV_PAD_BTN_SELECT) action = DIV_BORDER_ACT_CYCLE_BORDERS;
        else if ((edge & DIV_PAD_BTN_A) && s->mode == DIV_BORDERS_CONTROLLER && n) action = (s->focus_side ? s->right_buttons : s->left_buttons)[s->focus_idx].action;
    } else if (s->ctx == DIV_BORDER_CTX_GAMEPLAY) {
        if (curr & DIV_PAD_BTN_LB) {
            if (edge & DIV_PAD_BTN_X) action = DIV_BORDER_ACT_LOOT_ALL;
            else if (edge & DIV_PAD_BTN_Y) action = DIV_BORDER_ACT_PYRAMID_WARP;
            else if (edge & DIV_PAD_BTN_B) action = DIV_BORDER_ACT_TOGGLE_HD2D;
            else if (edge & DIV_PAD_BTN_A) action = DIV_BORDER_ACT_TOGGLE_RADIAL;
        }
        if (action == DIV_BORDER_ACT_NONE) {
            if (edge & DIV_PAD_BTN_RT) action = DIV_BORDER_ACT_ZOOM_IN;
            else if (edge & DIV_PAD_BTN_LT) action = DIV_BORDER_ACT_ZOOM_OUT;
            else if (edge & DIV_PAD_BTN_RB) action = DIV_BORDER_ACT_PHOTO_MODE;
            else if (edge & DIV_PAD_BTN_DUP) action = DIV_BORDER_ACT_OPEN_INVENTORY;
            else if (edge & DIV_PAD_BTN_DDOWN) action = DIV_BORDER_ACT_QUICKSAVE;
            else if (edge & DIV_PAD_BTN_DLEFT) action = DIV_BORDER_ACT_TOGGLE_MUTE;
            else if (edge & DIV_PAD_BTN_DRIGHT) action = DIV_BORDER_ACT_CYCLE_BORDERS;
            else if (edge & DIV_PAD_BTN_START) action = DIV_BORDER_ACT_TOGGLE_PAUSE;
            else if (edge & DIV_PAD_BTN_SELECT) action = DIV_BORDER_ACT_OPEN_JOURNAL;
            else if (!(curr & DIV_PAD_BTN_LB) && (edge & DIV_PAD_BTN_A) && s->mode == DIV_BORDERS_CONTROLLER && n) action = (s->focus_side ? s->right_buttons : s->left_buttons)[s->focus_idx].action;
        }
    }
    if (out) *out = action;
    return DIV_OK;
}

/* All drawing coordinates are widened before arithmetic and clipped at the pixel. */
static bool fb_valid(const div_framebuffer_t *f) {
    if (!f || !f->rgba || !f->stride_bytes || !f->width || !f->height) return false;
    if ((uint64_t)f->width * 4u > f->stride_bytes) return false;
    if ((size_t)(f->height - 1u) > SIZE_MAX / f->stride_bytes) return false;
    size_t off = (size_t)(f->height - 1u) * f->stride_bytes;
    return (uint64_t)f->width * 4u <= SIZE_MAX - off &&
           off + (size_t)f->width * 4u <= f->capacity_bytes;
}
static void put_px(div_framebuffer_t *f, int64_t x, int64_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (x < 0 || y < 0 || (uint64_t)x >= f->width || (uint64_t)y >= f->height ||
        (size_t)y > SIZE_MAX / f->stride_bytes) return;
    size_t off = (size_t)y * f->stride_bytes;
    if ((uint64_t)x > (SIZE_MAX - off) / 4u) return;
    off += (size_t)x * 4u;
    if (off > f->capacity_bytes || f->capacity_bytes - off < 4u) return;
    f->rgba[off] = r; f->rgba[off+1] = g; f->rgba[off+2] = b; f->rgba[off+3] = a;
}
static void blend_px(div_framebuffer_t *f, int64_t x, int64_t y, uint32_t c) {
    if (x < 0 || y < 0 || (uint64_t)x >= f->width || (uint64_t)y >= f->height ||
        (size_t)y > SIZE_MAX / f->stride_bytes) return;
    size_t off = (size_t)y * f->stride_bytes;
    if ((uint64_t)x > (SIZE_MAX - off) / 4u) return;
    off += (size_t)x * 4u;
    if (off > f->capacity_bytes || f->capacity_bytes - off < 4u) return;
    unsigned a = c & 255u, inv = 255u - a;
    for (unsigned i = 0; i < 3; ++i)
        f->rgba[off+i] = (uint8_t)((((c >> (24u-8u*i)) & 255u)*a + f->rgba[off+i]*inv + 127u)/255u);
    f->rgba[off+3] = (uint8_t)(a + (f->rgba[off+3]*inv+127u)/255u);
}
static int64_t max64(int64_t a, int64_t b) { return a > b ? a : b; }
static int64_t min64(int64_t a, int64_t b) { return a < b ? a : b; }
static uint8_t channel(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
static void clipped_text(div_framebuffer_t *fb, const div_ui_layout_t *ui, int64_t x, int64_t y,
                         int64_t x0, int64_t y0, int64_t x1, int64_t y1,
                         const char *text, uint32_t color, uint32_t scale) {
    x0 = max64(x0, 0); y0 = max64(y0, 0);
    x1 = min64(x1, fb->width); y1 = min64(y1, fb->height);
    if (x0 >= x1 || y0 >= y1 || x-x0 < INT32_MIN || x-x0 > INT32_MAX ||
        y-y0 < INT32_MIN || y-y0 > INT32_MAX) return;
    size_t off = (size_t)y0 * fb->stride_bytes + (size_t)x0 * 4u;
    div_framebuffer_t view = *fb;
    view.rgba += off; view.capacity_bytes -= off;
    view.width = (uint32_t)(x1-x0); view.height = (uint32_t)(y1-y0);
    (void)div_ui_draw_text(&view, ui, (int32_t)(x-x0), (int32_t)(y-y0), text, color, scale);
}
static void draw_pillar(div_framebuffer_t *fb, const div_ui_layout_t *ui, const div_side_borders_t *s,
                        div_rect_t p, int side, div_border_mode_t mode) {
    int64_t x0 = max64(p.x, 0), y0 = max64(p.y, 0);
    int64_t x1 = min64((int64_t)p.x+p.w, fb->width), y1 = min64((int64_t)p.y+p.h, fb->height);
    if (x0 >= x1 || y0 >= y1) return;
    for (int64_t y=y0; y<y1; ++y) for (int64_t x=x0; x<x1; ++x) {
        int64_t lx=x-p.x, ly=y-p.y;
        if (mode == DIV_BORDERS_OFF) { put_px(fb,x,y,0,0,0,255); continue; }
        uint32_t hash = (uint32_t)lx * UINT32_C(0x9e3779b1) ^ (uint32_t)ly * UINT32_C(0x85ebca6b);
        hash ^= hash >> 16; hash *= UINT32_C(0x7feb352d); hash ^= hash >> 15;
        int grain = (int)(hash % 9u)-4;
        int glow = 0;
        for (int k=0;k<2;k++) {
            double dx=((double)lx-(double)p.w/2.0)/(p.w > 0 ? (double)p.w*0.7 : 1.0);
            double dy=((double)ly-(double)p.h*(k ? 0.88 : 0.12))/(p.w > 0 ? (double)p.w*0.8 : 1.0);
            double d=dx*dx+dy*dy; if (d < 1.0) glow += (int)((1.0-d)*14.0);
        }
        int shade = (int)(ly * 8 / p.h) + grain;
        bool seam = ly % 48 < 2 || (lx + ((ly/48)%2)*40) % 80 < 2;
        int r=34+shade+glow, g=38+shade+glow/2, b=42+shade;
        if (seam) { r-=16; g-=16; b-=16; }
        int64_t edge = side ? lx : (int64_t)p.w-1-lx;
        if (lx < 2 || lx >= (int64_t)p.w-2 || ly < 2 || ly >= (int64_t)p.h-2) { r=113; g=79; b=37; }
        if (edge == 2) { r=16; g=13; b=12; }
        if (edge == 3) { r=167; g=120; b=54; }
        if (edge == 4) { r=45; g=32; b=21; }
        if ((lx < 5 || lx >= (int64_t)p.w-5) && (ly < 5 || ly >= (int64_t)p.h-5)) { r=196; g=150; b=72; }
        put_px(fb,x,y,channel(r),channel(g),channel(b),255);
    }
    if (mode == DIV_BORDERS_ART) {
        int64_t cx=(int64_t)p.x+p.w/2, cy=(int64_t)p.y+p.h/2;
        int64_t rad=min64(p.w/3,p.h/4); if (rad > 90) rad=90;
        for (int64_t y=max64(y0,cy-rad);y<min64(y1,cy+rad+1);y++)
            for (int64_t x=max64(x0,cx-rad);x<min64(x1,cx+rad+1);x++) {
                int64_t dx=llabs(x-cx), dy=llabs(y-cy), d=dx+dy;
                if ((d >= rad-2 && d <= rad) || (d >= rad*3/4-1 && d <= rad*3/4) ||
                    ((dx <= 1 || dy <= 1) && d < rad)) blend_px(fb,x,y,0xc49148e0u);
                if (d < rad/5) blend_px(fb,x,y,0xffbd50d0u);
            }
        return;
    }
    if (mode != DIV_BORDERS_TOUCH && mode != DIV_BORDERS_CONTROLLER) return;
    const div_border_button_t *buttons=side ? s->right_buttons : s->left_buttons;
    uint32_t count=side ? s->right_count : s->left_count;
    if (count > DIV_BORDER_MAX_BUTTONS) count=DIV_BORDER_MAX_BUTTONS;
    for (uint32_t i=0;i<count;i++) {
        const div_border_button_t *b=&buttons[i];
        if (b->w <= 0 || b->h <= 0) continue;
        int64_t bx=(int64_t)p.x+b->x, by=(int64_t)p.y+b->y;
        bool active=b->lit || b->focused || (s->pressed_active && s->pressed_side==side && s->pressed_idx==(int32_t)i);
        for (int64_t y=max64(y0,by);y<min64(y1,by+b->h);y++)
            for (int64_t x=max64(x0,bx);x<min64(x1,bx+b->w);x++) {
                int64_t dx=min64(x-bx,bx+b->w-1-x), dy=min64(y-by,by+b->h-1-y);
                int64_t radius=min64(6,min64(b->w/2,b->h/2));
                int64_t ax=max64(0,radius-dx-1), ay=max64(0,radius-dy-1);
                if (ax*ax+ay*ay > radius*radius) continue;
                bool border=dx<2 || dy<2 || (ax && ay && ax*ax+ay*ay > (radius-2)*(radius-2));
                if (border) blend_px(fb,x,y,active ? 0xf3bd59ffu : 0x98703cffu);
                else blend_px(fb,x,y,active ? 0x30271effu : 0x14171bffu);
            }
        char label[sizeof(b->label)+1], badge[sizeof(b->badge)+1];
        memcpy(label,b->label,sizeof(b->label)); label[sizeof(b->label)]=0;
        memcpy(badge,b->badge,sizeof(b->badge)); badge[sizeof(b->badge)]=0;
        uint32_t sc=p.w>=210 ? 2u : 1u;
        if (b->w>8 && div_ui_measure_text_w(label,sc)>(uint32_t)(b->w-8)) sc=1;
        uint32_t tw=div_ui_measure_text_w(label,sc);
        int64_t tx=bx+((int64_t)b->w-tw)/2;
        int64_t clipx0=max64(x0,bx+2), clipy0=max64(y0,by+2);
        int64_t clipx1=min64(x1,bx+b->w-2), clipy1=min64(y1,by+b->h-2);
        if (mode==DIV_BORDERS_TOUCH) {
            clipped_text(fb,ui,tx,by+((int64_t)b->h-7*sc)/2,clipx0,clipy0,clipx1,clipy1,label,
                         b->lit || (s->pressed_active && s->pressed_side==side && s->pressed_idx==(int32_t)i) ? 0xffd978ffu : 0xf2e5c9ffu,sc);
        } else {
            uint32_t bs=1;
            if (div_ui_measure_text_w(badge,2)<= (uint32_t)max64(0,b->w-8) && 7*sc+16 <= (uint32_t)b->h) bs=2;
            int64_t top=by+((int64_t)b->h-(int64_t)(7*sc+2+7*bs))/2;
            clipped_text(fb,ui,tx,top,clipx0,clipy0,clipx1,clipy1,label,0xf2e5c9ffu,sc);
            uint32_t bw=div_ui_measure_text_w(badge,bs);
            clipped_text(fb,ui,bx+((int64_t)b->w-bw)/2,top+7*sc+2,clipx0,max64(clipy0,top+7*sc+2),clipx1,clipy1,badge,b->focused ? 0xffdc87ffu : 0xe8b959ffu,bs);
        }
    }
    if (side==0 && s->has_stick && s->stick_r>0) {
        int64_t cx=(int64_t)p.x+s->stick_cx, cy=(int64_t)p.y+s->stick_cy, r=s->stick_r;
        double dx=isfinite(s->stick_dx) ? s->stick_dx : 0, dy=isfinite(s->stick_dy) ? s->stick_dy : 0;
        if (dx > r) dx=r;
        if (dx < -r) dx=-r;
        if (dy > r) dy=r;
        if (dy < -r) dy=-r;
        int64_t nx=cx+(int64_t)dx, ny=cy+(int64_t)dy, nr=max64(2,r*34/100);
        for (int64_t y=max64(y0,cy-r);y<min64(y1,cy+r+1);y++)
            for (int64_t x=max64(x0,cx-r);x<min64(x1,cx+r+1);x++) {
                double d=hypot((double)(x-cx),(double)(y-cy));
                if (d>r) continue;
                uint32_t c=d>r-2 ? 0xbaa05affu : d>r-5 ? 0x6f502fffU : d>r-7 ? 0xb48a4cffu : 0x15191cffu;
                if ((llabs(x-cx)<=1 || llabs(y-cy)<=1) && d<r-8) c=0x5c4c35ffu;
                double nd=hypot((double)(x-nx),(double)(y-ny));
                if (nd<nr) c=nd>nr-2 ? 0x805a2fffU : s->stick_active ? 0xf3c66affu : 0xb88b48ffu;
                blend_px(fb,x,y,c);
            }
        if (r>=16) {
            const char *letters[4]={"N","E","S","W"};
            int64_t xs[4]={cx-2,cx+r-8,cx-2,cx-r+3};
            int64_t ys[4]={cy-r+3,cy-3,cy+r-10,cy-3};
            for (int k=0;k<4;k++) clipped_text(fb,ui,xs[k],ys[k],x0,y0,x1,y1,letters[k],0xe8b959ffu,1);
        }
    }
}
div_status_t div_side_borders_compose(const div_side_borders_t *sb, div_framebuffer_t *full_fb,
                                       const div_framebuffer_t *game_fb, const div_display_layout_t *layout) {
    if (!sb || !layout || !fb_valid(full_fb) || !fb_valid(game_fb) ||
        full_fb->width < layout->win_w || full_fb->height < layout->win_h) return DIV_ERR_INVALID;
    div_ui_layout_t ui;
    if (div_ui_layout_init(&ui,full_fb->width,full_fb->height,1.0f)!=DIV_OK) return DIV_ERR_INVALID;
    div_rect_t g=layout->game;
    if (g.w>0 && g.h>0) {
        int64_t x0=max64(g.x,0), y0=max64(g.y,0);
        int64_t x1=min64((int64_t)g.x+g.w,full_fb->width), y1=min64((int64_t)g.y+g.h,full_fb->height);
        size_t game_span=(size_t)(game_fb->height-1u)*game_fb->stride_bytes+(size_t)game_fb->width*4u;
        uintptr_t game_start=(uintptr_t)game_fb->rgba;
        uintptr_t dest_start=(uintptr_t)full_fb->rgba;
        bool spans_valid=game_span<=UINTPTR_MAX-game_start &&
                         (size_t)full_fb->height*full_fb->stride_bytes<=UINTPTR_MAX-dest_start;
        uintptr_t game_end=spans_valid ? game_start+game_span : game_start;
        uintptr_t dest_end=spans_valid ? dest_start+(size_t)full_fb->height*full_fb->stride_bytes : dest_start;
        bool overlaps=!spans_valid || (game_start<dest_end && dest_start<game_end);
        const uint8_t *src=game_fb->rgba;
        size_t packed_stride=(size_t)game_fb->width*4u;
        uint8_t *packed=NULL;
        if (overlaps) {
            if ((size_t)game_fb->height>SIZE_MAX/packed_stride) return DIV_ERR_INTERNAL;
            packed=malloc((size_t)game_fb->height*packed_stride);
            if (!packed) return DIV_ERR_INTERNAL;
            for (uint32_t y=0;y<game_fb->height;y++)
                memcpy(packed+(size_t)y*packed_stride,
                       game_fb->rgba+(size_t)y*game_fb->stride_bytes,packed_stride);
            src=packed;
        }
        if ((uint32_t)g.w==game_fb->width && (uint32_t)g.h==game_fb->height &&
            g.x>=0 && g.y>=0 && (int64_t)g.x+g.w<=full_fb->width && (int64_t)g.y+g.h<=full_fb->height) {
            size_t packed_stride=(size_t)g.w*4u;
            for (int64_t y=0;y<g.h;y++) {
                size_t src_stride=overlaps ? packed_stride : game_fb->stride_bytes;
                memmove(full_fb->rgba+(size_t)(g.y+y)*full_fb->stride_bytes+(size_t)g.x*4u,
                        src+(size_t)y*src_stride,packed_stride);
            }
        } else for (int64_t y=y0;y<y1;y++) for (int64_t x=x0;x<x1;x++) {
            uint32_t sx=(uint32_t)(((uint64_t)(x-g.x)*game_fb->width)/(uint32_t)g.w);
            uint32_t sy=(uint32_t)(((uint64_t)(y-g.y)*game_fb->height)/(uint32_t)g.h);
            size_t off=(size_t)sy*game_fb->stride_bytes+(size_t)sx*4u;
            put_px(full_fb,x,y,src[overlaps ? (size_t)sy*packed_stride+(size_t)sx*4u : off],
                   src[overlaps ? (size_t)sy*packed_stride+(size_t)sx*4u+1u : off+1u],
                   src[overlaps ? (size_t)sy*packed_stride+(size_t)sx*4u+2u : off+2u],
                   src[overlaps ? (size_t)sy*packed_stride+(size_t)sx*4u+3u : off+3u]);
        }
        free(packed);
    }
    if (layout->borders_visible) {
        if (layout->left.w>0 && layout->left.h>0) draw_pillar(full_fb,&ui,sb,layout->left,0,layout->borders);
        if (layout->right.w>0 && layout->right.h>0) draw_pillar(full_fb,&ui,sb,layout->right,1,layout->borders);
    }
    return DIV_OK;
}
