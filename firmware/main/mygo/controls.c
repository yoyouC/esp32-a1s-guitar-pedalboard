#include "panel.h"
#include "audio_engine.h"
#include "engine.h"
#include "usb_control.h"
#include "asato_ce.h"
#include "model/asato_model.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static audio_snapshot_t snap;

static bool submit(const pedal_patch_t *patch)
{
    uint32_t revision;
    if (audio_submit(patch, &revision) != ESP_OK) {
        return false;
    }
    for (int n = 0; n < 60; n++) {
        vTaskDelay(pdMS_TO_TICKS(3));
        audio_snapshot(&snap);
        if (snap.fault) {
            return false;
        }
        if (snap.applied_revision == revision) {
            return true;
        }
    }
    return false;
}
bool set_global(int i, int value)
{
    static const uint64_t masks[] = {PEDAL_SET_INPUT, PEDAL_SET_GAIN, PEDAL_SET_VOLUME, PEDAL_SET_MUTE, PEDAL_SET_LOOP};
    pedal_patch_t patch = {.fields = masks[i], .settings = {.input = value, .input_gain_db = value, .output_volume_db = value,
                                                            .muted = value, .loop_enabled = value
                                                           }
                          };
    return submit(&patch);
}

// The USB command path shares panel_lock. A new explicit mute wins over resume.
bool tuner_mute(bool active)
{
    if (active) {
        bool resume = !snap.target.muted;
        if (!set_global(3, 1)) {
            return false;
        }
        panel_resume = resume;
    } else if (panel_resume && !set_global(3, 0)) {
        return false;
    }
    panel_tuning = active;
    return true;
}
static bool selection(int i, const voice_t *v)
{
    int lane = slots[i].lane;
    if (lane < 0) {
        return true;
    }
    const model_t *m = model(i, v);
    if (lane < ASATO_SLOTS) {
        return asato_engine_set(lane, m->wire, v->values, m->count);
    }
    unsigned id = m->wire, n = id ? m->count : 0;
    float raw[ASATO_MAX_KNOBS] = {0};
    memcpy(raw, v->values, sizeof v->values);
    return ce_color(lane - ASATO_SLOTS, true, &id, raw, &n);
}
static bool patch_slot(pedal_patch_t *p, int i, const voice_t *v)
{
    pedal_settings_t *t = &p->settings;
    const model_t *m = model(i, v);
    const float *r = v->values;
    switch (i) {
    case 0:
        p->fields |= PEDAL_SET_GATE_ENABLED | PEDAL_SET_GATE_THRESHOLD;
        t->noise_gate_enabled = v->on;
        t->gate_threshold_dbfs = r[0];
        break;
    case 1:
        p->fields |= PEDAL_SET_COMPRESSOR_ENABLED;
        t->compressor_enabled = v->on;
        break;
    case 2:
        p->fields |= PEDAL_SET_OVERDRIVE_ENABLED;
        t->overdrive_enabled = v->on;
        break;
    case 3:
        p->fields |= PEDAL_SET_OVERDRIVE2_ENABLED;
        t->overdrive2_enabled = v->on;
        break;
    case 4:
        p->fields |= PEDAL_SET_AMP_ENABLED;
        t->amp_enabled = v->on;
        break;
    case 5:
        p->fields |= PEDAL_SET_CAB_ENABLED | PEDAL_SET_CAB_MODEL;
        t->cab_enabled = v->on;
        return pedal_model_parse(PEDAL_SLOT_CAB, m->key, &t->cab_model);
    case 6:
        p->fields |= PEDAL_SET_EQ_ENABLED | PEDAL_SET_EQ_GAINS;
        t->eq_enabled = v->on;
        for (int j = 0; j < 5; j++) {
            t->eq_gain_db[j] = r[j];
        }
        break;
    case 7:
        p->fields |= PEDAL_SET_CHORUS_ENABLED;
        t->chorus_enabled = v->on;
        if (!m->wire) {
            p->fields |= PEDAL_SET_CHORUS_RATE | PEDAL_SET_CHORUS_DEPTH | PEDAL_SET_CHORUS_MIX;
            t->chorus_rate_mhz = r[0];
            t->chorus_depth_pct = r[1];
            t->chorus_mix_pct = r[2];
        }
        break;
    case 8:
        p->fields |= PEDAL_SET_DELAY_ENABLED;
        t->delay_enabled = v->on;
        if (!m->wire) {
            p->fields |= PEDAL_SET_DELAY_TIME | PEDAL_SET_DELAY_FEEDBACK | PEDAL_SET_DELAY_MIX;
            t->delay_time_ms = r[0];
            t->delay_feedback_pct = r[1];
            t->delay_mix_pct = r[2];
        }
        break;
    case 9:
        p->fields |= PEDAL_SET_REVERB_ENABLED;
        t->reverb_enabled = v->on;
        if (!m->wire) {
            p->fields |= PEDAL_SET_REVERB_DECAY | PEDAL_SET_REVERB_MIX;
            t->reverb_decay_ms = r[0];
            t->reverb_mix_pct = r[1];
        }
        break;
    default:
        return false;
    }
    return true;
}
static bool read_slot(int i, voice_t *v)
{
    const pedal_settings_t *t = &snap.target;
    const bool enabled[] = {t->noise_gate_enabled, t->compressor_enabled, t->overdrive_enabled, t->overdrive2_enabled,
                            t->amp_enabled, t->cab_enabled, t->eq_enabled, t->chorus_enabled, t->delay_enabled, t->reverb_enabled
                           };
    int lane = slots[i].lane;
    *v = (voice_t) {
        .on = enabled[i]
    };
    float *r = v->values;
    if (lane >= 0) {
        unsigned id = 0, n = 0;
        float raw[ASATO_MAX_KNOBS] = {0};
        if (lane < ASATO_SLOTS) {
            asato_engine_get(lane, &id, raw, &n);
        } else if (!ce_color(lane - ASATO_SLOTS, false, &id, raw, &n)) {
            return false;
        }
        if (id) {
            for (int j = 0; j < slots[i].count; j++) {
                const model_t *m = slots[i].models + j;
                if (m->wire == id && n == m->count) {
                    v->model = j;
                    memcpy(r, raw, n * sizeof(float));
                    return true;
                }
            }
            return false;
        }
        if (i == 7) {
            r[0] = t->chorus_rate_mhz;
            r[1] = t->chorus_depth_pct;
            r[2] = t->chorus_mix_pct;
        } else if (i == 8) {
            r[0] = t->delay_time_ms;
            r[1] = t->delay_feedback_pct;
            r[2] = t->delay_mix_pct;
        } else if (i == 9) {
            r[0] = t->reverb_decay_ms;
            r[1] = t->reverb_mix_pct;
        } else if (i != 1) {
            return false;
        }
    } else if (i == 0) {
        r[0] = t->gate_threshold_dbfs;
    } else if (i == 6) {
        for (int j = 0; j < 5; j++) {
            r[j] = t->eq_gain_db[j];
        }
    } else if (i == 5) {
        for (int j = 0; j < slots[i].count; j++) {
            if (!strcmp(pedal_model_name(t->cab_model), slots[i].models[j].key)) {
                v->model = j;
                return true;
            }
        }
        return false;
    }
    return true;
}
bool sync_panel(ui_t *s)
{
    audio_snapshot(&snap);
    bool old = s->ready;
    s->ready = snap.ready && !snap.fault;
    if (!s->ready) {
        return old;
    }
    const pedal_settings_t *t = &snap.target;
    int globals[] = {t->input, t->input_gain_db, t->output_volume_db, t->muted, t->loop_enabled};
    bool redraw = !old || memcmp(globals, s->global, sizeof globals);
    memcpy(s->global, globals, sizeof globals);
    s->loop_available = audio_loop_frames() > 0;
    if (s->page == TUNER) {
        s->global[3] = !panel_resume;
    }
    if (s->page == GLOBAL && t->loop_enabled && s->item < 2) {
        s->adj = false;
    }
    s->clips = 0;
    s->gate = snap.dynamics.gate_open;
    for (int i = 0; i < 4; i++) {
        float peak = snap.levels[i].peak;
        s->levels[i] = peak > 1e-5f ? (int)roundf(20 * log10f(peak)) : -100;
        s->clips += snap.levels[i].clips;
    }
    for (int i = 0; i < SLOTS; i++) {
        voice_t v;
        if (!read_slot(i, &v)) {
            s->ready = false;
            return true;
        }
        voice_t *last = s->live.slot + i;
        if (v.on != last->on || v.model != last->model || memcmp(v.values, last->values, sizeof v.values)) {
            if (i == s->slot && last->model != v.model) {
                s->cursor = 1;
                s->adj = false;
                s->preview = -1;
                if (s->page == RESET) {
                    s->page = MOD;
                }
            }
            *last = v;
            s->preset_revision++;
            redraw = true;
        }
    }
    return redraw;
}
bool apply_voice(int index, const voice_t *v)
{
    voice_t old;
    pedal_patch_t patch = {0};
    if (!read_slot(index, &old) || !patch_slot(&patch, index, v)) {
        return false;
    }
    bool changed = v->model != old.model || memcmp(v->values, old.values, sizeof v->values);
    if (changed && !selection(index, v)) {
        return false;
    }
    if ((old.on != v->on || slots[index].lane < 0 || !model(index, v)->wire) && !submit(&patch)) {
        if (changed) {
            selection(index, &old);
        }
        return false;
    }
    return true;
}
static bool apply_all(const preset_t *p)
{
    pedal_patch_t patch = {0};
    for (int i = 0; i < SLOTS; i++)if (!patch_slot(&patch, i, p->slot + i)) {
            return false;
        }
    for (int i = 0; i < SLOTS; i++)if (!selection(i, p->slot + i)) {
            return false;
        }
    return submit(&patch);
}
bool preset_quiet(bool *resume)
{
    audio_snapshot(&snap);
    *resume = !snap.target.muted;
    if (*resume && !set_global(3, 1)) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(25));
    return true;
}
bool recall(const preset_t *target, const preset_t *old)
{
    bool resume;
    if (!valid_preset(target) || !preset_quiet(&resume)) {
        return false;
    }
    bool ok = apply_all(target);
    if (!ok && !apply_all(old)) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(45));
    if (resume && !set_global(3, 0)) {
        return false;
    }
    return ok;
}
