#include "ui.h"
#include <string.h>

// v1: version, fixed UTF-8 name + ASCII tag, then ten NUL-terminated
// model keys, enable flag, parameter count and native little-endian f32s.
// Each record is one atomic NVS blob, with NVS-provided checksum.
int pack_preset(const preset_t *p, uint8_t out[PRESET_BYTES])
{
    if (!valid_preset(p)) {
        return 0;
    }
    int offset = 1;
    out[0] = 1;
    memcpy(out + offset, p->name, sizeof p->name);
    offset += sizeof p->name;
    memcpy(out + offset, p->tag, sizeof p->tag);
    offset += sizeof p->tag;
    for (int i = 0; i < SLOTS; i++) {
        const voice_t *v = p->slot + i;
        const model_t *m = model(i, v);
        int n = strlen(m->key) + 1, bytes = m->count * sizeof(float);
        if (offset + n + 2 + bytes > PRESET_BYTES) {
            return 0;
        }
        memcpy(out + offset, m->key, n);
        offset += n;
        out[offset++] = v->on;
        out[offset++] = m->count;
        memcpy(out + offset, v->values, bytes);
        offset += bytes;
    }
    return offset;
}
bool unpack_preset(preset_t *p, const uint8_t *data, int size)
{
    if (size < 20 || size > PRESET_BYTES || data[0] != 1) {
        return false;
    }
    *p = (preset_t) {
        0
    };
    int offset = 1;
    memcpy(p->name, data + offset, sizeof p->name);
    offset += sizeof p->name;
    memcpy(p->tag, data + offset, sizeof p->tag);
    offset += sizeof p->tag;
    for (int i = 0; i < SLOTS; i++) {
        voice_t *v = p->slot + i;
        const char *key = (const char *)data + offset;
        if (!memchr(key, 0, size - offset)) {
            return false;
        }
        offset += strlen(key) + 1;
        int j = 0;
        while (j < slots[i].count && strcmp(key, slots[i].models[j].key)) {
            j++;
        }
        if (j == slots[i].count) {
            return false;
        }
        v->model = j;
        int n = model(i, v)->count, bytes = n * sizeof(float);
        if (offset + 2 + bytes > size || data[offset] > 1 || data[offset + 1] != n) {
            return false;
        }
        v->on = data[offset];
        offset += 2;
        memcpy(v->values, data + offset, bytes);
        offset += bytes;
    }
    return offset == size && valid_preset(p);
}
