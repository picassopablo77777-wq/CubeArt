#pragma once
#include <stdint.h>
#include "config.h"

struct Color { uint8_t r, g, b; };

constexpr Color BLACK = {0, 0, 0};
constexpr Color WHITE = {255, 255, 255};
constexpr Color RED   = {255, 0, 0};
constexpr Color GREEN = {0, 255, 0};
constexpr Color BLUE  = {0, 0, 255};

// Кадр, который рисуют режимы. Рендер плавно подтягивает к нему реальные светодиоды.
extern Color target_leds[TOTAL_LEDS];

void leds_init();

// Вывести кадр: плавное смешивание (или мгновенно при snap), гамма, яркость
void leds_render(float brightness, bool snap);
// Мгновенно показать target_leds (служебные экраны)
void leds_show_now(float brightness);
void leds_off();

// --- Рисование в target_leds ---
void fill_all_faces(Color c);
void fill_face_solid(int face, Color c);
void draw_digit_on_face(int face, int number, Color c);   // точки как на кубике, 0..6
void draw_digit_range(int first_face, int last_face, int number, Color c);
void draw_digit_all_faces(int number, Color c);

// --- Цвет ---
Color hsv2rgb(uint16_t h, uint8_t s, uint8_t v);           // s, v в процентах
float gamma_decode(float c);                               // 0..255 -> линейная яркость 0..1
uint8_t gamma_encode(float linear);                        // линейная яркость 0..1 -> 0..255

// --- Flash і стрічка ---
// Поки йде читання/запис flash, переривання, що дописують дані на стрічку, стоять,
// і кадр рветься (засвічуються випадкові світлодіоди). Тому операції з flash
// (NVS, OTA, старт Wi‑Fi) не перетинаються з передачею кадру: беріть FlashGuard.
void leds_flash_lock();
void leds_flash_unlock();
struct FlashGuard {
    FlashGuard() { leds_flash_lock(); }
    ~FlashGuard() { leds_flash_unlock(); }
    FlashGuard(const FlashGuard &) = delete;
    FlashGuard &operator=(const FlashGuard &) = delete;
};
