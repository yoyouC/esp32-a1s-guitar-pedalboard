#pragma once

#include "pedal/pedal.h"

typedef enum {
    AUDIO_CONTROL_CODEC,
    AUDIO_CONTROL_CHAIN,
    AUDIO_CONTROL_WAIT,
    AUDIO_CONTROL_DONE,
} audio_control_step_t;

// One command at a time. Each CODEC result changes exactly one hardware
// setting; CHAIN changes only digital routing/config. Unmute is last.
static inline audio_control_step_t audio_next_control_step(
    const pedal_settings_t *running, const pedal_settings_t *target,
    bool configured, bool fading, pedal_settings_t *next)
{
    *next = *running;
    if (!configured) {
        if (target->muted && !running->muted) {
            next->muted = true;
            return AUDIO_CONTROL_CODEC;
        }
        if (target->input_gain_db != running->input_gain_db) {
            next->input_gain_db = target->input_gain_db;
            return AUDIO_CONTROL_CODEC;
        }
        if (target->output_volume_db != running->output_volume_db) {
            next->output_volume_db = target->output_volume_db;
            return AUDIO_CONTROL_CODEC;
        }
        *next = *target;
        next->muted = running->muted;
        return AUDIO_CONTROL_CHAIN;
    }
    if (fading) {
        return AUDIO_CONTROL_WAIT;
    }
    if (running->muted != target->muted) {
        next->muted = target->muted;
        return AUDIO_CONTROL_CODEC;
    }
    return AUDIO_CONTROL_DONE;
}
