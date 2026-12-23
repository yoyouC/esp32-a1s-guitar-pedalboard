#include <settings_json.h>
#include <string.h>
#include "cJSON.h"
#include "driver/uart.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_private/esp_clk.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "soc/i2s_struct.h"
#include "audio_engine.h"
#include "board_wiring.h"
#include "pedal_target.h"
#include <control_protocol.h>
#include "control_service.h"
#include "profile_protocol.h"
#include "usb_control.h"
#if PEDAL_PRODUCT_PAIR_COUNTERS
#include "overdrive.h"
#endif

#include "engine.h"
#if PEDAL_FX12
#include "asato_ce.h"
#endif
#include "model/asato_model.h"
#include <stdlib.h>
// Schedule JSON work in audio slack. Audio (priority 10) preempts this
// priority-3 task. The UART interrupt still runs on the installing core.
enum { USB_TASK_STACK_BYTES = 14336, USB_TASK_CORE = 1 };
enum { USB_BAUD = BOARD_USB_BAUD, RESPONSE_BYTES = 8192, USB_RX_FIFO_THRESHOLD = 64 };
static uint32_t s_boot_id;
static pedal_wave_t s_wave;
static unsigned char s_encoded[4 * ((sizeof(s_wave.values) + 2) / 3) + 1];
static char s_response[RESPONSE_BYTES];
static TaskHandle_t s_usb_task;
static SemaphoreHandle_t s_control_lock;
#if PEDAL_MYGO_LCD
bool panel_tuning;
bool panel_resume;
#endif

#if PEDAL_CHAIN_IO_PROFILE
static void io_sums_json(cJSON *parent, const char *key, const audio_io_sums_t *sums)
{
    cJSON *json = cJSON_AddObjectToObject(parent, key);
    cJSON_AddNumberToObject(json, "rx_wait", sums->rx_wait_us);
    cJSON_AddNumberToObject(json, "dsp", sums->dsp_us);
    cJSON_AddNumberToObject(json, "tx", sums->tx_us);
    cJSON_AddNumberToObject(json, "other", sums->other_us);
}
#endif

static cJSON *timing_json(const audio_snapshot_t *state)
{
    const pedal_timing_t *timing = &state->ready_to_submit;
    cJSON *json = cJSON_CreateObject();
    cJSON_AddNumberToObject(json, "blocks", timing->blocks);
    cJSON_AddNumberToObject(json, "total_us", timing->total_us);
    cJSON_AddNumberToObject(json, "min_us", timing->minimum_us);
    cJSON_AddNumberToObject(json, "max_us", timing->maximum_us);
    cJSON_AddNumberToObject(json, "window_max_us", timing->last_window_max_us);
    cJSON_AddNumberToObject(json, "current_window_max_us", timing->current_window_max_us);
    cJSON_AddNumberToObject(json, "windows", timing->windows);
    cJSON_AddNumberToObject(json, "deadline_misses", timing->deadline_misses);
    cJSON_AddNumberToObject(json, "histogram_bin_us", PEDAL_TIMING_BIN_US);
    cJSON *hist = cJSON_AddArrayToObject(json, "histogram");
    for (unsigned i = 0; i < PEDAL_TIMING_BINS; ++i) {
        cJSON_AddItemToArray(hist, cJSON_CreateNumber(timing->histogram[i]));
    }
    cJSON_AddNumberToObject(json, "service_max_us", state->service_max_us);
    cJSON_AddNumberToObject(json, "dsp_max_us", state->dsp_max_us);
    cJSON_AddNumberToObject(json, "rx_call_max_us", state->rx_call_max_us);
    cJSON_AddNumberToObject(json, "tx_call_max_us", state->tx_call_max_us);
    cJSON_AddNumberToObject(json, "control_max_us", state->control_max_us);
    // Preserve the old field as a wire-compatible alias of switch_max_us.
    cJSON_AddNumberToObject(json, "control_service_max_us", timing->switch_max_us);
    cJSON_AddNumberToObject(json, "steady_blocks", timing->blocks - timing->switch_blocks);
    cJSON_AddNumberToObject(json, "switch_blocks", timing->switch_blocks);
    cJSON_AddNumberToObject(json, "steady_max_us", timing->steady_max_us);
    cJSON_AddNumberToObject(json, "switch_max_us", timing->switch_max_us);
    cJSON_AddNumberToObject(json, "control_blocks", state->control_blocks);
    cJSON_AddNumberToObject(json, "transition_blocks", state->transition_blocks);
    cJSON_AddNumberToObject(json, "transition_max_us", state->transition_max_us);
    cJSON_AddNumberToObject(json, "control_total_us", state->control_total_us);
    cJSON_AddNumberToObject(json, "dsp_total_us", state->dsp_total_us);
    cJSON_AddNumberToObject(json, "service_total_us", state->service_total_us);
#if PEDAL_CHAIN_IO_PROFILE
    cJSON *io = cJSON_AddObjectToObject(json, "io_us");
    io_sums_json(io, "all", &state->io_all);
    io_sums_json(io, "late", &state->io_late);
#endif
    cJSON *slowest = cJSON_AddObjectToObject(json, "slowest");
    cJSON_AddNumberToObject(slowest, "first_frame", state->slowest_frame);
    cJSON_AddNumberToObject(slowest, "revision", state->slowest_revision);
    cJSON_AddNumberToObject(slowest, "dsp_us", state->slowest_dsp_us);
    cJSON_AddNumberToObject(slowest, "control_us", state->slowest_control_us);
    cJSON_AddNumberToObject(slowest, "tx_call_us", state->slowest_tx_call_us);
    return json;
}

#if PEDAL_PRODUCT_PAIR_COUNTERS
// Request-side reads of existing worker counters. The audio snapshot timestamps the completed block.
static void add_pair_counts(cJSON *reply, const audio_snapshot_t *snapshot)
{
    unsigned accepted;
    unsigned timeouts;
    pedal_model_pair_counts(&accepted, &timeouts);
    cJSON *pair = cJSON_AddObjectToObject(reply, "dual_models");
    cJSON_AddNumberToObject(pair, "accepted", accepted);
    cJSON_AddNumberToObject(pair, "timeouts", timeouts);
    cJSON_AddNumberToObject(pair, "snapshot_age_us", esp_timer_get_time() - snapshot->timestamp_us);
}
#endif

static cJSON *audio_json(void)
{
    audio_snapshot_t state;
    audio_snapshot(&state);
    cJSON *json = cJSON_CreateObject();
#if PEDAL_PRODUCT_PAIR_COUNTERS
    add_pair_counts(json, &state);
#endif
    cJSON_AddNumberToObject(json, "boot_id", s_boot_id);
    cJSON_AddBoolToObject(json, "ready", state.ready);
    cJSON_AddBoolToObject(json, "fault", state.fault);
    cJSON_AddStringToObject(json, "error", state.error_stage ? state.error_stage : "");
    cJSON_AddNumberToObject(json, "error_code", state.error_code);
    cJSON_AddNumberToObject(json, "frames", state.frames);
    cJSON_AddNumberToObject(json, "timestamp_us", state.timestamp_us);
    cJSON_AddNumberToObject(json, "meter_timestamp_us", state.meter_timestamp_us);
    cJSON_AddNumberToObject(json, "accepted_revision", state.accepted_revision);
    cJSON_AddNumberToObject(json, "applied_revision", state.applied_revision);
    cJSON_AddBoolToObject(json, "transition_active",
                          !state.fault && state.accepted_revision != state.applied_revision);
    cJSON_AddItemToObject(json, "active", pedal_settings_json(&state.active));
    cJSON_AddItemToObject(json, "target", pedal_settings_json(&state.target));
    cJSON *loop = cJSON_AddObjectToObject(json, "loop");
    cJSON_AddNumberToObject(loop, "frames", audio_loop_frames());
    cJSON_AddNumberToObject(loop, "cursor", state.loop_cursor);
    cJSON_AddNumberToObject(loop, "wraps", state.loop_wraps);
    cJSON_AddNumberToObject(loop, "source_max_us", state.loop_source_max_us);
    cJSON *dynamics = cJSON_AddObjectToObject(json, "dynamics");
    cJSON_AddBoolToObject(dynamics, "gate_open", state.dynamics.gate_open);
    cJSON_AddNumberToObject(dynamics, "gate_gain", state.dynamics.gate_gain);
    cJSON_AddNumberToObject(dynamics, "compressor_gain", state.dynamics.compressor_gain);
    cJSON *levels = cJSON_AddArrayToObject(json, "levels");
    for (unsigned i = 0; i < PEDAL_METER_LANES; ++i) {
        cJSON *level = cJSON_CreateObject();
        cJSON_AddNumberToObject(level, "peak", state.levels[i].peak);
        cJSON_AddNumberToObject(level, "rms", state.levels[i].rms);
        cJSON_AddNumberToObject(level, "clips", state.levels[i].clips);
        cJSON_AddItemToArray(levels, level);
    }
    cJSON_AddItemToObject(json, "timing", timing_json(&state));
    cJSON *driver = cJSON_AddObjectToObject(json, "driver");
    cJSON_AddNumberToObject(driver, "rx_events", state.board.rx_events);
#if PEDAL_FX12
    extern volatile unsigned pedal_duplex_pending;
    cJSON_AddNumberToObject(driver, "duplex_pending", pedal_duplex_pending);
#endif
    cJSON_AddNumberToObject(driver, "tx_events", state.board.tx_events);
    cJSON_AddNumberToObject(driver, "rx_overflows", state.board.rx_overflows);
    cJSON_AddNumberToObject(driver, "tx_overflows", state.board.tx_overflows);
    cJSON_AddNumberToObject(driver, "ready_stamp_errors", state.board.ready_stamp_errors);
    cJSON_AddNumberToObject(driver, "read_errors", state.read_errors);
    cJSON_AddNumberToObject(driver, "write_errors", state.write_errors);
    cJSON_AddNumberToObject(driver, "dsp_errors", state.dsp_errors);
    cJSON_AddNumberToObject(driver, "control_errors", state.control_errors);
    cJSON_AddNumberToObject(driver, "snapshot_drops", state.snapshot_drops);
    cJSON_AddNumberToObject(driver, "wave_drops", state.wave_drops);
    return json;
}

static cJSON *wave_json(void)
{
    audio_wave(&s_wave);
    size_t length;
    if (mbedtls_base64_encode(s_encoded, sizeof(s_encoded), &length, (unsigned char *)s_wave.values,
                              sizeof(s_wave.values))) {
        return NULL;
    }
    s_encoded[length] = 0;
    cJSON *json = cJSON_CreateObject();
    cJSON_AddNumberToObject(json, "boot_id", s_boot_id);
    cJSON_AddNumberToObject(json, "sequence", s_wave.sequence);
    cJSON_AddNumberToObject(json, "first_frame", s_wave.first_frame);
    cJSON_AddNumberToObject(json, "timestamp_us", s_wave.timestamp_us);
    cJSON_AddNumberToObject(json, "sample_rate", PEDAL_SAMPLE_RATE_HZ);
    cJSON_AddNumberToObject(json, "frame_count", PEDAL_WAVE_FRAMES);
    cJSON_AddNumberToObject(json, "bins", PEDAL_WAVE_BINS);
    cJSON_AddNumberToObject(json, "scale", 32768);
    cJSON_AddStringToObject(json, "encoding", "s16le-base64");
    cJSON_AddStringToObject(json, "samples", (char *)s_encoded);
    return json;
}

static void heap_json(cJSON *parent, const char *key, uint32_t caps)
{
    cJSON *memory = cJSON_AddObjectToObject(parent, key);
    cJSON_AddNumberToObject(memory, "total_bytes", heap_caps_get_total_size(caps));
    cJSON_AddNumberToObject(memory, "free_bytes", heap_caps_get_free_size(caps));
    cJSON_AddNumberToObject(memory, "minimum_bytes", heap_caps_get_minimum_free_size(caps));
    cJSON_AddNumberToObject(memory, "largest_bytes", heap_caps_get_largest_free_block(caps));
}

static void history_json(cJSON *parent, const char *key, const audio_history_probe_t *probe)
{
    cJSON *json = cJSON_AddObjectToObject(parent, key);
    cJSON_AddBoolToObject(json, "attempted", probe->attempted);
    cJSON_AddBoolToObject(json, "passed", probe->passed);
    cJSON_AddNumberToObject(json, "remaining_bytes", probe->remaining_bytes);
    cJSON_AddNumberToObject(json, "largest_bytes", probe->largest_bytes);
}

static cJSON *status_json(void)
{
    audio_snapshot_t state;
    audio_snapshot(&state);
    cJSON *json = cJSON_CreateObject();
#if PEDAL_PRODUCT_PAIR_COUNTERS
    add_pair_counts(json, &state);
#endif
    cJSON_AddNumberToObject(json, "boot_id", s_boot_id);
    cJSON_AddStringToObject(json, "version", esp_app_get_description()->version);
    cJSON_AddStringToObject(json, "idf_version", esp_get_idf_version());
    cJSON_AddStringToObject(json, "git_sha", PEDAL_GIT_SHA);
    cJSON_AddStringToObject(json, "core_sha", PEDAL_CORE_SHA);
    cJSON_AddBoolToObject(json, "git_dirty", PEDAL_GIT_DIRTY);
    cJSON_AddStringToObject(json, "transport", "usb");
    cJSON_AddBoolToObject(json, "radio_enabled", false);
    cJSON_AddNumberToObject(json, "uptime_s", esp_timer_get_time() / 1000000);
    cJSON_AddNumberToObject(json, "reset_reason", esp_reset_reason());
    cJSON_AddNumberToObject(json, "cpu_hz", esp_clk_cpu_freq());
    cJSON_AddBoolToObject(json, "target_vector_passed", state.target_vector_passed);
    cJSON_AddNumberToObject(json, "target_dynamics_benchmark_max_us", state.target_dynamics_benchmark_max_us);
    cJSON_AddNumberToObject(json, "target_ts9_benchmark_max_us", state.target_ts9_benchmark_max_us);
    cJSON_AddNumberToObject(json, "target_m2_benchmark_max_us", state.target_m2_benchmark_max_us);
    cJSON_AddNumberToObject(json, "target_eq_benchmark_max_us", state.target_eq_benchmark_max_us);
    cJSON_AddNumberToObject(json, "target_eq_full_chain_max_us", state.target_eq_full_chain_max_us);
    cJSON_AddNumberToObject(json, "target_eq_transition_max_us", state.target_eq_transition_max_us);
    cJSON_AddNumberToObject(json, "target_space_benchmark_max_us", state.target_space_benchmark_max_us);
    cJSON_AddNumberToObject(json, "dma_descriptors", BOARD_DMA_DESCRIPTORS);
    cJSON_AddNumberToObject(json, "sample_rate_hz", PEDAL_SAMPLE_RATE_HZ);
    cJSON_AddNumberToObject(json, "block_frames", PEDAL_BLOCK_FRAMES);
    cJSON_AddNumberToObject(json, "audio_stack_bytes", AUDIO_TASK_STACK_BYTES);
    cJSON_AddNumberToObject(json, "audio_stack_free_bytes", audio_stack_free_bytes());
    cJSON_AddNumberToObject(json, "usb_stack_bytes", USB_TASK_STACK_BYTES);
    cJSON_AddNumberToObject(json, "usb_stack_free_bytes", uxTaskGetStackHighWaterMark(s_usb_task));
    cJSON *clock = cJSON_AddObjectToObject(json, "i2s_clock");
    cJSON_AddBoolToObject(clock, "pll160", !I2S0.clkm_conf.clka_en);
    cJSON_AddNumberToObject(clock, "mclk_div_num", I2S0.clkm_conf.clkm_div_num);
    cJSON_AddNumberToObject(clock, "mclk_div_b", I2S0.clkm_conf.clkm_div_b);
    cJSON_AddNumberToObject(clock, "mclk_div_a", I2S0.clkm_conf.clkm_div_a);
    cJSON_AddNumberToObject(clock, "tx_bclk_div", I2S0.sample_rate_conf.tx_bck_div_num);
    cJSON_AddNumberToObject(clock, "rx_bclk_div", I2S0.sample_rate_conf.rx_bck_div_num);
    cJSON_AddNumberToObject(clock, "tx_bits", I2S0.sample_rate_conf.tx_bits_mod);
    cJSON_AddNumberToObject(clock, "rx_bits", I2S0.sample_rate_conf.rx_bits_mod);
    cJSON_AddNumberToObject(clock, "adc_format_register", state.board.adc_format);
    cJSON_AddNumberToObject(clock, "dac_format_register", state.board.dac_format);
    cJSON_AddNumberToObject(clock, "dac_control3_register", state.board.dac_control3);
    cJSON_AddNumberToObject(clock, "dac_power_register", state.board.dac_power);
    cJSON_AddBoolToObject(clock, "codec_resynced", state.board.codec_resynced);
    cJSON_AddBoolToObject(json, "speaker_pa_enabled", state.board.speaker_pa_enabled);
    cJSON_AddNumberToObject(json, "runtime_i2c_hz", state.board.runtime_i2c_hz);
    cJSON *memory = cJSON_AddObjectToObject(json, "memory");
    cJSON_AddBoolToObject(memory, "psram_initialized", state.psram_initialized);
    cJSON_AddBoolToObject(memory, "playback_minimum_started", state.heap_minimum_started);
    cJSON_AddNumberToObject(memory, "psram_bytes", state.psram_bytes);
    heap_json(memory, "internal", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_json(memory, "dma", MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    heap_json(memory, "psram", MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    history_json(memory, "internal_history_probe", &state.internal_probe);
    history_json(memory, "psram_history_probe", &state.psram_probe);
    cJSON_AddStringToObject(memory, "delay_history", audio_delay_history_memory());
    cJSON_AddStringToObject(memory, "reverb_history", audio_reverb_history_memory());
    cJSON_AddStringToObject(memory, "cab_history", audio_cab_history_memory());
    cJSON_AddNumberToObject(memory, "cab_memory_bytes", sizeof(pedal_cab_memory_t));
    cJSON_AddStringToObject(json, "cab_asset_sha256", pedal_cab_asset_sha256());
    cJSON_AddStringToObject(json, "cab_source_kind", pedal_cab_source_kind());
    cJSON_AddNumberToObject(memory, "delay_history_bytes", PEDAL_DELAY_HISTORY_FRAMES * sizeof(float));
#if PEDAL_CHAIN_EXACT
    cJSON_AddStringToObject(json, "chain_experiment", "exact");
#if PEDAL_CAB_FUSED_FFT
    cJSON_AddStringToObject(json, "cab_kernel", "fused_radix2");
#endif
#if PEDAL_CHAIN_SPACE_FUSED
    cJSON_AddStringToObject(json, "space_kernel", "direct_delay_fused_reverb");
#endif
#if PEDAL_CHAIN_SERIAL_MODELS
    cJSON_AddStringToObject(json, "chain_kernel", "strict4_scaled_range_serial");
#else
    cJSON_AddStringToObject(json, "chain_kernel", "strict4_scaled_range");
#endif
#endif
    cJSON_AddBoolToObject(json, "module_profile_enabled", PEDAL_MODULE_PROFILE);
    cJSON_AddBoolToObject(json, "monitor_optimized", PEDAL_MONITOR_OPTIMIZED);
    cJSON_AddBoolToObject(json, "handoff_shared_lut", PEDAL_HANDOFF_SHARED_LUT);
    cJSON_AddBoolToObject(json, "marshall_qat_literal", PEDAL_MARSHALL_QAT_LITERAL);
    cJSON_AddNumberToObject(json, "fp32_ram_mask", PEDAL_FP32_RAM_MASK);
    cJSON_AddNumberToObject(json, "fp32_ram_bytes", pedal_model_fp32_ram_bytes());
    cJSON_AddNumberToObject(json, "marshall_qat_expanded_bytes", pedal_model_expanded_weight_bytes());
    cJSON_AddNumberToObject(json, "marshall_qat_init_cycles", pedal_target_model_init_cycles);
#if PEDAL_MODULE_PROFILE
    static pedal_profile_report_t s_report;
    audio_profile_snapshot(&s_report);
    cJSON_AddItemToObject(json, "module_profile", pedal_profile_json(&s_report));
#endif
    return json;
}

static void send_reply(uint32_t id, cJSON *data, int status, const char *message)
{
    cJSON *reply = cJSON_CreateObject();
    if (!reply) {
        cJSON_Delete(data);
        return;
    }
    cJSON_AddNumberToObject(reply, "version", PEDAL_PROTOCOL_VERSION);
    cJSON_AddNumberToObject(reply, "request_id", id);
    cJSON_AddBoolToObject(reply, "ok", status == 200);
    if (data) {
        cJSON_AddItemToObject(reply, "data", data);
    } else {
        cJSON_AddNumberToObject(reply, "status", status);
        cJSON_AddStringToObject(reply, "error", message ? message : "No data");
    }
    if (cJSON_PrintPreallocated(reply, s_response, sizeof(s_response), false)) {
        uart_write_bytes(UART_NUM_0, "@pedal ", 7);
        uart_write_bytes(UART_NUM_0, s_response, strlen(s_response));
        uart_write_bytes(UART_NUM_0, "\n", 1);
    }
    cJSON_Delete(reply);
}

int pedal_control_request(const pedal_request_t *request, cJSON **data, const char **error)
{
    *data = NULL;
    *error = "Control unavailable";
    if (xSemaphoreTake(s_control_lock, pdMS_TO_TICKS(100)) != pdTRUE) {
        return 429;
    }
    int status = 200;
    switch (request->operation) {
    case PEDAL_OP_AUDIO:
        *data = audio_json();
        break;
    case PEDAL_OP_WAVE:
        *data = wave_json();
        break;
    case PEDAL_OP_STATUS:
        *data = status_json();
        break;
    case PEDAL_OP_CAPABILITIES:
        *data = pedal_capabilities_json(s_boot_id, audio_loop_frames());
        break;
    case PEDAL_OP_CONTROL: {
        if (request->boot_id != s_boot_id) {
            status = 409;
            *error = "Stale boot_id";
            break;
        }
        uint32_t revision;
#if PEDAL_MYGO_LCD
        if (panel_tuning && (request->patch.fields & PEDAL_SET_MUTE)) {
            if (!request->patch.settings.muted) {
                status = 409;
                *error = "Exit tuner before unmuting";
                break;
            }
            panel_resume = false;
        }
#endif
        esp_err_t result = audio_submit(&request->patch, &revision);
        if (result != ESP_OK) {
            status = result == ESP_ERR_INVALID_ARG ? 400 : result == ESP_ERR_TIMEOUT ? 429 : 503;
            *error = esp_err_to_name(result);
            break;
        }
        *data = cJSON_CreateObject();
        cJSON_AddNumberToObject(*data, "revision", revision);
        cJSON_AddNumberToObject(*data, "boot_id", s_boot_id);
        break;
    }
    }
    xSemaphoreGive(s_control_lock);
    return status == 200 && !*data ? 503 : status;
}


// @model <slot> [wire-id [raw ...]]. Omitting raw values selects model defaults.
static bool select_model(char *line)
{
    char *tail;
    unsigned long slot = strtoul(line, &tail, 10);
    if (tail == line || (*tail && *tail != ' ')) return false;
    unsigned wire = 0, n = 0;
    float raw[ASATO_MAX_KNOBS];
    bool set = *tail != 0;
    if (set) {
        line = tail;
        unsigned long id = strtoul(line, &tail, 10);
        if (tail == line || id > 255) return false;
        wire = id;
        while (*tail) {
            if (*tail != ' ' || n >= ASATO_MAX_KNOBS) return false;
            line = tail;
            raw[n++] = strtof(line, &tail);
            if (tail == line) return false;
        }
    }
    if (slot < ASATO_SLOTS) {
        if (set) {
            if (wire > ASATO_MODEL_COUNT || !asato_engine_allowed(slot, wire)) return false;
            if (!n && wire) {
                if (!asato_model_defaults(wire - 1, raw)) return false;
                n = asato_model_info(wire - 1)->knob_count;
            }
            if (!asato_engine_set(slot, wire, raw, n)) return false;
        }
        asato_engine_get(slot, &wire, raw, &n);
#if PEDAL_FX12
    } else if (slot < ASATO_SLOTS + PBM_TIME_SLOTS) {
        if (!ce_color(slot - ASATO_SLOTS, set, &wire, raw, &n)) return false;
#endif
    } else {
        return false;
    }
    int used = snprintf(s_response, sizeof(s_response), "@model %lu %u", slot, wire);
    for (unsigned i = 0; i < n; ++i) {
        used += snprintf(s_response + used, sizeof(s_response) - used, " %.9g", raw[i]);
    }
    s_response[used++] = '\n';
    uart_write_bytes(UART_NUM_0, s_response, used);
    return true;
}

#if PEDAL_MYGO_LCD
static SemaphoreHandle_t panel_mutex;
static panel_request_fn preset_handler;
void panel_bind_presets(panel_request_fn handler)
{
    panel_lock();
    preset_handler = handler;
    panel_unlock();
}
char panel_status[256] = "@lcd starting\n";
void panel_lock(void)
{
    xSemaphoreTake(panel_mutex, portMAX_DELAY);
}
void panel_unlock(void)
{
    xSemaphoreGive(panel_mutex);
}
#endif

static void dispatch(char *line)
{
#if PEDAL_MYGO_LCD
    if (!strcmp(line, "@lcd")) {
        uart_write_bytes(UART_NUM_0, panel_status, strlen(panel_status));
        return;
    }
#endif
    if (!strncmp(line, "@model ", 7)) {
        if (!select_model(line + 7)) uart_write_bytes(UART_NUM_0, "@model error\n", 13);
        return;
    }
    pedal_request_t request;
    if (!pedal_request_parse(line, &request)) {
        if (request.has_id) {
#if PEDAL_MYGO_LCD
            // The shared v1 parser only retains an ID for bounded, valid JSON.
            // Handle the LCD-only extension here without changing DSP Core or Wi-Fi.
            if (strstr(line, "preset.")) {
                cJSON *root = cJSON_ParseWithOpts(line, NULL, true);
                cJSON *data = NULL;
                const char *error = "Panel unavailable";
                int status = preset_handler ? preset_handler(root, s_boot_id, &data, &error) : 503;
                cJSON_Delete(root);
                send_reply(request.request_id, data, status, error);
                return;
            }
#endif
            send_reply(request.request_id, NULL, 400, "Invalid request");
        }
        return;
    }
    cJSON *data;
    const char *error;
    int status = pedal_control_request(&request, &data, &error);
    send_reply(request.request_id, data, status, error);
}

static void serial_task(void *arg)
{
    (void)arg;
    char line[PEDAL_COMMAND_BYTES + 1];
    size_t length = 0;
    bool discard = false;
    for (;;) {
        unsigned char byte;
        if (uart_read_bytes(UART_NUM_0, &byte, 1, pdMS_TO_TICKS(100)) != 1) {
            continue;
        }
        if (byte == '\n') {
            line[length] = 0;
            if (length && !discard) {
#if PEDAL_MYGO_LCD
                panel_lock();
#endif
                dispatch(line);
#if PEDAL_MYGO_LCD
                panel_unlock();
#endif
            }
            length = 0;
            discard = false;
        } else if (byte != '\r') {
            if (!byte || length == PEDAL_COMMAND_BYTES) {
                discard = true;
            } else if (!discard) {
                line[length++] = (char)byte;
            }
        }
    }
}


esp_err_t usb_control_start(void)
{
#if PEDAL_MYGO_LCD
    panel_mutex = xSemaphoreCreateMutex();
    if (!panel_mutex) {
        return ESP_ERR_NO_MEM;
    }
#endif
    s_boot_id = esp_random();
    s_control_lock = xSemaphoreCreateMutex();
    if (!s_control_lock) {
        return ESP_ERR_NO_MEM;
    }
    const uart_config_t config = {
        .baud_rate = USB_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t result = uart_param_config(UART_NUM_0, &config);
    if (result == ESP_OK) {
        result = uart_driver_install(UART_NUM_0, 2048, 8192, 0, NULL, 0);
    }
    if (result == ESP_OK) {
        // Service the 128-byte FIFO before the last few bytes.
        // Long atomic controls must still be received under concurrent DSP.
        result = uart_set_rx_full_threshold(UART_NUM_0, USB_RX_FIFO_THRESHOLD);
    }
    if (result == ESP_OK &&
            xTaskCreatePinnedToCore(serial_task, "usb", USB_TASK_STACK_BYTES, NULL, 3, &s_usb_task, USB_TASK_CORE) != pdPASS) {
        result = ESP_ERR_NO_MEM;
    }
    return result;
}
