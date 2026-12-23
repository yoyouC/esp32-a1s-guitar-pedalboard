#include "ui.h"

// Key mask 1 = left, 2 = right. Freeze chord duration at the first release.
// A consumed gesture cannot turn into another one until both keys are up.
event_t poll_keys(gesture_t *g, unsigned raw, uint32_t now, repeat_t repeat)
{
    event_t result = {0};
    for (int k = 0; k < 2; k++) {
        unsigned bit = 1u << k;
        if ((raw ^ g->raw)&bit) {
            g->edge[k] = now;
        }
        if (now - g->edge[k] >= 30) {
            g->held = (g->held & ~bit) | (raw & bit);
        }
    }
    g->raw = raw;
    if (g->lock) {
        if (!g->held && !raw) {
            g->lock = false;
        }
        return result;
    }
    if (!g->key && !g->held) {
        return result;
    }
    if (!g->key || (g->held == 3 && g->key != 3 && !g->count)) {
        g->key = g->held;
        g->start = now;
        g->next = 380;
        g->interval = 150;
        g->armed = false;
    }
    uint32_t age = now - g->start;
    bool chord = g->key == 3;
    if (!g->armed) {
        g->progress = (uint8_t)(age >= (chord ? 900 : 600) ? 100 : age * 100 / (chord ? 900 : 600));
    }
    if (chord && g->held != 3 && !g->armed) {
        g->armed = true;
        g->next = age;
    }
    if (!g->held) {
        if (chord) {
            result.action = repeat != ONCE ? AB : g->next >= 900 ? ABL : g->next < 350 ? AB : NONE;
        } else if (!g->count) {
            bool long_press = (repeat == ONCE || repeat == ANY) && age >= 600;
            result.action = g->key == 1 ? (long_press ? AL : A) : (long_press ? BL : B);
        }
        if (g->count && repeat == MODEL) {
            result.action = RELEASE;
        }
        g->count = g->progress = g->key = 0;
        g->armed = false;
    } else if (g->count && g->held != g->key) {
        if (repeat == MODEL) {
            result.action = RELEASE;
        }
        *g = (gesture_t) {
            .lock = true
        };
    } else if (!chord && repeat != ONCE && repeat != ANY && age >= g->next) {
        if (g->count < 255) {
            g->count++;
        }
        result = (event_t) {
            g->key == 1 ? A : B, g->count
        };
        unsigned floor = repeat == VOLUME && g->key == 2 ? 120 : repeat == GAIN &&
                         g->key == 2 ? 250 : repeat == MODEL ? 220 : 55;
        g->interval = g->interval * 86 / 100;
        if (g->interval < floor) {
            g->interval = floor;
        }
        g->next = age + g->interval;
    }
    return result;
}
