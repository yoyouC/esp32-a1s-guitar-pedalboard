#include "preset_rpc.h"
#include "esp_rom_crc.h"
#include <string.h>

typedef enum {LIST, GET, EXPORT, LOAD, SAVE, CREATE, RENAME, DELETE_USER, IMPORT} operation_t;
enum {
    VERSION = 1, REQUEST = 2, OP = 4, BOOT_ID = 8, REVISION = 16, ID = 32,
    NAME_FIELD = 64, DISCARD = 128, BLOB = 256, CRC = 512
};
static const struct {
    const char *op;
    unsigned required, optional;
} operations[] = {
    [LIST] = {"preset.list", 0, 0},
    [GET] = {"preset.get", 0, ID},
    [EXPORT] = {"preset.export", ID, 0},
    [LOAD] = {"preset.load", ID, DISCARD},
    [SAVE] = {"preset.save", ID, 0},
    [CREATE] = {"preset.create", NAME_FIELD, 0},
    [RENAME] = {"preset.rename", ID | NAME_FIELD, 0},
    [DELETE_USER] = {"preset.delete", ID, 0},
    [IMPORT] = {"preset.import", BLOB | CRC, ID},
};

static const cJSON *field(const cJSON *obj, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(obj, key);
}

static bool number(const cJSON *v)
{
    return cJSON_IsNumber(v) && v->valuedouble >= 0 && v->valuedouble <= UINT32_MAX &&
           v->valuedouble == (uint32_t)v->valuedouble;
}

static bool parse(const cJSON *r, operation_t *op)
{
    static const char *const keys[] = {
        "version", "request_id", "op", "boot_id", "revision", "id", "name", "discard", "blob", "crc32"
    };
    const char *name = cJSON_GetStringValue(field(r, "op"));
    if (!name || !number(field(r, "version")) || field(r, "version")->valuedouble != 1 ||
            !number(field(r, "request_id"))) {
        return false;
    }
    unsigned i = 0;
    while (i <= IMPORT && strcmp(operations[i].op, name)) {
        i++;
    }
    if (i > IMPORT) {
        return false;
    }
    *op = (operation_t)i;
    unsigned seen = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, r) {
        unsigned k = 0;
        while (k < sizeof keys / sizeof *keys && strcmp(item->string, keys[k])) {
            k++;
        }
        if (k == sizeof keys / sizeof *keys || (seen & (1u << k))) {
            return false;
        }
        seen |= 1u << k;
    }
    unsigned required = VERSION | REQUEST | OP | operations[i].required;
    if (i >= LOAD) {
        required |= BOOT_ID | REVISION;
        if (!number(field(r, "boot_id")) || !number(field(r, "revision"))) {
            return false;
        }
    }
    return (seen & ~operations[i].optional) == required &&
           (!(seen & ID) || number(field(r, "id"))) &&
           (!(seen & DISCARD) || cJSON_IsBool(field(r, "discard")));
}

static bool custom_name(const char *name)
{
    if (!name || !*name) {
        return false;
    }
    size_t n = strlen(name);
    if (n >= sizeof ((preset_t *)0)->name) {
        return false;
    }
    if ((unsigned char)name[0] < 128) {
        if (name[0] == ' ' || name[n - 1] == ' ') {
            return false;
        }
        return strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -") == n;
    }
    if (n != 9) {
        return false;
    }
    for (int i = 0; i < 9; i += 3) {
        int j = 0;
        while (j < POOL && memcmp(name + i, pool[j], 3)) {
            j++;
        }
        if (j == POOL) {
            return false;
        }
    }
    return true;
}

static bool valid_labels(const preset_t *p)
{
    for (unsigned i = 0; i < sizeof p->tag; i++) {
        if (p->tag[i] && (p->tag[i] < ' ' || p->tag[i] > '~')) {
            return false;
        }
    }
    // The original read-only P01 used characters outside the panel palette.
    return !strcmp(p->name, "初始化") || custom_name(p->name);
}

static const char hex[] = "0123456789abcdef";
static bool decode(const cJSON *r, preset_t *p)
{
    const char *str = cJSON_GetStringValue(field(r, "blob"));
    const cJSON *crc = field(r, "crc32");
    if (!str || !number(crc)) {
        return false;
    }
    uint8_t bytes[PRESET_BYTES];
    size_t size = strlen(str);
    if (size % 2 || size > 2 * sizeof bytes) {
        return false;
    }
    size /= 2;
    for (size_t i = 0; i < size; i++) {
        const char *a = strchr(hex, str[2 * i]), *b = strchr(hex, str[2 * i + 1]);
        if (!a || !b) {
            return false;
        }
        bytes[i] = (a - hex) * 16 + (b - hex);
    }
    return esp_rom_crc32_le(0, bytes, size) == (uint32_t)crc->valuedouble &&
           unpack_preset(p, bytes, size) && valid_labels(p);
}

static bool encode(cJSON *out, const preset_t *p)
{
    uint8_t bytes[PRESET_BYTES];
    char str[2 * PRESET_BYTES + 1];
    int n = pack_preset(p, bytes);
    for (int i = 0; i < n; i++) {
        str[2 * i] = hex[bytes[i] >> 4];
        str[2 * i + 1] = hex[bytes[i] & 15];
    }
    str[2 * n] = 0;
    return n && cJSON_AddStringToObject(out, "blob", str) &&
           cJSON_AddNumberToObject(out, "crc32", esp_rom_crc32_le(0, bytes, n));
}

static bool label(cJSON *item, const preset_t *p, int index)
{
    return cJSON_AddNumberToObject(item, "id", index + 1) &&
           cJSON_AddStringToObject(item, "name", p->name) &&
           cJSON_AddStringToObject(item, "tag", p->tag);
}

static bool list(const ui_t *s, cJSON *out)
{
    cJSON *items = cJSON_AddArrayToObject(out, "presets");
    if (!items || !cJSON_AddNumberToObject(out, "capacity", CAPACITY) ||
            !cJSON_AddNumberToObject(out, "factory", FACTORY) ||
            !cJSON_AddBoolToObject(out, "writable", bank_writable())) {
        return false;
    }
    char chars[POOL * 3 + 1] = {0};
    for (int i = 0; i < POOL; i++) {
        memcpy(chars + 3 * i, pool[i], 3);
    }
    if (!cJSON_AddStringToObject(out, "characters", chars) ||
            !cJSON_AddNumberToObject(out, "ascii_name_max", sizeof s->live.name - 1)) {
        return false;
    }
    for (int i = 0; i < s->total; i++) {
        cJSON *item = cJSON_CreateObject();
        if (!item || !cJSON_AddItemToArray(items, item) || !label(item, &s->bank[i], i)) {
            return false;
        }
    }
    return true;
}

static bool details(cJSON *out, const preset_t *p, int index)
{
    cJSON *chain = cJSON_AddArrayToObject(out, "slots");
    if (!chain || !label(out, p, index)) {
        return false;
    }
    for (int i = 0; i < SLOTS; i++) {
        cJSON *item = cJSON_CreateObject();
        const voice_t *v = &p->slot[i];
        const model_t *m = model(i, v);
        if (!item || !cJSON_AddItemToArray(chain, item) ||
                !cJSON_AddStringToObject(item, "slot", slots[i].name) ||
                !cJSON_AddStringToObject(item, "model", m->key) ||
                !cJSON_AddBoolToObject(item, "enabled", v->on)) {
            return false;
        }
        cJSON *values = cJSON_CreateFloatArray(v->values, m->count);
        if (!values || !cJSON_AddItemToObject(item, "values", values)) {
            cJSON_Delete(values);
            return false;
        }
    }
    return true;
}

static int change(ui_t *s, operation_t op, const cJSON *r, int index, cJSON *out, const char **error)
{
    if ((s->page != PLAY && s->page != CHAIN && s->page != GLOBAL) || s->adj) {
        *error = "Exit editing or tuner first";
        return 409;
    }
    if (op == LOAD) {
        if (dirty(s) && !cJSON_IsTrue(field(r, "discard"))) {
            *error = "Unsaved changes";
            return 409;
        }
        *error = "Recall failed";
        return ui_load(s, index) ? 200 : 503;
    }
    if (!bank_writable()) {
        *error = "Storage unavailable";
        return 503;
    }
    if (index == 0 || (op == DELETE_USER && index < FACTORY)) {
        *error = "Protected preset";
        return 403;
    }
    if ((op == SAVE && index != s->cur) || ((op == DELETE_USER || op == IMPORT) && index == s->cur)) {
        *error = "Selected preset conflict";
        return 409;
    }
    if (op == DELETE_USER) {
        int last = s->total - 1;
        if (index != last && !cJSON_AddNumberToObject(out, "moved_from", last + 1)) {
            return 503;
        }
        if (!bank_delete(index, last)) {
            *error = "Delete failed";
            return 503;
        }
        s->bank[index] = s->bank[last];
        if (s->cur == last) {
            s->cur = index;
        }
        s->total--;
        s->preset_revision++;
        return 200;
    }
    if (index == CAPACITY) {
        *error = "Preset bank full";
        return 409;
    }
    preset_t p = s->live;
    if (op == IMPORT) {
        if (!decode(r, &p)) {
            *error = "Invalid v1 preset or checksum";
            return 400;
        }
    } else if (op == RENAME || op == CREATE) {
        const char *name = cJSON_GetStringValue(field(r, "name"));
        if (!custom_name(name)) {
            *error = "Use 1-9 ASCII letters, digits, spaces, hyphens or three panel characters";
            return 400;
        }
        if (op == RENAME) {
            p = s->bank[index];
        } else if (!s->cur) {
            strcpy(p.tag, "USER");
        }
        memset(p.name, 0, sizeof p.name);
        memcpy(p.name, name, strlen(name));
    }
    *error = "Write failed";
    return ui_store(s, index, &p, op == SAVE || op == CREATE) ? 200 : 503;
}

int preset_rpc(ui_t *s, const cJSON *r, uint32_t boot, cJSON **data, const char **error)
{
    *data = NULL;
    *error = "Invalid preset request";
    operation_t op;
    if (!cJSON_IsObject(r) || !parse(r, &op)) {
        return 400;
    }
    if (!s || !s->ready || s->page == BOOT) {
        *error = "Panel not ready";
        return 503;
    }
    if (op >= LOAD && (field(r, "boot_id")->valuedouble != boot ||
                       field(r, "revision")->valuedouble != s->preset_revision)) {
        *error = "Stale boot_id or preset revision";
        return 409;
    }
    const cJSON *id = field(r, "id");
    if (id && (id->valueint < 1 || id->valueint > s->total)) {
        *error = "Unknown preset";
        return 404;
    }
    int index = id ? id->valueint - 1 : s->total;
    cJSON *out = cJSON_CreateObject();
    *error = "Response unavailable";
    if (!out) {
        return 503;
    }
    int status = 200;
    if (op == LIST) {
        status = list(s, out) ? 200 : 503;
    } else if (op == GET) {
        status = details(out, id ? &s->bank[index] : &s->live, id ? index : s->cur) ? 200 : 503;
    } else if (!cJSON_AddNumberToObject(out, "id", index + 1)) {
        status = 503;
    } else if (op == EXPORT) {
        status = encode(out, &s->bank[index]) ? 200 : 503;
    } else {
        status = change(s, op, r, index, out, error);
    }
    if (status == 200 && cJSON_AddNumberToObject(out, "boot_id", boot) &&
            cJSON_AddNumberToObject(out, "revision", s->preset_revision) &&
            cJSON_AddNumberToObject(out, "current", s->cur + 1) &&
            cJSON_AddBoolToObject(out, "dirty", dirty(s))) {
        *data = out;
        return 200;
    }
    cJSON_Delete(out);
    return status == 200 ? 503 : status;
}
