// Use the production boot checks. The host exercises numerical tests only.
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "engine.h"

static float delay[PEDAL_DELAY_HISTORY_FRAMES], reverb[PEDAL_REVERB_HISTORY_FRAMES];
static float *s_delay_history = delay, *s_reverb_history = reverb;
static pedal_cab_memory_t cab, *s_cab_memory = &cab;
static uint32_t esp_timer_get_time(void) { return 0; }
static uint32_t elapsed(uint32_t start) { return start; }
static void record_max(uint32_t *max, uint32_t value) { if (*max < value) *max = value; }
#include "../../firmware/components/audio_engine/startup_checks.inc"

int main(void)
{
    uint32_t values[3] = {0};
    assert(target_vector_test(values));
    assert(target_esr13_test());
    assert(target_eq_test(values, values+1, values+2));
    assert(target_space_test(values));
    puts("PASS boot-time numerical checks on host");
}
