#include "tunables.h"

#include <math.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "leds.h"

static const char *TAG = "tun";
static const char *NS = "tun";

Tunables tun;

static TunableInfo infos[] = {
#define TUN_INFO(key, group, label, def, mn, mx, step, unit) \
    {#key, group, label, unit, (float)(def), (float)(mn), (float)(mx), (float)(step), &tun.key},
    TUNABLES(TUN_INFO)
#undef TUN_INFO
};
static constexpr int COUNT = sizeof(infos) / sizeof(infos[0]);

static volatile bool dirty = false;
static volatile uint32_t changed_ms = 0;

static uint32_t now_ms() { return xTaskGetTickCount() * portTICK_PERIOD_MS; }

const TunableInfo *tunables_list(int *count) {
    *count = COUNT;
    return infos;
}

void tunables_load() {
    FlashGuard guard;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    int loaded = 0;
    for (auto &t : infos) {
        uint32_t raw;
        if (nvs_get_u32(h, t.key, &raw) != ESP_OK) continue;
        float v;
        memcpy(&v, &raw, sizeof(v));
        if (isfinite(v) && v >= t.min && v <= t.max) {
            *t.value = v;
            loaded++;
        }
    }
    nvs_close(h);
    ESP_LOGI(TAG, "завантажено %d параметрів", loaded);
}

bool tunables_set(const char *key, float value) {
    for (auto &t : infos) {
        if (strcmp(t.key, key) != 0) continue;
        if (!isfinite(value)) return false;
        if (value < t.min) value = t.min;
        if (value > t.max) value = t.max;
        *t.value = value;
        changed_ms = now_ms();
        dirty = true;
        return true;
    }
    return false;
}

void tunables_reset() {
    for (auto &t : infos) *t.value = t.def;
    changed_ms = now_ms();
    dirty = true;
}

void tunables_save_if_needed(uint32_t now) {
    // Повзунок шле значення десятки разів на секунду: пишемо у flash лише після паузы
    if (!dirty || (int32_t)(now - changed_ms) < 2000) return;
    dirty = false;
    FlashGuard guard;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    for (auto &t : infos) {
        uint32_t raw, old;
        memcpy(&raw, t.value, sizeof(raw));
        if (nvs_get_u32(h, t.key, &old) == ESP_OK && old == raw) continue;
        if (*t.value == t.def) {
            nvs_erase_key(h, t.key);         // за замовчуванням — не зберігаємо
        } else {
            nvs_set_u32(h, t.key, raw);
        }
    }
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "параметри збережено");
}
