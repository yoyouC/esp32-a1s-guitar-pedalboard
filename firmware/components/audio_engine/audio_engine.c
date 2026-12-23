#if PEDAL_ASATO_MINI
#include "engine.h"
#include "asato_ce.h"
#endif
#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "audio_engine.h"
#include "control_step.h"
#include <loop_source.h>
#include "pedal_target.h"

#ifndef PEDAL_AUDIO_TASK_PRIORITY
#define PEDAL_AUDIO_TASK_PRIORITY 10
#endif
_Static_assert(PEDAL_AUDIO_TASK_PRIORITY > 0 && PEDAL_AUDIO_TASK_PRIORITY < configMAX_PRIORITIES,
               "Audio priority must fit the FreeRTOS application range");

enum {
    COMMAND_CAPACITY = 8,
    HISTORY_DELAY_BYTES = PEDAL_SAMPLE_RATE_HZ / 2 * sizeof(float),
    HISTORY_REVERB_BYTES = PEDAL_SAMPLE_RATE_HZ / 5 * sizeof(float),
};


typedef struct {
    pedal_settings_t settings;
    pedal_chain_config_t config;
    float attenuation;
    uint32_t revision;
} audio_command_t;

static QueueHandle_t s_queue;
static SemaphoreHandle_t s_state_lock;
static SemaphoreHandle_t s_wave_lock;
static SemaphoreHandle_t s_submit_lock;
static TaskHandle_t s_audio_task;
static audio_snapshot_t s_snapshot;
static pedal_settings_t s_target;
static uint32_t s_accepted_revision;
static atomic_bool s_available;
static atomic_bool s_fault;
static pedal_wave_t s_waves[2];
static unsigned s_published_wave;
static float *s_chorus_history;
static float *s_delay_history;
static float *s_reverb_history;
static pedal_cab_memory_t *s_cab_memory;
static loop_source_t s_loop;
#if PEDAL_MODULE_PROFILE
static pedal_profile_t s_profile;
static pedal_profile_report_t s_profile_published;
#endif

static uint32_t elapsed(uint32_t start)
{
    return (uint32_t)esp_timer_get_time() - start;
}

static void record_max(uint32_t *maximum, uint32_t value)
{
    if (value > *maximum) {
        *maximum = value;
    }
}

static void publish(audio_snapshot_t *state)
{
    state->timestamp_us = esp_timer_get_time();
    if (xSemaphoreTake(s_state_lock, 0) == pdTRUE) {
        s_snapshot = *state;
#if PEDAL_MODULE_PROFILE
        uint64_t blocks = s_profile.report.blocks[0] + s_profile.report.blocks[1];
        uint64_t published = s_profile_published.blocks[0] + s_profile_published.blocks[1];
        if (!published || blocks - published >= PEDAL_SAMPLE_RATE_HZ / PEDAL_BLOCK_FRAMES) {
            s_profile_published = s_profile.report;
        }
#endif
        xSemaphoreGive(s_state_lock);
    } else {
        ++state->snapshot_drops;
    }
}

void audio_snapshot(audio_snapshot_t *out)
{
    xSemaphoreTake(s_submit_lock, portMAX_DELAY);
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    *out = s_snapshot;
    xSemaphoreGive(s_state_lock);
    out->target = s_target;
    out->accepted_revision = s_accepted_revision;
    xSemaphoreGive(s_submit_lock);
}

uint32_t audio_loop_frames(void)
{
    return s_loop.frames;
}

void audio_wave(pedal_wave_t *out)
{
    xSemaphoreTake(s_wave_lock, portMAX_DELAY);
    *out = s_waves[s_published_wave];
    xSemaphoreGive(s_wave_lock);
}

size_t audio_stack_free_bytes(void)
{
    return s_audio_task ? uxTaskGetStackHighWaterMark(s_audio_task) : 0;
}

const char *audio_delay_history_memory(void)
{
    return pedal_target_memory_kind(s_delay_history);
}

const char *audio_reverb_history_memory(void)
{
    return pedal_target_memory_kind(s_reverb_history);
}

const char *audio_cab_history_memory(void)
{
    return pedal_target_memory_kind(s_cab_memory);
}

#if PEDAL_MODULE_PROFILE
void audio_profile_snapshot(pedal_profile_report_t *out)
{
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    *out = s_profile_published;
    xSemaphoreGive(s_state_lock);
}
#endif

static esp_err_t lock_submit(uint32_t *revision)
{
    if (!revision || !atomic_load(&s_available) || atomic_load(&s_fault)) {
        return ESP_ERR_INVALID_STATE;
    }
    return xSemaphoreTake(s_submit_lock, pdMS_TO_TICKS(20)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t submit_locked(const pedal_patch_t *patch, uint32_t *revision)
{
    audio_command_t command;
    esp_err_t result = ESP_ERR_INVALID_ARG;
    if (pedal_settings_merge(&s_target, patch, &command.settings) &&
            (!command.settings.loop_enabled || s_loop.frames != 0) &&
            pedal_chain_configure(&command.settings, &command.config)) {
        int dac_db = pedal_dac_attenuation_db(command.settings.output_volume_db);
        command.attenuation = powf(10.0f, (float)dac_db / 20.0f);
        command.revision = s_accepted_revision + 1;
        if (!atomic_load(&s_fault) && xQueueSend(s_queue, &command, 0) == pdTRUE) {
            s_target = command.settings;
            s_accepted_revision = command.revision;
            *revision = command.revision;
            result = ESP_OK;
        } else {
            result = atomic_load(&s_fault) ? ESP_ERR_INVALID_STATE : ESP_ERR_TIMEOUT;
        }
    }
    return result;
}

esp_err_t audio_submit(const pedal_patch_t *patch, uint32_t *revision)
{
    esp_err_t result = lock_submit(revision);
    if (result == ESP_OK) {
        result = submit_locked(patch, revision);
        xSemaphoreGive(s_submit_lock);
    }
    return result;
}

esp_err_t audio_toggle_slot(pedal_slot_t slot, uint32_t *revision)
{
    esp_err_t result = lock_submit(revision);
    if (result == ESP_OK) {
        pedal_patch_t patch;
        result = pedal_slot_toggle_patch(&s_target, slot, &patch) ?
                 submit_locked(&patch, revision) : ESP_ERR_INVALID_ARG;
        xSemaphoreGive(s_submit_lock);
    }
    return result;
}

static void latch_fault(audio_snapshot_t *state, const char *stage, esp_err_t error)
{
    atomic_store(&s_fault, true);
    atomic_store(&s_available, false);
    state->fault = true;
    state->ready = false;
    state->active.muted = true;
    state->error_stage = stage;
    state->error_code = error;
    board_a1s_fault_mute();
    board_a1s_status(&state->board);
    publish(state);
}

// Verify the same production DSP binary on Xtensa before enabling the I2S stream.
static bool target_vector_test(uint32_t *benchmark_max)
{
    pedal_chain_t chain;
    if (!pedal_chain_prepare(&chain, PEDAL_SAMPLE_RATE_HZ, PEDAL_BLOCK_FRAMES)) {
        return false;
    }
    int32_t pcm[PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS];
    for (unsigned i = 0; i < PEDAL_BLOCK_FRAMES; ++i) {
        pcm[2 * i] = INT32_MIN + 7 * (int32_t)i;
        pcm[2 * i + 1] = INT32_MAX - 11 * (int32_t)i;
    }
    pedal_settings_t settings = pedal_default_settings();
    settings.input = PEDAL_INPUT_RIGHT;
    settings.muted = false;
    if (!pedal_process_pcm(&chain, &settings, pcm, pcm)) {
        return false;
    }
    for (unsigned i = 0; i < PEDAL_BLOCK_FRAMES; ++i) {
        if (pcm[2 * i] != INT32_MAX - 11 * (int32_t)i || pcm[2 * i + 1] != pcm[2 * i]) {
            return false;
        }
    }
    settings.muted = true;
    if (!pedal_process_pcm(&chain, &settings, pcm, pcm)) {
        return false;
    }
    for (unsigned i = 0; i < PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS; ++i) {
        if (pcm[i]) {
            return false;
        }
    }
    float block[PEDAL_BLOCK_FRAMES] = {0.25f, -0.5f, 0.75f};
    if (!pedal_chain_process(&chain, block) || block[0] != 0.25f || block[1] != -0.5f ||
            block[2] != 0.75f || block[127] != 0.0f || pedal_float_to_pcm(-1.0f) != INT32_MIN) {
        return false;
    }
    // Strong deterministic input exercises compression above threshold even with no guitar plugged in.
    settings.noise_gate_enabled = settings.compressor_enabled = true;
    settings.gate_threshold_dbfs = -40;
    pedal_chain_config_t config;
    if (!pedal_chain_configure(&settings, &config)) {
        return false;
    }
    pedal_chain_apply(&chain, &config);
    for (unsigned n = 0; n < 20; ++n) {
        for (unsigned i = 0; i < PEDAL_BLOCK_FRAMES; ++i) {
            block[i] = 0.4f;
        }
        uint32_t start = (uint32_t)esp_timer_get_time();
        if (!pedal_chain_process(&chain, block)) {
            return false;
        }
        record_max(benchmark_max, elapsed(start));
    }
    if (fabsf(block[127] - 0.2f) > 0.001f || pedal_chain_transitioning(&chain)) {
        return false;
    }
    pedal_chain_reset(&chain);
    for (unsigned i = 0; i < PEDAL_BLOCK_FRAMES; ++i) {
        block[i] = 0.001f;
    }
    return pedal_chain_process(&chain, block) && block[127] == 0.0f;
}

#include "model/asato_model.h"
static bool target_esr13_test(void)
{
    asato_model_coeff_t coeff = {0};
    asato_model_state_t state;
    for (unsigned id = FX_OPTO; id < ASATO_MODEL_COUNT; ++id) {
        const asato_model_info_t *info = asato_model_info(id);
        if (id > FX_DYNA && id < OPEN_DRIVE) continue; // Reserved for time effects.
        if (!info || !asato_model_prepare(id, &coeff, info->defaults, info->knob_count)) return false;
        asato_model_reset(id, &state);
        float x[128] = {.25f};
        asato_model_process(id, &state, &coeff, x, x, 128);
        bool signal = false;
        for (unsigned i = 0; i < 128; ++i) {
            if (!isfinite(x[i])) return false;
            signal |= x[i] != 0;
        }
        if (!signal) return false;
    }
    return true;
}
static bool target_eq_test(uint32_t *eq_max, uint32_t *chain_max, uint32_t *transition_max)
{
    // Independent SciPy float64 bilinear/SOS reference (last sample in each block).
    static const float checkpoints[] = {
        0.0f, 0.0f, 0.0036437548f, 0.0189219282f,
        0.1142794063f, 0.2075312274f, -0.1519737969f, 0.1175533380f,
        0.1665924507f, -0.2749912490f, 0.1337068810f, 0.1381850538f,
        0.0148677358f, 0.0100232264f, 0.0048492845f, 0.0012897070f,
    };
    pedal_chain_t chain;
    pedal_chain_config_t config;
    pedal_settings_t settings = pedal_default_settings();
    const int gains[PEDAL_EQ_BANDS] = {12, -12, 6, -6, 12};
    settings.eq_enabled = true;
    memcpy(settings.eq_gain_db, gains, sizeof(gains));
    if (!pedal_chain_prepare(&chain, PEDAL_SAMPLE_RATE_HZ, PEDAL_BLOCK_FRAMES) ||
            !pedal_chain_configure(&settings, &config)) {
        return false;
    }
    pedal_chain_apply(&chain, &config);
    pedal_chain_reset(&chain);
    float block[PEDAL_BLOCK_FRAMES];
    for (unsigned n = 0; n < sizeof(checkpoints) / sizeof(checkpoints[0]); ++n) {
        for (unsigned i = 0; i < PEDAL_BLOCK_FRAMES; ++i) {
            unsigned k = n * PEDAL_BLOCK_FRAMES + i;
            block[i] = n < 2 || n >= 12 ? 0.0f :
                       n < 4 ? (k % 31 == 0 ? (k % 2 ? 0.5f : -0.5f) : 0.0f) :
                       (float)((int)(k % 97) - 48) / 128.0f;
        }
        uint32_t start = (uint32_t)esp_timer_get_time();
        if (!pedal_chain_process(&chain, block)) {
            return false;
        }
        record_max(eq_max, elapsed(start));
        if (!isfinite(block[PEDAL_BLOCK_FRAMES - 1]) ||
                fabsf(block[PEDAL_BLOCK_FRAMES - 1] - checkpoints[n]) > 0.0005f) {
            return false;
        }
    }
    settings.noise_gate_enabled = settings.compressor_enabled = true;
    asato_engine_bind(&chain);
    settings.overdrive_enabled = true;
    for (unsigned pass = 0; pass < 3; ++pass) {
        for (unsigned band = 0; band < PEDAL_EQ_BANDS; ++band) {
            settings.eq_gain_db[band] = pass % 2 ? -12 : 12;
        }
        if (!pedal_chain_configure(&settings, &config)) {
            return false;
        }
        pedal_chain_apply(&chain, &config);
        for (unsigned n = 0; n < 24; ++n) {
            bool fading = pedal_chain_transitioning(&chain);
            for (unsigned i = 0; i < PEDAL_BLOCK_FRAMES; ++i) {
                block[i] = (float)((int)((n * PEDAL_BLOCK_FRAMES + i) % 97) - 48) / 64.0f;
            }
            uint32_t start = (uint32_t)esp_timer_get_time();
            if (!pedal_chain_process(&chain, block)) {
                return false;
            }
            record_max(fading ? transition_max : chain_max, elapsed(start));
            for (unsigned i = 0; i < PEDAL_BLOCK_FRAMES; ++i) {
                if (!isfinite(block[i]) || fabsf(block[i]) > 64.0f) {
                    return false;
                }
            }
        }
        if (pedal_chain_transitioning(&chain)) {
            return false;
        }
    }
    return true;
}

static bool target_space_test(uint32_t *space_max)
{
    pedal_chain_t chain;
    pedal_chain_config_t config;
    pedal_settings_t settings = pedal_default_settings();
    settings.delay_enabled = true;
    settings.delay_time_ms = 20;
    settings.delay_feedback_pct = 50;
    settings.delay_mix_pct = 50;
    if (!s_delay_history || !s_reverb_history || !s_cab_memory ||
            !pedal_chain_prepare_with_buffers(&chain, PEDAL_SAMPLE_RATE_HZ,
                    PEDAL_BLOCK_FRAMES, s_delay_history, s_reverb_history, s_cab_memory) ||
            !pedal_chain_configure(&settings, &config)) {
        return false;
    }
    pedal_chain_apply(&chain, &config);
    pedal_chain_reset(&chain);
    for (unsigned n = 0; n < 24; ++n) {
        float block[PEDAL_BLOCK_FRAMES] = {0};
        block[0] = n == 0 ? 0.5f : 0.0f;
        if (!pedal_chain_process(&chain, block)) {
            return false;
        }
        for (unsigned i = 0; i < PEDAL_BLOCK_FRAMES; ++i) {
            unsigned frame = n * PEDAL_BLOCK_FRAMES + i;
            float expected = frame == 0 || frame == 960 ? 0.25f :
                             frame == 1920 ? 0.125f : frame == 2880 ? 0.0625f : 0.0f;
            if (fabsf(block[i] - expected) > 1e-6f) {
                return false;
            }
        }
    }
    settings.delay_enabled = false;
    settings.reverb_enabled = true;
    settings.reverb_mix_pct = 50;
    if (!pedal_chain_configure(&settings, &config)) {
        return false;
    }
    pedal_chain_apply(&chain, &config);
    pedal_chain_reset(&chain);
    for (unsigned n = 0; n < 24; ++n) {
        float block[PEDAL_BLOCK_FRAMES] = {0};
        block[0] = n == 0 ? 0.5f : 0.0f;
        uint32_t start = (uint32_t)esp_timer_get_time();
        if (!pedal_chain_process(&chain, block)) {
            return false;
        }
        record_max(space_max, elapsed(start));
        if (n == 12 && fabsf(block[1559 % PEDAL_BLOCK_FRAMES] - 0.0031401731f) > 1e-5f) {
            return false;
        }
    }
    return true;
}

static audio_history_probe_t probe_history(uint32_t caps)
{
    audio_history_probe_t result = {.attempted = true};
    // Only boot-time experiment: simultaneous representative future allocations.
    void *delay = heap_caps_malloc(HISTORY_DELAY_BYTES, caps);
    void *reverb = heap_caps_malloc(HISTORY_REVERB_BYTES, caps);
    result.passed = delay && reverb;
    if (result.passed) {
        memset(delay, 0, HISTORY_DELAY_BYTES);
        memset(reverb, 0, HISTORY_REVERB_BYTES);
    }
    result.remaining_bytes = heap_caps_get_free_size(caps);
    result.largest_bytes = heap_caps_get_largest_free_block(caps);
    heap_caps_free(delay);
    heap_caps_free(reverb);
    return result;
}

static void measure_audio(audio_snapshot_t *state, pedal_meter_t *meter, const int32_t *input,
                          const int32_t *output, float attenuation, bool muted, unsigned *writing_wave,
                          uint64_t *next_wave, uint64_t first_frame)
{
#if PEDAL_MODULE_PROFILE
    uint32_t tick = pedal_profile_start(&s_profile);
#endif
    pedal_meter_push_mono(meter, input, output, attenuation);
    if (meter->frames >= PEDAL_METER_PERIOD_FRAMES) {
        pedal_meter_finish(meter, state->levels);
        state->meter_timestamp_us = esp_timer_get_time();
    }
    if (muted) {
        state->levels[2].peak = state->levels[2].rms = 0.0f;
        state->levels[3].peak = state->levels[3].rms = 0.0f;
    }
#if PEDAL_MODULE_PROFILE
    pedal_profile_end(&s_profile, PEDAL_PROFILE_METER, tick);
#endif
    if (first_frame < *next_wave) {
        return;
    }
#if PEDAL_MODULE_PROFILE
    tick = pedal_profile_start(&s_profile);
#endif
    unsigned offset = (unsigned)(first_frame - *next_wave);
    pedal_wave_t *wave = &s_waves[*writing_wave];
    if (offset == 0) {
        wave->first_frame = first_frame;
        wave->timestamp_us = esp_timer_get_time();
    }
    pedal_wave_push_mono(wave, offset, input, output, attenuation);
    if (offset + PEDAL_BLOCK_FRAMES == PEDAL_WAVE_FRAMES) {
        if (xSemaphoreTake(s_wave_lock, 0) == pdTRUE) {
            wave->sequence = s_waves[s_published_wave].sequence + 1;
            s_published_wave = *writing_wave;
            *writing_wave = 1 - *writing_wave;
            xSemaphoreGive(s_wave_lock);
        } else {
            ++state->wave_drops;
        }
        *next_wave += PEDAL_WAVE_PERIOD_FRAMES;
    }
#if PEDAL_MODULE_PROFILE
    pedal_profile_end(&s_profile, PEDAL_PROFILE_WAVE, tick);
#endif
}

#if PEDAL_CHAIN_IO_PROFILE
static void record_io(audio_io_sums_t *sum, uint32_t ready_elapsed, uint32_t rx_wait,
                      uint32_t dsp, uint32_t tx)
{
    sum->rx_wait_us += rx_wait;
    sum->dsp_us += dsp;
    sum->tx_us += tx;
    sum->other_us += ready_elapsed - rx_wait - dsp - tx;
}
#endif

#if PEDAL_MYGO_LCD
// Publish only a pointer. The LCD owns the sample storage, including on exit.
static float *pending_pitch;
bool audio_pitch_request(float samples[640])
{
    float *empty = NULL;
    return __atomic_compare_exchange_n(&pending_pitch, &empty, samples, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static void tap_pitch(const int32_t *input, const pedal_settings_t *running)
{
    static int count, phase, lane;
    static float sum;
    float *buffer = __atomic_load_n(&pending_pitch, __ATOMIC_ACQUIRE);
    if (!buffer) {
        return;
    }
    if (lane != running->input) {
        phase = count = 0;
        sum = 0;
        lane = running->input;
    }
    for (int i = 0; i < PEDAL_BLOCK_FRAMES; i++) {
        sum += (float)input[2 * i + lane];
        if (++phase == 6) {
            buffer[count++] = sum * (1.0f / (6.0f * 2147483648.f));
            phase = 0;
            sum = 0;
            if (count == 640) {
                count = 0;
                __atomic_store_n(&pending_pitch, NULL, __ATOMIC_RELEASE);
                break;
            }
        }
    }
}
#endif

static void audio_task(void *arg)
{
    (void)arg;
    audio_snapshot_t state = {.active = pedal_default_settings()};
    state.target_vector_passed = target_vector_test(&state.target_dynamics_benchmark_max_us) &&
                                 target_esr13_test() &&
                                 target_eq_test(&state.target_eq_benchmark_max_us,
                                         &state.target_eq_full_chain_max_us, &state.target_eq_transition_max_us) &&
                                 target_space_test(&state.target_space_benchmark_max_us);
    pedal_chain_t chain;
    esp_err_t result = board_a1s_prepare();
    if (result == ESP_OK && (!s_chorus_history || !s_delay_history || !s_reverb_history || !s_cab_memory ||
                             !state.target_vector_passed ||
                             !pedal_chain_prepare_with_buffers(&chain, PEDAL_SAMPLE_RATE_HZ, PEDAL_BLOCK_FRAMES,
                                     s_delay_history, s_reverb_history, s_cab_memory))) {
        result = ESP_FAIL;
    }
    if (result == ESP_OK) {
        chain.chorus_history = s_chorus_history;
        ce_bind(&chain);
#if PEDAL_MODULE_PROFILE
        pedal_profile_init(&s_profile, pedal_target_cycle_count);
        pedal_chain_set_profile(&chain, &s_profile);
#endif
        state.psram_initialized = esp_psram_is_initialized();
        state.psram_bytes = state.psram_initialized ? esp_psram_get_size() : 0;
        state.internal_probe = probe_history(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (state.psram_initialized) {
            state.psram_probe = probe_history(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        }
        // Playback minimum excludes deliberate boot allocation experiments.
        state.heap_minimum_started = heap_caps_monitor_local_minimum_free_size_start() == ESP_OK;
        if (result == ESP_OK) result = board_a1s_start();
    }
    if (result != ESP_OK) {
        latch_fault(&state, "initialization", result);
    } else {
#if PEDAL_ASATO_MINI
        asato_engine_bind(&chain);
#endif
        state.ready = true;
        atomic_store(&s_available, true);
        board_a1s_status(&state.board);
        publish(&state);
    }
    int32_t input[PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS];
    int32_t output[PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS];
    pedal_meter_t meter = {0};
    pedal_settings_t running = state.active;
    audio_command_t pending_command;
    bool pending = false;
    bool configured = false;
    float attenuation = 0.0316227766f;
    unsigned writing_wave = 1;
    uint64_t next_wave = 0;
    for (;;) {
        if (state.fault) {
            publish(&state);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        uint32_t read_start = (uint32_t)esp_timer_get_time();
        uint32_t ready_us;
        result = board_a1s_read(input, &ready_us);
        if (result != ESP_OK) {
            ++state.read_errors;
            latch_fault(&state, "I2S read", result);
            continue;
        }
        record_max(&state.rx_call_max_us, elapsed(read_start));
        uint32_t service_start = (uint32_t)esp_timer_get_time();
#if PEDAL_MODULE_PROFILE
        pedal_profile_begin_block(&s_profile);
        uint32_t tick = pedal_profile_start(&s_profile);
#endif
#if !PEDAL_ASATO_REALTIME || PEDAL_MODULE_PROFILE
        // Publication for the preceding complete block is part of this block's service.
        publish(&state);
#endif
#if PEDAL_MODULE_PROFILE
        pedal_profile_end(&s_profile, PEDAL_PROFILE_PUBLISH, tick);
#endif
        uint32_t control_us = 0;
        if (!pending && xQueueReceive(s_queue, &pending_command, 0) == pdTRUE) {
            pending = true;
            configured = false;
        }
        pedal_settings_t next;
        audio_control_step_t step = pending ?
                                    audio_next_control_step(&running, &pending_command.settings, configured,
                                            pedal_chain_transitioning(&chain), &next) :
                                    AUDIO_CONTROL_DONE;
        bool changed = step == AUDIO_CONTROL_CODEC || step == AUDIO_CONTROL_CHAIN;
        if (changed) {
#if PEDAL_MODULE_PROFILE
            tick = pedal_profile_start(&s_profile);
#endif
            uint32_t control_start = (uint32_t)esp_timer_get_time();
            if (step == AUDIO_CONTROL_CODEC) {
                result = board_a1s_apply(&running, &next);
            } else {
                pedal_chain_apply(&chain, &pending_command.config);
                configured = true;
                result = ESP_OK;
            }
            control_us = elapsed(control_start);
#if PEDAL_MODULE_PROFILE
            pedal_profile_end(&s_profile, PEDAL_PROFILE_CONTROL, tick);
#endif
            state.control_total_us += control_us;
            record_max(&state.control_max_us, control_us);
            if (result != ESP_OK) {
                ++state.control_errors;
                latch_fault(&state, "codec control", result);
                continue;
            }
            if (running.output_volume_db != next.output_volume_db) {
                attenuation = pending_command.attenuation;
            }
            running = next;
        }
#if PEDAL_FX12
        ce_commit_colors();
#endif
        bool fading = pedal_chain_transitioning(&chain);
        const bool source_switch = s_loop.active != running.loop_enabled;
#if PEDAL_MYGO_LCD
        tap_pitch(input, &running);
#endif
        if (running.loop_enabled || s_loop.active) {
            const uint32_t source_start = (uint32_t)esp_timer_get_time();
            loop_source_process(&s_loop, running.loop_enabled, input);
            state.loop_cursor = s_loop.cursor;
            state.loop_wraps = s_loop.wraps;
            record_max(&state.loop_source_max_us, elapsed(source_start));
        }
        uint32_t dsp_start = (uint32_t)esp_timer_get_time();
#if PEDAL_MODULE_PROFILE
        tick = pedal_profile_start(&s_profile);
#endif
        if (!pedal_process_pcm(&chain, &running, input, output)) {
            ++state.dsp_errors;
            latch_fault(&state, "DSP", ESP_FAIL);
            continue;
        }
        uint32_t dsp_us = elapsed(dsp_start);
#if PEDAL_MODULE_PROFILE
        pedal_profile_end(&s_profile, PEDAL_PROFILE_DSP, tick);
#endif
        state.dsp_total_us += dsp_us;
        record_max(&state.dsp_max_us, dsp_us);
        pedal_chain_dynamics(&chain, &state.dynamics);
#if !PEDAL_ASATO_REALTIME || PEDAL_MODULE_PROFILE
        measure_audio(&state, &meter, input, output, attenuation, running.muted, &writing_wave, &next_wave, state.frames);
#endif
        uint32_t write_start = (uint32_t)esp_timer_get_time();
#if PEDAL_MODULE_PROFILE
        tick = pedal_profile_start(&s_profile);
#endif
        result = board_a1s_write(output);
        uint32_t tx_call_us = elapsed(write_start);
#if PEDAL_MODULE_PROFILE
        pedal_profile_end(&s_profile, PEDAL_PROFILE_TX, tick);
#endif
        record_max(&state.tx_call_max_us, tx_call_us);
        board_a1s_status(&state.board);
        if (result != ESP_OK || state.board.rx_overflows || state.board.tx_overflows) {
            ++state.write_errors;
            latch_fault(&state, "I2S write/overflow", result == ESP_OK ? ESP_FAIL : result);
            continue;
        }
        state.frames += PEDAL_BLOCK_FRAMES;
        if (pending && configured && !pedal_chain_transitioning(&chain) &&
                running.muted == pending_command.settings.muted) {
            state.active = running;
            state.applied_revision = pending_command.revision;
            ++state.control_blocks;
            pending = false;
        }
        uint32_t service_us = elapsed(service_start);
        uint32_t ready_elapsed_us = elapsed(ready_us);
        state.service_total_us += service_us;
        record_max(&state.service_max_us, service_us);
        if (ready_elapsed_us > state.ready_to_submit.maximum_us) {
            state.slowest_frame = state.frames - PEDAL_BLOCK_FRAMES;
            state.slowest_revision = state.applied_revision;
            state.slowest_dsp_us = dsp_us;
            state.slowest_control_us = control_us;
            state.slowest_tx_call_us = tx_call_us;
        }
        if (fading) {
            ++state.transition_blocks;
            record_max(&state.transition_max_us, ready_elapsed_us);
        }
#if PEDAL_CHAIN_IO_PROFILE
        uint64_t previous_misses = state.ready_to_submit.deadline_misses;
#endif
        pedal_timing_record(&state.ready_to_submit, ready_elapsed_us, changed || fading || source_switch);
#if PEDAL_CHAIN_IO_PROFILE
        uint32_t rx_wait_us = service_start - ready_us;
        record_io(&state.io_all, ready_elapsed_us, rx_wait_us, dsp_us, tx_call_us);
        if (state.ready_to_submit.deadline_misses != previous_misses) {
            record_io(&state.io_late, ready_elapsed_us, rx_wait_us, dsp_us, tx_call_us);
        }
#endif
#if PEDAL_MODULE_PROFILE
        pedal_profile_finish_block(&s_profile, changed || fading || source_switch, state.frames - PEDAL_BLOCK_FRAMES,
                                   ready_elapsed_us);
#endif
#if PEDAL_ASATO_REALTIME && !PEDAL_MODULE_PROFILE
        // The DMA write is complete. Meter this same input/output pair before the next read.
        measure_audio(&state, &meter, input, output, attenuation, running.muted, &writing_wave,
                      &next_wave, state.frames - PEDAL_BLOCK_FRAMES);
        publish(&state);
#endif
    }
}

esp_err_t audio_engine_start(void)
{
    s_target = pedal_default_settings();
    s_snapshot.active = s_target;
    s_snapshot.dynamics.gate_gain = 1.0f;
    s_snapshot.dynamics.compressor_gain = 1.0f;
    s_queue = xQueueCreate(COMMAND_CAPACITY, sizeof(audio_command_t));
    s_state_lock = xSemaphoreCreateMutex();
    s_wave_lock = xSemaphoreCreateMutex();
    s_submit_lock = xSemaphoreCreateMutex();
    if (!s_queue || !s_state_lock || !s_wave_lock || !s_submit_lock) {
        return ESP_ERR_NO_MEM;
    }
    // Reverb interleaves six hot lines; keep them off the external cache.
    // Failure is published by audio_task while safely muted.
    // Three interpolated voices share this 4 KiB ring. Keep scattered reads
    // away from PSRAM while the Delay slot streams contiguous windows.
    s_chorus_history = heap_caps_malloc(PEDAL_CHORUS_HISTORY_FRAMES * sizeof(float),
#if PEDAL_FX12
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#else
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#endif
    s_delay_history = pedal_target_delay_alloc();
    s_reverb_history = heap_caps_malloc(PEDAL_REVERB_HISTORY_FRAMES * sizeof(float),
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_cab_memory = heap_caps_malloc(sizeof(*s_cab_memory), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    loop_asset_load(&s_loop);
    return xTaskCreatePinnedToCore(audio_task, "audio", AUDIO_TASK_STACK_BYTES, NULL, PEDAL_AUDIO_TASK_PRIORITY,
                                   &s_audio_task, 1) ==
           pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
