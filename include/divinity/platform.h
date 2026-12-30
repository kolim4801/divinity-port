#ifndef DIVINITY_PLATFORM_H
#define DIVINITY_PLATFORM_H

#include "divinity/abi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef DIV_SDL_MAJOR
#ifdef _WIN32
#define DIV_SDL_MAJOR 3
#else
#define DIV_SDL_MAJOR 2
#endif
#endif

typedef uint32_t div_platform_backend_t;
enum {
    DIV_PLATFORM_HEADLESS = 0,
    DIV_PLATFORM_SDL2,
    DIV_PLATFORM_SDL3,
    DIV_PLATFORM_X11
};

typedef uint32_t div_gl_profile_t;
enum {
    DIV_GL_NONE = 0,
    DIV_GL_ES2,
    DIV_GL_DESKTOP_30
};

typedef struct {
    const char *title;
    uint32_t width;
    uint32_t height;
    bool vsync;
    bool fullscreen;
    bool allow_hidpi;
    bool prefer_gles2;
    div_gl_profile_t gl_profile;
    bool headless;
} div_platform_config_t;

typedef uint32_t div_event_kind_t;
enum {
    DIV_EVENT_NONE = 0,
    DIV_EVENT_QUIT,
    DIV_EVENT_KEY_DOWN,
    DIV_EVENT_KEY_UP,
    DIV_EVENT_MOUSE_MOVE,
    DIV_EVENT_MOUSE_BUTTON_DOWN,
    DIV_EVENT_MOUSE_BUTTON_UP,
    DIV_EVENT_MOUSE_WHEEL,
    DIV_EVENT_GAMEPAD_ADDED,
    DIV_EVENT_GAMEPAD_REMOVED,
    DIV_EVENT_GAMEPAD_AXIS,
    DIV_EVENT_GAMEPAD_BUTTON_DOWN,
    DIV_EVENT_GAMEPAD_BUTTON_UP,
    DIV_EVENT_TOUCH_DOWN,
    DIV_EVENT_TOUCH_MOVE,
    DIV_EVENT_TOUCH_UP,
    DIV_EVENT_WINDOW_RESIZED,
    DIV_EVENT_HOTKEY_PHOTO_MODE,
    DIV_EVENT_HOTKEY_TOGGLE_RENDER_MODE,
    DIV_EVENT_HOTKEY_SCREENSHOT,
    DIV_EVENT_TEXT_INPUT
};

typedef uint32_t div_key_code_t;
enum {
    DIV_KEY_UNKNOWN = 0,
    DIV_KEY_ESCAPE,
    DIV_KEY_RETURN,
    DIV_KEY_SPACE,
    DIV_KEY_W,
    DIV_KEY_A,
    DIV_KEY_S,
    DIV_KEY_D,
    DIV_KEY_UP,
    DIV_KEY_DOWN,
    DIV_KEY_LEFT,
    DIV_KEY_RIGHT,
    DIV_KEY_F10,
    DIV_KEY_F11,
    DIV_KEY_F12,
    DIV_KEY_I, DIV_KEY_J, DIV_KEY_M, DIV_KEY_C, DIV_KEY_TAB,
    DIV_KEY_F5, DIV_KEY_F9, DIV_KEY_1, DIV_KEY_2, DIV_KEY_3,
    DIV_KEY_4, DIV_KEY_5, DIV_KEY_6, DIV_KEY_PLUS, DIV_KEY_MINUS,
    DIV_KEY_K, DIV_KEY_T, DIV_KEY_P, DIV_KEY_E, DIV_KEY_BACKSPACE, DIV_KEY_B,
    DIV_KEY_L, DIV_KEY_N, DIV_KEY_LSHIFT, DIV_KEY_RSHIFT, DIV_KEY_COUNT
};

typedef struct {
    bool connected;
    uint32_t instance_id;
    float left_x, left_y, right_x, right_y; /* [-1, 1] */
    float left_trigger, right_trigger;     /* [0, 1] */
    uint32_t buttons;
    char name[64];
} div_gamepad_state_t;

typedef struct {
    div_event_kind_t kind;
    div_key_code_t key;
    bool key_repeat;
    float mouse_x, mouse_y;
    uint8_t mouse_button;
    float wheel_y;
    uint32_t gamepad_id;
    uint8_t axis;    /* Left X/Y, right X/Y, then left/right trigger, starting at zero. */
    float axis_value; /* [-1, 1] for sticks, [0, 1] for triggers. */
    uint8_t button;
    uint64_t touch_id;
    float touch_x, touch_y; /* Normalized window coordinates in [0, 1]. */
    uint32_t width;
    uint32_t height;
    char text[32]; /* NUL-terminated UTF-8 for DIV_EVENT_TEXT_INPUT. */
} div_platform_event_t;

typedef struct {
    div_platform_backend_t backend;
    div_gl_profile_t gl_profile;
    uint32_t width;
    uint32_t height;
    uint32_t drawable_width;
    uint32_t drawable_height;
    float dpi_scale; /* [1, 2] */
    bool should_quit;
    bool photo_mode_requested;
    bool render_toggle_requested;
    bool screenshot_requested;
    uint32_t active_gamepad_count;
    div_gamepad_state_t gamepads[4];
    void *window_handle;
    void *gl_context_handle;
    void *renderer_handle;
    void *texture_handle;
    uint32_t texture_w;
    uint32_t texture_h;
    bool initialized;
    bool text_input_active;
} div_platform_t;

typedef void (*div_gl_proc_t)(void);

div_status_t div_platform_init(div_platform_t *platform,
                               const div_platform_config_t *config);
void div_platform_shutdown(div_platform_t *platform);
void div_platform_set_text_input(div_platform_t *platform, bool active);
bool div_platform_poll_event(div_platform_t *platform, div_platform_event_t *out_event);
void div_platform_swap_buffers(div_platform_t *platform);
div_status_t div_platform_present_rgba(div_platform_t *platform, const uint8_t *rgba,
                                       uint32_t width, uint32_t height, size_t stride_bytes);
void div_platform_sleep_ms(uint32_t ms);
/* Clamp scale to [1, 2]. */
void div_platform_set_dpi_scale(div_platform_t *platform, float scale);
/* Return the connected gamepad with this instance ID, or NULL. */
const div_gamepad_state_t *div_platform_get_gamepad(const div_platform_t *platform,
                                                    uint32_t instance_id);
uint64_t div_platform_ticks_ms(void);
div_gl_proc_t div_platform_gl_get_proc_address(const char *name);
const char *div_platform_backend_name(div_platform_backend_t backend);

/* Queue an event for headless polling. F10/F11/F12 request photo mode, render toggle,
 * and screenshot respectively on non-repeated key down. */
div_status_t div_platform_inject_event(div_platform_t *platform,
                                       const div_platform_event_t *event);

#ifdef __cplusplus
}
#endif

#endif
