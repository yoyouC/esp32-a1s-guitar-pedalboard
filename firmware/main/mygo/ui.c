#include "ui.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "catalog.inc"

const char *const global_names[] = {"输入声道", "输入增益", "输出音量", "总静音", "PCM 循环"};
static int wrap(int n, int count)
{
    return (n + count) % count;
}
static float clip(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}
float display(const control_t *p, float r)
{
    if (p->integer) {
        return !strcmp(p->unit, "Hz") ? r * .001f : r;
    }
    return p->min + r * (p->max - p->min);
}
void bounds(const model_t *m, const voice_t *v, int i, float *lo, float *hi)
{
    const control_t *p = m->p + i;
    *lo = p->integer ? (!strcmp(p->unit, "Hz") ? 100 : p->min) : 0;
    *hi = p->limit;
    if (m->wire == 39 && !v->values[3]) {
        if (i == 0) {
            *hi = .625f;
        }
        if (i == 1) {
            *lo = .5f;
        }
    }
    if (m->wire == 40 && i == 0) {
        if (v->values[1]) {
            *hi = .5f;
        } else {
            *lo = .25f;
        }
    }
}
bool valid_preset(const preset_t *p)
{
    if (p->name[9] || p->tag[8]) {
        return false;
    }
    for (int i = 0; i < SLOTS; i++) {
        const voice_t *v = p->slot + i;
        if (v->model >= slots[i].count) {
            return false;
        }
        const model_t *m = model(i, v);
        for (int j = 0; j < m->count; j++) {
            float lo, hi, r = v->values[j];
            bounds(m, v, j, &lo, &hi);
            if (!isfinite(r) || r < lo || r > hi || ((m->p[j].integer || m->p[j].options[0]) && r != roundf(r))) {
                return false;
            }
        }
    }
    return true;
}
bool dirty(const ui_t *s)
{
    const preset_t *p = s->bank + s->cur;
    for (int i = 0; i < SLOTS; i++) {
        const voice_t *a = s->live.slot + i, *b = p->slot + i;
        if (a->on != b->on || a->model != b->model) {
            return true;
        }
        for (int j = 0; j < model(i, a)->count; j++)if (fabsf(a->values[j] - b->values[j]) > 1e-6f) {
                return true;
            }
    }
    return false;
}
void ui_init(ui_t *s)
{
    *s = (ui_t) {
        .ref = 440, .preview = -1, .total = FACTORY, .slot = 2, .global = {0, 0, -30, 1, 0}
    };
    memcpy(s->bank, factory, sizeof factory);
    s->live = factory[0];
}
void ui_alert(ui_t *s, const char *msg)
{
    snprintf(s->message, sizeof s->message, "%s", msg);
    s->until = s->now + 1500;
}
static void page(ui_t *s, page_t next)
{
    s->page = next;
    s->preview = -1;
    s->adj = false;
    s->until = 0;
}
static void error(ui_t *s)
{
    ui_alert(s, "操作失败");
}
static bool change_global(ui_t *s, int i, int value)
{
    if (!set_global(i, value)) {
        error(s);
        return false;
    }
    s->global[i] = value;
    return true;
}
static void toggle_mute(ui_t *s)
{
    if (change_global(s, 3, !s->global[3])) {
        ui_alert(s, s->global[3] ? "已静音" : "已解除静音");
    }
}
static void commit(ui_t *s, voice_t v)
{
    int i = s->slot;
    if (!apply_voice(i, &v)) {
        error(s);
        return;
    }
    voice_t *old = s->live.slot + i;
    if (v.model != old->model) {
        memcpy(s->cache[i][old->model], old->values, sizeof old->values);
        s->cached[i][old->model] = true;
    }
    *old = v;
    s->preset_revision++;
}
static void toggle(ui_t *s)
{
    voice_t v = s->live.slot[s->slot];
    v.on = !v.on;
    commit(s, v);
}
bool ui_load(ui_t *s, int n)
{
    if (n < 0 || n >= s->total || !recall(s->bank + n, &s->live)) {
        error(s);
        return false;
    }
    s->cur = n;
    s->live = s->bank[n];
    s->preset_revision++;
    memset(s->cached, 0, sizeof s->cached);
    return true;
}
// Publish a preset only after the verified NVS write. Renaming the selected
// entry must keep any unsaved changes to its live effects.
bool ui_store(ui_t *s, int n, const preset_t *p, bool select)
{
    if (n <= 0 || n > s->total || n >= CAPACITY || !persist(n, p)) {
        return false;
    }
    if (n == s->total) {
        s->total++;
    }
    s->bank[n] = *p;
    if (select) {
        s->cur = n;
        s->live = *p;
    } else if (n == s->cur) {
        memcpy(s->live.name, p->name, sizeof p->name);
    }
    s->preset_revision++;
    return true;
}
static void naming(ui_t *s)
{
    if (s->total == CAPACITY) {
        ui_alert(s, "预设已满");
        return;
    }
    s->letter = 0;
    for (int j = 0; j < 3; j++) {
        s->chars[j] = POOL;
        for (int i = 0; i < POOL; i++)if (!memcmp(s->live.name + 3 * j, pool[i], 3)) {
                s->chars[j] = i;
            }
    }
    if (memchr(s->chars, POOL, 3)) {
        memset(s->chars, POOL, 3);
    }
    page(s, NAME);
}
static void save(ui_t *s, bool create)
{
    if (!create && !s->cur) {
        naming(s);
        return;
    }
    int n = create ? s->total : s->cur;
    preset_t p = s->live;
    if (create) {
        if (n >= CAPACITY) {
            error(s);
            return;
        }
        for (int i = 0; i < 3; i++)if (s->chars[i] >= POOL) {
                s->letter = i;
                ui_alert(s, "还有空格没选字");
                return;
            }
        for (int i = 0; i < 3; i++) {
            memcpy(p.name + 3 * i, pool[s->chars[i]], 3);
        }
        if (!s->cur) {
            strcpy(p.tag, "USER");
        }
    }
    if (!ui_store(s, n, &p, true)) {
        ui_alert(s, "保存失败");
        return;
    }
    page(s, PLAY);
    ui_alert(s, "预设已保存");
}
static void defaults(voice_t *v, const model_t *m)
{
    memset(v->values, 0, sizeof v->values);
    for (int j = 0; j < m->count; j++) {
        v->values[j] = m->p[j].def;
    }
}
static void step(ui_t *s, int d, int count)
{
    int i = s->slot, j = s->cursor - 2;
    voice_t v = s->live.slot[i];
    if (j == -1) {
        int selected = s->preview < 0 ? v.model : s->preview;
        selected = (int)clip(selected + d, 0, slots[i].count - 1);
        if (count) {
            s->preview = selected;
            return;
        }
        s->preview = -1;
        if (selected == v.model) {
            return;
        }
        v.model = selected;
        if (s->cached[i][v.model]) {
            memcpy(v.values, s->cache[i][v.model], sizeof v.values);
        } else {
            defaults(&v, model(i, &v));
        }
    } else {
        const model_t *m = model(i, &v);
        const control_t *p = m->p + j;
        float *r = v.values + j;
        if (p->options[0]) {
            *r = !*r;
            for (int h = 0; h < m->count; h++) {
                float lo, hi;
                bounds(m, &v, h, &lo, &hi);
                v.values[h] = clip(v.values[h], lo, hi);
            }
            ui_alert(s, m->wire == 39 ? (*r ? "Bright TC4" : "Dark TC6  V2-7 T6-8") : m->wire == 40 ?
                     (*r ? "V10  Gain 2-6" : "V3  Gain 4-10") : p->options[(int)*r]);
        } else if (m->wire == 0 && i == 7 && j == 0) {
            int n = 0;
            while (n < 100 && 2 * (*r) > rates[n] + rates[n + 1]) {
                n++;
            }
            *r = rates[(int)clip(n + d * (count > 10 ? 4 : 1), 0, 100)];
        } else {
            float lo, hi;
            bounds(m, &v, j, &lo, &hi);
            float n = (display(p, hi) - display(p, lo)) / p->step;
            int mult = count > 24 && n >= 120 ? 10 : count > 10 && n >= 48 ? 4 : 1;
            float value = p->min + (roundf((display(p, *r) - p->min) / p->step) + d * mult) * p->step;
            *r = clip(p->integer ? roundf(value) : (value - p->min) / (p->max - p->min), lo, hi);
        }
    }
    commit(s, v);
}
repeat_t ui_repeat(const ui_t *s)
{
    if (s->page == BOOT || s->page == TUNER) {
        return ANY;
    }
    if (!s->adj) {
        return ONCE;
    }
    if (s->page == GLOBAL && s->item == 1) {
        return GAIN;
    }
    if (s->page == GLOBAL && s->item == 2) {
        return VOLUME;
    }
    return s->page == MOD && s->cursor == 1 ? MODEL : VALUE;
}
void ui_hint(const ui_t *s, const char **h)
{
    static const char *const hints[][7] = {
        [BOOT] = {"", "跳过", "跳过", "跳过", "跳过", "跳过", "跳过"},
        [PLAY] = {"", "上一个", "下一个", "调音器", "编辑", "静音", "全局"},
        [CHAIN] = {"", "上一槽", "下一槽", "返回", "开/关", "调参数", "保存"},
        [MOD] = {"", "上一项", "下一项", "返回", "调整", "开/关", "重置"},
        [GLOBAL] = {"", "上一项", "下一项", "返回", "切换", "静音", ""},
        [TUNER] = {"", "A4 -1", "A4 +1", "退出", "退出", "退出", ""},
        [DIALOG] = {"", "上一项", "下一项", "取消", "确定", "", ""},
        [NAME] = {"", "上一字", "下一字", "前一格", "后一格", "随机", "全随机"},
        [RESET] = {"", "上一项", "下一项", "取消", "确定", "", ""}
    };
    static const char *const adj[] = {"", "减少", "增加", "", "", "完成", ""};
    memcpy(h, s->adj ? adj : hints[s->page], sizeof adj);
    if (s->adj) {
        return;
    }
    if ((s->page == PLAY || s->page == GLOBAL) && s->global[3]) {
        h[AB] = "解除静音";
    }
    if (s->page == GLOBAL && (s->item == 1 || s->item == 2)) {
        h[BL] = "调整";
    }
    if (s->page == GLOBAL && s->global[4] && s->item < 2) {
        h[BL] = "已锁定";
    }
    if (s->page == MOD) {
        const model_t *m = model(s->slot, &s->live.slot[s->slot]);
        if (!m->count) {
            h[ABL] = "";
        }
        if (s->cursor == 0) {
            h[BL] = "开/关";
        } else if (s->cursor == 1) {
            h[BL] = "换型号";
        } else if (m->p[s->cursor - 2].options[0]) {
            h[BL] = "切换";
        }
    }
    if (s->page == NAME) {
        if (!s->letter) {
            h[AL] = "取消";
        }
        if (s->letter == 2) {
            h[BL] = "完成";
        }
    }
}
void ui_event(ui_t *s, event_t e)
{
    action_t k = e.action;
    const char *h[7];
    ui_hint(s, h);
    if (!s->ready) {
        return;
    }
    if (k == RELEASE) {
        if (s->preview >= 0 && ui_repeat(s) == MODEL) {
            step(s, 0, 0);
        }
        return;
    }
    if (k == NONE || !h[k][0]) {
        return;
    }
    int d = k == A ? -1 : 1;
    s->until = 0;
    if (s->adj) {
        if (k == AB) {
            s->adj = false;
            s->preview = -1;
            return;
        }
        if (k != A && k != B) {
            return;
        }
        if (s->page == MOD) {
            step(s, d, e.repeats);
        } else if (s->item == 2) {
            int v = s->global[2];
            if (e.repeats && v >= 0 && d > 0) {
                return;
            }
            change_global(s, 2, clip(v + (e.repeats > 10 && d < 0 ? -5 : d), -60, 6));
        } else {
            change_global(s, 1, clip(s->global[1] + 3 * d, 0, 24));
        }
        return;
    }
    switch (s->page) {
    case BOOT:
        page(s, PLAY);
        break;
    case PLAY:
        if (k == AB) {
            toggle_mute(s);
        } else if (k == ABL) {
            s->item = 0;
            page(s, GLOBAL);
        } else if (k == AL) {
            if (tuner_mute(true)) {
                s->hz = 0;
                page(s, TUNER);
            } else {
                error(s);
            }
        } else if (k == BL) {
            s->slot = 2;
            page(s, CHAIN);
        } else if (dirty(s)) {
            s->dialog = 3;
            page(s, DIALOG);
        } else if (ui_load(s, wrap(s->cur + d, s->total))) {
            s->slide = s->now;
            s->direction = d;
        }
        break;
    case CHAIN:
        if (k == A || k == B) {
            s->slot = wrap(s->slot + d, SLOTS);
        } else if (k == BL) {
            toggle(s);
        } else if (k == AB) {
            s->cursor = model(s->slot, s->live.slot + s->slot)->count ? 2 : 1;
            page(s, MOD);
        } else if (k == ABL) {
            save(s, false);
        } else if (dirty(s)) {
            s->dialog = s->cur ? 0 : 1;
            page(s, DIALOG);
        } else {
            page(s, PLAY);
        }
        break;
    case MOD: {
        int i = s->slot;
        const model_t *m = model(i, s->live.slot + i);
        if (k == A || k == B) {
            do {
                s->cursor = wrap(s->cursor + d, m->count + 2);
            } while (s->cursor == 1 && (i == 0 || i == 6));
        } else if (k == AL) {
            page(s, CHAIN);
        } else if (k == ABL) {
            s->dialog = 0;
            page(s, RESET);
        } else if (k == AB || !s->cursor) {
            toggle(s);
        } else if (s->cursor > 1 && m->p[s->cursor - 2].options[0]) {
            step(s, 1, 0);
        } else {
            s->adj = true;
        }
        break;
    }
    case RESET:
        if (k == A || k == B) {
            s->dialog ^= 1;
        } else {
            page(s, MOD);
            if (k == BL && s->dialog) {
                voice_t v = s->live.slot[s->slot];
                defaults(&v, model(s->slot, &v));
                commit(s, v);
            }
        }
        break;
    case GLOBAL:
        if (k == AL) {
            page(s, PLAY);
        } else if (k == AB) {
            toggle_mute(s);
        } else if (k == A || k == B) {
            s->item = wrap(s->item + d, s->loop_available ? 5 : 4);
        } else if (s->global[4] && s->item < 2) {
            ui_alert(s, "输入控制已锁定");
        } else if (s->item == 1 || s->item == 2) {
            s->adj = true;
        } else {
            change_global(s, s->item, !s->global[s->item]);
        }
        break;
    case TUNER:
        if (k == A || k == B) {
            s->ref = clip(s->ref + d, 430, 450);
        } else if (tuner_mute(false)) {
            page(s, PLAY);
        } else {
            error(s);
        }
        break;
    case DIALOG:
        if (k == A || k == B) {
            do {
                s->dialog = wrap(s->dialog + d, 4);
            } while (!s->cur && !s->dialog);
        } else if (k == AL || s->dialog == 3) {
            page(s, CHAIN);
        } else if (s->dialog == 0) {
            save(s, false);
        } else if (s->dialog == 1) {
            naming(s);
        } else if (ui_load(s, s->cur)) {
            page(s, PLAY);
        }
        break;
    case NAME:
        if (k == A || k == B) {
            s->chars[s->letter] = s->chars[s->letter] == POOL ? (d > 0 ? 0 : POOL - 1) : wrap(s->chars[s->letter] + d, POOL);
        } else if (k == BL) {
            if (s->letter < 2) {
                s->letter++;
            } else {
                save(s, true);
            }
        } else if (k == AL) {
            if (s->letter) {
                s->letter--;
            } else {
                page(s, CHAIN);
            }
        } else for (int i = 0; i < 3; i++)if (k == ABL || i == s->letter) {
                    s->chars[i] = (s->now * 17 + 13 * i + s->chars[i]) % POOL;
                }
        break;
    }
}
