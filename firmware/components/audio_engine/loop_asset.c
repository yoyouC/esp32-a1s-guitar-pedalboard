#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include <loop_source.h>

typedef struct {
    char magic[8];
    uint32_t sample_rate;
    uint32_t frames;
    uint32_t crc32;
} loop_header_t;

_Static_assert(sizeof(loop_header_t) == 20, "PCM asset header layout");
static const char *const TAG = "loop_asset";

void loop_asset_load(loop_source_t *loop)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                  ESP_PARTITION_SUBTYPE_ANY, "loop_pcm");
    loop_header_t header;
    if (!part || part->size < sizeof(header) ||
            esp_partition_read(part, 0, &header, sizeof(header)) != ESP_OK ||
            memcmp(header.magic, "PLOOP01", sizeof(header.magic)) ||
            header.sample_rate != PEDAL_SAMPLE_RATE_HZ || header.frames < PEDAL_BLOCK_FRAMES ||
            header.frames > (part->size - sizeof(header)) / sizeof(int16_t)) {
        ESP_LOGI(TAG, "No compatible loop PCM asset");
        return;
    }
    const uint32_t bytes = header.frames * sizeof(int16_t);
    enum { CHUNK = 4096 };
    uint8_t *scratch = heap_caps_malloc(CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    int16_t *pcm = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint32_t crc = 0;
    bool ok = scratch && pcm;
    for (uint32_t pos = 0; ok && pos < bytes;) {
        const uint32_t count = bytes - pos < CHUNK ? bytes - pos : CHUNK;
        ok = esp_partition_read(part, sizeof(header) + pos, scratch, count) == ESP_OK;
        if (ok) {
            crc = esp_rom_crc32_le(crc, scratch, count);
            memcpy((uint8_t *)pcm + pos, scratch, count);
            pos += count;
        }
    }
    heap_caps_free(scratch);
    if (!ok || crc != header.crc32) {
        heap_caps_free(pcm);
        ESP_LOGW(TAG, "Loop unavailable (read, allocation or CRC failure)");
        return;
    }
    loop->samples = pcm;
    loop->frames = header.frames;
    ESP_LOGI(TAG, "Loaded loop PCM: %lu frames", (unsigned long)header.frames);
}
