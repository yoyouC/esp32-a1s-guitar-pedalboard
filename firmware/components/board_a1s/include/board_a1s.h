#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "pedal/pedal.h"

enum { BOARD_DMA_DESCRIPTORS = 8 };

typedef struct {
    uint32_t rx_events;
    uint32_t tx_events;
    uint32_t rx_overflows;
    uint32_t tx_overflows;
    uint32_t ready_stamp_errors;
    uint32_t runtime_i2c_hz;
    uint8_t adc_format;
    uint8_t dac_format;
    uint8_t dac_power;
    uint8_t dac_control3;
    bool speaker_pa_enabled;
    bool codec_resynced;
} board_audio_status_t;

// All functions except status are owned by the audio task, including initialization.
esp_err_t board_a1s_prepare(void);
esp_err_t board_a1s_start(void);
// Stop a finite diagnostic stream after queuing its silence tail; always mute.
esp_err_t board_a1s_stop(void);
esp_err_t board_a1s_read(int32_t samples[PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS], uint32_t *ready_us);
esp_err_t board_a1s_write(const int32_t samples[PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS]);
// Only changed hardware fields are written; mute first, unmute last.
esp_err_t board_a1s_apply(const pedal_settings_t *previous, const pedal_settings_t *next);
// Fault path: attempt hardware mute, disable TX if mute fails.
void board_a1s_fault_mute(void);
void board_a1s_status(board_audio_status_t *status);
