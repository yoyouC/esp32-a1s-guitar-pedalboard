#include "asato_ce.h"
#include <string.h>

// Native Chorus, Delay and Reverb remain available on ID zero.
static pedal_fx_t effects;

void ce_bind(pedal_chain_t *chain)
{
    effects = (pedal_fx_t){0};
    chain->fx = &effects;
}

#if PEDAL_FX12
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
static portMUX_TYPE color_lock = portMUX_INITIALIZER_UNLOCKED;
static pedal_color_program_t target[PBM_TIME_SLOTS];
static atomic_uint changed;

bool ce_color(unsigned slot, bool set, unsigned *id, float *values, unsigned *count)
{
    if (slot >= PBM_TIME_SLOTS) return false;
    pedal_color_program_t p;
    if (set) {
        const pedal_color_info_t *info = pedal_color_info(*id);
        if (info && !*count) {
            memcpy(values, info->defaults, sizeof(info->defaults));
            *count = info->count;
        }
        if (!pedal_color_prepare(&p, slot, *id, values, *count)) return false;
        portENTER_CRITICAL(&color_lock);
        target[slot] = p;
        atomic_fetch_or_explicit(&changed, 1u << slot, memory_order_release);
        portEXIT_CRITICAL(&color_lock);
    } else {
        portENTER_CRITICAL(&color_lock);
        p = target[slot];
        portEXIT_CRITICAL(&color_lock);
        *id = p.id;
        *count = p.id ? pedal_color_info(p.id)->count : 0;
        memcpy(values, p.raw, sizeof(p.raw));
    }
    return true;
}

void ce_commit_colors(void)
{
    if (!atomic_load_explicit(&changed, memory_order_acquire)) return;
    portENTER_CRITICAL(&color_lock);
    unsigned mask = atomic_exchange(&changed, 0);
    for (unsigned i = 0; i < PBM_TIME_SLOTS; ++i) {
        if (mask & (1u << i)) pedal_color_select(&effects.colors[i], &target[i]);
    }
    portEXIT_CRITICAL(&color_lock);
}
#endif
