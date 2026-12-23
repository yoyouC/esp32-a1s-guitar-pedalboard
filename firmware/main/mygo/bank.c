#include "ui.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <stdio.h>
#include <string.h>

#ifndef MYGO_BANK
#define MYGO_BANK "mygo_open_v1"
#endif

static bool writable;

bool bank_writable(void)
{
    return writable;
}

static bool write_checked(nvs_handle_t h, const char *key, const uint8_t *data, size_t n)
{
    uint8_t check[PRESET_BYTES + 2];
    size_t size = sizeof check;
    return nvs_set_blob(h, key, data, n) == ESP_OK && nvs_commit(h) == ESP_OK &&
           nvs_get_blob(h, key, check, &size) == ESP_OK && size == n && !memcmp(check, data, n);
}

static bool erase_checked(nvs_handle_t h, const char *key)
{
    esp_err_t rc = nvs_erase_key(h, key);
    size_t n = 0;
    return (rc == ESP_OK || rc == ESP_ERR_NVS_NOT_FOUND) && nvs_commit(h) == ESP_OK &&
           nvs_get_blob(h, key, NULL, &n) == ESP_ERR_NVS_NOT_FOUND;
}

// The panel expects contiguous user slots. Move just the last one into a hole.
// Keep its original v1 bytes until the replacement AND removal are durable.
// Replaying after a reset is safe even if the old tail has already gone.
static bool finish_move(nvs_handle_t h, const uint8_t *move, size_t size)
{
    preset_t p;
    if (size <= 2 || move[0] < FACTORY || move[0] >= move[1] || move[1] >= CAPACITY ||
            !unpack_preset(&p, move + 2, size - 2)) {
        return false;
    }
    char dst[12], src[12];
    snprintf(dst, sizeof dst, "p%u", (unsigned)move[0]);
    snprintf(src, sizeof src, "p%u", (unsigned)move[1]);
    return write_checked(h, dst, move + 2, size - 2) && erase_checked(h, src) && erase_checked(h, "move_v1");
}

void load_bank(ui_t *s)
{
    writable = false;
    nvs_handle_t h;
    if (nvs_flash_init() != ESP_OK) {
        return;
    }
    esp_err_t rc = nvs_open(MYGO_BANK, NVS_READONLY, &h);
    if (rc == ESP_ERR_NVS_NOT_FOUND) {
        writable = true;
        return;
    }
    if (rc != ESP_OK) {
        return;
    }
    uint8_t data[PRESET_BYTES + 2];
    size_t size = sizeof data;
    rc = nvs_get_blob(h, "move_v1", data, &size);
    if (rc == ESP_OK) {
        nvs_close(h);
        if (nvs_open(MYGO_BANK, NVS_READWRITE, &h) != ESP_OK) {
            return;
        }
        writable = finish_move(h, data, size);
    } else {
        writable = rc == ESP_ERR_NVS_NOT_FOUND;
    }
    for (int i = 1; i < CAPACITY; i++) {
        char key[12];
        snprintf(key, sizeof key, "p%d", i);
        size_t n = PRESET_BYTES;
        preset_t p;
        rc = nvs_get_blob(h, key, data, &n);
        if (rc == ESP_ERR_NVS_NOT_FOUND) {
            continue;
        }
        if (rc != ESP_OK || !unpack_preset(&p, data, n) || i > s->total) {
            writable = false;
            break;
        }
        s->bank[i] = p;
        if (i == s->total) {
            s->total++;
        }
    }
    nvs_close(h);
}

static bool change(int id, int last, const preset_t *p)
{
    bool resume;
    uint8_t data[PRESET_BYTES + 2];
    int len = p ? pack_preset(p, data) : 0;
    if (!writable || id <= 0 || id >= CAPACITY || (p && !len) || !preset_quiet(&resume)) {
        return false;
    }
    char key[16];
    snprintf(key, sizeof key, "p%d", id);
    nvs_handle_t h;
    bool ok = nvs_open(MYGO_BANK, NVS_READWRITE, &h) == ESP_OK;
    if (ok) {
        if (p) {
            ok = write_checked(h, key, data, len);
        } else if (id == last) {
            ok = erase_checked(h, key);
        } else {
            data[0] = id;
            data[1] = last;
            snprintf(key, sizeof key, "p%d", last);
            size_t n = PRESET_BYTES;
            preset_t tail;
            ok = nvs_get_blob(h, key, data + 2, &n) == ESP_OK && unpack_preset(&tail, data + 2, n) &&
                 write_checked(h, "move_v1", data, n + 2) && finish_move(h, data, n + 2);
        }
        nvs_close(h);
    }
    // A failed commit/readback can leave flash ahead of RAM. Reload before writing again.
    writable = ok;
    if (resume) {
        set_global(3, 0);
    }
    return ok;
}

bool persist(int id, const preset_t *p)
{
    return p && change(id, 0, p);
}

bool bank_delete(int index, int last)
{
    return index >= FACTORY && index <= last && last < CAPACITY && change(index, last, NULL);
}
