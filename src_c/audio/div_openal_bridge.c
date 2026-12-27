#include "divinity/audio.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
typedef FARPROC symbol_t;
static SRWLOCK g_alc_lock = SRWLOCK_INIT;
static void alc_lock(void) { AcquireSRWLockExclusive(&g_alc_lock); }
static void alc_unlock(void) { ReleaseSRWLockExclusive(&g_alc_lock); }
#else
#include <dlfcn.h>
#include <pthread.h>
typedef void *symbol_t;
static pthread_mutex_t g_alc_lock = PTHREAD_MUTEX_INITIALIZER;
static void alc_lock(void) { (void)pthread_mutex_lock(&g_alc_lock); }
static void alc_unlock(void) { (void)pthread_mutex_unlock(&g_alc_lock); }
#endif

typedef struct ALCdevice_struct device_t;
typedef struct ALCcontext_struct context_t;

typedef struct {
    device_t *(*open_device)(const char *);
    char (*close_device)(device_t *);
    context_t *(*create_context)(device_t *, const int *);
    void (*destroy_context)(context_t *);
    char (*make_current)(context_t *);
    context_t *(*get_current_context)(void);
    char (*set_thread_context)(context_t *);
    context_t *(*get_thread_context)(void);
    char (*has_extension)(device_t *, const char *);
} alc_api_t;

typedef struct {
    void (*gen_effects)(int, unsigned int *);
    void (*delete_effects)(int, const unsigned int *);
    void (*effect_i)(unsigned int, int, int);
    void (*effect_f)(unsigned int, int, float);
    void (*gen_slots)(int, unsigned int *);
    void (*delete_slots)(int, const unsigned int *);
    void (*slot_i)(unsigned int, int, int);
    void (*slot_f)(unsigned int, int, float);
    int (*get_error)(void);
} efx_api_t;

static void *load_library(void)
{
#ifdef _WIN32
    return LoadLibraryExA("soft_oal.dll", NULL,
                         LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
#elif defined(__APPLE__)
    return dlopen("libopenal.dylib", RTLD_LAZY | RTLD_LOCAL);
#else
    return dlopen("libopenal.so.1", RTLD_LAZY | RTLD_LOCAL);
#endif
}

static void unload_library(void *handle)
{
#ifdef _WIN32
    FreeLibrary(handle);
#else
    dlclose(handle);
#endif
}

static bool resolve(void *handle, const char *name, void *target, size_t size)
{
#ifdef _WIN32
    symbol_t sym = GetProcAddress(handle, name);
#else
    symbol_t sym = dlsym(handle, name);
#endif
    if (sym == NULL || size != sizeof(sym)) return false;
    memcpy(target, &sym, size);
    return true;
}

static bool load_api(void *handle, alc_api_t *api)
{
#define LOAD(field, name) resolve(handle, name, &api->field, sizeof(api->field))
    void *(*alc_get_proc)(device_t *, const char *);
    api->set_thread_context = NULL;
    api->get_thread_context = NULL;
    (void)resolve(handle, "alcSetThreadContext", &api->set_thread_context,
                  sizeof(api->set_thread_context));
    (void)resolve(handle, "alcGetThreadContext", &api->get_thread_context,
                  sizeof(api->get_thread_context));
    if (api->set_thread_context == NULL || api->get_thread_context == NULL) {
        if (resolve(handle, "alcGetProcAddress", &alc_get_proc, sizeof(alc_get_proc))) {
            if (api->set_thread_context == NULL) {
                void *sym = (void *)alc_get_proc(NULL, "alcSetThreadContext");
                if (sym != NULL && sizeof(sym) == sizeof(api->set_thread_context))
                    memcpy(&api->set_thread_context, &sym, sizeof(sym));
            }
            if (api->get_thread_context == NULL) {
                void *sym = (void *)alc_get_proc(NULL, "alcGetThreadContext");
                if (sym != NULL && sizeof(sym) == sizeof(api->get_thread_context))
                    memcpy(&api->get_thread_context, &sym, sizeof(sym));
            }
        }
    }
    return LOAD(close_device, "alcCloseDevice") &&
           LOAD(destroy_context, "alcDestroyContext") &&
           LOAD(make_current, "alcMakeContextCurrent") &&
           LOAD(get_current_context, "alcGetCurrentContext") &&
           LOAD(open_device, "alcOpenDevice") &&
           LOAD(create_context, "alcCreateContext") &&
           LOAD(has_extension, "alcIsExtensionPresent");
#undef LOAD
}

static context_t *get_ctx(const alc_api_t *api)
{
    return api->get_thread_context();
}

static char set_ctx(const alc_api_t *api, context_t *ctx)
{
    return api->set_thread_context(ctx);
}

static bool enter_bridge_context(const alc_api_t *api, context_t *ctx,
                                 context_t **out_prev)
{
    alc_lock();
    *out_prev = get_ctx(api);
    if (!set_ctx(api, ctx)) {
        if (*out_prev != ctx) (void)set_ctx(api, *out_prev);
        alc_unlock();
        return false;
    }
    return true;
}

static void leave_bridge_context(const alc_api_t *api, context_t *ctx,
                                 context_t *prev)
{
    if (get_ctx(api) == ctx && prev != ctx) (void)set_ctx(api, prev);
    alc_unlock();
}

static bool load_efx(void *handle, efx_api_t *api)
{
    void *(*get_proc)(const char *);
    if (!resolve(handle, "alGetProcAddress", &get_proc, sizeof(get_proc)) ||
        !resolve(handle, "alGetError", &api->get_error, sizeof(api->get_error))) return false;
#define LOAD_EFX(field, name) do { \
    void *sym = get_proc(name); \
    if (sym == NULL || sizeof(sym) != sizeof(api->field)) return false; \
    memcpy(&api->field, &sym, sizeof(sym)); \
} while (0)
    LOAD_EFX(gen_effects, "alGenEffects");
    LOAD_EFX(delete_effects, "alDeleteEffects");
    LOAD_EFX(effect_i, "alEffecti");
    LOAD_EFX(effect_f, "alEffectf");
    LOAD_EFX(gen_slots, "alGenAuxiliaryEffectSlots");
    LOAD_EFX(delete_slots, "alDeleteAuxiliaryEffectSlots");
    LOAD_EFX(slot_i, "alAuxiliaryEffectSloti");
    LOAD_EFX(slot_f, "alAuxiliaryEffectSlotf");
#undef LOAD_EFX
    return true;
}

static void delete_efx(const efx_api_t *api, unsigned int effect, unsigned int slot)
{
    if (slot != 0) api->delete_slots(1, &slot);
    if (effect != 0) api->delete_effects(1, &effect);
}

static void reset_bridge(div_openal_bridge_t *bridge, const char *name)
{
    memset(bridge, 0, sizeof(*bridge));
    bridge->status.fallback_active = true;
    snprintf(bridge->status.backend_name, sizeof(bridge->status.backend_name), "%s", name);
}

div_status_t div_openal_bridge_init(div_openal_bridge_t *bridge, bool request_hrtf)
{
    if (bridge == NULL) return DIV_ERR_INVALID;
    reset_bridge(bridge, "pure-c-fdn-fallback");

    void *handle = load_library();
    if (handle == NULL) return DIV_OK;
    alc_api_t api;
    if (!load_api(handle, &api) || api.set_thread_context == NULL ||
        api.get_thread_context == NULL) {
        unload_library(handle);
        return DIV_OK;
    }

    device_t *device = api.open_device(NULL);
    if (device == NULL) {
        unload_library(handle);
        return DIV_OK;
    }

    bool efx = api.has_extension(device, "ALC_EXT_EFX") != 0;
    bool hrtf = api.has_extension(device, "ALC_SOFT_HRTF") != 0;
    const int attributes[] = {0x1992, 1, 0}; /* ALC_HRTF_SOFT, ALC_TRUE */
    context_t *context = api.create_context(device, request_hrtf && hrtf ? attributes : NULL);
    if (!efx) {
        if (context != NULL) api.destroy_context(context);
        api.close_device(device);
        unload_library(handle);
        return DIV_OK;
    }
    context_t *previous = NULL;
    if (context == NULL || !enter_bridge_context(&api, context, &previous)) {
        if (context != NULL) api.destroy_context(context);
        api.close_device(device);
        unload_library(handle);
        return DIV_OK;
    }
    leave_bridge_context(&api, context, previous);

    bridge->lib_handle = handle;
    bridge->device = device;
    bridge->context = context;
    bridge->status.library_loaded = true;
    bridge->status.device_opened = true;
    bridge->status.efx_available = efx;
    bridge->status.hrtf_available = hrtf;
    bridge->status.fallback_active = false;
    snprintf(bridge->status.backend_name, sizeof(bridge->status.backend_name), "openal-soft");
    return DIV_OK;
}

void div_openal_bridge_shutdown(div_openal_bridge_t *bridge)
{
    if (bridge == NULL) return;
    if (bridge->lib_handle != NULL) {
        alc_api_t api;
        if (load_api(bridge->lib_handle, &api)) {
            if (bridge->context != NULL) {
                efx_api_t efx;
                alc_lock();
                context_t *previous = get_ctx(&api);
                if ((api.set_thread_context && api.get_thread_context) ||
                    previous == NULL || previous == bridge->context) {
                    if (set_ctx(&api, bridge->context) &&
                        load_efx(bridge->lib_handle, &efx))
                        delete_efx(&efx, (unsigned int)(uintptr_t)bridge->effect,
                                   (unsigned int)(uintptr_t)bridge->aux_slot);
                    if (get_ctx(&api) == bridge->context)
                        (void)set_ctx(&api, previous == bridge->context ? NULL : previous);
                }
                api.destroy_context(bridge->context);
                if (bridge->device != NULL) api.close_device(bridge->device);
                alc_unlock();
                bridge->device = NULL;
            }
            if (bridge->device != NULL) api.close_device(bridge->device);
        }
        unload_library(bridge->lib_handle);
    }
    reset_bridge(bridge, "shutdown");
}

static bool normalized(float value)
{
    return value >= 0.0f && value <= 1.0f;
}

div_status_t div_openal_bridge_apply_eax(div_openal_bridge_t *bridge,
                                         const div_eax_params_t *params)
{
    if (bridge == NULL || params == NULL) return DIV_ERR_INVALID;
    if (bridge->status.fallback_active || !bridge->status.efx_available) return DIV_OK;

    if (!(params->decay_sec >= 0.05f && params->decay_sec <= 100.0f) ||
        !(params->pre_delay_ms >= 0.0f && params->pre_delay_ms <= 100.0f) ||
        !normalized(params->early_reflection) || !normalized(params->hf_damping) ||
        !normalized(params->wet_send) || !normalized(params->room_gain) ||
        !normalized(params->diffusion)) {
        return DIV_ERR_INVALID;
    }
    alc_api_t alc;
    if (bridge->lib_handle == NULL || !load_api(bridge->lib_handle, &alc) ||
        bridge->context == NULL) return DIV_ERR_INTERNAL;
    context_t *previous = NULL;
    if (!enter_bridge_context(&alc, bridge->context, &previous)) return DIV_ERR_INTERNAL;
    efx_api_t api;
    if (!load_efx(bridge->lib_handle, &api)) {
        leave_bridge_context(&alc, bridge->context, previous);
        return DIV_ERR_UNSUPPORTED;
    }

    unsigned int existing_effect = (unsigned int)(uintptr_t)bridge->effect;
    unsigned int existing_slot = (unsigned int)(uintptr_t)bridge->aux_slot;
    unsigned int effect = existing_effect, slot = existing_slot;
    bool created_effect = false;
    bool created_slot = false;
    (void)api.get_error();
#define AL_CALL(call) do { call; if (api.get_error() != 0) goto al_error; } while (0)
    if (existing_effect == 0) {
        AL_CALL(api.gen_effects(1, &effect));
        created_effect = true;
    }
    AL_CALL(api.effect_i(effect, 0x8001, 0x0001)); /* AL_EFFECT_TYPE, AL_EFFECT_REVERB */
    float decay = params->decay_sec < 0.1f ? 0.1f :
                  (params->decay_sec > 20.0f ? 20.0f : params->decay_sec);
    AL_CALL(api.effect_f(effect, 0x0005, decay));
    AL_CALL(api.effect_f(effect, 0x0002, params->diffusion));
    AL_CALL(api.effect_f(effect, 0x0003, params->room_gain));
    AL_CALL(api.effect_f(effect, 0x0004, 1.0f - params->hf_damping));
    AL_CALL(api.effect_f(effect, 0x0007, params->early_reflection));
    AL_CALL(api.effect_f(effect, 0x0008, params->pre_delay_ms * 0.001f));
    if (existing_slot == 0) {
        AL_CALL(api.gen_slots(1, &slot));
        created_slot = true;
    }
    AL_CALL(api.slot_i(slot, 0x0001, (int)effect));
    AL_CALL(api.slot_f(slot, 0x0002, params->wet_send));
#undef AL_CALL
    bridge->effect = (void *)(uintptr_t)effect;
    bridge->aux_slot = (void *)(uintptr_t)slot;
    leave_bridge_context(&alc, bridge->context, previous);
    return DIV_OK;

al_error:
    delete_efx(&api, created_effect ? effect : 0, created_slot ? slot : 0);
    leave_bridge_context(&alc, bridge->context, previous);
    return DIV_ERR_INTERNAL;
}

div_openal_status_t div_openal_bridge_get_status(const div_openal_bridge_t *bridge)
{
    if (bridge == NULL) return (div_openal_status_t){.fallback_active = true};
    return bridge->status;
}
