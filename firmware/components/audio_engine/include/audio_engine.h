#pragma once

#include "board_a1s.h"
#include "pedal/metrics.h"

// Two EQ banks, a transition scratch block and a larger command snapshot.
enum { AUDIO_TASK_STACK_BYTES = 16384 };

typedef struct {
    bool attempted;
    bool passed;
    size_t remaining_bytes;
    size_t largest_bytes;
} audio_history_probe_t;

#if PEDAL_CHAIN_IO_PROFILE
typedef struct {
    uint64_t rx_wait_us, dsp_us, tx_us, other_us;
} audio_io_sums_t;
#endif

typedef struct {
    pedal_settings_t active;
    pedal_settings_t target;
    bool ready;
    bool fault;
    bool target_vector_passed;
    bool psram_initialized;
    bool heap_minimum_started;
    size_t psram_bytes;
    audio_history_probe_t internal_probe;
    audio_history_probe_t psram_probe;
    uint32_t accepted_revision;
    uint32_t applied_revision;
    uint64_t frames;
    uint64_t timestamp_us;
    uint64_t meter_timestamp_us;
    uint32_t loop_cursor;
    uint32_t loop_wraps;
    uint32_t loop_source_max_us;
    uint32_t read_errors;
    uint32_t write_errors;
    uint32_t dsp_errors;
    uint32_t control_errors;
    uint32_t snapshot_drops;
    uint32_t wave_drops;
    uint64_t control_blocks;
    uint64_t transition_blocks;
    uint32_t transition_max_us;
    uint32_t target_dynamics_benchmark_max_us;
    uint32_t target_ts9_benchmark_max_us;
    uint32_t target_m2_benchmark_max_us;
    uint32_t target_eq_benchmark_max_us;
    uint32_t target_eq_full_chain_max_us;
    uint32_t target_eq_transition_max_us;
    uint32_t target_space_benchmark_max_us;
    pedal_dynamics_status_t dynamics;
    uint64_t control_total_us;
    uint64_t dsp_total_us;
    uint64_t service_total_us;
#if PEDAL_CHAIN_IO_PROFILE
    audio_io_sums_t io_all, io_late;
#endif
    uint32_t control_max_us;
    uint32_t dsp_max_us;
    uint32_t rx_call_max_us;
    uint32_t tx_call_max_us;
    uint32_t service_max_us;
    uint64_t slowest_frame;
    uint32_t slowest_revision;
    uint32_t slowest_dsp_us;
    uint32_t slowest_control_us;
    uint32_t slowest_tx_call_us;
    const char *error_stage;
    esp_err_t error_code;
    board_audio_status_t board;
    pedal_timing_t ready_to_submit;
    pedal_level_t levels[PEDAL_METER_LANES];
} audio_snapshot_t;

// Queue and snapshot storage are initialized before USB starts.
esp_err_t audio_engine_start(void);
// Bounded, atomic target update. Caller is non-realtime; accepted != applied.
esp_err_t audio_submit(const pedal_patch_t *patch, uint32_t *revision);
// Toggle one slot against the latest accepted settings under the same lock as audio_submit.
esp_err_t audio_toggle_slot(pedal_slot_t slot, uint32_t *revision);
void audio_snapshot(audio_snapshot_t *out);
uint32_t audio_loop_frames(void);
void audio_wave(pedal_wave_t *out);
size_t audio_stack_free_bytes(void);
const char *audio_delay_history_memory(void);
const char *audio_reverb_history_memory(void);
const char *audio_cab_history_memory(void);
#if PEDAL_MODULE_PROFILE
void audio_profile_snapshot(pedal_profile_report_t *out);
#endif
#if PEDAL_MYGO_LCD
// Single consumer owns the buffer from completion until the next request.
bool audio_pitch_request(float samples[640]);
#endif
