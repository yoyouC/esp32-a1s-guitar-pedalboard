#include "esp_log.h"
#include "pedal_target.h"
#include "audio_engine.h"
#include "usb_control.h"
#ifdef PEDAL_PANEL_KEYS
#include "panel_keys.h"
#endif

uint32_t pedal_target_model_init_cycles;

void app_main(void)
{
    uint32_t start = pedal_target_cycle_count();
    pedal_models_prepare();
    pedal_target_model_init_cycles = pedal_target_cycle_count() - start;
    esp_err_t result = audio_engine_start();
    if (result == ESP_OK) {
        result = usb_control_start();
    }
    if (result != ESP_OK) {
        ESP_LOGE("pedalboard", "Startup failed: %s", esp_err_to_name(result));
        return;
    }
#ifdef PEDAL_PANEL_KEYS
    result = panel_keys_start();
    if (result != ESP_OK) {
        ESP_LOGW("pedalboard", "Panel keys unavailable: %s", esp_err_to_name(result));
    }
#endif
}
