#include "leds.h"

#include <math.h>
#include <string.h>
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "led_strip.h"

Color target_leds[TOTAL_LEDS];

namespace {

struct ColorF { float r, g, b; };

led_strip_handle_t strip;
ColorF current_leds[TOTAL_LEDS];   // в линейной яркости 0..1: так переходы плавные
float gamma_lut[256];   // 0..255 -> 0..1 (линейная яркость)

const uint8_t DICE_PATTERNS[7][LEDS_PER_FACE] = {
    {0,0,0, 0,0,0, 0,0,0},
    {0,0,0, 0,1,0, 0,0,0}, // 1
    {1,0,0, 0,0,0, 0,0,1}, // 2
    {1,0,0, 0,1,0, 0,0,1}, // 3
    {1,0,1, 0,0,0, 1,0,1}, // 4
    {1,0,1, 0,1,0, 1,0,1}, // 5
    {1,0,1, 1,0,1, 1,0,1}, // 6
};

inline uint8_t to_u8(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return (uint8_t)(v + 0.5f);
}

// ---------------------------------------------------------------- Виведення
// Мерехтіння на малій яскравості: раніше тут був часовий дизеринг — сусідні рівні
// чергувались (3,4,3,4…), щоб отримати 3.5. На низькій яскравості крок 3→4 — це
// +33 %, і таке чергування, накладаючись на власну ШІМ світлодіодів WS2812, око
// бачить як мерехтіння (на будь-якій частоті оновлення). Тому дизерингу немає:
// кожен канал показує стале ціле значення і змінюється лише тоді, коли колір
// справді зрушив більш ніж на півступеньки (гістерезис) — без «тремтіння» на межі.
// Стрічку перезаписуємо постійно, навіть якщо нічого не змінилось: якщо кадр
// зіпсується (переривання Wi‑Fi затримали передачу — засвічуються випадкові
// світлодіоди), наступний за кілька мілісекунд його виправить. Однакові дані
// мерехтіння не дають — його давало саме чергування рівнів.

constexpr int REFRESH_MS = 6;                   // ~166 разів на секунду
constexpr float OUT_SMOOTH = 0.45f;             // дотягування між кадрами режимів
constexpr float HYSTERESIS = 0.65f;             // >0.5: значення на межі не стрибає туди-сюди

SemaphoreHandle_t flash_mutex = nullptr;   // див. FlashGuard у leds.h
SemaphoreHandle_t out_mutex = nullptr;     // захищає out_target / out_snap
ColorF out_target[TOTAL_LEDS];     // що показати, 0..255 в лінійній яскравості (вже з яскравістю)
bool out_snap = false;             // показати миттєво, без дотягування

ColorF shown[TOTAL_LEDS];          // плавне значення (задача виведення)
uint8_t sent[TOTAL_LEDS][3];       // що зараз реально на стрічці

// Ціле значення каналу з гістерезисом: змінюємо, лише коли відійшли далеко
inline uint8_t quantize(float v, uint8_t prev, bool snap) {
    if (v < 0.35f) return 0;                    // зовсім тьмяне — гасимо
    if (!snap && fabsf(v - prev) < HYSTERESIS) return prev;
    return to_u8(v);
}

// Передача кадру між задачами. Важливо: НЕ через критичну секцію (вона вимикає
// переривання). У ESP32-C3 немає FPU, і 162 множення float займають ~100 мкс —
// стільки переривання, що дописує дані на стрічку, чекати не може, і окремі
// світлодіоди отримували сміття (сильно блимали). Тому рахуємо заздалегідь,
// а під м'ютексом (переривання працюють) лише копіюємо готовий масив.
void publish(float brightness, bool snap) {
    static ColorF next[TOTAL_LEDS];
    for (int i = 0; i < TOTAL_LEDS; i++) {
        next[i] = {current_leds[i].r * brightness, current_leds[i].g * brightness,
                   current_leds[i].b * brightness};
    }
    xSemaphoreTake(out_mutex, portMAX_DELAY);
    memcpy(out_target, next, sizeof(out_target));
    if (snap) out_snap = true;
    xSemaphoreGive(out_mutex);
}

void task_leds(void *) {
    static ColorF target[TOTAL_LEDS];
    TickType_t wake = xTaskGetTickCount();
    while (true) {
        xSemaphoreTake(out_mutex, portMAX_DELAY);
        memcpy(target, out_target, sizeof(target));
        bool snap = out_snap;
        out_snap = false;
        xSemaphoreGive(out_mutex);

        float k = snap ? 1.0f : OUT_SMOOTH;
        for (int i = 0; i < TOTAL_LEDS; i++) {
            shown[i].r += (target[i].r - shown[i].r) * k;
            shown[i].g += (target[i].g - shown[i].g) * k;
            shown[i].b += (target[i].b - shown[i].b) * k;
            uint8_t r = quantize(shown[i].r, sent[i][0], snap);
            uint8_t g = quantize(shown[i].g, sent[i][1], snap);
            uint8_t b = quantize(shown[i].b, sent[i][2], snap);
            sent[i][0] = r; sent[i][1] = g; sent[i][2] = b;
            led_strip_set_pixel(strip, i, r, g, b);
        }
        xSemaphoreTake(flash_mutex, portMAX_DELAY);   // не під час роботи з flash
        led_strip_refresh(strip);
        xSemaphoreGive(flash_mutex);
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(REFRESH_MS));
    }
}

} // namespace

void leds_init() {
    out_mutex = xSemaphoreCreateMutex();
    for (int i = 0; i < 256; i++) gamma_lut[i] = powf(i / 255.0f, LED_GAMMA);

    led_strip_config_t s_cfg;
    memset(&s_cfg, 0, sizeof(s_cfg));
    s_cfg.strip_gpio_num = LED_GPIO;
    s_cfg.max_leds = TOTAL_LEDS;
    s_cfg.led_model = LED_MODEL_WS2812;
    s_cfg.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB;

    led_strip_rmt_config_t r_cfg;
    memset(&r_cfg, 0, sizeof(r_cfg));
    r_cfg.resolution_hz = 10 * 1000 * 1000;
    // Уся пам'ять RMT (4 блоки × 48) під стрічку: буфер на 8 світлодіодів, тож
    // переривання Wi‑Fi (до ~120 мкс) не встигають «зірвати» передачу
    // Якщо драйвер не дасть стільки — пробуємо менше, аж до стандартного
    const size_t sizes[] = {192, 96, 0};
    esp_err_t err = ESP_FAIL;
    for (size_t s : sizes) {
        r_cfg.mem_block_symbols = s;
        err = led_strip_new_rmt_device(&s_cfg, &r_cfg, &strip);
        if (err == ESP_OK) {
            ESP_LOGI("leds", "буфер RMT: %d символів", (int)s);
            break;
        }
    }
    ESP_ERROR_CHECK(err);
    led_strip_clear(strip);
    flash_mutex = xSemaphoreCreateMutex();
    // Пріоритет вищий за задачу куба: оновлення стрічки йдуть рівно
    xTaskCreate(task_leds, "leds", 3072, NULL, 7, NULL);
    leds_off();
}

void leds_render(float brightness, bool snap) {
    // Сглаживаем в линейной яркости (после гаммы), иначе гаснущий цвет
    // проваливается быстрее, а загорающийся вспыхивает в конце
    float k = snap ? 1.0f : LED_SMOOTHING;
    for (int i = 0; i < TOTAL_LEDS; i++) {
        current_leds[i].r += (gamma_lut[target_leds[i].r] - current_leds[i].r) * k;
        current_leds[i].g += (gamma_lut[target_leds[i].g] - current_leds[i].g) * k;
        current_leds[i].b += (gamma_lut[target_leds[i].b] - current_leds[i].b) * k;
    }
    publish(brightness, snap);
}

void leds_show_now(float brightness) { leds_render(brightness, true); }

void leds_flash_lock() {
    if (flash_mutex) xSemaphoreTake(flash_mutex, portMAX_DELAY);
}
void leds_flash_unlock() {
    if (flash_mutex) xSemaphoreGive(flash_mutex);
}

void leds_off() {
    fill_all_faces(BLACK);
    memset(current_leds, 0, sizeof(current_leds));
    publish(0, true);
    vTaskDelay(pdMS_TO_TICKS(2 * REFRESH_MS + 2));   // дочекатися, поки задача погасить стрічку
}

// ------------------------------------------------------------------ Рисование

void fill_all_faces(Color c) {
    for (int i = 0; i < TOTAL_LEDS; i++) target_leds[i] = c;
}

void fill_face_solid(int face, Color c) {
    for (int k = 0; k < LEDS_PER_FACE; k++) target_leds[face * LEDS_PER_FACE + k] = c;
}

void draw_digit_on_face(int face, int number, Color c) {
    if (number < 0 || number > 6) number = 0;
    const uint8_t *pat = DICE_PATTERNS[number];
    for (int k = 0; k < LEDS_PER_FACE; k++) {
        target_leds[face * LEDS_PER_FACE + k] = pat[k] ? c : BLACK;
    }
}

void draw_digit_range(int first_face, int last_face, int number, Color c) {
    for (int f = first_face; f <= last_face; f++) draw_digit_on_face(f, number, c);
}

void draw_digit_all_faces(int number, Color c) { draw_digit_range(0, FACES_COUNT - 1, number, c); }

// ----------------------------------------------------------------------- Цвет

Color hsv2rgb(uint16_t h, uint8_t s, uint8_t v) {
    h %= 360;
    uint8_t rgb_max = v * 2.55f;
    uint8_t rgb_min = rgb_max * (100 - s) / 100.0f;
    uint8_t i = h / 60;
    uint8_t diff = h % 60;
    uint8_t rgb_adj = (rgb_max - rgb_min) * diff / 60;
    uint8_t r = 0, g = 0, b = 0;
    switch (i) {
    case 0: r = rgb_max;           g = rgb_min + rgb_adj; b = rgb_min;           break;
    case 1: r = rgb_max - rgb_adj; g = rgb_max;           b = rgb_min;           break;
    case 2: r = rgb_min;           g = rgb_max;           b = rgb_min + rgb_adj; break;
    case 3: r = rgb_min;           g = rgb_max - rgb_adj; b = rgb_max;           break;
    case 4: r = rgb_min + rgb_adj; g = rgb_min;           b = rgb_max;           break;
    case 5: r = rgb_max;           g = rgb_min;           b = rgb_max - rgb_adj; break;
    }
    return {r, g, b};
}

float gamma_decode(float c) { return powf(c / 255.0f, LED_GAMMA); }

uint8_t gamma_encode(float linear) {
    if (linear <= 0.0f) return 0;
    return to_u8(255.0f * powf(linear, 1.0f / LED_GAMMA));
}
