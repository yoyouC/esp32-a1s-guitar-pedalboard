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
    unsigned tested = 0;
    for (unsigned id = 0; id < ASATO_MODEL_COUNT; ++id) {
        const asato_model_info_t *info = asato_model_info(id);
        if (!info) continue;
        ++tested;
        if (!asato_model_prepare(id, &coeff, info->defaults, info->knob_count)) return false;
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
    return tested == 13; // 3 compressors, 5 drives and 5 amps.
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
