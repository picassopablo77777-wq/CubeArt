#include "settings.h"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "leds.h"

static const char *TAG = "settings";
static const char *NS = "cube";
static const char *KEY_MODE = "mode";
static const char *KEY_IMU = "imu_ofs";

void settings_init() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS повреждён или устарел, стираю");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

bool settings_load_mode(uint8_t *mode) {
    FlashGuard guard;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return false;
    esp_err_t err = nvs_get_u8(h, KEY_MODE, mode);
    nvs_close(h);
    return err == ESP_OK;
}

void settings_save_mode(uint8_t mode) {
    FlashGuard guard;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t old;
    if (nvs_get_u8(h, KEY_MODE, &old) != ESP_OK || old != mode) {
        nvs_set_u8(h, KEY_MODE, mode);
        nvs_commit(h);
        ESP_LOGI(TAG, "режим %d сохранён", mode);
    }
    nvs_close(h);
}

static bool load_blob(const char *key, void *out, size_t size) {
    FlashGuard guard;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = size;
    esp_err_t err = nvs_get_blob(h, key, out, &len);
    nvs_close(h);
    return err == ESP_OK && len == size;
}

static void save_blob(const char *key, const void *data, size_t size) {
    FlashGuard guard;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, key, data, size);
    nvs_commit(h);
    nvs_close(h);
}

bool settings_load_lamp(LampSettings *out) { return load_blob("lamp", out, sizeof(*out)); }
void settings_save_lamp(const LampSettings &lamp) { save_blob("lamp", &lamp, sizeof(lamp)); }

bool settings_load_rainbow_level(uint8_t *level) { return load_blob("rainbow", level, 1); }
void settings_save_rainbow_level(uint8_t level) { save_blob("rainbow", &level, 1); }

bool settings_load_imu_offsets(ImuOffsets *out) {
    FlashGuard guard;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = sizeof(*out);
    esp_err_t err = nvs_get_blob(h, KEY_IMU, out, &len);
    nvs_close(h);
    return err == ESP_OK && len == sizeof(*out);
}

void settings_save_imu_offsets(const ImuOffsets &offsets) {
    FlashGuard guard;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, KEY_IMU, &offsets, sizeof(offsets));
    nvs_commit(h);
    nvs_close(h);
}
