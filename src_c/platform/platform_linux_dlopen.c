/* SPDX-License-Identifier: GPL-3.0-or-later
 * Portable Linux platform backend: runtime dlopen of libSDL2-2.0.so.0,
 * fallback to libX11.so.6 software XImage, fallback to headless.
 * Zero link-time DT_NEEDED dependencies on SDL2 or X11.
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "divinity/platform.h"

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
    g_sdl = a;
    return true;
}

static div_key_code_t map_sdl_scancode(int32_t sc)
{
    switch (sc) {
    case 41: return DIV_KEY_ESCAPE; case 40: return DIV_KEY_RETURN; case 44: return DIV_KEY_SPACE;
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
    unsigned long (*lookup_keysym)(void *, int);
} x11_api_t;

static x11_api_t g_x11;

static div_key_code_t map_x11_keysym(unsigned long ks)
{
    switch (ks) {
    case 0xFF1BUL: return DIV_KEY_ESCAPE; case 0xFF0DUL: return DIV_KEY_RETURN;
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

static bool x11_start(div_platform_t *p, const div_platform_config_t *cfg)
{
    void *h = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
    if (!h) return false;
    x11_api_t a = { .lib = h };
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
    /* KeyPress|KeyRelease|ButtonPress|ButtonRelease|PointerMotion|Exposure|StructureNotify */
    (void)a.select_input(a.display, a.window, 0x2804FL);
    (void)a.map_window(a.display, a.window);
    a.gc = a.create_gc(a.display, a.window, 0UL, NULL);
    (void)a.flush(a.display);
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

void div_platform_shutdown(div_platform_t *platform)
{
    if (!platform || !platform->initialized) return;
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
            if (g_x11.gc) (void)g_x11.free_gc(g_x11.display, g_x11.gc);
            if (g_x11.window) (void)g_x11.destroy_win(g_x11.display, g_x11.window);
            (void)g_x11.close_display(g_x11.display);
        }
        if (g_x11.image && g_x11.xfree) (void)g_x11.xfree(g_x11.image);
        free(g_x11.bgra);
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
    if (q->count == DIV_QUEUE_CAPACITY) return DIV_ERR_BOUNDS;
    q->events[(q->head + q->count) % DIV_QUEUE_CAPACITY] = *event;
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
    if (platform->backend == DIV_PLATFORM_HEADLESS) {
        if (!poll_headless(platform, out_event)) return false;
        apply_common_event_flags(platform, out_event);
        return true;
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
            uint8_t ev[192];
            (void)g_x11.next_event(g_x11.display, ev);
            int type = 0; memcpy(&type, ev, 4);
            if (type == 2 || type == 3) {
                unsigned long ks = g_x11.lookup_keysym(ev, 0);
                out_event->kind = (type == 2) ? DIV_EVENT_KEY_DOWN : DIV_EVENT_KEY_UP;
                out_event->key = map_x11_keysym(ks);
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
