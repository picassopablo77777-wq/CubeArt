#include "modes.h"

#include <math.h>
#include "esp_random.h"

// ================================================================== Лампа ====


static Color lamp_color(float hue) {
    if (hue >= 360.0f) return {255, 150, 60};   // тёплый белый (ночник)
    return hsv2rgb((uint16_t)hue, 100, 100);
}

void LampMode::enter(const Frame &f) {
    if (!settings_load_lamp(&lamp_) || lamp_.hue >= 420 || lamp_.level >= FACES_COUNT) lamp_ = {380, 2};
    hue_ = lamp_.hue;
    q_prev_ = f.q;
    flip_.reset();
    dirty_ = false;
}

void LampMode::update(const Frame &f, RenderParams &out) {
    uint32_t now = f.now_ms;

    // Поворот вокруг вертикали: dq = q · q_prev⁻¹ в мировых осях, угол вокруг Z ≈ 2·dq.z
    Quat dq = quat_mul(f.q, quat_conj(q_prev_));
    if (dq.w < 0) dq = {-dq.w, -dq.x, -dq.y, -dq.z};
    q_prev_ = f.q;
    float yaw = 2.0f * dq.z;
    if (fabsf(yaw) > LAMP_HUE_DEADBAND) {
        hue_ += yaw * 180.0f / (float)M_PI;     // полный оборот = весь круг цветов
        while (hue_ < 0) hue_ += 420.0f;
        while (hue_ >= 420.0f) hue_ -= 420.0f;
        dirty_ = true;
        changed_ms_ = now;
    }

    // Яскравість: явний переворот з грані на грань (на підставці на куті не змінюється)
    uint8_t level;
    if (flip_.update(f.up, now, &level)) {
        level_shown_until_ms_ = now + 1200;             // показуємо рівень навіть якщо він той самий
        if (level != lamp_.level) {
            lamp_.level = level;
            dirty_ = true;
            changed_ms_ = now;
        }
    }

    if (dirty_ && now - changed_ms_ > SETTINGS_SAVE_DELAY_MS) {
        lamp_.hue = (uint16_t)hue_;
        settings_save_lamp(lamp_);
        dirty_ = false;
    }

    Color c = lamp_color(hue_);
    if ((int32_t)(level_shown_until_ms_ - now) > 0) draw_digit_all_faces(lamp_.level + 1, c);
    else fill_all_faces(c);
    out.brightness = lamp_level(lamp_.level);
    out.ramp = true;
}

// ================================================================ Уровень ====

void LevelMode::enter(const Frame &f) { down_ = {-f.up.x, -f.up.y, -f.up.z}; }

void LevelMode::update(const Frame &f, RenderParams &out) {
    out.brightness = BRIGHT_ACTIVE;
    out.snap = true;

    // Шарик катится с небольшой инерцией
    Vec3 target = {-f.up.x, -f.up.y, -f.up.z};
    down_ = vec_normalized({down_.x + (target.x - down_.x) * 0.12f,
                            down_.y + (target.y - down_.y) * 0.12f,
                            down_.z + (target.z - down_.z) * 0.12f});
    Vec3 up = {-down_.x, -down_.y, -down_.z};

    // Фон: грань, выставленная в горизонт (< 2°), зелёная, почти (< 5°) — жёлтая
    int level_face = face_up(f.up, 0.99939f);
    int near_face = face_up(f.up, 0.99619f);

    for (int p = 0; p < TOTAL_LEDS; p++) {
        int face = p / LEDS_PER_FACE;
        Vec3 dir = vec_normalized(pixel_position(p));
        float ball = expf(-(1.0f - vec_dot(dir, down_)) / 0.03f);
        float bubble = expf(-(1.0f - vec_dot(dir, up)) / 0.03f);

        float r = 0, g = 0, b = 25;
        if (face == level_face) { r = 0; g = 90; b = 0; }
        else if (face == near_face) { r = 70; g = 60; b = 0; }
        r += 255 * ball + 200 * bubble;
        g += 140 * ball + 255 * bubble;
        b += 0 * ball + 255 * bubble;
        target_leds[p] = {(uint8_t)fminf(r, 255), (uint8_t)fminf(g, 255), (uint8_t)fminf(b, 255)};
    }
}

// =============================================================== Жидкость ====

static float clamp01f(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

static float smoothstepf(float a, float b, float x) {
    float t = clamp01f((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}

void LiquidMode::enter(const Frame &f) {
    surface_ = prev_up_ = f.up;
    vel_ = {0, 0, 0};
    energy_ = 0;
    last_ms_ = f.now_ms;
}

// Нормаль поверхности — маятник (~1.1 Гц, затухает за 2–3 качания): вода отстаёт
// от поворота и плещется. Рывки и повороты раскачивают «волнение» — волны по кромке
// становятся выше, появляется пена. Край воды сглажен по глубине, поэтому пиксели
// на границе не мигают. Подобрано в симуляторе tools/effect_sim.py.
void LiquidMode::update(const Frame &f, RenderParams &out) {
    out.brightness = BRIGHT_ACTIVE;
    out.snap = false;

    float dt = (f.now_ms - last_ms_) / 1000.0f;
    last_ms_ = f.now_ms;
    if (dt <= 0 || dt > 0.05f) dt = 0.01f;

    const float W = 2.0f * (float)M_PI * 1.1f, ZETA = 0.12f, MIN_COS = 0.57f;
    Vec3 a = f.lin_acc;
    float a_len = sqrtf(vec_dot(a, a));
    if (a_len < 0.08f) a = {0, 0, 0}, a_len = 0;           // шум датчика не раскачивает воду
    Vec3 target = vec_normalized({f.up.x - 0.6f * a.x, f.up.y - 0.6f * a.y, f.up.z - 0.6f * a.z});
    vel_.x += ((target.x - surface_.x) * W * W - 2 * ZETA * W * vel_.x) * dt;
    vel_.y += ((target.y - surface_.y) * W * W - 2 * ZETA * W * vel_.y) * dt;
    vel_.z += ((target.z - surface_.z) * W * W - 2 * ZETA * W * vel_.z) * dt;
    float vr = vec_dot(vel_, surface_);                     // движемся по сфере
    vel_ = {vel_.x - surface_.x * vr, vel_.y - surface_.y * vr, vel_.z - surface_.z * vr};
    surface_ = vec_normalized({surface_.x + vel_.x * dt, surface_.y + vel_.y * dt, surface_.z + vel_.z * dt});
    float c = vec_dot(surface_, f.up);                      // не опрокидываемся дальше 55°
    if (c < MIN_COS) {
        Vec3 perp = vec_normalized({surface_.x - f.up.x * c, surface_.y - f.up.y * c, surface_.z - f.up.z * c});
        float k = sqrtf(1 - MIN_COS * MIN_COS);
        surface_ = {f.up.x * MIN_COS + perp.x * k, f.up.y * MIN_COS + perp.y * k, f.up.z * MIN_COS + perp.z * k};
    }
    Vec3 du = {f.up.x - prev_up_.x, f.up.y - prev_up_.y, f.up.z - prev_up_.z};
    float turn = sqrtf(vec_dot(du, du)) / dt;
    prev_up_ = f.up;
    float speed = sqrtf(vec_dot(vel_, vel_));
    float decay = powf(0.985f, dt * 100);
    energy_ = fminf(1.0f, energy_ * decay + (0.04f * speed + 0.02f * a_len + 0.002f * turn) * dt * 100);

    float t = (f.now_ms % 600000) / 1000.0f;
    Vec3 e1, e2;
    vec_basis(surface_, &e1, &e2);
    float amp = 0.07f + 0.45f * energy_;
    for (int p = 0; p < TOTAL_LEDS; p++) {
        Vec3 pos = pixel_position(p);
        float phi = atan2f(vec_dot(pos, e2), vec_dot(pos, e1));
        // волны бегут по кругу вдоль кромки — соседние пиксели движутся согласованно
        float wave = amp * (0.7f * sinf(2 * phi - 1.6f * t) + 0.3f * sinf(3 * phi + 2.3f * t + 1));
        float depth = -vec_dot(pos, surface_) - wave;       // > 0 — под водой
        float cover = smoothstepf(-0.35f, 0.35f, depth);
        float surf = expf(-(depth / 0.45f) * (depth / 0.45f));    // светлая кромка
        float deep = clamp01f(depth / 2.2f);
        float foam = energy_ * clamp01f(1 - fabsf(depth) / 0.35f) * (0.5f + 0.5f * sinf(9 * t + p * 2.3f));
        float r = 70 * surf * cover + 190 * foam;
        float g = (120 - 85 * deep + 110 * surf) * cover + 230 * foam;
        float b = (255 - 90 * deep) * cover + 255 * foam;
        target_leds[p] = {(uint8_t)fminf(r, 255), (uint8_t)fminf(g, 255), (uint8_t)fminf(b, 255)};
    }
}
