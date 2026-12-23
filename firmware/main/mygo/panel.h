#pragma once
#include "ui.h"
#include "esp_err.h"
esp_err_t panel_init(void);
void panel_update(uint16_t *pixels, int from, int until);
void panel_dot(uint16_t *pixels, int x, int y);
void panel_clear_dot(uint16_t *pixels);
bool sync_panel(ui_t *s);
