#if defined(DIV_PORTABLE_LINUX_DLOPEN)
#include "platform_linux_dlopen.c"
#else
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "divinity/platform.h"
#include "text_input.h"

#include <limits.h>
#include <stdlib.h>

#ifndef DIV_HEADLESS_ONLY
#if DIV_SDL_MAJOR == 3
#include <SDL3/SDL.h>
#elif DIV_SDL_MAJOR == 2
#include <SDL2/SDL.h>
#else
#error "Unsupported SDL major version"
#endif
#endif

#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <time.h>
#endif

#ifndef DIV_HEADLESS_ONLY
#if DIV_SDL_MAJOR == 3
static const SDL_InitFlags DIV_SDL_SUBSYSTEMS = SDL_INIT_VIDEO | SDL_INIT_GAMEPAD;
static char *g_sdl3_text_pending = NULL;
static size_t g_sdl3_text_pos = 0;
static size_t g_sdl3_text_len = 0;

static void clear_sdl3_text(void)
{
    free(g_sdl3_text_pending);
    g_sdl3_text_pending = NULL;
    g_sdl3_text_pos = 0;
    g_sdl3_text_len = 0;
}

static void queue_sdl3_text(const char *text, size_t len)
{
    if (len == SIZE_MAX) return;
    g_sdl3_text_pending = malloc(len + 1u);
    if (!g_sdl3_text_pending) return;
    memcpy(g_sdl3_text_pending, text, len);
    g_sdl3_text_pending[len] = '\0';
    g_sdl3_text_len = len;
}
#else
static const Uint32 DIV_SDL_SUBSYSTEMS = SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER;
#endif
static bool g_sdl_subsystems_started = false;
#endif

#define DIV_PAD_COUNT (sizeof(((div_platform_t *)0)->gamepads) / sizeof(div_gamepad_state_t))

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

static size_t pad_slot(const div_platform_t *platform, uint32_t id)
{
    for (size_t i = 0; i < DIV_PAD_COUNT; ++i) {
        const div_gamepad_state_t *pad = &platform->gamepads[i];
        if (pad->connected && pad->instance_id == id) return i;
    }
    return DIV_PAD_COUNT;
}

const div_gamepad_state_t *div_platform_get_gamepad(const div_platform_t *platform,
                                                    uint32_t instance_id)
{
    if (!platform) return NULL;
    size_t slot = pad_slot(platform, instance_id);
    return slot < DIV_PAD_COUNT ? &platform->gamepads[slot] : NULL;
}

#define DIV_QUEUE_CAPACITY 64u

/* Headless instances own their queue through the otherwise unused window handle. */
typedef struct div_event_queue {
    div_platform_event_t events[DIV_QUEUE_CAPACITY];
    size_t head;
    size_t count;
    const div_platform_t *owner;
    struct div_event_queue *next;
} div_event_queue_t;

static div_event_queue_t *g_headless_queues = NULL;

static bool next_headless_event(div_platform_t *platform, div_platform_event_t *event)
{
    div_event_queue_t *queue = platform->window_handle;
    if (!queue || !queue->count) return false;
    *event = queue->events[queue->head];
    queue->head = (queue->head + 1) % DIV_QUEUE_CAPACITY;
    --queue->count;
    return true;
}
#ifndef DIV_HEADLESS_ONLY

static bool g_sdl_active = false;
static const div_platform_t *g_sdl_owner = NULL;
static bool g_pad_rescan_needed = false;

#if DIV_SDL_MAJOR == 3
typedef SDL_Gamepad div_sdl_pad_t;
#define DIV_PAD_NAME SDL_GetGamepadName
#define DIV_PAD_CLOSE SDL_CloseGamepad
#define DIV_PAD_LOOKUP SDL_GetGamepadFromID
#else
typedef SDL_GameController div_sdl_pad_t;
#define DIV_PAD_NAME SDL_GameControllerName
#define DIV_PAD_CLOSE SDL_GameControllerClose
#define DIV_PAD_LOOKUP SDL_GameControllerFromInstanceID
#endif

static bool open_pad(const div_platform_t *platform, SDL_JoystickID device,
                     div_platform_event_t *event);
static bool update_pad(div_platform_t *platform, div_platform_event_t *event);

static void close_pad(uint32_t id)
{
    div_sdl_pad_t *pad = DIV_PAD_LOOKUP((SDL_JoystickID)id);
    if (pad) DIV_PAD_CLOSE(pad);
}

static uint64_t touch_id(uint64_t device, uint64_t finger)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned int i = 0; i < 8; ++i) {
        hash = (hash ^ ((device >> (i * 8)) & UINT64_C(255))) * UINT64_C(1099511628211);
    }
    for (unsigned int i = 0; i < 8; ++i) {
        hash = (hash ^ ((finger >> (i * 8)) & UINT64_C(255))) * UINT64_C(1099511628211);
    }
    return hash;
}

static void refresh_size(div_platform_t *platform)
{
    SDL_Window *window = platform->window_handle;
    int width = 0, height = 0, pixels_x = 0, pixels_y = 0;
    SDL_GetWindowSize(window, &width, &height);
    if (width <= 0 || height <= 0) return;
    platform->width = (uint32_t)width;
    platform->height = (uint32_t)height;
#if DIV_SDL_MAJOR == 3
    SDL_GetWindowSizeInPixels(window, &pixels_x, &pixels_y);
#else
    if (SDL_GetWindowFlags(window) & SDL_WINDOW_OPENGL) {
        SDL_GL_GetDrawableSize(window, &pixels_x, &pixels_y);
    } else {
#if SDL_VERSION_ATLEAST(2, 26, 0)
        SDL_GetWindowSizeInPixels(window, &pixels_x, &pixels_y);
#else
        SDL_Renderer *renderer = SDL_GetRenderer(window);
        if (renderer && SDL_GetRenderTarget(renderer) != NULL) {
            pixels_x = (int)scaled_size(platform->width, platform->dpi_scale);
            pixels_y = (int)scaled_size(platform->height, platform->dpi_scale);
        } else if (!renderer || SDL_GetRendererOutputSize(renderer, &pixels_x, &pixels_y) != 0) {
            pixels_x = width, pixels_y = height;
        }
#endif
    }
#endif
    div_platform_set_dpi_scale(platform, (float)pixels_x / width);
    if (pixels_x > 0 && pixels_y > 0) {
        platform->drawable_width = (uint32_t)pixels_x;
        platform->drawable_height = (uint32_t)pixels_y;
    }
}

static div_status_t start_sdl(div_platform_t *platform, const div_platform_config_t *config)
{
    const char *title = config->title ? config->title : "Divinity";
#if DIV_SDL_MAJOR == 3
    if (!SDL_InitSubSystem(DIV_SDL_SUBSYSTEMS)) return DIV_ERR_INTERNAL;
    platform->backend = DIV_PLATFORM_SDL3;
    SDL_WindowFlags flags = config->allow_hidpi ? SDL_WINDOW_HIGH_PIXEL_DENSITY : 0;
#else
    if (SDL_InitSubSystem(DIV_SDL_SUBSYSTEMS) != 0) return DIV_ERR_INTERNAL;
    platform->backend = DIV_PLATFORM_SDL2;
    Uint32 flags = config->allow_hidpi ? SDL_WINDOW_ALLOW_HIGHDPI : 0;
#endif
    g_sdl_subsystems_started = true;
    flags |= SDL_WINDOW_RESIZABLE;
    if (config->fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
    if (platform->gl_profile != DIV_GL_NONE) {
        bool es = platform->gl_profile == DIV_GL_ES2;
        flags |= SDL_WINDOW_OPENGL;
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, es ? SDL_GL_CONTEXT_PROFILE_ES : 0);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, es ? 2 : 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    }
#if DIV_SDL_MAJOR == 3
    platform->window_handle = SDL_CreateWindow(title, (int)config->width,
                                               (int)config->height, flags);
#else
    platform->window_handle = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED,
                                               SDL_WINDOWPOS_CENTERED, (int)config->width,
                                               (int)config->height, flags);
#endif
    if (!platform->window_handle) return DIV_ERR_INTERNAL;
    if (platform->gl_profile != DIV_GL_NONE) {
        platform->gl_context_handle = SDL_GL_CreateContext(platform->window_handle);
        if (!platform->gl_context_handle) return DIV_ERR_UNSUPPORTED;
        SDL_GL_SetSwapInterval(config->vsync ? 1 : 0);
    } else {
#if DIV_SDL_MAJOR == 3
        platform->renderer_handle = SDL_CreateRenderer(platform->window_handle, NULL);
        if (!platform->renderer_handle)
            platform->renderer_handle = SDL_CreateRenderer(platform->window_handle, "software");
#else
        platform->renderer_handle = SDL_CreateRenderer(platform->window_handle, -1,
                                                       SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!platform->renderer_handle)
            platform->renderer_handle = SDL_CreateRenderer(platform->window_handle, -1, SDL_RENDERER_SOFTWARE);
#endif
        if (!platform->renderer_handle) return DIV_ERR_INTERNAL;
    }
    refresh_size(platform);
#if DIV_SDL_MAJOR == 3
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; ++i) {
        div_platform_event_t event = {0};
        if (open_pad(platform, ids[i], &event)) {
            if (!update_pad(platform, &event)) close_pad(event.gamepad_id);
        }
    }
    SDL_free(ids);
#else
    int count = SDL_NumJoysticks();
    for (int i = 0; i < count; ++i) {
        div_platform_event_t event = {0};
        if (SDL_IsGameController(i) && open_pad(platform, i, &event)) {
            if (!update_pad(platform, &event)) close_pad(event.gamepad_id);
        }
    }
#endif
    return DIV_OK;
}

static div_key_code_t map_key(SDL_Scancode code)
{
    switch (code) {
    case SDL_SCANCODE_ESCAPE: return DIV_KEY_ESCAPE;
    case SDL_SCANCODE_BACKSPACE: return DIV_KEY_BACKSPACE;
    case SDL_SCANCODE_RETURN: return DIV_KEY_RETURN;
    case SDL_SCANCODE_SPACE: return DIV_KEY_SPACE;
    case SDL_SCANCODE_W: return DIV_KEY_W;
    case SDL_SCANCODE_A: return DIV_KEY_A;
    case SDL_SCANCODE_B: return DIV_KEY_B;
    case SDL_SCANCODE_S: return DIV_KEY_S;
    case SDL_SCANCODE_D: return DIV_KEY_D;
    case SDL_SCANCODE_I: return DIV_KEY_I;
    case SDL_SCANCODE_J: return DIV_KEY_J;
    case SDL_SCANCODE_K: return DIV_KEY_K;
    case SDL_SCANCODE_L: return DIV_KEY_L;
    case SDL_SCANCODE_N: return DIV_KEY_N;
    case SDL_SCANCODE_LSHIFT: return DIV_KEY_LSHIFT;
    case SDL_SCANCODE_RSHIFT: return DIV_KEY_RSHIFT;
    case SDL_SCANCODE_T: return DIV_KEY_T;
    case SDL_SCANCODE_P: return DIV_KEY_P;
    case SDL_SCANCODE_E: return DIV_KEY_E;
    case SDL_SCANCODE_M: return DIV_KEY_M;
    case SDL_SCANCODE_C: return DIV_KEY_C;
    case SDL_SCANCODE_TAB: return DIV_KEY_TAB;
    case SDL_SCANCODE_F5: return DIV_KEY_F5;
    case SDL_SCANCODE_F9: return DIV_KEY_F9;
    case SDL_SCANCODE_1: return DIV_KEY_1;
    case SDL_SCANCODE_2: return DIV_KEY_2;
    case SDL_SCANCODE_3: return DIV_KEY_3;
    case SDL_SCANCODE_4: return DIV_KEY_4;
    case SDL_SCANCODE_5: return DIV_KEY_5;
    case SDL_SCANCODE_6: return DIV_KEY_6;
    case SDL_SCANCODE_EQUALS: case SDL_SCANCODE_KP_PLUS: return DIV_KEY_PLUS;
    case SDL_SCANCODE_MINUS: case SDL_SCANCODE_KP_MINUS: return DIV_KEY_MINUS;
    case SDL_SCANCODE_UP: return DIV_KEY_UP;
    case SDL_SCANCODE_DOWN: return DIV_KEY_DOWN;
    case SDL_SCANCODE_LEFT: return DIV_KEY_LEFT;
    case SDL_SCANCODE_RIGHT: return DIV_KEY_RIGHT;
    case SDL_SCANCODE_F10: return DIV_KEY_F10;
    case SDL_SCANCODE_F11: return DIV_KEY_F11;
    case SDL_SCANCODE_F12: return DIV_KEY_F12;
    default: return DIV_KEY_UNKNOWN;
    }
}

static bool open_pad(const div_platform_t *platform, SDL_JoystickID device,
                     div_platform_event_t *event)
{
    if (platform->active_gamepad_count >= DIV_PAD_COUNT) {
        g_pad_rescan_needed = true;
        return false;
    }
#if DIV_SDL_MAJOR == 3
    SDL_Gamepad *pad = SDL_OpenGamepad(device);
    if (!pad) return false;
    SDL_JoystickID id = SDL_GetGamepadID(pad);
    bool valid = id != 0;
#else
    SDL_GameController *pad = SDL_GameControllerOpen(device);
    if (!pad) return false;
    SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad));
    bool valid = id >= 0;
#endif
    if (!valid || div_platform_get_gamepad(platform, (uint32_t)id)) {
        DIV_PAD_CLOSE(pad);
        return false;
    }
    event->kind = DIV_EVENT_GAMEPAD_ADDED;
    event->gamepad_id = (uint32_t)id;
    return true;
}

static bool next_event(div_platform_t *platform, div_platform_event_t *event)
{
#if DIV_SDL_MAJOR == 3
    if (g_pad_rescan_needed && platform->active_gamepad_count < DIV_PAD_COUNT) {
        int count = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&count);
        bool opened = false;
        for (int i = 0; ids && i < count; ++i) {
            if (open_pad(platform, ids[i], event)) {
                opened = true;
                break;
            }
        }
        SDL_free(ids);
        if (opened) return true;
        g_pad_rescan_needed = false;
    }
#else
    if (g_pad_rescan_needed && platform->active_gamepad_count < DIV_PAD_COUNT) {
        int n = SDL_NumJoysticks();
        bool opened = false;
        for (int i = 0; i < n; ++i) {
            if (SDL_IsGameController(i) && open_pad(platform, i, event)) {
                opened = true;
                break;
            }
        }
        if (opened) return true;
        g_pad_rescan_needed = false;
    }
#endif
    SDL_Event raw;
    while (SDL_PollEvent(&raw)) {
        switch (raw.type) {
#if DIV_SDL_MAJOR == 3
        case SDL_EVENT_QUIT:
            event->kind = DIV_EVENT_QUIT;
            return true;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if (raw.window.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->kind = DIV_EVENT_QUIT;
            return true;
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            if (raw.window.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            if (raw.key.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->kind = raw.type == SDL_EVENT_KEY_DOWN ? DIV_EVENT_KEY_DOWN : DIV_EVENT_KEY_UP;
            event->key = map_key(raw.key.scancode);
            event->key_repeat = raw.key.repeat;
            return true;
        case SDL_EVENT_TEXT_INPUT: {
            if (!platform->text_input_active) continue;
            if (raw.text.windowID != SDL_GetWindowID(platform->window_handle) || !raw.text.text) continue;
            size_t copied = div_text_input_copy(event->text, sizeof event->text, raw.text.text);
            if (!copied) continue;
            size_t total_len = strlen(raw.text.text);
            if (copied < total_len) queue_sdl3_text(raw.text.text + copied, total_len - copied);
            event->kind = DIV_EVENT_TEXT_INPUT;
            return true;
        }
        case SDL_EVENT_GAMEPAD_ADDED:
            if (open_pad(platform, raw.gdevice.which, event)) return true;
            continue;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (!div_platform_get_gamepad(platform, raw.gdevice.which)) continue;
            event->kind = DIV_EVENT_GAMEPAD_REMOVED;
            event->gamepad_id = raw.gdevice.which;
            return true;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            event->kind = DIV_EVENT_GAMEPAD_AXIS;
            event->gamepad_id = raw.gaxis.which;
            event->axis = raw.gaxis.axis;
            event->axis_value = raw.gaxis.value / 32767.0f;
            return true;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            event->kind = raw.gbutton.down ? DIV_EVENT_GAMEPAD_BUTTON_DOWN
                                           : DIV_EVENT_GAMEPAD_BUTTON_UP;
            event->gamepad_id = raw.gbutton.which;
            event->button = raw.gbutton.button;
            return true;
        case SDL_EVENT_MOUSE_MOTION:
            if (raw.motion.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->kind = DIV_EVENT_MOUSE_MOVE;
            event->mouse_x = raw.motion.x;
            event->mouse_y = raw.motion.y;
            return true;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (raw.button.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->kind = raw.button.down ? DIV_EVENT_MOUSE_BUTTON_DOWN : DIV_EVENT_MOUSE_BUTTON_UP;
            event->mouse_button = raw.button.button;
            event->mouse_x = raw.button.x;
            event->mouse_y = raw.button.y;
            return true;
        case SDL_EVENT_MOUSE_WHEEL:
            if (raw.wheel.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->kind = DIV_EVENT_MOUSE_WHEEL;
            event->wheel_y = raw.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -raw.wheel.y : raw.wheel.y;
            return true;
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_CANCELED:
        case SDL_EVENT_FINGER_UP:
            if (raw.tfinger.windowID != 0u &&
                raw.tfinger.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->touch_id = touch_id((uint64_t)raw.tfinger.touchID,
                                       (uint64_t)raw.tfinger.fingerID);
            event->kind = raw.type == SDL_EVENT_FINGER_DOWN ? DIV_EVENT_TOUCH_DOWN :
                          (raw.type == SDL_EVENT_FINGER_UP ||
                           raw.type == SDL_EVENT_FINGER_CANCELED) ? DIV_EVENT_TOUCH_UP : DIV_EVENT_TOUCH_MOVE;
#else
        case SDL_QUIT:
            event->kind = DIV_EVENT_QUIT;
            return true;
        case SDL_WINDOWEVENT:
            if (raw.window.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            if (raw.window.event == SDL_WINDOWEVENT_CLOSE) {
                event->kind = DIV_EVENT_QUIT;
                return true;
            }
            if (raw.window.event != SDL_WINDOWEVENT_SIZE_CHANGED &&
                raw.window.event != SDL_WINDOWEVENT_RESIZED) continue;
            break;
        case SDL_KEYDOWN:
        case SDL_KEYUP:
            if (raw.key.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->kind = raw.type == SDL_KEYDOWN ? DIV_EVENT_KEY_DOWN : DIV_EVENT_KEY_UP;
            event->key = map_key(raw.key.keysym.scancode);
            event->key_repeat = raw.key.repeat;
            return true;
        case SDL_TEXTINPUT:
            if (!platform->text_input_active) continue;
            if (raw.text.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            if (!div_text_input_copy(event->text, sizeof event->text, raw.text.text)) continue;
            event->kind = DIV_EVENT_TEXT_INPUT;
            return true;
#if SDL_VERSION_ATLEAST(2, 0, 22)
        case SDL_TEXTEDITING_EXT:
            SDL_free(raw.editExt.text);
            continue;
#endif
        case SDL_DROPFILE:
        case SDL_DROPTEXT:
            SDL_free(raw.drop.file);
            continue;
        case SDL_CONTROLLERDEVICEADDED:
            if (open_pad(platform, raw.cdevice.which, event)) return true;
            continue;
        case SDL_CONTROLLERDEVICEREMOVED:
            if (!div_platform_get_gamepad(platform, (uint32_t)raw.cdevice.which)) continue;
            event->kind = DIV_EVENT_GAMEPAD_REMOVED;
            event->gamepad_id = (uint32_t)raw.cdevice.which;
            return true;
        case SDL_CONTROLLERAXISMOTION:
            event->kind = DIV_EVENT_GAMEPAD_AXIS;
            event->gamepad_id = (uint32_t)raw.caxis.which;
            event->axis = raw.caxis.axis;
            event->axis_value = raw.caxis.value / 32767.0f;
            return true;
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:
            event->kind = raw.type == SDL_CONTROLLERBUTTONDOWN ? DIV_EVENT_GAMEPAD_BUTTON_DOWN
                                                              : DIV_EVENT_GAMEPAD_BUTTON_UP;
            event->gamepad_id = (uint32_t)raw.cbutton.which;
            event->button = raw.cbutton.button;
            return true;
        case SDL_MOUSEMOTION:
            if (raw.motion.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->kind = DIV_EVENT_MOUSE_MOVE;
            event->mouse_x = raw.motion.x;
            event->mouse_y = raw.motion.y;
            return true;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            if (raw.button.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->kind = raw.type == SDL_MOUSEBUTTONDOWN ? DIV_EVENT_MOUSE_BUTTON_DOWN
                                                         : DIV_EVENT_MOUSE_BUTTON_UP;
            event->mouse_button = raw.button.button;
            event->mouse_x = raw.button.x;
            event->mouse_y = raw.button.y;
            return true;
        case SDL_MOUSEWHEEL:
            if (raw.wheel.windowID != SDL_GetWindowID(platform->window_handle)) continue;
            event->kind = DIV_EVENT_MOUSE_WHEEL;
#if SDL_VERSION_ATLEAST(2, 0, 18)
            event->wheel_y = raw.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -raw.wheel.preciseY
                                                                          : raw.wheel.preciseY;
#else
            event->wheel_y = raw.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -(float)raw.wheel.y
                                                                          : (float)raw.wheel.y;
#endif
            return true;
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
        case SDL_FINGERUP:
#if SDL_VERSION_ATLEAST(2, 0, 12)
            if (raw.tfinger.windowID != 0u &&
                raw.tfinger.windowID != SDL_GetWindowID(platform->window_handle)) continue;
#endif
            event->touch_id = touch_id((uint64_t)raw.tfinger.touchId,
                                       (uint64_t)raw.tfinger.fingerId);
            event->kind = raw.type == SDL_FINGERDOWN ? DIV_EVENT_TOUCH_DOWN :
                          raw.type == SDL_FINGERUP ? DIV_EVENT_TOUCH_UP : DIV_EVENT_TOUCH_MOVE;
#endif
            event->touch_x = raw.tfinger.x;
            event->touch_y = raw.tfinger.y;
            return true;
        default:
            continue;
        }
        refresh_size(platform);
        event->kind = DIV_EVENT_WINDOW_RESIZED;
        event->width = platform->width;
        event->height = platform->height;
        return true;
    }
    return false;
}
#endif

div_status_t div_platform_init(div_platform_t *platform, const div_platform_config_t *config)
{
    if (!platform || !config || !config->width || !config->height ||
        config->gl_profile > DIV_GL_DESKTOP_30) return DIV_ERR_INVALID;
    for (div_event_queue_t *node = g_headless_queues; node; node = node->next) {
        if (node->owner == platform) return DIV_ERR_INVALID;
    }
#ifndef DIV_HEADLESS_ONLY
    if (g_sdl_active && g_sdl_owner == platform) return DIV_ERR_INVALID;
    if (!config->headless) {
        if (config->width > INT_MAX || config->height > INT_MAX) return DIV_ERR_BOUNDS;
        if (g_sdl_active) return DIV_ERR_UNSUPPORTED;
    }
#endif
    *platform = (div_platform_t){
        .width = config->width,
        .height = config->height,
        .gl_profile = config->prefer_gles2 ? DIV_GL_ES2 : config->gl_profile
    };
    div_platform_set_dpi_scale(platform, 1.0f);
#ifdef DIV_HEADLESS_ONLY
    if (true) {
#else
    if (config->headless) {
#endif
        platform->backend = DIV_PLATFORM_HEADLESS;
        platform->gl_profile = DIV_GL_NONE;
        platform->window_handle = calloc(1, sizeof(div_event_queue_t));
        if (!platform->window_handle) return DIV_ERR_INTERNAL;
        div_event_queue_t *queue = platform->window_handle;
        queue->owner = platform;
        queue->next = g_headless_queues;
        g_headless_queues = queue;
    }
#ifndef DIV_HEADLESS_ONLY
    else {
        div_status_t status = start_sdl(platform, config);
        if (status != DIV_OK) {
            if (platform->renderer_handle) SDL_DestroyRenderer(platform->renderer_handle);
            if (platform->gl_context_handle) {
#if DIV_SDL_MAJOR == 3
                SDL_GL_DestroyContext(platform->gl_context_handle);
#else
                SDL_GL_DeleteContext(platform->gl_context_handle);
#endif
            }
            if (platform->window_handle) SDL_DestroyWindow(platform->window_handle);
            if (g_sdl_subsystems_started) {
                SDL_QuitSubSystem(DIV_SDL_SUBSYSTEMS);
                g_sdl_subsystems_started = false;
            }
            *platform = (div_platform_t){0};
            return status;
        }
#if DIV_SDL_MAJOR == 2
        SDL_StopTextInput(); /* SDL2 enables text input by default on desktop. */
#endif
        g_sdl_active = true;
        g_sdl_owner = platform;
    }
#endif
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
#if !defined(DIV_HEADLESS_ONLY) && DIV_SDL_MAJOR == 3
    if (!active && platform == g_sdl_owner) clear_sdl3_text();
#endif
    if (platform->text_input_active == active) return;
#ifndef DIV_HEADLESS_ONLY
#if DIV_SDL_MAJOR == 3
    if (platform->backend == DIV_PLATFORM_SDL3) {
        SDL_Window *window = platform->window_handle;
        if (!window || !(active ? SDL_StartTextInput(window) : SDL_StopTextInput(window))) return;
    }
#else
    if (platform->backend == DIV_PLATFORM_SDL2) {
        if (active) SDL_StartTextInput();
        else SDL_StopTextInput();
    }
#endif
#endif
    platform->text_input_active = active;
}

void div_platform_shutdown(div_platform_t *platform)
{
    if (!platform || !platform->initialized) return;
    div_platform_set_text_input(platform, false);
    if (platform->backend == DIV_PLATFORM_HEADLESS) {
        div_event_queue_t **link = &g_headless_queues;
        while (*link) {
            div_event_queue_t *node = *link;
            if (node->owner == platform && node == platform->window_handle) {
                *link = node->next;
                free(node);
                break;
            }
            link = &node->next;
        }
    }
#ifndef DIV_HEADLESS_ONLY
    else {
        for (size_t i = 0; i < DIV_PAD_COUNT; ++i) {
            if (platform->gamepads[i].connected) close_pad(platform->gamepads[i].instance_id);
        }
        if (platform->gl_context_handle) {
#if DIV_SDL_MAJOR == 3
            SDL_GL_DestroyContext(platform->gl_context_handle);
#else
            SDL_GL_DeleteContext(platform->gl_context_handle);
#endif
        }
        if (platform->texture_handle) SDL_DestroyTexture(platform->texture_handle);
        if (platform->renderer_handle) SDL_DestroyRenderer(platform->renderer_handle);
        SDL_DestroyWindow(platform->window_handle);
        g_sdl_active = false;
        g_sdl_owner = NULL;
        g_pad_rescan_needed = false;
        if (g_sdl_subsystems_started) {
            SDL_QuitSubSystem(DIV_SDL_SUBSYSTEMS);
            g_sdl_subsystems_started = false;
        }
    }
#endif
    *platform = (div_platform_t){0};
}

div_status_t div_platform_inject_event(div_platform_t *platform,
                                       const div_platform_event_t *event)
{
    if (!platform || !platform->initialized || !event) return DIV_ERR_INVALID;
    if (platform->backend != DIV_PLATFORM_HEADLESS) return DIV_ERR_UNSUPPORTED;
    div_event_queue_t *queue = platform->window_handle;
    if (!queue) return DIV_ERR_INVALID;
    div_platform_event_t queued = *event;
    if (event->kind == DIV_EVENT_TEXT_INPUT &&
        !div_text_input_copy(queued.text, sizeof queued.text, event->text)) return DIV_OK;
    if (queue->count == DIV_QUEUE_CAPACITY) return DIV_ERR_BOUNDS;
    size_t tail = (queue->head + queue->count) % DIV_QUEUE_CAPACITY;
    queue->events[tail] = queued;
    ++queue->count;
    return DIV_OK;
}

static bool update_pad(div_platform_t *platform, div_platform_event_t *event)
{
    uint32_t id = event->gamepad_id;
    size_t slot = pad_slot(platform, id);
    if (event->kind == DIV_EVENT_GAMEPAD_ADDED) {
        if (slot != DIV_PAD_COUNT) return true;
        for (slot = 0; slot < DIV_PAD_COUNT; ++slot) {
            if (!platform->gamepads[slot].connected) break;
        }
        if (slot == DIV_PAD_COUNT) return false;
        div_gamepad_state_t *pad = &platform->gamepads[slot];
        *pad = (div_gamepad_state_t){.connected = true, .instance_id = id};
#ifndef DIV_HEADLESS_ONLY
        div_sdl_pad_t *handle = platform->backend == DIV_PLATFORM_HEADLESS ? NULL : DIV_PAD_LOOKUP((SDL_JoystickID)id);
        const char *name = handle ? DIV_PAD_NAME(handle) : NULL;
        if (name) SDL_strlcpy(pad->name, name, sizeof(pad->name));
#endif
        ++platform->active_gamepad_count;
        return true;
    }
    if (slot == DIV_PAD_COUNT) return true;
    div_gamepad_state_t *pad = &platform->gamepads[slot];
    if (event->kind == DIV_EVENT_GAMEPAD_REMOVED) {
#ifndef DIV_HEADLESS_ONLY
        if (platform->backend != DIV_PLATFORM_HEADLESS) close_pad(id);
#endif
        *pad = (div_gamepad_state_t){0};
        --platform->active_gamepad_count;
    } else if (event->kind == DIV_EVENT_GAMEPAD_AXIS) {
        float *axes[] = {&pad->left_x, &pad->left_y, &pad->right_x, &pad->right_y,
                         &pad->left_trigger, &pad->right_trigger};
        if (event->axis >= sizeof(axes) / sizeof(axes[0])) return true;
        float minimum = event->axis < 4 ? -1.0f : 0.0f;
        float value = event->axis_value;
        if (value != value) value = 0.0f;
        if (value < minimum) value = minimum;
        if (value > 1.0f) value = 1.0f;
        event->axis_value = value;
        *axes[event->axis] = value;
    } else if (event->button < 32) {
        uint32_t mask = UINT32_C(1) << event->button;
        if (event->kind == DIV_EVENT_GAMEPAD_BUTTON_DOWN) pad->buttons |= mask;
        else pad->buttons &= ~mask;
    }
    return true;
}

bool div_platform_poll_event(div_platform_t *platform, div_platform_event_t *out_event)
{
    if (!platform || !platform->initialized || !out_event) return false;
    *out_event = (div_platform_event_t){0};
#if !defined(DIV_HEADLESS_ONLY) && DIV_SDL_MAJOR == 3
    if (platform == g_sdl_owner && g_sdl3_text_pending) {
        size_t copied = div_text_input_copy(out_event->text, sizeof out_event->text,
                                            g_sdl3_text_pending + g_sdl3_text_pos);
        g_sdl3_text_pos += copied;
        if (!copied || g_sdl3_text_pos == g_sdl3_text_len) clear_sdl3_text();
        if (copied) {
            out_event->kind = DIV_EVENT_TEXT_INPUT;
            return true;
        }
    }
#endif
    while (platform->backend == DIV_PLATFORM_HEADLESS ? next_headless_event(platform, out_event)
#ifndef DIV_HEADLESS_ONLY
           : next_event(platform, out_event)
#else
           : false
#endif
    ) {
        if (out_event->kind == DIV_EVENT_TEXT_INPUT && !platform->text_input_active) continue;

    div_event_kind_t action = out_event->kind;
    if (action == DIV_EVENT_KEY_DOWN && !out_event->key_repeat) {
        switch (out_event->key) {
        case DIV_KEY_F10: action = DIV_EVENT_HOTKEY_PHOTO_MODE; break;
        case DIV_KEY_F11: action = DIV_EVENT_HOTKEY_TOGGLE_RENDER_MODE; break;
        case DIV_KEY_F12: action = DIV_EVENT_HOTKEY_SCREENSHOT; break;
        default: break;
        }
    }
    switch (action) {
    case DIV_EVENT_QUIT:
        platform->should_quit = true;
        break;
    case DIV_EVENT_HOTKEY_PHOTO_MODE:
        platform->photo_mode_requested = true;
        break;
    case DIV_EVENT_HOTKEY_TOGGLE_RENDER_MODE:
        platform->render_toggle_requested = true;
        break;
    case DIV_EVENT_HOTKEY_SCREENSHOT:
        platform->screenshot_requested = true;
        break;
    case DIV_EVENT_GAMEPAD_ADDED:
    case DIV_EVENT_GAMEPAD_REMOVED:
    case DIV_EVENT_GAMEPAD_AXIS:
    case DIV_EVENT_GAMEPAD_BUTTON_DOWN:
    case DIV_EVENT_GAMEPAD_BUTTON_UP:
        if (action == DIV_EVENT_GAMEPAD_ADDED && !update_pad(platform, out_event)) {
            *out_event = (div_platform_event_t){0};
            continue;
        }
        if (action != DIV_EVENT_GAMEPAD_ADDED) update_pad(platform, out_event);
        break;
    case DIV_EVENT_WINDOW_RESIZED:
        if (platform->backend == DIV_PLATFORM_HEADLESS) {
            platform->width = out_event->width;
            platform->height = out_event->height;
            div_platform_set_dpi_scale(platform, platform->dpi_scale);
        }
        break;
    default:
        break;
    }
        return true;
    }
    return false;
}

void div_platform_swap_buffers(div_platform_t *platform)
{
#ifndef DIV_HEADLESS_ONLY
    if (platform && platform->initialized && platform->backend != DIV_PLATFORM_HEADLESS &&
        platform->window_handle && platform->gl_context_handle)
        SDL_GL_SwapWindow(platform->window_handle);
#else
    (void)platform;
#endif
}

div_status_t div_platform_present_rgba(div_platform_t *platform, const uint8_t *rgba,
                                       uint32_t width, uint32_t height, size_t stride_bytes)
{
    if (!platform || !platform->initialized) return DIV_ERR_INVALID;
    if (platform->backend == DIV_PLATFORM_HEADLESS) return DIV_OK;
    if (!rgba || !width || !height || width > INT_MAX || height > INT_MAX ||
#if SIZE_MAX <= UINT32_MAX
        width > SIZE_MAX / 4 ||
#endif
        stride_bytes < (size_t)width * 4 ||
        stride_bytes > INT_MAX || (size_t)(height - 1) > (SIZE_MAX - (size_t)width * 4) / stride_bytes)
        return DIV_ERR_INVALID;
#ifndef DIV_HEADLESS_ONLY
    SDL_Renderer *renderer = platform->renderer_handle;
    if (!renderer) return DIV_ERR_UNSUPPORTED;
    if (!platform->texture_handle || platform->texture_w != width || platform->texture_h != height) {
        if (platform->texture_handle) SDL_DestroyTexture(platform->texture_handle);
        platform->texture_handle = NULL;
        platform->texture_w = 0;
        platform->texture_h = 0;
#ifndef SDL_PIXELFORMAT_RGBA32
#define SDL_PIXELFORMAT_RGBA32 SDL_PIXELFORMAT_ABGR8888
#endif
        platform->texture_handle = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                                      SDL_TEXTUREACCESS_STREAMING, (int)width, (int)height);
        if (!platform->texture_handle) return DIV_ERR_INTERNAL;
        platform->texture_w = width;
        platform->texture_h = height;
    }
#if DIV_SDL_MAJOR == 3
    if (!SDL_UpdateTexture(platform->texture_handle, NULL, rgba, (int)stride_bytes) ||
        !SDL_RenderClear(renderer) || !SDL_RenderTexture(renderer, platform->texture_handle, NULL, NULL) ||
        !SDL_RenderPresent(renderer)) return DIV_ERR_INTERNAL;
#else
    if (SDL_UpdateTexture(platform->texture_handle, NULL, rgba, (int)stride_bytes) != 0 ||
        SDL_RenderClear(renderer) != 0 || SDL_RenderCopy(renderer, platform->texture_handle, NULL, NULL) != 0)
        return DIV_ERR_INTERNAL;
    SDL_RenderPresent(renderer);
#endif
    return DIV_OK;
#else
    return DIV_ERR_UNSUPPORTED;
#endif
}

void div_platform_sleep_ms(uint32_t ms)
{
#ifndef DIV_HEADLESS_ONLY
    if (g_sdl_active) {
        SDL_Delay(ms);
        return;
    }
#endif
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec remaining = {(time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L};
    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR) {}
#endif
}

div_gl_proc_t div_platform_gl_get_proc_address(const char *name)
{
#ifndef DIV_HEADLESS_ONLY
    if (name && *name) return (div_gl_proc_t)SDL_GL_GetProcAddress(name);
#else
    (void)name;
#endif
    return NULL;
}

uint64_t div_platform_ticks_ms(void)
{
#ifndef DIV_HEADLESS_ONLY
#if DIV_SDL_MAJOR == 3
    return SDL_GetTicks();
#elif SDL_VERSION_ATLEAST(2, 0, 18)
    return SDL_GetTicks64();
#else
#define DIV_USE_OS_TICKS 1
#endif
#else
#define DIV_USE_OS_TICKS 1
#endif
#ifdef DIV_USE_OS_TICKS
#ifdef _WIN32
    return GetTickCount64();
#else
#ifdef CLOCK_MONOTONIC
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) == 0)
        return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
#endif
    clock_t ticks = clock();
    if (ticks == (clock_t)-1) return 0;
    return (uint64_t)(ticks / CLOCKS_PER_SEC) * 1000u +
           (uint64_t)(ticks % CLOCKS_PER_SEC) * 1000u / CLOCKS_PER_SEC;
#endif
#undef DIV_USE_OS_TICKS
#endif
}
#endif
