#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t usb_control_start(void);

// Wi-Fi build only: read the board's current IPv4 address, if available.
bool usb_control_wifi_address(char ip[16]);
#if PEDAL_MYGO_LCD
// Serialize panel read-modify-write transactions with USB model and JSON commands.
void panel_lock(void);
void panel_unlock(void);
extern bool panel_tuning, panel_resume;
extern char panel_status[256];
struct cJSON;
typedef int (*panel_request_fn)(const struct cJSON *, uint32_t, struct cJSON **, const char **);
void panel_bind_presets(panel_request_fn handler);
#endif
