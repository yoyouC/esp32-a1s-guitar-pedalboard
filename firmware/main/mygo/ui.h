#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { W = 240, H = 320, SLOTS = 10, PARAMS = 5, FACTORY = 10, CAPACITY = 32, OPTIONS = 12, POOL = 52 };
typedef enum {BOOT, PLAY, CHAIN, MOD, GLOBAL, TUNER, DIALOG, NAME, RESET} page_t;
typedef enum {NONE, A, B, AL, BL, AB, ABL, RELEASE} action_t;
typedef enum {ONCE, VALUE, VOLUME, MODEL, GAIN, ANY} repeat_t;
typedef struct {
    uint32_t edge[2], start, next;
    uint16_t interval;
    uint8_t raw, held, key, count, progress;
    bool lock, armed;
} gesture_t;
typedef struct {
    action_t action;
    unsigned repeats;
} event_t;
event_t poll_keys(gesture_t *g, unsigned raw, uint32_t now, repeat_t repeat);
typedef struct {
    const char *name, *unit, *options[2];
    float min, max, step, def, limit;
    uint8_t decimals;
    bool integer;
} control_t;
typedef struct {
    const char *key, *title, *shortname, *spec, *mic;
    int wire, count, art;
    control_t p[PARAMS];
} model_t;
typedef struct {
    const char *name, *title;
    int lane, count;
    const model_t *models;
} slot_t;
typedef struct {
    uint8_t model;
    bool on;
    float values[PARAMS];
} voice_t;
typedef struct {
    char name[10], tag[9];
    voice_t slot[SLOTS];
} preset_t;
typedef struct {
    page_t page;
    int cur, total, slot, cursor, item, dialog, letter, ref;
    bool adj, ready, loop_available, gate;
    uint8_t chars[3];
    int global[5], levels[4];
    unsigned clips;
    float hz;
    uint32_t now, until, slide, preset_revision;
    int direction, preview;
    char message[72];
    preset_t live, bank[CAPACITY];
    float cache[SLOTS][OPTIONS][PARAMS];
    bool cached[SLOTS][OPTIONS];
} ui_t;
extern const slot_t slots[SLOTS];
extern const preset_t factory[FACTORY];
extern const char *const pool[POOL];
extern const char *const global_names[5];
void ui_init(ui_t *s);
void ui_event(ui_t *s, event_t e);
void ui_alert(ui_t *s, const char *msg);
void ui_hint(const ui_t *s, const char **hints);
repeat_t ui_repeat(const ui_t *s);
bool dirty(const ui_t *s);
bool valid_preset(const preset_t *p);
void bounds(const model_t *m, const voice_t *v, int i, float *lo, float *hi);
float display(const control_t *p, float r);
static inline const model_t *model(int i, const voice_t *v)
{
    return slots[i].models + v->model;
}
bool tuner_mute(bool active);
bool set_global(int index, int value);
bool apply_voice(int index, const voice_t *v);
bool recall(const preset_t *target, const preset_t *old);
bool persist(int id, const preset_t *p);
bool ui_load(ui_t *s, int index);
bool ui_store(ui_t *s, int index, const preset_t *p, bool select);
bool preset_quiet(bool *resume);
bool bank_writable(void);
bool bank_delete(int index, int last);
void load_bank(ui_t *s);
void paint(const ui_t *s, const gesture_t *g, uint16_t *canvas);
float pitch(const float samples[640]);
void paint_bar(const ui_t *s, const gesture_t *g, uint16_t *canvas);
void route_point(page_t page, uint32_t now, int *x, int *y);
void paint_header(const ui_t *s, uint16_t *canvas);
enum {PRESET_BYTES = 512};
int pack_preset(const preset_t *p, uint8_t out[PRESET_BYTES]);
bool unpack_preset(preset_t *p, const uint8_t *data, int size);
