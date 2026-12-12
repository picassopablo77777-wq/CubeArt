#pragma once
#include <stdint.h>
#include "cube_math.h"
#include "effects.h"
#include "geometry.h"
#include "settings.h"
#include "leds.h"

// Что режим получает каждый кадр
struct Frame {
    uint32_t now_ms;
    Quat q;             // ориентация куба
    Vec3 up;            // направление «вверх» в координатах куба
    Vec3 lin_acc;       // линейное ускорение без гравитации, g (координаты куба)
    float motion;       // скорость поворота (условные единицы, как раньше)
    bool shake;         // куб трясут
};

// Что режим просит у рендера
struct RenderParams {
    float brightness = BRIGHT_ACTIVE;
    bool ramp = false;  // менять яркость плавно (иначе сразу)
    bool snap = false;  // без плавного перехода цветов
};

class Mode {
public:
    virtual ~Mode() = default;
    virtual const char *name() const = 0;
    virtual Color color() const = 0;    // цвет индикатора при переключении
    virtual void enter(const Frame &f) {}
    virtual void update(const Frame &f, RenderParams &out) = 0;
    // Короткое нажатие. true — режим обработал его сам (иначе следующий режим)
    virtual bool on_button() { return false; }
    // Можно ли в этом режиме уходить в заставку, если куб не трогают (игры — нет)
    virtual bool idle_allowed() const { return false; }
};

// ----------------------------------------------------------------------------
class GravityMode : public Mode {
public:
    const char *name() const override { return "gravity"; }
    Color color() const override { return {0, 255, 151}; }
    void enter(const Frame &f) override;
    void update(const Frame &f, RenderParams &out) override;
    bool idle_allowed() const override { return true; }

private:
    Quat displayed_ = {1, 0, 0, 0};
};

// Тестовая прошивка: заставки по кнопке, по порядку (SCREENSAVER_TEST в config.h)
class ScreensaverTestMode : public Mode {
public:
    const char *name() const override { return "screensaver-test"; }
    Color color() const override { return WHITE; }
    void enter(const Frame &f) override;
    void update(const Frame &f, RenderParams &out) override;
    bool on_button() override;

private:
    IdleEffects fx_;
    int index_ = 0;
    bool restart_ = false;
};

// Кубик (один) и нарды (два кубика: грани 0-2 и 3-5)
class DiceMode : public Mode {
public:
    explicit DiceMode(bool backgammon) : backgammon_(backgammon) {}
    const char *name() const override { return backgammon_ ? "backgammon" : "dice"; }
    Color color() const override { return backgammon_ ? Color{255, 120, 0} : RED; }
    void enter(const Frame &f) override;
    void update(const Frame &f, RenderParams &out) override;

private:
    enum State { DEMO, WAIT, CHAOS, RESULT };
    bool backgammon_;
    State state_ = DEMO;
    uint32_t timer_ms_ = 0;
    uint32_t shake_start_ms_ = 0;
    int demo_digit_ = 1;
    bool demo_blank_ = false;
    int color1_ = 0, color2_ = 0;
};

class YesNoMode : public Mode {
public:
    const char *name() const override { return "yesno"; }
    Color color() const override { return BLUE; }
    void enter(const Frame &f) override;
    void update(const Frame &f, RenderParams &out) override;

private:
    enum State { INTRO, WAIT, THINKING, RESULT };
    State state_ = INTRO;
    uint32_t timer_ms_ = 0;
    uint32_t blink_ms_ = 0;
    bool toggle_ = false;
};

// Змейка: ползёт «под горку» по всем граням, тряска — новая игра
class SnakeMode : public Mode {
public:
    const char *name() const override { return "snake"; }
    Color color() const override { return {0, 220, 0}; }
    void enter(const Frame &f) override;
    void update(const Frame &f, RenderParams &out) override;

private:
    enum State { READY, PLAY, DEAD, SCORE, WAIT };
    State state_ = READY;
    uint32_t timer_ms_ = 0, last_step_ms_ = 0;
    int body_[TOTAL_LEDS];
    int len_ = 0, grow_ = 0, eaten_ = 0, food_ = -1;
    Sticker head_;
    IVec dir_;

    void start(const Frame &f);
    void steer(Vec3 up);
    bool move();            // false — врезались
    bool place_food();      // false — места нет (победа)
    void draw(uint32_t now);
};

// Лампа: поворот вокруг вертикали — цвет, грань сверху — яркость
class LampMode : public Mode {
public:
    const char *name() const override { return "lamp"; }
    Color color() const override { return {255, 150, 60}; }
    void enter(const Frame &f) override;
    void update(const Frame &f, RenderParams &out) override;

private:
    LampSettings lamp_ = {380, 2};
    float hue_ = 380;
    Quat q_prev_ = {1, 0, 0, 0};
    FlipSelector flip_;
    uint32_t level_shown_until_ms_ = 0, changed_ms_ = 0;
    bool dirty_ = false;
};

// Уровень: шарик в самой нижней точке, пузырёк — в самой верхней
class LevelMode : public Mode {
public:
    const char *name() const override { return "level"; }
    Color color() const override { return {0, 255, 255}; }
    void enter(const Frame &f) override;
    void update(const Frame &f, RenderParams &out) override;
    bool idle_allowed() const override { return true; }

private:
    Vec3 down_ = {0, 0, -1};
};

// Веселка: градієнт по всьому кубику; кольори випадково переливаються по колу,
// напрямок градієнта плавно змінюється. Яскравість — переворотом з грані на грань.
class RainbowMode : public Mode {
public:
    const char *name() const override { return "rainbow"; }
    Color color() const override { return {255, 0, 255}; }
    void enter(const Frame &f) override;
    void update(const Frame &f, RenderParams &out) override;

private:
    // Фази (радіани) рівномірних рухів: відтінок, обертання і нахил градієнта, його ширина
    float phase_hue_ = 0, phase_az_ = 0, phase_el_ = 0, phase_spread_ = 0;
    uint32_t last_ms_ = 0;
    uint8_t level_ = 3;
    FlipSelector flip_;
    uint32_t level_shown_until_ms_ = 0, changed_ms_ = 0;
    bool dirty_ = false;
};

// Жидкость: вода держит горизонт и плещется
class LiquidMode : public Mode {
public:
    const char *name() const override { return "liquid"; }
    Color color() const override { return {0, 90, 255}; }
    void enter(const Frame &f) override;
    void update(const Frame &f, RenderParams &out) override;
    bool idle_allowed() const override { return true; }

private:
    Vec3 surface_ = {0, 0, 1};  // нормаль поверхности воды (маятник)
    Vec3 vel_ = {0, 0, 0};
    Vec3 prev_up_ = {0, 0, 1};
    float energy_ = 0;          // волнение: от рывков растёт, само затухает
    uint32_t last_ms_ = 0;
};
