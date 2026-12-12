#include "modes.h"

#include <math.h>
#include "esp_random.h"
#include "geometry.h"

// Веселка: по всьому кубику безперервно перетікає кольорове коло.
//
// Щоб не було жодних ривків, усе тут — гладкі функції часу без випадкових цілей:
//  * відтінок рівномірно пливе по колу з постійною швидкістю (ніколи не зупиняється
//    і не розвертається);
//  * напрямок градієнта повільно і рівномірно обертається (азимут крутиться,
//    нахил гойдається синусоїдою);
//  * ширина градієнта (скільки кольорів видно одночасно) плавно «дихає».
// Колір рахується синусоїдами в лінійній яркості: сума потужностей каналів стала,
// тому немає яскравих «смуг» на жовтому/блакитному/пурпуровому, як у HSV.

static constexpr float MAX_RADIUS = 1.87f;     // найдальший піксель від центру
static constexpr float TWO_PI = 2.0f * (float)M_PI;

static float rand01() { return (esp_random() & 0xFFFF) / 65535.0f; }

// Плавний колір за фазою кола (радіани). Канали — зсунуті на 120° косинуси,
// піднесені до квадрата: так кольори насиченіші, а сума каналів стала (1.125).
// Насиченість <1 підмішує білий тієї ж потужності (0.375 = 1.125 / 3).
static Color smooth_hue(float phase) {
    float sat = tun.rb_saturation;
    float c[3];
    for (int i = 0; i < 3; i++) {
        float w = 0.5f + 0.5f * cosf(phase - i * (TWO_PI / 3.0f));
        c[i] = w * w * sat + 0.375f * (1.0f - sat);   // лінійна яскравість 0..1
    }
    return {gamma_encode(c[0]), gamma_encode(c[1]), gamma_encode(c[2])};
}

void RainbowMode::enter(const Frame &f) {
    uint8_t lvl;
    level_ = (settings_load_rainbow_level(&lvl) && lvl < FACES_COUNT) ? lvl : 3;
    // Випадкові початкові фази — щоб кожного разу картинка була інша
    phase_hue_ = rand01() * TWO_PI;
    phase_az_ = rand01() * TWO_PI;
    phase_el_ = rand01() * TWO_PI;
    phase_spread_ = rand01() * TWO_PI;
    last_ms_ = f.now_ms;
    flip_.reset();
    dirty_ = false;
}

static inline float wrap(float a) { return a >= TWO_PI ? a - TWO_PI : a; }

void RainbowMode::update(const Frame &f, RenderParams &out) {
    uint32_t now = f.now_ms;
    float dt = (float)(now - last_ms_);
    if (dt > 100) dt = 100;
    last_ms_ = now;

    // ---- Усі фази просто рівномірно йдуть вперед
    phase_hue_    = wrap(phase_hue_    + TWO_PI * dt / RAINBOW_CYCLE_MS);
    phase_az_     = wrap(phase_az_     + TWO_PI * dt / RAINBOW_ROTATE_MS);
    phase_el_     = wrap(phase_el_     + TWO_PI * dt / RAINBOW_TILT_MS);
    phase_spread_ = wrap(phase_spread_ + TWO_PI * dt / RAINBOW_SPREAD_MS);

    // Напрямок градієнта: азимут обертається, нахил гойдається (±40° за замовчуванням)
    float el = tun.rb_tilt_deg * ((float)M_PI / 180.0f) * sinf(phase_el_);
    float ce = cosf(el);
    Vec3 dir = {ce * cosf(phase_az_), ce * sinf(phase_az_), sinf(el)};

    // Яка частина кола кольорів видна на кубику одночасно (від краю до краю)
    float spread = RAINBOW_SPREAD + RAINBOW_SPREAD_SWING * sinf(phase_spread_);

    // ---- Яскравість переворотом
    uint8_t lvl;
    if (flip_.update(f.up, now, &lvl)) {
        level_shown_until_ms_ = now + 1200;
        if (lvl != level_) {
            level_ = lvl;
            dirty_ = true;
            changed_ms_ = now;
        }
    }
    if (dirty_ && now - changed_ms_ > SETTINGS_SAVE_DELAY_MS) {
        settings_save_rainbow_level(level_);
        dirty_ = false;
    }

    // ---- Малюємо
    if ((int32_t)(level_shown_until_ms_ - now) > 0) {
        draw_digit_all_faces(level_ + 1, smooth_hue(phase_hue_));
    } else {
        for (int p = 0; p < TOTAL_LEDS; p++) {
            float t = vec_dot(pixel_position(p), dir) / MAX_RADIUS;   // -1..1
            target_leds[p] = smooth_hue(phase_hue_ + t * spread * (float)M_PI);
        }
    }
    out.brightness = lamp_level(level_);
    out.ramp = true;
}
