#pragma once

#include "esp_cpu.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "pedal/pedal.h"

// Measured once at application startup, before the audio/diagnostic tasks.
extern uint32_t pedal_target_model_init_cycles;

#ifndef PEDAL_DELAY_INTERNAL
#define PEDAL_DELAY_INTERNAL 0
#endif

// Memory policy is shared by normal and diagnostic firmware. No silent fallback.
static inline float *pedal_target_delay_alloc(void)
{
    uint32_t caps = PEDAL_DELAY_INTERNAL ? MALLOC_CAP_INTERNAL : MALLOC_CAP_SPIRAM;
    return heap_caps_malloc(PEDAL_DELAY_HISTORY_FRAMES * sizeof(float), caps | MALLOC_CAP_8BIT);
}

static inline const char *pedal_target_memory_kind(const void *ptr)
{
    if (!ptr) {
        return "unallocated";
    }
    return esp_ptr_internal(ptr) ? "internal" : esp_ptr_external_ram(ptr) ? "psram" : "unknown";
}

static inline IRAM_ATTR uint32_t pedal_target_cycle_count(void)
{
    return esp_cpu_get_cycle_count();
}
