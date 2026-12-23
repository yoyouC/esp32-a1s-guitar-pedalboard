// Host-only transport for the real preset code. Only NVS, codec and keys are simulated.
#include "control_protocol.h"
#include "preset_rpc.h"
#include "nvs.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ui_t ui;
static uint32_t boot = 1234;
static int fail_after = -1;
static bool fail_recall;
static struct {
    size_t size;
    uint8_t data[PRESET_BYTES + 2];
} flash[CAPACITY + 1];

static int slot(const char *key)
{
    if (!strcmp(key, "move_v1")) {
        return CAPACITY;
    }
    int n = atoi(key + 1);
    assert(key[0] == 'p' && n > 0 && n < CAPACITY);
    return n;
}

int nvs_flash_init(void) { return ESP_OK; }
void nvs_close(int h) { assert(h == 1); }
int nvs_commit(int h) { assert(h == 1); return ESP_OK; }
int nvs_open(const char *space, int mode, nvs_handle_t *h)
{
    assert(!strcmp(space, "mygo_open_v1") && (mode == NVS_READWRITE || mode == NVS_READONLY));
    *h = 1;
    return ESP_OK;
}

int nvs_set_blob(int h, const char *key, const void *data, size_t n)
{
    int i = slot(key);
    assert(h == 1 && n <= sizeof flash[i].data);
    if (!fail_after) {
        return FAILURE;
    }
    fail_after--;
    flash[i].size = n;
    memcpy(flash[i].data, data, n);
    return ESP_OK;
}

int nvs_erase_key(int h, const char *key)
{
    assert(h == 1);
    if (!fail_after) {
        return FAILURE;
    }
    fail_after--;
    flash[slot(key)].size = 0;
    return ESP_OK;
}

int nvs_get_blob(int h, const char *key, void *data, size_t *n)
{
    int i = slot(key);
    assert(h == 1);
    if (!flash[i].size) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (data) {
        assert(*n >= flash[i].size);
        memcpy(data, flash[i].data, flash[i].size);
    }
    *n = flash[i].size;
    return ESP_OK;
}

bool preset_quiet(bool *resume) { *resume = !ui.global[3]; ui.global[3] = 1; return true; }
bool set_global(int i, int value) { ui.global[i] = value; return true; }
bool tuner_mute(bool active) { return active; }
bool apply_voice(int i, const voice_t *v) { return v->model < slots[i].count; }
bool recall(const preset_t *p, const preset_t *old)
{
    return !fail_recall && valid_preset(p) && valid_preset(old);
}

static void restart(void)
{
    boot++;
    fail_after = -1;
    ui_init(&ui);
    load_bank(&ui);
    ui.ready = true;
    ui.page = PLAY;
}

static void respond(char *line)
{
    pedal_request_t frame;
    assert(!pedal_request_parse(line, &frame) && frame.has_id);
    cJSON *request = cJSON_Parse(line), *data = NULL;
    const char *error = NULL;
    int status = preset_rpc(&ui, request, boot, &data, &error);
    cJSON_Delete(request);
    assert((status == 200) == (data != NULL));
    cJSON *reply = cJSON_CreateObject();
    cJSON_AddNumberToObject(reply, "version", 1);
    cJSON_AddNumberToObject(reply, "request_id", frame.request_id);
    cJSON_AddBoolToObject(reply, "ok", data != NULL);
    if (data) {
        cJSON_AddItemToObject(reply, "data", data);
    } else {
        cJSON_AddNumberToObject(reply, "status", status);
        cJSON_AddStringToObject(reply, "error", error);
    }
    char buf[8192];
    assert(cJSON_PrintPreallocated(reply, buf, sizeof buf, false));
    printf("@pedal %s\n", buf);
    cJSON_Delete(reply);
}

int main(void)
{
    restart();
    char line[1100];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "restart")) {
            restart();
        } else if (!strcmp(line, "toggle")) {
            ui.page = CHAIN;
            ui_event(&ui, (event_t){BL, 0});
        } else if (!strcmp(line, "save")) {
            ui.page = CHAIN;
            ui_event(&ui, (event_t){ABL, 0});
        } else if (!strcmp(line, "bad")) {
            flash[10].data[0] = 99;
        } else if (!strcmp(line, "tuner")) {
            ui.page = TUNER;
        } else if (!strcmp(line, "recall_error")) {
            fail_recall = !fail_recall;
        } else if (!strncmp(line, "fail ", 5)) {
            fail_after = atoi(line + 5);
        } else {
            assert(strlen(line) <= PEDAL_COMMAND_BYTES);
            respond(line);
            fflush(stdout);
        }
    }
    return 0;
}
