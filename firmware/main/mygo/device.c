#include "../panel_keys.h"
#include "panel.h"
#include "preset_rpc.h"
#include "board_wiring.h"
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <stdatomic.h>
#include "audio_engine.h"
#include "usb_control.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static QueueHandle_t events;
static atomic_uint repeats, progress, drops, epoch;
static TaskHandle_t sampler;
static uint32_t millis(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}
static void keys(void *unused)
{
    gesture_t gesture = {.lock = true};
    unsigned generation = 0;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        unsigned raw = (!gpio_get_level(BOARD_KEY_A)) | (!gpio_get_level(BOARD_KEY_B) << 1);
        unsigned current = atomic_load(&epoch);
        if (generation != current) {
            gesture = (gesture_t) {
                .lock = raw || gesture.held
            };
            generation = current;
        }
        event_t e = poll_keys(&gesture, raw, millis(), atomic_load(&repeats));
        atomic_store(&progress, (gesture.key << 8) | gesture.progress);
        if (e.repeats && uxQueueMessagesWaiting(events)) {
            e.action = NONE;
        }
        if (e.action && xQueueSend(events, &e, 0) != pdTRUE) {
            atomic_fetch_add(&drops, 1);
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(5));
    }
}
static bool tune(ui_t *s, float *buffer, bool fresh)
{
    static int next;
    static bool pending;
    if (!audio_pitch_request(buffer + 640 * next)) {
        return false;
    }
    next ^= 1;
    s->hz = pending && !fresh ? pitch(buffer + 640 * next) : 0;
    pending = true;
    return true;
}
static TaskHandle_t painter;
static ui_t *view;
static uint16_t *screen;
static uint32_t start;
static atomic_uint frames, peak;
enum {REDRAW = 1, UPDATE = 2};

// A single pending snapshot is enough. Display lag must not queue old gestures
// or hold the control lock during PSRAM painting or SPI transfers.
static void render(void *source)
{
    ui_t *s = view, *live = source;
    uint32_t anim = 0, hold = 0, prev = 0;
    int led = 0;
    for (;;) {
        uint32_t notice = 0;
        xTaskNotifyWait(0, UINT32_MAX, &notice, pdMS_TO_TICKS(20));
        if (!notice && !atomic_load(&frames)) {
            continue;
        }
        if (notice) {
            panel_lock();
            memcpy(s, live, offsetof(ui_t, bank));
            s->bank[s->cur] = live->bank[s->cur];
            panel_unlock();
        }
        uint32_t begin = millis();
        s->now = begin - start;
        bool redraw = notice & REDRAW;
        unsigned state = atomic_load(&progress);
        gesture_t g = {.key = state >> 8, .progress = state & 255};
        if (s->direction && s->now - s->slide >= 50 && s->now - anim >= 45) {
            redraw = true;
            if (s->now - s->slide >= 150) {
                s->direction = 0;
            }
        }
        int level = s->levels[2] < -48 ? 0 : (s->levels[2] + 48) / 11 + 1;
        if (redraw) {
            led = level;
            panel_clear_dot(screen);
            paint(s, &g, screen);
            panel_update(screen, 0, H);
            atomic_fetch_add(&frames, 1);
            prev = state;
            uint32_t cost = millis() - begin;
            if (cost > atomic_load(&peak)) {
                atomic_store(&peak, cost);
            }
        } else if (s->page != BOOT) {
            if (level != led) {
                led = level;
                paint_header(s, screen);
                panel_update(screen, 0, 16);
            }
            if (state != prev && (s->now - hold >= 45 || !state)) {
                paint_bar(s, &g, screen);
                panel_update(screen, 288, H);
                prev = state;
                hold = s->now;
            }
        }
        if (s->now - anim >= 50) {
            anim = s->now;
            if ((s->page == PLAY || s->page == CHAIN) && (s->global[4] || s->levels[s->global[0]] > -50)) {
                int x = 0, y = 0;
                route_point(s->page, s->now, &x, &y);
                panel_dot(screen, x, y);
            } else {
                panel_clear_dot(screen);
            }
        }
    }
}
static ui_t *panel_state;

// dispatch() holds panel_lock, just like a physical gesture. Refresh before
// saving so an immediately preceding USB edit is included in the snapshot.
static int preset_request(const cJSON *r, uint32_t boot, cJSON **data, const char **error)
{
    ui_t *s = panel_state;
    bool redraw = s->page != BOOT && sync_panel(s);
    uint32_t previous = s->preset_revision;
    int result = preset_rpc(s, r, boot, data, error);
    if (redraw || s->preset_revision != previous) {
        xTaskNotify(painter, REDRAW, eSetBits);
    }
    return result;
}
static void run(void *unused)
{
    ui_t *s = heap_caps_calloc(1, sizeof(ui_t), MALLOC_CAP_SPIRAM);
    view = heap_caps_calloc(1, sizeof(ui_t), MALLOC_CAP_SPIRAM);
    screen = heap_caps_calloc(W * H, sizeof(*screen), MALLOC_CAP_SPIRAM);
    float *buffer = heap_caps_calloc(1280, sizeof(float), MALLOC_CAP_SPIRAM);
    if (!s || !view || !screen || !buffer || panel_init() != ESP_OK ||
            xTaskCreatePinnedToCore(render, "lcd", 4608, s, 2, &painter, 1) != pdPASS) {
        panel_lock();
        snprintf(panel_status, 256, "@lcd init_error\n");
        panel_unlock();
        vTaskDelete(NULL);
        return;
    }
    ui_init(s);
    load_bank(s);
    start = millis();
    panel_state = s;
    panel_bind_presets(preset_request);
    uint32_t last = 0, processed = 0;
    bool redraw = true, fresh = true;
    for (;;) {
        event_t e = {0};
        xQueueReceive(events, &e, pdMS_TO_TICKS(15));
        uint32_t begin = millis();
        bool tick = begin - start - last >= 100;
        if (tick || e.action || redraw) {
            panel_lock();
            s->now = begin - start;
            if (s->direction && s->now - s->slide >= 150) {
                s->direction = 0;
            }
            page_t page = s->page;
            redraw |= sync_panel(s);
            if (e.action) {
                ui_event(s, e);
                redraw = true;
                processed++;
            }
            if (s->page == BOOT && s->ready && s->now >= 3700) {
                s->page = PLAY;
                redraw = true;
            }
            atomic_store(&repeats, ui_repeat(s));
            if (s->page != page) {
                fresh = true;
                atomic_fetch_add(&epoch, 1);
                xQueueReset(events);
            }
            snprintf(panel_status, 256,
                     "@lcd ready=%d page=%d preset=%d total=%d dirty=%d slot=%d cursor=%d adj=%d events=%u drops=%u frames=%u peak_ms=%u stack=%u key_stack=%u lcd_stack=%u\n",
                     s->ready, s->page, s->cur + 1, s->total, dirty(s), s->slot, s->cursor, s->adj, (unsigned)processed,
                     atomic_load(&drops), (unsigned)frames, (unsigned)peak, (unsigned)uxTaskGetStackHighWaterMark(NULL),
                     (unsigned)uxTaskGetStackHighWaterMark(sampler), (unsigned)uxTaskGetStackHighWaterMark(painter));
            if (tick) {
                last = s->now;
                if (s->page == BOOT || s->page == GLOBAL) {
                    redraw = true;
                }
                if (s->page == TUNER && tune(s, buffer, fresh)) {
                    redraw = true;
                    fresh = false;
                }
                if (s->until && (int32_t)(s->now - s->until) >= 0) {
                    s->until = 0;
                    redraw = true;
                }
            }
            panel_unlock();
            xTaskNotify(painter, redraw ? REDRAW : UPDATE, eSetBits);
            redraw = false;
        }
    }
}
esp_err_t panel_keys_start(void)
{
    gpio_config_t buttons = {.pin_bit_mask = 1ULL << BOARD_KEY_A, .mode = GPIO_MODE_INPUT};
    if (gpio_config(&buttons) != ESP_OK) {
        return ESP_FAIL;
    }
    buttons.pin_bit_mask = 1ULL << BOARD_KEY_B;
    buttons.pull_up_en = BOARD_KEY_B_PULLUP ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    if (gpio_config(&buttons) != ESP_OK) {
        return ESP_FAIL;
    }
    events = xQueueCreate(16, sizeof(event_t));
    if (!events) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCore(keys, "buttons", 2304, NULL, 5, &sampler, 0) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return xTaskCreatePinnedToCore(run, "mygo", 9216, NULL, 3, NULL, 1) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
