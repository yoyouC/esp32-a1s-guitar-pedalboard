#include "ui.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static ui_t s;
static bool fail;
static int saves;
static bool tuning;
bool tuner_mute(bool active)
{
    tuning = active;
    return true;
}
static uint16_t canvas[W * H];
bool recall(const preset_t *p, const preset_t *old)
{
    assert(valid_preset(p) && valid_preset(old));
    return !fail;
}
bool apply_voice(int i, const voice_t *v)
{
    preset_t p = s.live;
    p.slot[i] = *v;
    if (!valid_preset(&p)) {
        fprintf(stderr, "invalid %d %s\n", i, model(i, v)->key);
    }
    assert(valid_preset(&p));
    return !fail;
}
bool set_global(int i, int v)
{
    assert(i >= 0 && i < 5);
    if (i == 2) {
        assert(v >= -60 && v <= 6);
    }
    return !fail;
}
bool persist(int id, const preset_t *p)
{
    assert(id > 0 && id < CAPACITY && valid_preset(p));
    saves++;
    return !fail;
}
static void send_key(action_t a)
{
    ui_event(&s, (event_t) {
        a, 0
    });
}
static void begin(void)
{
    ui_init(&s);
    s.now = 4000;
    s.ready = s.loop_available = true;
    send_key(A);
    assert(s.page == PLAY);
}
static void frame(const char *file)
{
    gesture_t g = {0};
    paint(&s, &g, canvas);
    if (!file) {
        return;
    }
    FILE *out = fopen(file, "wb");
    assert(out);
    fprintf(out, "P6\n240 320\n255\n");
    for (int i = 0; i < W * H; i++) {
        int n = canvas[i];
        fputc((n >> 11) * 255 / 31, out);
        fputc(((n >> 5) & 63) * 255 / 63, out);
        fputc((n & 31) * 255 / 31, out);
    }
    fclose(out);
}
static void actions(void)
{
    begin();
    assert(!dirty(&s));
    send_key(ABL);
    assert(s.page == GLOBAL);
    send_key(B);
    send_key(B);
    send_key(BL);
    for (int i = 1; i <= 100; i++)ui_event(&s, (event_t) {
        B, i
    });
    assert(!s.global[2]);
    send_key(B);
    assert(s.global[2] == 1);
    send_key(AB);
    send_key(B);
    send_key(B);
    send_key(BL);
    assert(s.global[4]);
    send_key(B);
    send_key(BL);
    assert(!s.global[0]);
    send_key(AL);
    assert(s.page == PLAY);
    s.global[3] = 0;
    send_key(AL);
    assert(s.page == TUNER && tuning && !s.global[3]);
    s.hz = 110;
    frame("tuner.ppm");
    send_key(AB);
    assert(s.page == PLAY && !tuning && !s.global[3]);
    send_key(BL);
    assert(s.slot == 2);
    fail = true;
    send_key(BL);
    assert(!dirty(&s));
    fail = false;
    send_key(BL);
    assert(dirty(&s));
    send_key(AL);
    assert(s.dialog == 1);
    send_key(B);
    send_key(BL);
    assert(!dirty(&s) && s.page == PLAY);
    send_key(BL);
    send_key(BL);
    send_key(ABL);
    assert(s.page == NAME);
    send_key(B);
    send_key(BL);
    send_key(B);
    send_key(BL);
    send_key(B);
    fail = true;
    send_key(BL);
    assert(s.page == NAME && s.total == 10);
    fail = false;
    send_key(BL);
    assert(s.total == 11 && s.cur == 10 && !dirty(&s) && saves == 2);
    send_key(A);
    assert(s.cur == 9);
    send_key(BL);
    send_key(AB);
    assert(s.page == MOD);
    send_key(ABL);
    assert(s.page == RESET);
    send_key(AL);
    assert(s.page == MOD);
}
static void voices(void)
{
    for (int i = 0; i < FACTORY; i++) {
        assert(valid_preset(factory + i));
    }
    begin();
    frame("play.ppm");
    send_key(B);
    s.now += 2000;
    s.until = 0;
    frame("p2.ppm");
    send_key(BL);
    frame("chain.ppm");
    send_key(AB);
    int count = 0;
    for (int i = 0; i < SLOTS; i++) {
        s.slot = i;
        for (int j = 0; j < slots[i].count; j++) {
            voice_t *v = s.live.slot + i;
            *v = (voice_t) {
                .model = j
            };
            const model_t *m = model(i, v);
            for (int k = 0; k < m->count; k++) {
                v->values[k] = m->p[k].def;
            }
            s.cursor = 0;
            s.adj = false;
            send_key(AB);
            frame(NULL);
            send_key(AB);
            for (int k = 0; k < m->count; k++) {
                s.cursor = 2 + k;
                send_key(BL);
                if (s.adj) {
                    for (int d = 0; d < 300; d++)ui_event(&s, (event_t) {
                        A, d
                    });
                    for (int d = 0; d < 300; d++)ui_event(&s, (event_t) {
                        B, d
                    });
                    send_key(AB);
                }
                frame(NULL);
            }
            if (m->wire == 42) {
                frame("fet.ppm");
            }
            if (m->wire == 55) {
                frame("amp.ppm");
            }
            if (i != 3) {
                count++;
            }
        }
    }
    assert(count == 31);
    for (int i = 0; i <= RESET; i++) {
        s.page = i;
        frame(NULL);
    }
    for (int i = 0; i < 10000; i++) {
        int x = -1, y = -1;
        route_point(i & 1 ? CHAIN : PLAY, i, &x, &y);
        assert(x >= 0 && x <= 236 && y >= 0 && y <= 316);
    }
}
static action_t overlap(unsigned n, repeat_t mode)
{
    gesture_t g = {0};
    action_t a = NONE;
    for (unsigned t = 0; t < n + 400; t++) {
        event_t e = poll_keys(&g, t < 60 ? 1 : t < 60 + n ? 3 : t < 290 + n ? 2 : 0, t, mode);
        if (e.action) {
            assert(!a);
            a = e.action;
        }
    }
    return a;
}
static void keys(void)
{
    assert(overlap(349, ONCE) == AB);
    assert(overlap(350, ONCE) == NONE);
    assert(overlap(899, ONCE) == NONE);
    assert(overlap(900, ONCE) == ABL);
    assert(overlap(1100, VALUE) == AB);
    gesture_t g = {.lock = true};
    for (int i = 0; i < 1000; i++) {
        assert(!poll_keys(&g, i < 700 ? 3 : 0, i, ONCE).action);
    }
    int last = 0, n = 0;
    for (int i = 0; i < 1800; i++) {
        event_t e = poll_keys(&g, i < 1300 ? 2 : i < 1500 ? 3 : i < 1600 ? 1 : 0, i, VOLUME);
        if (e.action) {
            assert(e.action == B && i - last >= 120);
            last = i;
            n++;
        }
    }
    assert(n > 3);
}
static void tones(void)
{
    float pcm[640] = {0};
    assert(!pitch(pcm));
    const float hz[] = {61.735, 82.407, 110, 146.83, 196, 246.94, 329.63, 440};
    for (unsigned i = 0; i < sizeof hz / sizeof hz[0]; i++) {
        for (int j = 0; j < 640; j++) {
            pcm[j] = .5f * sinf(j * 6.2831853f * hz[i] / 8000) + .08f * sinf(j * 12.5663706f * hz[i] / 8000);
        }
        float cents = 1200 * log2f(pitch(pcm) / hz[i]);
        assert(fabsf(cents) < 3);
    }
}
static void persistence(void)
{
    for (int i = 0; i < FACTORY; i++) {
        uint8_t bytes[PRESET_BYTES];
        int n = pack_preset(factory + i, bytes);
        preset_t decoded;
        assert(n > 20 && unpack_preset(&decoded, bytes, n));
        assert(!strcmp(decoded.name, factory[i].name));
        for (int j = 0; j < SLOTS; j++) {
            const voice_t *v = &decoded.slot[j], *src = &factory[i].slot[j];
            assert(v->on == src->on && v->model == src->model);
            assert(!memcmp(v->values, src->values, model(j, v)->count * sizeof(float)));
        }
        for (int len = 0; len < n; len++) {
            assert(!unpack_preset(&decoded, bytes, len));
        }
        bytes[20] = '?';
        assert(!unpack_preset(&decoded, bytes, n));
    }
}
static void limits(void)
{
    begin();
    send_key(BL);
    send_key(ABL);
    assert(s.page == NAME && s.chars[0] == POOL);
    send_key(BL);
    send_key(BL);
    send_key(BL);
    assert(s.letter == 0 && s.total == 10);
    send_key(AL);
    assert(s.page == CHAIN && s.total == 10);
    send_key(AB);
    send_key(A);
    send_key(BL);
    assert(ui_repeat(&s) == MODEL);
    for (int i = 1; i < 20; i++)ui_event(&s, (event_t) {
        B, i
    });
    const int last_drive = slots[2].count - 1;
    assert(s.live.slot[2].model == 0 && s.preview == last_drive);
    send_key(RELEASE);
    assert(s.live.slot[2].model == last_drive && s.preview == -1);
    send_key(B);
    assert(s.live.slot[2].model == last_drive);
    send_key(AB);
    send_key(AL);
    s.slot = 7;
    send_key(AB);
    send_key(BL);
    voice_t *v = s.live.slot + 7;
    v->values[0] = 1080;
    send_key(B);
    assert(v->values[0] == 1129);
    v->values[0] = 100;
    for (int j = 0; j < 100; j++) {
        float old = v->values[0];
        send_key(B);
        assert(v->values[0] > old);
    }
    assert(v->values[0] == 5000);
}
static void worst_record(void)
{
    preset_t p = factory[1];
    for (int i = 0; i < SLOTS; i++) {
        size_t longest = 0;
        for (int j = 0; j < slots[i].count; j++) {
            const model_t *m = slots[i].models + j;
            size_t n = strlen(m->key) + sizeof(float) * m->count;
            if (n <= longest) {
                continue;
            }
            longest = n;
            p.slot[i] = (voice_t) {
                .model = j, .on = true
            };
            for (int k = 0; k < m->count; k++) {
                p.slot[i].values[k] = m->p[k].def;
            }
        }
    }
    uint8_t record[PRESET_BYTES];
    int bytes = pack_preset(&p, record);
    assert(bytes > 0 && bytes <= PRESET_BYTES);
    FILE *fp = fopen("largest.bin", "wb");
    assert(fp && fwrite(record, bytes, 1, fp) == 1);
    fclose(fp);
    printf("Largest preset %d bytes\n", bytes);
}

static void boundaries(void)
{
    gesture_t g = {0};
    unsigned last = 0;
    for (unsigned t = 0; t < 2200; t++) {
        event_t e = poll_keys(&g, t < 1900 ? 2 : 0, t, GAIN);
        if (e.action) {
            assert(e.action == B && e.repeats && t - last >= 250);
            last = t;
        }
    }
    assert(last > 1600);
    memset(&g, 0, sizeof g);
    int released = 0;
    for (unsigned t = 0; t < 2200; t++) {
        event_t e = poll_keys(&g, t < 1900 ? 1 : 0, t, MODEL);
        if (e.action == RELEASE) {
            released++;
        } else if (e.action) {
            assert(e.action == A && e.repeats);
        }
    }
    assert(released == 1);
    assert(overlap(765, ONCE) == NONE);
    assert(overlap(765, ANY) == AB);
    begin();
    send_key(BL);
    send_key(AB);
    send_key(BL);
    assert(s.adj);
    send_key(B);
    float knob = s.live.slot[2].values[0];
    send_key(AB);
    send_key(A);
    send_key(BL);
    send_key(B);
    send_key(A);
    assert(s.live.slot[2].values[0] == knob && s.live.slot[3].values[0] != knob);
    send_key(AB);
    send_key(AL);
    send_key(ABL);
    assert(s.page == NAME);
    send_key(AL);
    assert(s.page == CHAIN && dirty(&s) && s.total == 10);
}

int main(void)
{
    ui_init(&s);
    s.now = 2000;
    frame("boot.ppm");
    worst_record();
    boundaries();
    persistence();
    limits();
    keys();
    tones();
    actions();
    voices();
    puts("PASS gestures, tuner, presets, 31 models, 9 pages");
    return 0;
}
