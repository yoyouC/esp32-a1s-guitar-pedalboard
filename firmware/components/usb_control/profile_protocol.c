#include "profile_protocol.h"

cJSON *pedal_profile_json(const pedal_profile_report_t *report)
{
    cJSON *json = cJSON_CreateObject();
    cJSON_AddNumberToObject(json, "clock_min_cycles", report->clock_min_cycles);
    cJSON_AddNumberToObject(json, "clock_max_cycles", report->clock_max_cycles);
    cJSON *columns = cJSON_AddArrayToObject(json, "columns");
    cJSON_AddItemToArray(columns, cJSON_CreateString("blocks"));
    cJSON_AddItemToArray(columns, cJSON_CreateString("total_cycles"));
    cJSON_AddItemToArray(columns, cJSON_CreateString("max_cycles"));
    const char *classes[] = {"steady", "switch"};
    cJSON *blocks = cJSON_AddObjectToObject(json, "blocks");
    cJSON *slowest = cJSON_AddObjectToObject(json, "slowest");
    for (unsigned category = 0; category < PEDAL_PROFILE_CLASS_COUNT; ++category) {
        cJSON_AddNumberToObject(blocks, classes[category], report->blocks[category]);
        const pedal_profile_slowest_t *peak = &report->slowest[category];
        cJSON *block = cJSON_AddObjectToObject(slowest, classes[category]);
        cJSON_AddNumberToObject(block, "first_frame", peak->first_frame);
        cJSON_AddNumberToObject(block, "elapsed_us", peak->elapsed_us);
        cJSON *cycles = cJSON_AddObjectToObject(block, "cycles");
        for (unsigned stage = 0; stage < PEDAL_PROFILE_STAGE_COUNT; ++stage) {
            if (peak->stage_mask & (UINT32_C(1) << stage)) {
                cJSON_AddNumberToObject(cycles, pedal_profile_stage_name((pedal_profile_stage_t)stage),
                                        peak->cycles[stage]);
            }
        }
    }
    cJSON *stages = cJSON_AddObjectToObject(json, "stages");
    for (unsigned stage = 0; stage < PEDAL_PROFILE_STAGE_COUNT; ++stage) {
        cJSON *entry = cJSON_AddObjectToObject(stages, pedal_profile_stage_name((pedal_profile_stage_t)stage));
        for (unsigned category = 0; category < PEDAL_PROFILE_CLASS_COUNT; ++category) {
            const pedal_profile_stat_t *stat = &report->stages[stage][category];
            cJSON *values = cJSON_AddArrayToObject(entry, classes[category]);
            cJSON_AddItemToArray(values, cJSON_CreateNumber(stat->blocks));
            cJSON_AddItemToArray(values, cJSON_CreateNumber(stat->total_cycles));
            cJSON_AddItemToArray(values, cJSON_CreateNumber(stat->max_cycles));
        }
    }
    return json;
}
