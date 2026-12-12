#include "modes.h"

#include "esp_log.h"
#include "esp_random.h"
#include "geometry.h"


// Мировые направления в том же порядке, что и PALETTE
static const Vec3 WORLD_DIRS[FACES_COUNT] = {
    {0, 0, 1},  {0, 0, -1},   // вверх, вниз
    {1, 0, 0},  {-1, 0, 0},   // вперёд, назад
    {0, 1, 0},  {0, -1, 0},   // вправо, влево
};

// Мертва зона береться з налаштувань щокадру (її можна міняти з веб-інтерфейсу)
#define DEADZONE_COS cosf(GRAVITY_DEADZONE_DEG * (float)M_PI / 180.0f)

// Палитра в линейной яркости (считается один раз: на C3 нет FPU, powf дорогой)
static float palette_linear[FACES_COUNT][3];
static bool palette_ready = false;

void GravityMode::enter(const Frame &f) {
    if (!palette_ready) {
        for (int w = 0; w < FACES_COUNT; w++) {
            palette_linear[w][0] = gamma_decode(PALETTE[w].r);
            palette_linear[w][1] = gamma_decode(PALETTE[w].g);
            palette_linear[w][2] = gamma_decode(PALETTE[w].b);
        }
        palette_ready = true;
    }
    displayed_ = f.q;          // после заставки — сразу текущая ориентация
}

void GravityMode::update(const Frame &f, RenderParams &out) {
    out.brightness = BRIGHT_ACTIVE;
    out.ramp = true;

    // Защита: если ориентация когда-то стала NaN, lerp её уже не вылечит — берём текущую
    if (!(displayed_.w == displayed_.w) || !(displayed_.x == displayed_.x)) displayed_ = f.q;

    // Инерция поворота и перевод мировых осей в систему координат куба
    displayed_ = quat_lerp(displayed_, f.q, INERTIA_FACTOR);
    Quat inv = quat_conj(displayed_);
    Vec3 local[FACES_COUNT];
    for (int w = 0; w < FACES_COUNT; w++) local[w] = rotate_vector(WORLD_DIRS[w], inv);

    const float deadzone_cos = DEADZONE_COS;
    for (int i = 0; i < FACES_COUNT; i++) {
        float weights[FACES_COUNT];
        float total = 0.0f;
        for (int w = 0; w < FACES_COUNT; w++) {
            float d = vec_dot(face_normal(i), local[w]);
            if (d > deadzone_cos)  weights[w] = 1000.0f;     // мёртвая зона: чистый цвет
            else if (d > 0.0f)     weights[w] = d * d * d * d;
            else                   weights[w] = 0.0f;
            total += weights[w];
        }

        // Смешиваем в линейной яркости, чтобы на переходах не было провалов
        float r = 0, g = 0, b = 0;
        if (total > 0.001f) {
            for (int w = 0; w < FACES_COUNT; w++) {
                float k = weights[w] / total;
                r += palette_linear[w][0] * k;
                g += palette_linear[w][1] * k;
                b += palette_linear[w][2] * k;
            }
        }
        fill_face_solid(i, {gamma_encode(r), gamma_encode(g), gamma_encode(b)});
    }
}

// ===================================================== Тест заставок =========

void ScreensaverTestMode::enter(const Frame &f) {
    index_ = 0;
    restart_ = true;
}

bool ScreensaverTestMode::on_button() {
    index_ = (index_ + 1) % IDLE_EFFECT_COUNT;
    restart_ = true;
    return true;                 // режим не переключаем
}

void ScreensaverTestMode::update(const Frame &f, RenderParams &out) {
    if (restart_) {
        restart_ = false;
        fill_all_faces(BLACK);
        fx_.start((IdleEffect)index_, f.now_ms, true);
        ESP_LOGI("saver", "заставка %d: %s", index_ + 1, idle_effect_name((IdleEffect)index_));
    }
    out.brightness = fx_.brightness();
    out.ramp = true;
    fx_.step(f.now_ms, f.up);
}
