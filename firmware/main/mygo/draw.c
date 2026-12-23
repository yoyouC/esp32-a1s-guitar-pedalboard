#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct {
    uint8_t x, y, s;
    uint16_t ptr;
} pointer_t;
typedef struct {
    uint8_t w, h;
    uint32_t start[2];
    pointer_t kn[5];
} image_t;
typedef struct {
    uint16_t code;
    uint8_t width;
    uint16_t rows[12];
} glyph_t;
#include "images.inc"

#define RGB(x) ((((x)>>8)&0xf800)|(((x)>>5)&0x7e0)|(((x)>>3)&31))
#define LEN(x) (sizeof(x)/sizeof((x)[0]))
enum {BG = RGB(0xdcf1f4), PANEL = RGB(0xc6e7ed), RULE = RGB(0xa5d3dd), INK = RGB(0x173f4d),
          SUB = RGB(0x4d7c8a), HI = RGB(0x1f9bb5), PINK = RGB(0xff8899), GOLD = RGB(0xffdd67),
          MINT = RGB(0x46c491), LILAC = RGB(0x9994dc), WHITE = 65535
};
static const int palette[] = {SUB, HI, PINK, PINK, LILAC, LILAC, HI, HI, HI, RGB(0x68b9df)};
static uint16_t *pixels;
static int min(int a, int b)
{
    return a < b ? a : b;
}
static int max(int a, int b)
{
    return a > b ? a : b;
}
static void rect(int x, int y, int w, int h, int c)
{
    int end = min(W, x + w);
    for (int j = max(y, 0); j < min(H, y + h); j++)
        for (int i = max(0, x); i < end; i++) {
            pixels[W * j + i] = c;
        }
}
static void frame(int x, int y, int w, int h, int c)
{
    rect(x + 2, y, w - 4, 2, c);
    rect(x + 2, y + h - 2, w - 4, 2, c);
    rect(x, y + 2, 2, h - 4, c);
    rect(x + w - 2, y + 2, 2, h - 4, c);
}
static void focus(int x, int y, int w, int h, int c)
{
    for (int i = 0; i < 4; i++) {
        int a = x + ((i & 1) ? w - 10 : 0), b = y + ((i & 2) ? h - 10 : 0);
        rect(a, b + ((i & 2) ? 8 : 0), 10, 2, c);
        rect(a + ((i & 1) ? 8 : 0), b, 2, 10, c);
    }
}
static const glyph_t *glyph(const char **p, int size)
{
    const unsigned char *t = (const unsigned char *)*p;
    int n = *t++, remaining = n < 128 ? 0 : n < 224 ? 1 : 2;
    if (remaining) {
        n &= remaining == 1 ? 31 : 15;
    }
    while (remaining-- && (*t & 192) == 128) {
        n = n * 64 + (*t++ & 63);
    }
    *p = (const char *)t;
    const glyph_t *font = size == 8 ? font0 : font1;
    int a = 0, b = size == 8 ? LEN(font0) : LEN(font1);
    while (a < b) {
        int m = (a + b) / 2;
        if (font[m].code == n) {
            return font + m;
        }
        if (font[m].code < n) {
            a = m + 1;
        } else {
            b = m;
        }
    }
    return font + ('?' - 32);
}
static int width(const char *str, int size)
{
    int n = 0;
    while (*str) {
        n += glyph(&str, size)->width;
    }
    return n;
}
static void label(int x, int y, int c, const char *str, int size, int scale)
{
    while (*str) {
        const glyph_t *g = glyph(&str, size);
        for (int j = 0; j < size; j++) {
            unsigned bits = g->rows[j];
            for (int k = 0; bits; k++, bits >>= 1)if (bits & 1) {
                    rect(x + k * scale, y + j * scale, scale, scale, c);
                }
        }
        x += g->width * scale;
    }
}
static void text(int x, int y, int c, const char *str)
{
    label(x, y, c, str, 12, 1);
}
static void tiny(int x, int y, int c, const char *str)
{
    label(x, y, c, str, 8, 1);
}
static void center(int x, int y, int c, const char *str, int size, int scale)
{
    label(x - width(str, size)*scale / 2, y, c, str, size, scale);
}
static void fit(int x, int y, int w, int c, const char *str)
{
    int sz = width(str, 12) > w ? 8 : 12;
    center(x, y + (12 - sz) / 2, c, str, sz, 1);
}
static void star(int x, int y, int c)
{
    rect(x - 3, y - 1, 8, 4, c);
    rect(x - 1, y - 3, 4, 8, c);
    rect(x, y, 2, 2, WHITE);
}
static int fade(int c)
{
    int y = (((c >> 11) * 77 + ((c >> 5) & 63) * 75 + (c & 31) * 28) >> 8);
    return ((y * 2 + 81) / 5 << 11) | ((y * 4 + 180) / 5 << 5) | ((y * 2 + 90) / 5);
}
static float norm(const control_t *p, float value)
{
    return (display(p, value) - p->min) / (p->max - p->min);
}
static float angle(float f)
{
    return (135 + 270 * f) * .017453293f;
}
static void sprite(const ui_t *s, int i, int x, int y, int scale, bool editor)
{
    const voice_t *v = s->live.slot + i;
    const model_t *m = model(i, v);
    const image_t *im = images + m->art;
    const uint16_t *src = runs + im->start[v->on];
    int a = 0, b = 0;
    while (b < im->h) {
        int n = *src++, c = *src++;
        if (c && !editor && !v->on) {
            c = fade(c);
        }
        while (n > 0) {
            int span = min(n, im->w - a);
            if (c) {
                rect(x + scale * a, y + scale * b, scale * span, scale, c);
            }
            a += span;
            n -= span;
            if (a == im->w) {
                a = 0;
                b++;
            }
        }
    }
    for (int j = 0; j < m->count; j++) {
        pointer_t p = im->kn[j];
        if (!p.s) {
            continue;
        }
        float r = (p.s - 1) * .5f, f = angle(norm(m->p + j, v->values[j]));
        int xx = x + p.x * scale, yy = y + p.y * scale;
        if (editor && s->cursor == j + 2) {
            frame(xx - 2, yy - 2, p.s * scale + 4, p.s * scale + 4, GOLD);
        }
        rect(xx + scale * lroundf(r * (1 + cosf(f))), yy + scale * lroundf(r * (1 + sinf(f))), scale, scale,
             !editor && !v->on ? fade(p.ptr) : p.ptr);
    }
}

typedef struct {
    int x, y;
} point_t;
static void route(page_t page, uint32_t now, int *x, int *y)
{
    bool chain = page == CHAIN;
    int base = chain ? 40 : 66, a = chain ? 35 : 42, b = chain ? 63 : 70, d = chain ? 85 : 91;
    point_t pts[] = {{0, 12}, {117, 12}, {117, a}, {60, a}, {60, b}, {2, b}, {2, d}, {119, d}};
    int distance = (now / 25 * 3) % (2 * (117 + 57 + 58 + 117 + d - 12));
    for (unsigned i = 1; i < LEN(pts); i++) {
        int dx = pts[i].x - pts[i - 1].x, dy = pts[i].y - pts[i - 1].y;
        int xx = pts[i - 1].x * 2, yy = pts[i - 1].y * 2 + base;
        int len = (abs(dx) + abs(dy)) * 2;
        if (!x) {
            rect(min(xx, xx + 2 * dx), yy, abs(dx) * 2 + 2, dy * 2 + 2, RGB(0x69afc0));
        } else if (distance < len) {
            *x = min(236, max(0, xx + (dx < 0 ? -distance : dx > 0 ? distance : 0) - 1));
            *y = yy + (dy ? distance : 0) - 1;
            return;
        }
        distance -= len;
    }
}
void route_point(page_t page, uint32_t now, int *x, int *y)
{
    route(page, now, x, y);
}
static void board(const ui_t *s)
{
    bool chain = s->page != PLAY;
    int top = chain ? 40 : 66;
    route(chain ? CHAIN : PLAY, 0, NULL, NULL);
    if (chain) {
        char title[48];
        snprintf(title, sizeof title, "编辑链条 · %s", s->live.name);
        text(10, 22, INK, title);
        snprintf(title, sizeof title, "%02d / 10", s->slot + 1);
        tiny(202, 24, INK, title);
    }
    for (int i = 0; i < SLOTS; i++) {
        const voice_t *v = s->live.slot + i;
        int x = 12 + 58 * (i % 6), y = top + 2;
        if (i == 4) {
            x = 60;
            y = top + (chain ? 52 : 66);
        }
        if (i == 5) {
            x = 64;
            y = top + (chain ? 88 : 102);
        }
        if (i >= 6) {
            y = top + (chain ? 148 : 160);
        }
        const image_t *im = images + model(i, v)->art;
        sprite(s, i, x, y, 2, false);
        if (!chain) {
            int xx = i == 4 || i == 5 ? 30 : x + 18, yy = i == 4 || i == 5 ? y + 8 : y + 46;
            int color = v->on ? INK : fade(INK);
            center(xx, yy, color, slots[i].name, 8, 1);
            rect(xx - 17, yy + 1, 4, 4, v->on ? palette[i] : color);
            center(xx, yy + 10, color, model(i, v)->shortname, 8, 1);
        } else if (i == s->slot) {
            focus(x - 5, y - 4, im->w * 2 + 10, im->h * 2 + 8, HI);
            char id[8];
            snprintf(id, sizeof id, "%02d", i + 1);
            int xx = i == 3 || i == 9 ? x - 21 : x + im->w * 2 + 6;
            rect(xx, y, 15, 11, HI);
            tiny(xx + 3, y + 2, WHITE, id);
        }
    }
    rect(236, top + (chain ? 164 : 176), 4, 12, s->global[3] ? PINK : HI);
    if (!chain) {
        return;
    }
    int i = s->slot;
    const voice_t *v = s->live.slot + i;
    const model_t *m = model(i, v);
    rect(6, 240, 228, 48, SUB);
    rect(6, 240, 226, 46, PANEL);
    frame(6, 240, 226, 46, INK);
    rect(13, 249, 6, 6, palette[i]);
    text(24, 246, INK, slots[i].name);
    fit(129, 246, 138, INK, m->title);
    rect(202, 246, 23, 12, v->on ? palette[i] : RULE);
    tiny(205, 248, INK, v->on ? "ON" : "OFF");
    if (!m->count) {
        if (i == 5) {
            fit(120, 260, 212, SUB, m->spec);
            center(120, 275, SUB, m->mic, 8, 1);
        } else {
            text(14, 266, SUB, "只有开关");
        }
    }
    for (int j = 0; j < m->count; j++) {
        int w = 214 / m->count, x = 14 + j * w;
        center(x + w / 2, 263, SUB, m->p[j].name, 8, 1);
        rect(x, 274, w - 4, 5, RULE);
        rect(x, 274, (w - 4)*norm(m->p + j, v->values[j]), 5, palette[i]);
    }
}
static void play(const ui_t *s)
{
    char str[24];
    int x = 6;
    if (s->direction && s->now - s->slide < 150) {
        x += s->direction * (3 - (s->now - s->slide) / 50) * 8;
    }
    rect(x + 3, 23, 226, 40, RULE);
    rect(x, 20, 226, 40, PANEL);
    frame(x, 20, 226, 40, INK);
    snprintf(str, sizeof str, "%02d", s->cur + 1);
    label(x + 10, 24, HI, str, 12, 2);
    snprintf(str, sizeof str, "/ %02d", s->total);
    tiny(x + 16, 48, SUB, str);
    // Keep wide ASCII names clear of the modified marker and the artist tag.
    int size = width(s->live.name, 12) <= 56 ? 12 : 8;
    label(x + 44, 40 - size, INK, s->live.name, size, 2);
    if (dirty(s)) {
        star(x + 162, 36, PINK);
    }
    center(x + 196, 29, HI, s->live.tag, 8, 1);
    int enabled = 0;
    for (int i = 0; i < SLOTS; i++) {
        enabled += s->live.slot[i].on;
    }
    snprintf(str, sizeof str, "%d/10 ON", enabled);
    if (s->global[3]) {
        rect(x + 179, 42, 34, 10, PINK);
    }
    center(x + 196, 43, INK, s->global[3] ? "MUTE" : str, 8, 1);
    board(s);
}
static void dial(int x, int y, float f, float lo, float hi, int color)
{
    for (int j = 0; j <= 40; j++) {
        float a = angle(j * .025f);
        int c = j < lo * 40 || j > hi * 40 ? PINK : j <= f * 40 ? color : RULE;
        rect(x + roundf(16 * cosf(a)) - 2, y + roundf(16 * sinf(a)) - 2, 4, 4, c);
    }
    for (int j = -10; j <= 10; j++) {
        int n = (int)sqrtf(110 - j * j);
        rect(x - n, y + j, n * 2 + 1, 1, j == -10 || j == 10 ? SUB : PANEL);
    }
    for (int j = 1; j <= 11; j++) {
        rect(x + lroundf(j * cosf(angle(f))), y + lroundf(j * sinf(angle(f))), 2, 2, INK);
    }
}
static void param(const ui_t *s, int j)
{
    int i = s->slot;
    const voice_t *v = s->live.slot + i;
    const model_t *m = model(i, v);
    const control_t *p = m->p + j;
    int cols = min(m->count, 3), x = 120 / cols + (j % cols) * 240 / cols;
    int y = 130 + 70 * (j / cols) + (m->count <= 3 ? 29 : 0);
    bool sel = s->cursor == j + 2;
    int color = sel || v->on ? INK : SUB;
    if (sel) {
        frame(x - 37, y - 2, 74, 69, s->adj ? PINK : HI);
    }
    fit(x, y + 1, 70, color, p->name);
    char val[32];
    float r = v->values[j];
    if (p->options[0]) {
        rect(x - 26, y + 22, 52, 23, RULE);
        rect(x - 24, y + 24, 48, 19, PANEL);
        fit(x, y + 28, 48, color, p->options[(int)r]);
        snprintf(val, sizeof val, "%s", m->wire == 39 ? (r ? "TC4" : "TC6") : m->wire == 40 ? (r ? "V10" : "V3") : "");
    } else {
        float lo, hi;
        bounds(m, v, j, &lo, &hi);
        dial(x, y + 33, norm(p, r), norm(p, lo), norm(p, hi), sel ? GOLD : v->on ? palette[i] : SUB);
        snprintf(val, sizeof val, "%.*f%s", p->decimals, (double)display(p, r), p->unit);
    }
    fit(x, y + 52, 70, color, val);
}
static void editor(const ui_t *s)
{
    int i = s->slot;
    const voice_t *v = s->live.slot + i;
    const model_t *m = model(i, v);
    bool big = i == 4 || i == 5;
    int scale = i == 5 ? 2 : 3;
    sprite(s, i, big ? (240 - scale * images[m->art].w) / 2 : 10, 21, scale, true);
    if (i == 5) {
        for (int j = 0; j < 2; j++) {
            int x = 94 + j * 52;
            rect(x, 69, 2, 19, INK);
            rect(x - 3, 60, 8, 13, INK);
            rect(x - 2, 61, 6, 6, j ? GOLD : SUB);
        }
    }
    int x = big ? 10 : 74, y = big ? 82 : 21;
    label(x, y, INK, slots[i].name, 12, big ? 1 : 2);
    char str[48];
    snprintf(str, sizeof str, "%s · %d/10", slots[i].title, i + 1);
    tiny(big ? 48 : x, big ? 84 : 52, SUB, str);
    int sw = big ? 196 : 74, sy = big ? 78 : 73;
    rect(sw, sy, 36, 19, v->on ? palette[i] : PANEL);
    if (!s->cursor) {
        frame(sw - 2, sy - 2, 40, 23, HI);
    }
    center(sw + 18, sy + 4, INK, v->on ? "ON" : "OFF", 12, 1);
    if (!v->on && i != 5) {
        tiny(sw + (big ? -52 : 46), sy + 6, SUB, "旁路可编辑");
    }
    rect(7, 100, 226, 24, PANEL);
    if (s->cursor == 1) {
        frame(7, 100, 226, 24, s->adj ? PINK : HI);
    }
    bool preview = s->preview >= 0;
    const model_t *selected = preview ? slots[i].models + s->preview : m;
    if (!big && slots[i].lane >= 0) {
        snprintf(str, sizeof str, "@model %d  #%d", slots[i].lane, m->wire);
        tiny(74, 62, SUB, str);
    }
    bool fixed = slots[i].count == 1;
    tiny(14, 108, SUB, fixed ? "固定" : s->cursor == 1 && s->adj ? "◀" : "型号");
    fit(114, 106, 150, preview ? SUB : INK, selected->title);
    snprintf(str, sizeof str, "%d/%d", v->model + 1, slots[i].count);
    center(214, 108, SUB, preview ? "松手换" : fixed ? "无型号" : str, 8, 1);
    if (i == 6) {
        for (int j = 0; j < 5; j++) {
            int xx = 30 + j * 45, vv = v->values[j];
            if (s->cursor == j + 2) {
                frame(xx - 21, 136, 42, 125, s->adj ? PINK : HI);
            }
            center(xx, 142, INK, m->p[j].name, 12, 1);
            rect(xx - 1, 163, 3, 73, SUB);
            rect(xx - 11, 199, 22, 1, RULE);
            rect(xx - 9, 195 - vv * 3, 19, 9, HI);
            snprintf(str, sizeof str, "%+d", vv);
            center(xx, 243, INK, str, 12, 1);
        }
    } else if (!m->count) {
        if (i == 5) {
            center(120, 151, SUB, "CABINET   /   IR", 8, 1);
            fit(120, 168, 227, INK, m->spec);
            center(120, 196, SUB, "MIC BLEND", 8, 1);
            center(120, 214, INK, m->mic, 12, 1);
            center(120, 249, SUB, m->key, 8, 1);
        } else {
            center(120, 189, SUB, "固定参数", 12, 1);
        }
    } else for (int j = 0; j < m->count; j++) {
            param(s, j);
        }
    for (int j = 0; j < SLOTS; j++) {
        rect(5 + 23 * j, 275, 22, 11, s->live.slot[j].on ? palette[j] : PANEL);
        center(16 + 23 * j, 277, s->live.slot[j].on ? INK : SUB, slots[j].name, 8, 1);
    }
    frame(i * 23 + 3, 272, 26, 16, INK);
}
static void global(const ui_t *s)
{
    char str[40];
    for (int i = 0; i < (s->loop_available ? 5 : 4); i++) {
        int y = 24 + i * 29, n = s->global[i];
        bool locked = s->global[4] && i < 2;
        rect(8, y, 224, 26, PANEL);
        if (i == s->item) {
            frame(8, y, 224, 26, s->adj ? PINK : HI);
        }
        text(16, y + 7, locked ? SUB : INK, global_names[i]);
        if (locked) {
            tiny(90, y + 9, SUB, "PCM 锁定");
        }
        if (i == 1 || i == 2) {
            snprintf(str, sizeof str, "%+d dB", n);
        } else {
            snprintf(str, sizeof str, "%s", i == 0 ? (n ? "右 R" : "左 L") : n ? "ON" : "OFF");
        }
        center(191, y + 7, locked ? SUB : i == 2 && n > 0 ? PINK : INK, str, 12, 1);
    }
    const char *const levels[] = {"IN L", "IN R", "OUT L", "OUT R"};
    tiny(51, 176, SUB, "-60                  -30                   0 dBFS");
    for (int i = 0; i < 4; i++) {
        int y = 190 + i * 18;
        int c = i < 2 && s->global[0] != i ? SUB : INK;
        tiny(11, y, c, levels[i]);
        int db = s->levels[i];
        rect(50, y, 143, 7, RULE);
        rect(50, y, max(0, min(143, (db + 60) * 143 / 60)), 7, c == SUB ? SUB : db >= -3 ? PINK : HI);
        snprintf(str, sizeof str, "%d", db);
        tiny(202, y, c, db <= -100 ? "--" : str);
    }
    snprintf(str, sizeof str, "GATE %s   CLIP %u   48 kHz / 128",
             s->live.slot[0].on ? (s->gate ? "OPEN" : "CLOSED") : "BYP", s->clips);
    center(120, 270, SUB, str, 8, 1);
}
static void tuner(const ui_t *s)
{
    const char *const notes[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int strings[] = {40, 45, 50, 55, 59, 64};
    char str[32];
    float midi = s->hz > 0 ? 69 + 12 * log2f(s->hz / s->ref) : 0;
    int key = lroundf(midi), cents = lroundf(100 * (midi - key));
    int color = key && abs(cents) <= 3 ? MINT : HI;
    snprintf(str, sizeof str, "A4  %d Hz   /   MUTE", s->ref);
    center(120, 32, SUB, str, 12, 1);
    for (int j = 0; j < 6; j++) {
        int note = strings[j];
        snprintf(str, sizeof str, "%s%d", notes[note % 12], note / 12 - 1);
        rect(13 + 36 * j, 60, 33, 20, key == note ? color : PANEL);
        center(29 + 36 * j, 64, INK, str, 12, 1);
    }
    for (int j = -50; j <= 50; j += 5) {
        rect(119 + 2 * j, 106 + j * j / 160, 2, j % 10 ? 5 : 10, SUB);
    }
    center(120, 275, SUB, s->global[0] ? "输入 R · 干声 · 输出静音中" : "输入 L · 干声 · 输出静音中",
           12, 1);
    if (key) {
        star(119 + cents * 2, 98 + cents * cents / 160, color);
    }
    if (key) {
        snprintf(str, sizeof str, "%s%d", notes[key % 12], key / 12 - 1);
    } else {
        strcpy(str, "--");
    }
    center(120, 141, color, str, 12, 4);
    snprintf(str, sizeof str, "%+d cent", cents);
    center(120, 207, INK, key ? str : "请拨弦", 12, 1);
    snprintf(str, sizeof str, "%.1f Hz", (double)s->hz);
    center(120, 250, SUB, key ? str : "-- Hz", 12, 1);
}
static void dialog(const ui_t *s)
{
    const char *const opts[] = {"保存覆盖", "另存为新 Preset", "放弃修改", "继续编辑"};
    const char *const reset[] = {"取消", "恢复默认值"};
    bool resetting = s->page == RESET;
    if (resetting) {
        editor(s);
    } else {
        board(s);
    }
    for (int y = 16; y < 289; y++)for (int x = y % 2; x < 240; x += 2) {
            pixels[y * 240 + x] = SUB;
        }
    int y = resetting ? 85 : 62;
    rect(21, y, 198, resetting ? 124 : 177, BG);
    frame(21, y, 198, resetting ? 124 : 177, INK);
    center(120, y + 16, INK, resetting ? "重置当前参数？" : "未保存的修改", 12, 1);
    for (int j = 0; j < (resetting ? 2 : 4); j++) {
        int yy = y + 39 + 32 * j;
        if (j == s->dialog) {
            rect(34, yy, 172, 26, HI);
        }
        if (!resetting && !s->cur && !j) {
            center(120, yy + 7, SUB, "P01 只读 · 只能另存", 12, 1);
            continue;
        }
        center(120, yy + 7, s->dialog == j ? WHITE : INK, resetting ? reset[j] : opts[j], 12, 1);
    }
}
static void name_page(const ui_t *s)
{
    center(120, 55, SUB, "NEW PRESET   /   命名", 12, 1);
    for (int i = 0; i < 3; i++) {
        int x = 54 + i * 66, k = s->chars[i];
        rect(x - 28, 121, 56, 56, PANEL);
        center(x, 132, INK, k == POOL ? "＿" : pool[k], 12, 3);
        if (i == s->letter) {
            focus(x - 30, 119, 60, 60, HI);
            center(x, 92, SUB, pool[(k + POOL - 1) % POOL], 12, 1);
            center(x, 195, SUB, pool[k == POOL ? 0 : (k + 1) % POOL], 12, 1);
        }
    }
    center(120, 245, SUB, "长按 B 确认当前字", 12, 1);
}
static void boot(const ui_t *s)
{
    int t = min(s->now, 3600);
    char title[] = "MYGO";
    title[min(4, 1 + t / 245)] = 0;
    label(120 - width("MYGO", 12) * 2, 93, INK, title, 12, 4);
    center(120, 157, HI, "Pedalboard", 12, 2);
    rect(32, 211, 176, 3, RULE);
    rect(32, 211, t * 176 / 3600, 3, HI);
    center(120, 232, SUB, s->ready ? (s->global[3] ? "就绪 · 输出静音中" : "就绪") : "等待音频就绪", 12, 1);
    center(120, 294, SUB, "A / B   跳过", 8, 1);
}
void paint_header(const ui_t *s, uint16_t *canvas)
{
    pixels = canvas;
    char str[64];
    const char *const modes[] = {"", "PLAY", "CHAIN", "EDIT", "GLOBAL", "TUNER", "SAVE", "NAME", "RESET"};
    rect(0, 0, 240, 16, PANEL);
    rect(0, 14, 240, 2, RULE);
    snprintf(str, sizeof str, "P%02d  %s %s", s->cur + 1, s->live.name, dirty(s) ? "*" : "");
    tiny(5, 3, INK, str);
    if (s->global[4]) {
        tiny(122, 3, HI, "PCM");
    }
    if (s->global[3] || s->page == TUNER) {
        rect(144, 2, 29, 10, PINK);
        tiny(148, 3, INK, "MUTE");
    }
    rect(177, 2, 35, 10, SUB);
    center(195, 3, WHITE, s->adj ? "ADJ" : modes[s->page], 8, 1);
    for (int j = 0; j < 5; j++) {
        tiny(216 + j * 4, 3, s->levels[2] >= -48 + 11 * j ? (j == 4 ? PINK : INK) : RULE, "!");
    }
}
void paint_bar(const ui_t *s, const gesture_t *g, uint16_t *canvas)
{
    pixels = canvas;
    const char *h[7];
    ui_hint(s, h);
    rect(0, 289, 240, 31, PANEL);
    rect(0, 289, 240, 2, RULE);
    for (int i = 0; i < 3; i++) {
        int key = i == 0 ? A : i == 1 ? AB : B, x = 40 + 80 * i;
        int lng = i == 0 ? AL : i == 1 ? ABL : BL;
        char str[48];
        snprintf(str, sizeof str, "%s %s", i == 0 ? "◀" : i == 1 ? "◀▶" : "▶", h[key]);
        center(x, 292, INK, str, 12, 1);
        if (h[lng][0]) {
            snprintf(str, sizeof str, "长 %s", h[lng]);
            center(x, 307, SUB, str, 12, 1);
        }
    }
    if (g->key && !s->adj) {
        int k = g->key == 1 ? AL : g->key == 2 ? BL : ABL;
        bool chord = g->key == 3;
        bool ready = g->progress >= 100 && h[k][0];
        if (h[k][0] || (chord && h[AB][0])) {
            if (h[k][0]) {
                rect(0, 289, g->progress * 240 / 100, 3, ready ? PINK : HI);
            }
            char msg[72];
            if (chord && (g->progress < 39 || s->page == TUNER)) {
                snprintf(msg, sizeof msg, "%s", h[AB]);
            } else if (!h[k][0]) {
                strcpy(msg, "松开取消");
            } else {
                snprintf(msg, sizeof msg, "%s → %s", ready ? "松开" : "继续按住", h[k]);
            }
            rect(2, 304, 236, 16, ready ? PINK : INK);
            center(120, 306, ready ? INK : WHITE, msg, 12, 1);
        }
    }
}
void paint(const ui_t *s, const gesture_t *g, uint16_t *canvas)
{
    pixels = canvas;
    rect(0, 0, W, H, BG);
    for (int y = 19; y < 289; y += 6)for (int x = (y % 4) * 2; x < W; x += 6) {
            rect(x, y, 2, 2, RGB(0xe3f5f7));
        }
    star(212, 40, WHITE);
    star(21, 221, WHITE);
    star(168, 211, WHITE);
    if (s->page == BOOT) {
        boot(s);
        return;
    }
    paint_header(s, canvas);
    switch (s->page) {
    case PLAY:
        play(s);
        break;
    case CHAIN:
        board(s);
        break;
    case MOD:
        editor(s);
        break;
    case GLOBAL:
        global(s);
        break;
    case TUNER:
        tuner(s);
        break;
    case NAME:
        name_page(s);
        break;
    case DIALOG:
    case RESET:
        dialog(s);
        break;
    default:
        break;
    }
    paint_bar(s, g, canvas);
    if (!s->ready || (s->until && (int32_t)(s->until - s->now) > 0)) {
        const char *msg = s->ready ? s->message : "音频未就绪";
        int w = min(236, width(msg, 12) + 24);
        rect(120 - w / 2, 138, w, 27, INK);
        fit(120, 146, w - 4, WHITE, msg);
    }
}
