#pragma once

#include "cJSON.h"
#include "pedal/profile.h"

// Non-realtime serialization. Stages use compact [blocks,total_cycles,max_cycles].
cJSON *pedal_profile_json(const pedal_profile_report_t *report);
