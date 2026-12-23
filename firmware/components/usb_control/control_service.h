#pragma once

#include "cJSON.h"
#include <control_protocol.h>

// Same snapshots, atomic patches and boot identity for both transports.
// Returns HTTP-style status; the caller owns any returned JSON.
int pedal_control_request(const pedal_request_t *request, cJSON **data, const char **error);
