#pragma once
#include "ui.h"
#include "cJSON.h"

// Called under panel_lock after the USB v1 frame and request ID checks.
int preset_rpc(ui_t *s, const cJSON *request, uint32_t boot, cJSON **data, const char **error);
