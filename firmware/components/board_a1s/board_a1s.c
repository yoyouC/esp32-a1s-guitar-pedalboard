#include <stdatomic.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_timer.h"
#include "board_a1s.h"

enum {
    SPEAKER_PA_GPIO = GPIO_NUM_21,
    CODEC_ADDRESS = 0x10,
    // ES8388 rev 5.0 specifies 400 kHz maximum; boot init remains at SDK's 100 kHz.
    CODEC_I2C_HZ = 400000,
    CODEC_TIMEOUT_MS = 4,
    IO_TIMEOUT_MS = 50,
    STAMP_COUNT = 16,
    REG_CHIP_POWER = 0x02,
    REG_DAC_POWER = 0x04,
    REG_ADC_GAIN = 0x09,
    REG_ADC_INPUT = 0x0a,
    REG_ADC_FORMAT = 0x0c,
    REG_ADC_ALC = 0x12,
    REG_DAC_FORMAT = 0x17,
    REG_DAC_MUTE = 0x19,
    REG_DAC_VOLUME_LEFT = 0x1a,
    REG_DAC_VOLUME_RIGHT = 0x1b,
    REG_DAC_MIXER_LEFT = 0x27,
    REG_DAC_MIXER_RIGHT = 0x2a,
    REG_LOUT1_VOLUME = 0x2e,
    REG_ROUT1_VOLUME = 0x2f,
    REG_LOUT2_VOLUME = 0x30,
    REG_ROUT2_VOLUME = 0x31,
    DAC_OUTPUTS_ON = 0x3c,
    ANALOG_OUTPUT_GAIN_0DB = 0x1e,
    DAC_MUTE_BIT = 1 << 2,
    DAC_LINK_CHANNELS_BIT = 1 << 3,
    DAC_SOFT_RAMP_BIT = 1 << 5,
    RESET_DIGITAL_STATE = 0xf0,
};

static esp_codec_dev_handle_t s_codec;
static const audio_codec_ctrl_if_t *s_codec_control;
static i2c_master_dev_handle_t s_runtime_i2c;
static i2s_chan_handle_t s_tx;
static i2s_chan_handle_t s_rx;
static atomic_uint s_rx_events;
static atomic_uint s_tx_events;
static atomic_uint s_rx_overflows;
static atomic_uint s_tx_overflows;
static atomic_uint s_stamps[STAMP_COUNT];
static uint32_t s_read_events;
static uint32_t s_stamp_errors;
static uint8_t s_adc_format;
static uint8_t s_dac_format;
static uint8_t s_dac_power;
static uint8_t s_mute_register;
static bool s_speaker_pa_enabled;
static bool s_codec_resynced;

static bool IRAM_ATTR on_rx(i2s_chan_handle_t handle, i2s_event_data_t *event, void *arg)
{
    (void)handle;
    (void)event;
    (void)arg;
    unsigned sequence = atomic_load_explicit(&s_rx_events, memory_order_relaxed);
    atomic_store_explicit(&s_stamps[sequence % STAMP_COUNT], (uint32_t)esp_timer_get_time(), memory_order_relaxed);
    atomic_store_explicit(&s_rx_events, sequence + 1, memory_order_release);
    return false;
}

static bool IRAM_ATTR on_tx(i2s_chan_handle_t handle, i2s_event_data_t *event, void *arg)
{
    (void)handle;
    (void)event;
    (void)arg;
    atomic_fetch_add(&s_tx_events, 1);
    return false;
}

static bool IRAM_ATTR on_rx_overflow(i2s_chan_handle_t handle, i2s_event_data_t *event, void *arg)
{
    (void)handle;
    (void)event;
    (void)arg;
    atomic_fetch_add(&s_rx_overflows, 1);
    return false;
}

static bool IRAM_ATTR on_tx_overflow(i2s_chan_handle_t handle, i2s_event_data_t *event, void *arg)
{
    (void)handle;
    (void)event;
    (void)arg;
    atomic_fetch_add(&s_tx_overflows, 1);
    return false;
}

#define BOARD_CHECK(call) do { esp_err_t result = (call); if (result != ESP_OK) { return result; } } while (0)

static esp_err_t init_write(uint8_t reg, uint8_t value)
{
    return s_codec_control->write_reg(s_codec_control, reg, 1, &value, 1);
}

static esp_err_t runtime_write(uint8_t reg, uint8_t value)
{
    const uint8_t data[] = {reg, value};
    return i2c_master_transmit(s_runtime_i2c, data, sizeof(data), CODEC_TIMEOUT_MS);
}

static esp_err_t speaker_pa(bool enabled)
{
#if PEDAL_BOARD_Y4
    // Y4 has no amplifier on GPIO21. Only the ES8388 DAC controls J4.
    (void)enabled;
    return ESP_OK;
#else
    esp_err_t result = gpio_set_level(SPEAKER_PA_GPIO, enabled);
    if (result == ESP_OK) {
        s_speaker_pa_enabled = enabled;
    }
    return result;
#endif
}

static esp_err_t set_mute(bool muted)
{
    uint8_t value = muted ? s_mute_register | DAC_MUTE_BIT : s_mute_register & ~DAC_MUTE_BIT;
    // Wake the speaker amplifier while the DAC is still muted. Both output
    // pairs then follow the existing linked DAC gain and soft mute ramp.
    if (!muted) {
        BOARD_CHECK(speaker_pa(true));
    }
    esp_err_t result = runtime_write(REG_DAC_MUTE, value);
    if (result == ESP_OK) {
        s_mute_register = value;
    }
    if (muted || result != ESP_OK) {
        esp_err_t pa_result = speaker_pa(false);
        if (result == ESP_OK) {
            result = pa_result;
        }
    }
    return result;
}

esp_err_t board_a1s_prepare(void)
{
    BOARD_CHECK(speaker_pa(false));
#if !PEDAL_BOARD_Y4
    BOARD_CHECK(gpio_set_direction(SPEAKER_PA_GPIO, GPIO_MODE_OUTPUT));
#endif
    i2c_master_bus_handle_t bus;
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = GPIO_NUM_33,
        .scl_io_num = GPIO_NUM_32,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    BOARD_CHECK(i2c_new_master_bus(&bus_cfg, &bus));
    BOARD_CHECK(i2c_master_probe(bus, CODEC_ADDRESS, 100));
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.dma_desc_num = BOARD_DMA_DESCRIPTORS;
    channel.dma_frame_num = PEDAL_BLOCK_FRAMES;
    channel.auto_clear = true;
    BOARD_CHECK(i2s_new_channel(&channel, &s_tx, &s_rx));
    i2s_std_config_t standard = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(PEDAL_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = GPIO_NUM_0, .bclk = GPIO_NUM_27, .ws = GPIO_NUM_25,
            .dout = GPIO_NUM_26, .din = GPIO_NUM_35,
        },
    };
    // Preserve the verified PLL160 / 256 Fs MCLK path on classic ESP32.
    standard.clk_cfg.clk_src = I2S_CLK_SRC_DEFAULT;
    BOARD_CHECK(i2s_channel_init_std_mode(s_tx, &standard));
    BOARD_CHECK(i2s_channel_init_std_mode(s_rx, &standard));
    audio_codec_i2s_cfg_t data_cfg = {
        .port = 0, .rx_handle = s_rx, .tx_handle = s_tx, .clk_src = I2S_CLK_SRC_DEFAULT,
    };
    const audio_codec_data_if_t *data = audio_codec_new_i2s_data(&data_cfg);
    audio_codec_i2c_cfg_t control_cfg = {
        .port = 0, .addr = ES8388_CODEC_DEFAULT_ADDR, .bus_handle = bus,
    };
    s_codec_control = audio_codec_new_i2c_ctrl(&control_cfg);
    if (!data || !s_codec_control) {
        return ESP_ERR_NO_MEM;
    }
    es8388_codec_cfg_t codec_cfg = {
        .ctrl_if = s_codec_control, .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH, .pa_pin = -1,
    };
    const audio_codec_if_t *chip = es8388_codec_new(&codec_cfg);
    if (!chip) {
        return ESP_ERR_NO_MEM;
    }
    esp_codec_dev_cfg_t dev_cfg = {
        .codec_if = chip, .data_if = data, .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT,
    };
    s_codec = esp_codec_dev_new(&dev_cfg);
    if (!s_codec) {
        return ESP_ERR_NO_MEM;
    }
    esp_codec_dev_sample_info_t format = {
        .sample_rate = PEDAL_SAMPLE_RATE_HZ, .channel = PEDAL_CHANNELS, .bits_per_sample = 32,
    };
    BOARD_CHECK(esp_codec_dev_open(s_codec, &format));
    BOARD_CHECK(esp_codec_dev_set_out_mute(s_codec, true));
    BOARD_CHECK(esp_codec_dev_set_in_gain(s_codec, 0));
    // A1S LINE IN is LIN2/RIN2; no analog bypass or automatic level control.
    BOARD_CHECK(init_write(REG_ADC_INPUT, 0x50));
    BOARD_CHECK(init_write(REG_ADC_ALC, 0x00));
    BOARD_CHECK(init_write(REG_DAC_MIXER_LEFT, 0x90));
    BOARD_CHECK(init_write(REG_DAC_MIXER_RIGHT, 0x90));
    // Both ES8388 analog output pairs carry the same processed DAC signal.
    // Keep their analog gains fixed at 0 dB, with user volume at the DAC.
    const uint8_t outputs[] = {REG_LOUT1_VOLUME, REG_ROUT1_VOLUME, REG_LOUT2_VOLUME, REG_ROUT2_VOLUME};
    for (unsigned i = 0; i < sizeof(outputs) / sizeof(outputs[0]); ++i) {
        uint8_t gain = 0;
        BOARD_CHECK(init_write(outputs[i], ANALOG_OUTPUT_GAIN_0DB));
        BOARD_CHECK(s_codec_control->read_reg(s_codec_control, outputs[i], 1, &gain, 1));
        if (gain != ANALOG_OUTPUT_GAIN_0DB) {
            return ESP_ERR_INVALID_STATE;
        }
    }
    BOARD_CHECK(s_codec_control->read_reg(s_codec_control, REG_DAC_POWER, 1, &s_dac_power, 1));
    if (s_dac_power != DAC_OUTPUTS_ON) {
        return ESP_ERR_INVALID_STATE;
    }
    BOARD_CHECK(init_write(REG_DAC_VOLUME_LEFT, -2 * PEDAL_BOOT_VOLUME_DB));
    BOARD_CHECK(init_write(REG_DAC_VOLUME_RIGHT, -2 * PEDAL_BOOT_VOLUME_DB));
    BOARD_CHECK(s_codec_control->read_reg(s_codec_control, REG_ADC_FORMAT, 1, &s_adc_format, 1));
    BOARD_CHECK(s_codec_control->read_reg(s_codec_control, REG_DAC_FORMAT, 1, &s_dac_format, 1));
    BOARD_CHECK(s_codec_control->read_reg(s_codec_control, REG_DAC_MUTE, 1, &s_mute_register, 1));
    if ((s_adc_format & 0x1f) != 0x10 || (s_dac_format & 0x3e) != 0x20 || !(s_mute_register & DAC_MUTE_BIT)) {
        return ESP_ERR_INVALID_STATE;
    }
    // The DSP sends dual mono. ES8388 reg 25 DACLeR makes both gains follow
    // LDACVOL, so one runtime write changes both without a stereo mismatch.
    s_mute_register |= DAC_LINK_CHANNELS_BIT | DAC_SOFT_RAMP_BIT;
    BOARD_CHECK(init_write(REG_DAC_MUTE, s_mute_register));
    // The library starts DMA during codec open. Restart cleanly before counters begin.
    BOARD_CHECK(i2s_channel_disable(s_rx));
    BOARD_CHECK(i2s_channel_disable(s_tx));
    const i2s_event_callbacks_t rx_callbacks = {.on_recv = on_rx, .on_recv_q_ovf = on_rx_overflow};
    const i2s_event_callbacks_t tx_callbacks = {.on_sent = on_tx, .on_send_q_ovf = on_tx_overflow};
    BOARD_CHECK(i2s_channel_register_event_callback(s_rx, &rx_callbacks, NULL));
    BOARD_CHECK(i2s_channel_register_event_callback(s_tx, &tx_callbacks, NULL));
    // The SDK codec adapter uses a 100 ms timeout. Runtime writes use a bounded
    // dedicated handle on the same bus; only this task can write either handle.
    const i2c_device_config_t runtime_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = CODEC_ADDRESS, .scl_speed_hz = CODEC_I2C_HZ,
    };
    BOARD_CHECK(i2c_master_bus_add_device(bus, &runtime_cfg, &s_runtime_i2c));
    // Confirm the faster runtime bus and the new channel-link/ramp settings
    // before enabling output. Do not silently fall back or unmute on failure.
    const uint8_t reg = REG_DAC_MUTE;
    uint8_t actual = 0;
    BOARD_CHECK(i2c_master_transmit_receive(s_runtime_i2c, &reg, 1, &actual, 1, CODEC_TIMEOUT_MS));
    return actual == s_mute_register ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t board_a1s_start(void)
{
    // Channels are disabled here: a new finite stream gets independent DMA counters.
    atomic_store(&s_rx_events, 0);
    atomic_store(&s_tx_events, 0);
    atomic_store(&s_rx_overflows, 0);
    atomic_store(&s_tx_overflows, 0);
    s_read_events = 0;
    s_stamp_errors = 0;
    BOARD_CHECK(i2s_channel_enable(s_tx));
    esp_err_t result = i2s_channel_enable(s_rx);
#if PEDAL_CODEC_RESYNC
    if (result == ESP_OK) {
        // ES8388 register 2 bits 7:4 reset the ADC/DAC digital blocks and
        // state machines. Match the vendor driver's 0xf0 -> 0x00 sequence
        // after MCLK/LRCK are running, without touching analog gains/mute.
        result = runtime_write(REG_CHIP_POWER, RESET_DIGITAL_STATE);
        if (result == ESP_OK) {
            result = runtime_write(REG_CHIP_POWER, 0x00);
        }
        if (result == ESP_OK) {
            const uint8_t reg = REG_CHIP_POWER;
            uint8_t actual = 0xff;
            result = i2c_master_transmit_receive(s_runtime_i2c, &reg, 1, &actual, 1, CODEC_TIMEOUT_MS);
            if (result == ESP_OK && actual != 0) {
                result = ESP_ERR_INVALID_STATE;
            }
        }
        if (result == ESP_OK) {
            const uint8_t reg = REG_DAC_MUTE;
            uint8_t actual = 0;
            result = i2c_master_transmit_receive(s_runtime_i2c, &reg, 1, &actual, 1, CODEC_TIMEOUT_MS);
            if (result == ESP_OK && actual != s_mute_register) {
                result = ESP_ERR_INVALID_STATE;
            }
        }
        s_codec_resynced = result == ESP_OK;
        if (result != ESP_OK) {
            (void)i2s_channel_disable(s_rx);
        }
    }
#endif
    if (result != ESP_OK) {
        (void)i2s_channel_disable(s_tx);
    }
    return result;
}

esp_err_t board_a1s_stop(void)
{
    esp_err_t mute_result = set_mute(true);
    esp_err_t rx_result = i2s_channel_disable(s_rx);
    esp_err_t tx_result = i2s_channel_disable(s_tx);
    if (mute_result != ESP_OK) {
        return mute_result;
    }
    return rx_result != ESP_OK ? rx_result : tx_result;
}

esp_err_t board_a1s_read(int32_t samples[PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS], uint32_t *ready_us)
{
    size_t transferred = 0;
    const size_t bytes = PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS * sizeof(*samples);
    BOARD_CHECK(i2s_channel_read(s_rx, samples, bytes, &transferred, IO_TIMEOUT_MS));
    if (transferred != bytes) {
        return ESP_FAIL;
    }
    uint32_t produced = atomic_load_explicit(&s_rx_events, memory_order_acquire);
    if (atomic_load(&s_rx_overflows) || produced == s_read_events || produced - s_read_events > STAMP_COUNT) {
        ++s_stamp_errors;
        return ESP_FAIL;
    }
    *ready_us = atomic_load_explicit(&s_stamps[s_read_events++ % STAMP_COUNT], memory_order_relaxed);
    return ESP_OK;
}

esp_err_t board_a1s_write(const int32_t samples[PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS])
{
    size_t transferred = 0;
    const size_t bytes = PEDAL_BLOCK_FRAMES * PEDAL_CHANNELS * sizeof(*samples);
    BOARD_CHECK(i2s_channel_write(s_tx, samples, bytes, &transferred, IO_TIMEOUT_MS));
    return transferred == bytes ? ESP_OK : ESP_FAIL;
}

esp_err_t board_a1s_apply(const pedal_settings_t *previous, const pedal_settings_t *next)
{
    if (next->muted && !previous->muted) {
        BOARD_CHECK(set_mute(true));
    }
    if (next->input_gain_db != previous->input_gain_db) {
        int gain = next->input_gain_db / 3;
        BOARD_CHECK(runtime_write(REG_ADC_GAIN, (uint8_t)(gain * 17)));
    }
    int prev_dac_db = pedal_dac_attenuation_db(previous->output_volume_db);
    int next_dac_db = pedal_dac_attenuation_db(next->output_volume_db);
    if (next_dac_db != prev_dac_db) {
        uint8_t volume = (uint8_t)(-2 * next_dac_db);
        BOARD_CHECK(runtime_write(REG_DAC_VOLUME_LEFT, volume));
    }
    if (!next->muted && previous->muted) {
        BOARD_CHECK(set_mute(false));
    }
    return ESP_OK;
}

void board_a1s_fault_mute(void)
{
    // Shut down the speaker even if I2C or codec initialization fails.
    (void)speaker_pa(false);
    esp_err_t result = s_runtime_i2c ? set_mute(true) :
                       s_codec ? esp_codec_dev_set_out_mute(s_codec, true) : ESP_FAIL;
    if (result != ESP_OK && s_tx) {
        (void)i2s_channel_disable(s_tx);
    }
}

void board_a1s_status(board_audio_status_t *status)
{
    *status = (board_audio_status_t) {
        .rx_events = atomic_load(&s_rx_events),
        .tx_events = atomic_load(&s_tx_events),
        .rx_overflows = atomic_load(&s_rx_overflows),
        .tx_overflows = atomic_load(&s_tx_overflows),
        .ready_stamp_errors = s_stamp_errors,
        .runtime_i2c_hz = CODEC_I2C_HZ,
        .adc_format = s_adc_format,
        .dac_format = s_dac_format,
        .dac_power = s_dac_power,
        .dac_control3 = s_mute_register,
        .speaker_pa_enabled = s_speaker_pa_enabled,
        .codec_resynced = s_codec_resynced,
    };
}
