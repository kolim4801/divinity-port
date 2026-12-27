#include "divinity/abi.h"

#include <stdio.h>
#include <stdlib.h>

#if defined(__linux__)
#include <stdatomic.h>

static int g_trap_allocs;
static _Atomic size_t g_alloc_count;

/* Link this test with --wrap for malloc, calloc, realloc, free, and aligned allocation APIs. */
void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *ptr, size_t size);
void __real_free(void *ptr);
void *__real_aligned_alloc(size_t alignment, size_t size);
#ifndef _WIN32
int __real_posix_memalign(void **memptr, size_t alignment, size_t size);
#endif

static void count_alloc_call(void)
{
    if (g_trap_allocs != 0) {
        atomic_fetch_add_explicit(&g_alloc_count, 1, memory_order_relaxed);
    }
}

void *__wrap_malloc(size_t size)
{
    count_alloc_call();
    return __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    count_alloc_call();
    return __real_calloc(count, size);
}

void *__wrap_realloc(void *ptr, size_t size)
{
    count_alloc_call();
    return __real_realloc(ptr, size);
}

void __wrap_free(void *ptr)
{
    count_alloc_call();
    __real_free(ptr);
}

void *__wrap_aligned_alloc(size_t alignment, size_t size)
{
    count_alloc_call();
    return __real_aligned_alloc(alignment, size);
}

#ifndef _WIN32
int __wrap_posix_memalign(void **memptr, size_t alignment, size_t size)
{
    count_alloc_call();
    return __real_posix_memalign(memptr, alignment, size);
}
#endif
#endif

static div_status_t exercise_tick_and_snapshot(void)
{
    div_tick_input_batch_t inputs = {.active_mask = 1u};
    div_render_snapshot_t render;
    div_audio_event_batch_t audio;
    div_sha256_t hash;
    uint8_t snap[512];
    size_t snap_len = 0;

    inputs.players[0].move_x = 1;
    for (uint64_t tick = 1; tick <= 1000; ++tick) {
        inputs.tick = tick;
        div_status_t status = div_ada_step_tick(&inputs, &render, &audio);
        if (status != DIV_OK) {
            return status;
        }
    }

    div_status_t status = div_ada_state_sha256(&hash);
    if (status != DIV_OK) {
        return status;
    }
    status = div_ada_serialize_snapshot(snap, sizeof(snap), &snap_len);
    if (status != DIV_OK) {
        return status;
    }
    return div_ada_restore_snapshot(snap, snap_len);
}

int main(void)
{
    divinity_init();
    div_status_t status =
        div_ada_init(DIV_CAMPAIGN_DD1, DIV_RULE_CLASSIC, UINT64_C(0x0123456789ABCDEF));
    if (status != DIV_OK) {
        fprintf(stderr, "div_ada_init failed (%d)\n", (int)status);
        divinity_final();
        return EXIT_FAILURE;
    }

#if defined(__linux__)
    g_trap_allocs = 1;
#endif
    status = exercise_tick_and_snapshot();
    int result = EXIT_SUCCESS;
#if defined(__linux__)
    g_trap_allocs = 0;
    size_t alloc_count = atomic_load_explicit(&g_alloc_count, memory_order_relaxed);
    printf("alloc_count=%zu\n", alloc_count);
    if (alloc_count != 0) {
        result = EXIT_FAILURE;
    }
#else
    puts("Allocation trapping skipped on non-Linux.");
#endif
    if (status != DIV_OK) {
        fprintf(stderr, "Tick or snapshot operation failed (%d)\n", (int)status);
        result = EXIT_FAILURE;
    }

    divinity_final();
    return result;
}
