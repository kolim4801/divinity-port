/* SPDX-License-Identifier: GPL-3.0-or-later
 * Portable Linux platform backend: runtime dlopen of libSDL2-2.0.so.0,
 * fallback to libX11.so.6 software XImage, fallback to headless.
 * Zero link-time DT_NEEDED dependencies on SDL2 or X11.
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "divinity/platform.h"
#include "text_input.h"

#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DIV_PAD_COUNT (sizeof(((div_platform_t *)0)->gamepads) / sizeof(div_gamepad_state_t))
#define DIV_QUEUE_CAPACITY 64u

const char *div_platform_backend_name(div_platform_backend_t backend)
{
    switch (backend) {
    case DIV_PLATFORM_HEADLESS: return "headless";
    case DIV_PLATFORM_SDL2: return "sdl2";
    case DIV_PLATFORM_SDL3: return "sdl3";
    case DIV_PLATFORM_X11: return "x11";
    default: return "unknown";
    }
}

static uint32_t scaled_size(uint32_t size, float scale)
{
    double pixels = (double)size * scale + 0.5;
    return pixels >= UINT32_MAX ? UINT32_MAX : (uint32_t)pixels;
}

void div_platform_set_dpi_scale(div_platform_t *platform, float scale)
{
    if (!platform) return;
    if (!(scale >= 1.0f)) scale = 1.0f;
    if (scale > 2.0f) scale = 2.0f;
    platform->dpi_scale = scale;
    platform->drawable_width = scaled_size(platform->width, scale);
    platform->drawable_height = scaled_size(platform->height, scale);
}

const div_gamepad_state_t *div_platform_get_gamepad(const div_platform_t *platform,
                                                    uint32_t instance_id)
{
    if (!platform) return NULL;
    for (size_t i = 0; i < DIV_PAD_COUNT; ++i) {
        const div_gamepad_state_t *pad = &platform->gamepads[i];
        if (pad->connected && pad->instance_id == instance_id) return pad;
    }
    return NULL;
}

typedef struct div_event_queue {
    div_platform_event_t events[DIV_QUEUE_CAPACITY];
    size_t head, count;
    const div_platform_t *owner;
    struct div_event_queue *next;
} div_event_queue_t;

static div_event_queue_t *g_headless_queues = NULL;

static bool dl_sym(void *h, const char *name, void *out, size_t sz)
{
    void *p = dlsym(h, name);
    if (!p || sz != sizeof(p)) return false;
    memcpy(out, &p, sz);
    return true;
}

/* ---- Runtime SDL2 ABI definitions (LP64 Linux x86_64/aarch64) ---- */
typedef struct {
    void *lib;
    int (*init_sub)(uint32_t);
    void (*quit_sub)(uint32_t);
    void *(*create_win)(const char *, int, int, int, int, uint32_t);
    void (*destroy_win)(void *);
    uint32_t (*get_win_id)(void *);
    void (*get_win_size)(void *, int *, int *);
    void *(*create_ren)(void *, int, uint32_t);
    void (*destroy_ren)(void *);
    void *(*create_tex)(void *, uint32_t, int, int, int);
    void (*destroy_tex)(void *);
    int (*update_tex)(void *, const void *, const void *, int);
    int (*ren_clear)(void *);
    int (*ren_copy)(void *, void *, const void *, const void *);
    void (*ren_present)(void *);
    int (*poll_ev)(uint8_t *);
    void (*start_text_input)(void);
    void (*stop_text_input)(void);
    int (*gl_set_attr)(int, int);
    void *(*gl_create_ctx)(void *);
    void (*gl_del_ctx)(void *);
    int (*gl_set_swap)(int);
    void (*gl_swap)(void *);
    void *(*gl_get_proc)(const char *);
    void (*delay)(uint32_t);
    uint64_t (*get_ticks64)(void);
    uint32_t (*get_ticks)(void);
} sdl2_api_t;

static sdl2_api_t g_sdl;
static bool g_sdl_active = false;

static bool load_sdl2(void)
{
    if (g_sdl.lib) return true;
    void *h = dlopen("libSDL2-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!h) return false;
    sdl2_api_t a = { .lib = h };
    bool ok =
        dl_sym(h, "SDL_InitSubSystem", &a.init_sub, sizeof(a.init_sub)) &&
        dl_sym(h, "SDL_QuitSubSystem", &a.quit_sub, sizeof(a.quit_sub)) &&
        dl_sym(h, "SDL_CreateWindow", &a.create_win, sizeof(a.create_win)) &&
        dl_sym(h, "SDL_DestroyWindow", &a.destroy_win, sizeof(a.destroy_win)) &&
        dl_sym(h, "SDL_GetWindowID", &a.get_win_id, sizeof(a.get_win_id)) &&
        dl_sym(h, "SDL_GetWindowSize", &a.get_win_size, sizeof(a.get_win_size)) &&
        dl_sym(h, "SDL_CreateRenderer", &a.create_ren, sizeof(a.create_ren)) &&
        dl_sym(h, "SDL_DestroyRenderer", &a.destroy_ren, sizeof(a.destroy_ren)) &&
        dl_sym(h, "SDL_CreateTexture", &a.create_tex, sizeof(a.create_tex)) &&
        dl_sym(h, "SDL_DestroyTexture", &a.destroy_tex, sizeof(a.destroy_tex)) &&
        dl_sym(h, "SDL_UpdateTexture", &a.update_tex, sizeof(a.update_tex)) &&
        dl_sym(h, "SDL_RenderClear", &a.ren_clear, sizeof(a.ren_clear)) &&
        dl_sym(h, "SDL_RenderCopy", &a.ren_copy, sizeof(a.ren_copy)) &&
        dl_sym(h, "SDL_RenderPresent", &a.ren_present, sizeof(a.ren_present)) &&
        dl_sym(h, "SDL_PollEvent", &a.poll_ev, sizeof(a.poll_ev)) &&
        dl_sym(h, "SDL_GL_SetAttribute", &a.gl_set_attr, sizeof(a.gl_set_attr)) &&
        dl_sym(h, "SDL_GL_CreateContext", &a.gl_create_ctx, sizeof(a.gl_create_ctx)) &&
        dl_sym(h, "SDL_GL_DeleteContext", &a.gl_del_ctx, sizeof(a.gl_del_ctx)) &&
        dl_sym(h, "SDL_GL_SetSwapInterval", &a.gl_set_swap, sizeof(a.gl_set_swap)) &&
        dl_sym(h, "SDL_GL_SwapWindow", &a.gl_swap, sizeof(a.gl_swap)) &&
        dl_sym(h, "SDL_GL_GetProcAddress", &a.gl_get_proc, sizeof(a.gl_get_proc)) &&
        dl_sym(h, "SDL_Delay", &a.delay, sizeof(a.delay)) &&
        dl_sym(h, "SDL_GetTicks", &a.get_ticks, sizeof(a.get_ticks));
    if (!ok) { dlclose(h); return false; }
    (void)dl_sym(h, "SDL_GetTicks64", &a.get_ticks64, sizeof(a.get_ticks64));
    (void)dl_sym(h, "SDL_StartTextInput", &a.start_text_input, sizeof(a.start_text_input));
    (void)dl_sym(h, "SDL_StopTextInput", &a.stop_text_input, sizeof(a.stop_text_input));
    g_sdl = a;
    return true;
}

static div_key_code_t map_sdl_scancode(int32_t sc)
{
    switch (sc) {
    case 41: return DIV_KEY_ESCAPE; case 40: return DIV_KEY_RETURN; case 44: return DIV_KEY_SPACE;
    case 42: return DIV_KEY_BACKSPACE;
    case 5: return DIV_KEY_B;
    case 26: return DIV_KEY_W; case 4: return DIV_KEY_A; case 22: return DIV_KEY_S; case 7: return DIV_KEY_D;
    case 12: return DIV_KEY_I; case 13: return DIV_KEY_J; case 14: return DIV_KEY_K;
    case 23: return DIV_KEY_T; case 19: return DIV_KEY_P; case 8: return DIV_KEY_E;
    case 16: return DIV_KEY_M; case 6: return DIV_KEY_C; case 43: return DIV_KEY_TAB;
    case 62: return DIV_KEY_F5; case 66: return DIV_KEY_F9;
    case 67: return DIV_KEY_F10; case 68: return DIV_KEY_F11; case 69: return DIV_KEY_F12;
    case 30: return DIV_KEY_1; case 31: return DIV_KEY_2; case 32: return DIV_KEY_3;
    case 33: return DIV_KEY_4; case 34: return DIV_KEY_5; case 35: return DIV_KEY_6;
    case 46: return DIV_KEY_PLUS; case 45: return DIV_KEY_MINUS;
    case 82: return DIV_KEY_UP; case 81: return DIV_KEY_DOWN; case 80: return DIV_KEY_LEFT; case 79: return DIV_KEY_RIGHT;
    default: return DIV_KEY_UNKNOWN;
    }
}

/* ---- Runtime X11 fallback (zero libX11 DT_NEEDED) ---- */
typedef struct {
    void *lib;
    void *display;
    unsigned long window;
    void *gc;
    int screen;
    int depth;
    void *visual;
    uint8_t *bgra;
    size_t bgra_cap;
    void *image;
    uint32_t img_w, img_h;
    void *(*open_display)(const char *);
    int (*close_display)(void *);
    int (*default_screen)(void *);
    unsigned long (*root_window)(void *, int);
    unsigned long (*black_pixel)(void *, int);
    void *(*default_visual)(void *, int);
    int (*default_depth)(void *, int);
    unsigned long (*create_simple_win)(void *, unsigned long, int, int, unsigned int, unsigned int, unsigned int, unsigned long, unsigned long);
    int (*store_name)(void *, unsigned long, const char *);
    int (*select_input)(void *, unsigned long, long);
    int (*map_window)(void *, unsigned long);
    int (*destroy_win)(void *, unsigned long);
    void *(*create_gc)(void *, unsigned long, unsigned long, void *);
    int (*free_gc)(void *, void *);
    void *(*create_image)(void *, void *, unsigned int, int, int, char *, unsigned int, unsigned int, int, int);
    int (*put_image)(void *, unsigned long, void *, void *, int, int, int, int, unsigned int, unsigned int);
    int (*xfree)(void *);
    int (*flush)(void *);
    int (*pending)(void *);
    int (*next_event)(void *, uint8_t *);
    int (*peek_event)(void *, uint8_t *);
    unsigned long last_rep_time;
    unsigned int last_rep_code;
    bool has_last_rep;
    bool focused;
    uint8_t key_down[32];
    unsigned long (*lookup_keysym)(void *, int);
    void *xkb_lib;
    uint32_t (*keysym_to_utf32)(uint32_t);
    int (*lookup_string)(void *, char *, int, unsigned long *, void *);
    void *im, *ic;
    void *(*open_im)(void *, void *, char *, char *);
    int (*close_im)(void *);
    void *(*create_ic)(void *, ...);
    void (*destroy_ic)(void *);
    int (*utf8_lookup_string)(void *, void *, char *, int, unsigned long *, int *);
    char *(*utf8_reset_ic)(void *);
    char *(*get_ic_values)(void *, ...);
    int (*filter_event)(uint8_t *, unsigned long);
    void (*set_ic_focus)(void *);
    void (*unset_ic_focus)(void *);
    char *commit;
    size_t commit_pos;
    bool has_pending_ev;
    div_platform_event_t pending_ev;
} x11_api_t;

static x11_api_t g_x11;

typedef struct {
    int type;
    unsigned long serial;
    int send_event;
    void *display;
    unsigned long window, root, subwindow, time;
    int x, y, x_root, y_root;
    unsigned int state, keycode;
    int same_screen;
} div_xkey_ev_t;

static div_key_code_t map_x11_keysym(unsigned long ks)
{
    switch (ks) {
    case 0xFF1BUL: return DIV_KEY_ESCAPE; case 0xFF0DUL: return DIV_KEY_RETURN;
    case 0xFF08UL: return DIV_KEY_BACKSPACE;
    case 'b': case 'B': return DIV_KEY_B;
    case 0x0020UL: return DIV_KEY_SPACE; case 0xFF09UL: return DIV_KEY_TAB;
    case 'w': case 'W': return DIV_KEY_W; case 'a': case 'A': return DIV_KEY_A;
    case 's': case 'S': return DIV_KEY_S; case 'd': case 'D': return DIV_KEY_D;
    case 'i': case 'I': return DIV_KEY_I; case 'j': case 'J': return DIV_KEY_J;
    case 'k': case 'K': return DIV_KEY_K; case 't': case 'T': return DIV_KEY_T;
    case 'p': case 'P': return DIV_KEY_P; case 'e': case 'E': return DIV_KEY_E;
    case 'm': case 'M': return DIV_KEY_M; case 'c': case 'C': return DIV_KEY_C;
    case '1': return DIV_KEY_1; case '2': return DIV_KEY_2; case '3': return DIV_KEY_3;
    case '4': return DIV_KEY_4; case '5': return DIV_KEY_5; case '6': return DIV_KEY_6;
    case '=': case '+': return DIV_KEY_PLUS; case '-': return DIV_KEY_MINUS;
    case 0xFF51UL: return DIV_KEY_LEFT; case 0xFF52UL: return DIV_KEY_UP;
    case 0xFF53UL: return DIV_KEY_RIGHT; case 0xFF54UL: return DIV_KEY_DOWN;
    case 0xFFC2UL: return DIV_KEY_F5; case 0xFFC6UL: return DIV_KEY_F9;
    case 0xFFC7UL: return DIV_KEY_F10; case 0xFFC8UL: return DIV_KEY_F11; case 0xFFC9UL: return DIV_KEY_F12;
    default: return DIV_KEY_UNKNOWN;
    }
}

static void x11_clear_commit(void)
{
    free(g_x11.commit);
    g_x11.commit = NULL;
    g_x11.commit_pos = 0;
}

static void x11_lookup_commit(void *ev)
{
    enum { buffer_overflow = -1, lookup_chars = 2, lookup_both = 4 };
    div_platform_event_t *pending = &g_x11.pending_ev;
    char local[sizeof pending->text];
    char *text = local;
    int status = 0, cap = (int)sizeof local - 1;
    unsigned long ks = 0;
    int n = g_x11.utf8_lookup_string(g_x11.ic, ev, text, cap, &ks, &status);
    if (status == buffer_overflow && n > cap) {
        cap = n;
        text = malloc((size_t)cap + 1u);
        if (!text) return;
        n = g_x11.utf8_lookup_string(g_x11.ic, ev, text, cap, &ks, &status);
    }
    if ((status == lookup_chars || status == lookup_both) && n > 0 && n <= cap) {
        text[n] = '\0';
        size_t len = 0;
        for (int i = 0; i < n; ++i) {
            unsigned char b = (unsigned char)text[i];
            if (b < 0x20u || b == 0x7Fu) continue;
            if (b == 0xC2u && i + 1 < n && (unsigned char)text[i + 1] < 0xA0u) {
                ++i;
                continue;
            }
            text[len++] = text[i];
        }
        text[len] = '\0';
        size_t copied = div_text_input_copy(pending->text, sizeof pending->text, text);
        if (copied) {
            pending->kind = DIV_EVENT_TEXT_INPUT;
            g_x11.has_pending_ev = true;
            if (text != local && copied < len) {
                g_x11.commit = text;
                g_x11.commit_pos = copied;
                return;
            }
        }
    }
    if (text != local) free(text);
}

static void x11_queue_text(void *ev, unsigned long ks, unsigned int state)
{
    g_x11.pending_ev = (div_platform_event_t){0};
    if (g_x11.ic && g_x11.utf8_lookup_string) {
        x11_lookup_commit(ev);
        return;
    }
    if (state & 0x04u) return; // ControlMask
    char buf[32];
    int n = g_x11.lookup_string ? g_x11.lookup_string(ev, buf, (int)sizeof buf, &ks, NULL) : 0;
    if (n < 0 || (size_t)n > sizeof buf) return;
    if (n > 0 && ((unsigned char)buf[0] < 0x20u || (unsigned char)buf[0] == 0x7Fu)) return;
    uint32_t mapped = 0;
    if (g_x11.keysym_to_utf32 && ks <= UINT32_MAX)
        mapped = g_x11.keysym_to_utf32((uint32_t)ks);
    /* Without XIM or libxkbcommon, only direct Unicode keysyms and ASCII/Latin-1 are decoded. */
    if (!mapped && ks >= 0x01000000UL && ks <= 0x0110FFFFUL)
        mapped = (uint32_t)(ks & 0x00FFFFFFUL);
    // At most two bytes per Latin-1 byte, or one Unicode scalar.
    char utf8[2 * sizeof buf + 1];
    size_t o = 0;
    for (int i = 0; i < (mapped ? 1 : n); ++i) {
        uint32_t cp = mapped ? mapped : (unsigned char)buf[i];
        if (cp < 0x20u || (cp >= 0x7Fu && cp < 0xA0u) || (cp >= 0xD800u && cp <= 0xDFFFu)) continue;
        if (cp < 0x80u) {
            utf8[o++] = (char)cp;
            continue;
        }
        if (cp < 0x800u) {
            utf8[o++] = (char)(0xC0u | (cp >> 6));
        } else {
            if (cp < 0x10000u) {
                utf8[o++] = (char)(0xE0u | (cp >> 12));
            } else {
                utf8[o++] = (char)(0xF0u | (cp >> 18));
                utf8[o++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
            }
            utf8[o++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        }
        utf8[o++] = (char)(0x80u | (cp & 0x3Fu));
    }
    utf8[o] = '\0';
    div_platform_event_t *pending = &g_x11.pending_ev;
    if (!o || !div_text_input_copy(pending->text, sizeof pending->text, utf8)) return;
    pending->kind = DIV_EVENT_TEXT_INPUT;
    g_x11.has_pending_ev = true;
}

static bool x11_start(div_platform_t *p, const div_platform_config_t *cfg)
{
    void *h = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
    if (!h) return false;
    x11_api_t a = { .lib = h, .focused = true };
    bool ok =
        dl_sym(h, "XOpenDisplay", &a.open_display, sizeof(a.open_display)) &&
        dl_sym(h, "XCloseDisplay", &a.close_display, sizeof(a.close_display)) &&
        dl_sym(h, "XDefaultScreen", &a.default_screen, sizeof(a.default_screen)) &&
        dl_sym(h, "XRootWindow", &a.root_window, sizeof(a.root_window)) &&
        dl_sym(h, "XBlackPixel", &a.black_pixel, sizeof(a.black_pixel)) &&
        dl_sym(h, "XDefaultVisual", &a.default_visual, sizeof(a.default_visual)) &&
        dl_sym(h, "XDefaultDepth", &a.default_depth, sizeof(a.default_depth)) &&
        dl_sym(h, "XCreateSimpleWindow", &a.create_simple_win, sizeof(a.create_simple_win)) &&
        dl_sym(h, "XStoreName", &a.store_name, sizeof(a.store_name)) &&
        dl_sym(h, "XSelectInput", &a.select_input, sizeof(a.select_input)) &&
        dl_sym(h, "XMapWindow", &a.map_window, sizeof(a.map_window)) &&
        dl_sym(h, "XDestroyWindow", &a.destroy_win, sizeof(a.destroy_win)) &&
        dl_sym(h, "XCreateGC", &a.create_gc, sizeof(a.create_gc)) &&
        dl_sym(h, "XFreeGC", &a.free_gc, sizeof(a.free_gc)) &&
        dl_sym(h, "XCreateImage", &a.create_image, sizeof(a.create_image)) &&
        dl_sym(h, "XPutImage", &a.put_image, sizeof(a.put_image)) &&
        dl_sym(h, "XFree", &a.xfree, sizeof(a.xfree)) &&
        dl_sym(h, "XFlush", &a.flush, sizeof(a.flush)) &&
        dl_sym(h, "XPending", &a.pending, sizeof(a.pending)) &&
        dl_sym(h, "XNextEvent", &a.next_event, sizeof(a.next_event)) &&
        dl_sym(h, "XLookupKeysym", &a.lookup_keysym, sizeof(a.lookup_keysym));
    if (!ok) { dlclose(h); return false; }
    (void)dl_sym(h, "XLookupString", &a.lookup_string, sizeof(a.lookup_string));
    (void)dl_sym(h, "XPeekEvent", &a.peek_event, sizeof(a.peek_event));
    (void)dl_sym(h, "XOpenIM", &a.open_im, sizeof a.open_im);
    (void)dl_sym(h, "XCloseIM", &a.close_im, sizeof a.close_im);
    (void)dl_sym(h, "XCreateIC", &a.create_ic, sizeof a.create_ic);
    (void)dl_sym(h, "XDestroyIC", &a.destroy_ic, sizeof a.destroy_ic);
    (void)dl_sym(h, "Xutf8LookupString", &a.utf8_lookup_string, sizeof a.utf8_lookup_string);
    (void)dl_sym(h, "Xutf8ResetIC", &a.utf8_reset_ic, sizeof a.utf8_reset_ic);
    (void)dl_sym(h, "XGetICValues", &a.get_ic_values, sizeof a.get_ic_values);
    (void)dl_sym(h, "XFilterEvent", &a.filter_event, sizeof a.filter_event);
    (void)dl_sym(h, "XSetICFocus", &a.set_ic_focus, sizeof a.set_ic_focus);
    (void)dl_sym(h, "XUnsetICFocus", &a.unset_ic_focus, sizeof a.unset_ic_focus);
    a.display = a.open_display(NULL);
    if (!a.display) { dlclose(h); return false; }
    a.screen = a.default_screen(a.display);
    unsigned long root = a.root_window(a.display, a.screen);
    unsigned long black = a.black_pixel(a.display, a.screen);
    a.visual = a.default_visual(a.display, a.screen);
    a.depth = a.default_depth(a.display, a.screen);
    a.window = a.create_simple_win(a.display, root, 0, 0, cfg->width, cfg->height, 0u, black, black);
    if (!a.window) { (void)a.close_display(a.display); dlclose(h); return false; }
    (void)a.store_name(a.display, a.window, cfg->title ? cfg->title : "Divinity");
    long event_mask = 0x22804FL;
    if (a.open_im && a.close_im && a.create_ic && a.destroy_ic && a.utf8_lookup_string) {
        a.im = a.open_im(a.display, NULL, NULL, NULL);
        if (a.im) {
            // XIMPreeditNothing | XIMStatusNothing
            a.ic = a.create_ic(a.im, "inputStyle", 0x0008UL | 0x0400UL, "clientWindow", a.window, NULL);
            if (!a.ic) {
                (void)a.close_im(a.im);
                a.im = NULL;
            } else if (a.get_ic_values) {
                long fevent = 0;
                if (!a.get_ic_values(a.ic, "filterEvents", &fevent, NULL)) event_mask |= fevent;
            }
        }
    }
    /* KeyPress|KeyRelease|ButtonPress|ButtonRelease|PointerMotion|Exposure|StructureNotify|FocusChange */
    (void)a.select_input(a.display, a.window, event_mask);
    (void)a.map_window(a.display, a.window);
    a.gc = a.create_gc(a.display, a.window, 0UL, NULL);
    (void)a.flush(a.display);
    if (!a.ic) {
        a.xkb_lib = dlopen("libxkbcommon.so.0", RTLD_NOW | RTLD_LOCAL);
        if (a.xkb_lib && !dl_sym(a.xkb_lib, "xkb_keysym_to_utf32", &a.keysym_to_utf32, sizeof a.keysym_to_utf32)) {
            dlclose(a.xkb_lib);
            a.xkb_lib = NULL;
        }
    }
    g_x11 = a;
    p->backend = DIV_PLATFORM_X11;
    p->gl_profile = DIV_GL_NONE;
    p->window_handle = a.display;
    return true;
}

static div_status_t init_headless(div_platform_t *platform)
{
    platform->backend = DIV_PLATFORM_HEADLESS;
    platform->gl_profile = DIV_GL_NONE;
    platform->window_handle = calloc(1, sizeof(div_event_queue_t));
    if (!platform->window_handle) return DIV_ERR_INTERNAL;
    div_event_queue_t *q = platform->window_handle;
    q->owner = platform;
    q->next = g_headless_queues;
    g_headless_queues = q;
    return DIV_OK;
}

div_status_t div_platform_init(div_platform_t *platform, const div_platform_config_t *config)
{
    if (!platform || !config || !config->width || !config->height ||
        config->gl_profile > DIV_GL_DESKTOP_30) return DIV_ERR_INVALID;
    *platform = (div_platform_t){
        .width = config->width,
        .height = config->height,
        .gl_profile = config->prefer_gles2 ? DIV_GL_ES2 : config->gl_profile
    };
    div_platform_set_dpi_scale(platform, 1.0f);
    if (config->headless) {
        if (init_headless(platform) != DIV_OK) return DIV_ERR_INTERNAL;
        platform->initialized = true;
        return DIV_OK;
    }
    if (load_sdl2()) {
        const uint32_t subsys = 0x00000020u; /* SDL_INIT_VIDEO */
        if (g_sdl.init_sub(subsys) == 0) {
            uint32_t flags = 0x00000020u; /* RESIZABLE */
            if (config->allow_hidpi) flags |= 0x00002000u;
            if (config->fullscreen) flags |= 0x00000001u;
            if (platform->gl_profile != DIV_GL_NONE) {
                flags |= 0x00000002u; /* OPENGL */
                bool es = (platform->gl_profile == DIV_GL_ES2);
                (void)g_sdl.gl_set_attr(21, es ? 4 : 0);
                (void)g_sdl.gl_set_attr(17, es ? 2 : 3);
                (void)g_sdl.gl_set_attr(18, 0);
                (void)g_sdl.gl_set_attr(5, 1);
            }
            platform->window_handle = g_sdl.create_win(
                config->title ? config->title : "Divinity",
                0x2FFF0000, 0x2FFF0000, (int)config->width, (int)config->height, flags);
            if (platform->window_handle) {
                if (g_sdl.stop_text_input) g_sdl.stop_text_input();
                if (platform->gl_profile != DIV_GL_NONE) {
                    platform->gl_context_handle = g_sdl.gl_create_ctx(platform->window_handle);
                    if (platform->gl_context_handle) {
                        (void)g_sdl.gl_set_swap(config->vsync ? 1 : 0);
                        platform->backend = DIV_PLATFORM_SDL2;
                        g_sdl_active = true;
                        platform->initialized = true;
                        return DIV_OK;
                    }
                } else {
                    platform->renderer_handle = g_sdl.create_ren(platform->window_handle, -1, 0x6u);
                    if (!platform->renderer_handle)
                        platform->renderer_handle = g_sdl.create_ren(platform->window_handle, -1, 0x1u);
                    if (platform->renderer_handle) {
                        platform->backend = DIV_PLATFORM_SDL2;
                        g_sdl_active = true;
                        platform->initialized = true;
                        return DIV_OK;
                    }
                }
                g_sdl.destroy_win(platform->window_handle);
                platform->window_handle = NULL;
            }
            g_sdl.quit_sub(subsys);
        }
    }
    if (x11_start(platform, config)) {
        platform->initialized = true;
        return DIV_OK;
    }
    if (init_headless(platform) != DIV_OK) return DIV_ERR_INTERNAL;
    platform->initialized = true;
    return DIV_OK;
}

static void purge_headless_text_events(div_platform_t *platform)
{
    div_event_queue_t *q = platform->window_handle;
    if (!q) return;
    size_t kept = 0;
    for (size_t i = 0; i < q->count; ++i) {
        size_t src = (q->head + i) % DIV_QUEUE_CAPACITY;
        if (q->events[src].kind == DIV_EVENT_TEXT_INPUT) continue;
        if (kept != i) q->events[(q->head + kept) % DIV_QUEUE_CAPACITY] = q->events[src];
        ++kept;
    }
    q->count = kept;
}

void div_platform_set_text_input(div_platform_t *platform, bool active)
{
    if (!platform || !platform->initialized) return;
    if (!active && platform->backend == DIV_PLATFORM_HEADLESS) purge_headless_text_events(platform);
    if (platform->text_input_active == active) return;
    if (!active && platform->backend == DIV_PLATFORM_X11) {
        if (g_x11.pending_ev.kind == DIV_EVENT_TEXT_INPUT) g_x11.has_pending_ev = false;
        x11_clear_commit();
        if (g_x11.ic && g_x11.utf8_reset_ic) {
            char *stale = g_x11.utf8_reset_ic(g_x11.ic);
            if (stale) g_x11.xfree(stale);
        }
        if (g_x11.ic && g_x11.unset_ic_focus) g_x11.unset_ic_focus(g_x11.ic);
    }
    if (active && platform->backend == DIV_PLATFORM_X11 && g_x11.focused && g_x11.ic && g_x11.set_ic_focus)
        g_x11.set_ic_focus(g_x11.ic);
    if (platform->backend == DIV_PLATFORM_SDL2) {
        void (*set_input)(void) = active ? g_sdl.start_text_input : g_sdl.stop_text_input;
        if (set_input) set_input();
    }
    platform->text_input_active = active;
}

void div_platform_shutdown(div_platform_t *platform)
{
    if (!platform || !platform->initialized) return;
    div_platform_set_text_input(platform, false);
    if (platform->backend == DIV_PLATFORM_HEADLESS) {
        div_event_queue_t **link = &g_headless_queues;
        while (*link) {
            div_event_queue_t *n = *link;
            if (n->owner == platform && n == platform->window_handle) {
                *link = n->next;
                free(n);
                break;
            }
            link = &n->next;
        }
    } else if (platform->backend == DIV_PLATFORM_SDL2) {
        if (platform->gl_context_handle) g_sdl.gl_del_ctx(platform->gl_context_handle);
        if (platform->texture_handle) g_sdl.destroy_tex(platform->texture_handle);
        if (platform->renderer_handle) g_sdl.destroy_ren(platform->renderer_handle);
        if (platform->window_handle) g_sdl.destroy_win(platform->window_handle);
        g_sdl.quit_sub(0x00000020u);
        g_sdl_active = false;
    } else if (platform->backend == DIV_PLATFORM_X11) {
        if (g_x11.display) {
            if (g_x11.ic) g_x11.destroy_ic(g_x11.ic);
            if (g_x11.im) (void)g_x11.close_im(g_x11.im);
            if (g_x11.gc) (void)g_x11.free_gc(g_x11.display, g_x11.gc);
            if (g_x11.window) (void)g_x11.destroy_win(g_x11.display, g_x11.window);
            (void)g_x11.close_display(g_x11.display);
        }
        if (g_x11.image && g_x11.xfree) (void)g_x11.xfree(g_x11.image);
        free(g_x11.bgra);
        if (g_x11.xkb_lib) dlclose(g_x11.xkb_lib);
        if (g_x11.lib) dlclose(g_x11.lib);
        memset(&g_x11, 0, sizeof(g_x11));
    }
    *platform = (div_platform_t){0};
}

div_status_t div_platform_inject_event(div_platform_t *platform,
                                       const div_platform_event_t *event)
{
    if (!platform || !platform->initialized || !event) return DIV_ERR_INVALID;
    if (platform->backend != DIV_PLATFORM_HEADLESS) return DIV_ERR_UNSUPPORTED;
    div_event_queue_t *q = platform->window_handle;
    if (!q) return DIV_ERR_INVALID;
    div_platform_event_t queued = *event;
    if (event->kind == DIV_EVENT_TEXT_INPUT &&
        !div_text_input_copy(queued.text, sizeof queued.text, event->text)) return DIV_OK;
    if (q->count == DIV_QUEUE_CAPACITY) return DIV_ERR_BOUNDS;
    q->events[(q->head + q->count) % DIV_QUEUE_CAPACITY] = queued;
    ++q->count;
    return DIV_OK;
}

static bool poll_headless(div_platform_t *p, div_platform_event_t *ev)
{
    div_event_queue_t *q = p->window_handle;
    if (!q || !q->count) return false;
    *ev = q->events[q->head];
    q->head = (q->head + 1u) % DIV_QUEUE_CAPACITY;
    --q->count;
    return true;
}

static void update_pad_state(div_platform_t *platform, div_platform_event_t *ev)
{
    uint32_t id = ev->gamepad_id;
    size_t slot = DIV_PAD_COUNT;
    for (size_t i = 0; i < DIV_PAD_COUNT; ++i) {
        if (platform->gamepads[i].connected && platform->gamepads[i].instance_id == id) {
            slot = i;
            break;
        }
    }
    if (ev->kind == DIV_EVENT_GAMEPAD_ADDED) {
        if (slot != DIV_PAD_COUNT) return;
        for (slot = 0; slot < DIV_PAD_COUNT; ++slot) {
            if (!platform->gamepads[slot].connected) break;
        }
        if (slot == DIV_PAD_COUNT) return;
        platform->gamepads[slot] = (div_gamepad_state_t){ .connected = true, .instance_id = id };
        ++platform->active_gamepad_count;
        return;
    }
    if (slot == DIV_PAD_COUNT) return;
    div_gamepad_state_t *pad = &platform->gamepads[slot];
    if (ev->kind == DIV_EVENT_GAMEPAD_REMOVED) {
        *pad = (div_gamepad_state_t){0};
        --platform->active_gamepad_count;
    } else if (ev->kind == DIV_EVENT_GAMEPAD_AXIS) {
        float *axes[] = { &pad->left_x, &pad->left_y, &pad->right_x, &pad->right_y,
                          &pad->left_trigger, &pad->right_trigger };
        if (ev->axis >= 6u) return;
        float min_v = ev->axis < 4u ? -1.0f : 0.0f;
        float val = ev->axis_value;
        if (val != val) val = 0.0f;
        if (val < min_v) val = min_v;
        if (val > 1.0f) val = 1.0f;
        ev->axis_value = val;
        *axes[ev->axis] = val;
    } else if (ev->button < 32u) {
        uint32_t mask = UINT32_C(1) << ev->button;
        if (ev->kind == DIV_EVENT_GAMEPAD_BUTTON_DOWN) pad->buttons |= mask;
        else pad->buttons &= ~mask;
    }
}

static void apply_common_event_flags(div_platform_t *platform, div_platform_event_t *ev)
{
    div_event_kind_t action = ev->kind;
    if (action == DIV_EVENT_KEY_DOWN && !ev->key_repeat) {
        switch (ev->key) {
        case DIV_KEY_F10: action = DIV_EVENT_HOTKEY_PHOTO_MODE; break;
        case DIV_KEY_F11: action = DIV_EVENT_HOTKEY_TOGGLE_RENDER_MODE; break;
        case DIV_KEY_F12: action = DIV_EVENT_HOTKEY_SCREENSHOT; break;
        default: break;
        }
    }
    switch (action) {
    case DIV_EVENT_QUIT: platform->should_quit = true; break;
    case DIV_EVENT_HOTKEY_PHOTO_MODE: platform->photo_mode_requested = true; break;
    case DIV_EVENT_HOTKEY_TOGGLE_RENDER_MODE: platform->render_toggle_requested = true; break;
    case DIV_EVENT_HOTKEY_SCREENSHOT: platform->screenshot_requested = true; break;
    case DIV_EVENT_GAMEPAD_ADDED:
    case DIV_EVENT_GAMEPAD_REMOVED:
    case DIV_EVENT_GAMEPAD_AXIS:
    case DIV_EVENT_GAMEPAD_BUTTON_DOWN:
    case DIV_EVENT_GAMEPAD_BUTTON_UP:
        update_pad_state(platform, ev);
        break;
    case DIV_EVENT_WINDOW_RESIZED:
        platform->width = ev->width;
        platform->height = ev->height;
        div_platform_set_dpi_scale(platform, platform->dpi_scale);
        break;
    default: break;
    }
}

bool div_platform_poll_event(div_platform_t *platform, div_platform_event_t *out_event)
{
    if (!platform || !platform->initialized || !out_event) return false;
    *out_event = (div_platform_event_t){0};
    if (platform->backend == DIV_PLATFORM_X11 && g_x11.commit) {
        size_t copied = div_text_input_copy(out_event->text, sizeof out_event->text,
                                            g_x11.commit + g_x11.commit_pos);
        g_x11.commit_pos += copied;
        if (!copied || !g_x11.commit[g_x11.commit_pos]) x11_clear_commit();
        if (copied) {
            out_event->kind = DIV_EVENT_TEXT_INPUT;
            return true;
        }
    }
    if (platform->backend == DIV_PLATFORM_X11 && g_x11.has_pending_ev) {
        *out_event = g_x11.pending_ev;
        g_x11.has_pending_ev = false;
        apply_common_event_flags(platform, out_event);
        return true;
    }
    if (platform->backend == DIV_PLATFORM_HEADLESS) {
        while (poll_headless(platform, out_event)) {
            if (out_event->kind == DIV_EVENT_TEXT_INPUT && !platform->text_input_active) continue;
            apply_common_event_flags(platform, out_event);
            return true;
        }
        return false;
    }
    if (platform->backend == DIV_PLATFORM_SDL2) {
        uint8_t raw[64];
        while (g_sdl.poll_ev(raw)) {
            uint32_t type = 0; memcpy(&type, raw, 4);
            if (type == 0x100u) {
                out_event->kind = DIV_EVENT_QUIT;
                platform->should_quit = true;
                return true;
            }
            if (type == 0x200u) {
                uint8_t wev = raw[12];
                if (wev == 14u) { out_event->kind = DIV_EVENT_QUIT; platform->should_quit = true; return true; }
                if (wev == 5u || wev == 6u) {
                    int w = 0, h = 0;
                    g_sdl.get_win_size(platform->window_handle, &w, &h);
                    if (w > 0 && h > 0) {
                        platform->width = (uint32_t)w; platform->height = (uint32_t)h;
                        div_platform_set_dpi_scale(platform, platform->dpi_scale);
                        out_event->kind = DIV_EVENT_WINDOW_RESIZED;
                        out_event->width = platform->width; out_event->height = platform->height;
                        return true;
                    }
                }
            } else if (type == 0x300u || type == 0x301u) {
                int32_t sc = 0; memcpy(&sc, raw + 16, 4);
                out_event->kind = (type == 0x300u) ? DIV_EVENT_KEY_DOWN : DIV_EVENT_KEY_UP;
                out_event->key = map_sdl_scancode(sc);
                out_event->key_repeat = (raw[13] != 0u);
                apply_common_event_flags(platform, out_event);
                return true;
            } else if (type == 0x303u) { /* SDL_TEXTINPUT */
                if (!platform->text_input_active) continue;
                uint32_t window_id;
                memcpy(&window_id, raw + 8, sizeof window_id);
                if (window_id != g_sdl.get_win_id(platform->window_handle)) continue;
                if (!div_text_input_copy(out_event->text, sizeof out_event->text, (const char *)raw + 12)) continue;
                out_event->kind = DIV_EVENT_TEXT_INPUT;
                return true;
            } else if (type == 0x400u) {
                int32_t mx = 0, my = 0; memcpy(&mx, raw + 20, 4); memcpy(&my, raw + 24, 4);
                out_event->kind = DIV_EVENT_MOUSE_MOVE;
                out_event->mouse_x = (float)mx; out_event->mouse_y = (float)my;
                return true;
            } else if (type == 0x401u || type == 0x402u) {
                int32_t mx = 0, my = 0; memcpy(&mx, raw + 20, 4); memcpy(&my, raw + 24, 4);
                out_event->kind = (type == 0x401u) ? DIV_EVENT_MOUSE_BUTTON_DOWN : DIV_EVENT_MOUSE_BUTTON_UP;
                out_event->mouse_button = raw[16];
                out_event->mouse_x = (float)mx; out_event->mouse_y = (float)my;
                return true;
            } else if (type == 0x700u || type == 0x701u || type == 0x702u) {
                float tx = 0, ty = 0; memcpy(&tx, raw + 24, 4); memcpy(&ty, raw + 28, 4);
                out_event->kind = (type == 0x700u) ? DIV_EVENT_TOUCH_DOWN :
                                  (type == 0x701u) ? DIV_EVENT_TOUCH_UP : DIV_EVENT_TOUCH_MOVE;
                out_event->touch_x = tx; out_event->touch_y = ty;
                return true;
            }
        }
        return false;
    }
    if (platform->backend == DIV_PLATFORM_X11 && g_x11.display) {
        while (g_x11.pending(g_x11.display) > 0) {
            alignas(unsigned long) uint8_t ev[192];
            (void)g_x11.next_event(g_x11.display, ev);
            if (g_x11.ic && g_x11.filter_event && g_x11.filter_event(ev, 0UL)) continue;
            int type = 0; memcpy(&type, ev, 4);
            if (type == 9 || type == 10) { // FocusIn or FocusOut
                g_x11.focused = type == 9;
                if (g_x11.focused) {
                    if (platform->text_input_active && g_x11.ic && g_x11.set_ic_focus)
                        g_x11.set_ic_focus(g_x11.ic);
                } else if (g_x11.ic && g_x11.unset_ic_focus) {
                    g_x11.unset_ic_focus(g_x11.ic);
                }
                memset(g_x11.key_down, 0, sizeof g_x11.key_down);
                g_x11.has_last_rep = false;
                continue;
            }
            if (type == 2 || type == 3) {
                div_xkey_ev_t kev;
                static_assert(sizeof kev <= sizeof ev);
                memcpy(&kev, ev, sizeof kev);
                unsigned long time = kev.time;
                unsigned int code = kev.keycode;
                bool repeat = g_x11.has_last_rep && time == g_x11.last_rep_time && code == g_x11.last_rep_code;
                g_x11.has_last_rep = false;
                if (code > 255u) continue;
                uint8_t *down = &g_x11.key_down[code >> 3];
                uint8_t mask = (uint8_t)(1u << (code & 7u));
                if (type == 3) {
                    // X11 may insert a synthetic release before each repeated press.
                    if (g_x11.peek_event && g_x11.pending(g_x11.display) > 0) {
                        alignas(unsigned long) uint8_t next[192];
                        div_xkey_ev_t next_key;
                        static_assert(sizeof next_key <= sizeof next);
                        (void)g_x11.peek_event(g_x11.display, next);
                        memcpy(&next_key, next, sizeof next_key);
                        if (next_key.type == 2 && next_key.time == time && next_key.keycode == code) {
                            g_x11.last_rep_time = time;
                            g_x11.last_rep_code = code;
                            g_x11.has_last_rep = true;
                            continue;
                        }
                    }
                    *down &= (uint8_t)~mask;
                } else {
                    out_event->key_repeat = repeat || (*down & mask) != 0;
                    *down |= mask;
                }
                unsigned long ks = g_x11.lookup_keysym(ev, 0);
                if (type == 2 && platform->text_input_active) x11_queue_text(ev, ks, kev.state);
                out_event->kind = (type == 2) ? DIV_EVENT_KEY_DOWN : DIV_EVENT_KEY_UP;
                out_event->key = map_x11_keysym(ks);
                if (g_x11.has_pending_ev) {
                    // Drain the entire IME commit before delivering its triggering key.
                    div_platform_event_t key = *out_event;
                    *out_event = g_x11.pending_ev;
                    g_x11.pending_ev = key;
                    return true;
                }
                apply_common_event_flags(platform, out_event);
                return true;
            }
            if (type == 4 || type == 5) {
                int x = 0, y = 0; unsigned int btn = 0;
                memcpy(&x, ev + 64, 4); memcpy(&y, ev + 68, 4); memcpy(&btn, ev + 84, 4);
                out_event->kind = (type == 4) ? DIV_EVENT_MOUSE_BUTTON_DOWN : DIV_EVENT_MOUSE_BUTTON_UP;
                out_event->mouse_x = (float)x; out_event->mouse_y = (float)y;
                out_event->mouse_button = (uint8_t)btn;
                return true;
            }
            if (type == 6) {
                int x = 0, y = 0; memcpy(&x, ev + 64, 4); memcpy(&y, ev + 68, 4);
                out_event->kind = DIV_EVENT_MOUSE_MOVE;
                out_event->mouse_x = (float)x; out_event->mouse_y = (float)y;
                return true;
            }
            if (type == 22) {
                int w = 0, h = 0; memcpy(&w, ev + 56, 4); memcpy(&h, ev + 60, 4);
                if (w > 0 && h > 0) {
                    platform->width = (uint32_t)w; platform->height = (uint32_t)h;
                    div_platform_set_dpi_scale(platform, platform->dpi_scale);
                    out_event->kind = DIV_EVENT_WINDOW_RESIZED;
                    out_event->width = platform->width; out_event->height = platform->height;
                    return true;
                }
            }
        }
        return false;
    }
    return false;
}

void div_platform_swap_buffers(div_platform_t *platform)
{
    if (platform && platform->initialized && platform->backend == DIV_PLATFORM_SDL2 &&
        platform->window_handle && platform->gl_context_handle) {
        g_sdl.gl_swap(platform->window_handle);
    }
}

div_status_t div_platform_present_rgba(div_platform_t *platform, const uint8_t *rgba,
                                       uint32_t width, uint32_t height, size_t stride_bytes)
{
    if (!platform || !platform->initialized) return DIV_ERR_INVALID;
    if (platform->backend == DIV_PLATFORM_HEADLESS) return DIV_OK;
    if (!rgba || !width || !height || width > INT_MAX || height > INT_MAX ||
        stride_bytes < (size_t)width * 4u) return DIV_ERR_INVALID;
    if (platform->backend == DIV_PLATFORM_SDL2) {
        if (!platform->renderer_handle) return DIV_ERR_UNSUPPORTED;
        if (!platform->texture_handle || platform->texture_w != width || platform->texture_h != height) {
            if (platform->texture_handle) g_sdl.destroy_tex(platform->texture_handle);
            platform->texture_handle = g_sdl.create_tex(
                platform->renderer_handle, 0x16762004u, 1, (int)width, (int)height);
            if (!platform->texture_handle) return DIV_ERR_INTERNAL;
            platform->texture_w = width; platform->texture_h = height;
        }
        if (g_sdl.update_tex(platform->texture_handle, NULL, rgba, (int)stride_bytes) != 0 ||
            g_sdl.ren_clear(platform->renderer_handle) != 0 ||
            g_sdl.ren_copy(platform->renderer_handle, platform->texture_handle, NULL, NULL) != 0)
            return DIV_ERR_INTERNAL;
        g_sdl.ren_present(platform->renderer_handle);
        return DIV_OK;
    }
    if (platform->backend == DIV_PLATFORM_X11 && g_x11.display && g_x11.gc) {
        size_t need = (size_t)width * height * 4u;
        if (need > g_x11.bgra_cap) {
            uint8_t *nb = realloc(g_x11.bgra, need);
            if (!nb) return DIV_ERR_INTERNAL;
            g_x11.bgra = nb; g_x11.bgra_cap = need;
            if (g_x11.image && g_x11.xfree) { (void)g_x11.xfree(g_x11.image); g_x11.image = NULL; }
        }
        for (uint32_t y = 0; y < height; ++y) {
            const uint8_t *src = rgba + (size_t)y * stride_bytes;
            uint8_t *dst = g_x11.bgra + (size_t)y * width * 4u;
            for (uint32_t x = 0; x < width; ++x) {
                dst[x * 4u + 0u] = src[x * 4u + 2u];
                dst[x * 4u + 1u] = src[x * 4u + 1u];
                dst[x * 4u + 2u] = src[x * 4u + 0u];
                dst[x * 4u + 3u] = 255u;
            }
        }
        if (!g_x11.image || g_x11.img_w != width || g_x11.img_h != height) {
            if (g_x11.image && g_x11.xfree) (void)g_x11.xfree(g_x11.image);
            g_x11.image = g_x11.create_image(g_x11.display, g_x11.visual, (unsigned int)g_x11.depth,
                                             2, 0, (char *)g_x11.bgra, width, height, 32, (int)(width * 4u));
            g_x11.img_w = width; g_x11.img_h = height;
        }
        if (g_x11.image) {
            (void)g_x11.put_image(g_x11.display, g_x11.window, g_x11.gc, g_x11.image, 0, 0, 0, 0, width, height);
            (void)g_x11.flush(g_x11.display);
        }
        return DIV_OK;
    }
    return DIV_ERR_UNSUPPORTED;
}

void div_platform_sleep_ms(uint32_t ms)
{
    if (g_sdl_active && g_sdl.delay) {
        g_sdl.delay(ms);
        return;
    }
    struct timespec remaining = {(time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L};
    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR) {}
}

div_gl_proc_t div_platform_gl_get_proc_address(const char *name)
{
    if (name && *name && g_sdl.gl_get_proc) {
        void *p = g_sdl.gl_get_proc(name);
        div_gl_proc_t fn = NULL;
        memcpy(&fn, &p, sizeof(fn));
        return fn;
    }
    return NULL;
}

uint64_t div_platform_ticks_ms(void)
{
    if (g_sdl.get_ticks64) return g_sdl.get_ticks64();
    if (g_sdl.get_ticks) return (uint64_t)g_sdl.get_ticks();
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) == 0)
        return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
    return 0;
}
