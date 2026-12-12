#pragma once
// ============================================================================
//  Все настройки куба в одном месте
// ============================================================================
#include "driver/gpio.h"
#include "tunables.h"     // параметри, що змінюються з веб-інтерфейсу (значення — там)

// ---------------------------------------------------------------- Железо ----
#define LED_GPIO                8
#define LEDS_PER_FACE           9
#define FACES_COUNT             6
#define TOTAL_LEDS              (LEDS_PER_FACE * FACES_COUNT)

#define KUBE_POWER_PIN          GPIO_NUM_7      // удержание питания
#define BUTTON_PIN              GPIO_NUM_4      // активный уровень — высокий
#define PIN_SDA                 GPIO_NUM_5
#define PIN_SCL                 GPIO_NUM_6
#define I2C_FREQ_HZ             400000

// ---------------------------------------------------------------- Кнопка ----
#define BUTTON_POLL_MS          20
#define BUTTON_DEBOUNCE_MS      50
#define BUTTON_STUCK_MS         6000            // кнопка «нажата» дольше — линия залипла, игнорируем
#define LONG_PRESS_MS           1500            // удержание = выключение
#define CALIB_HOLD_MS           4000            // удержание при включении = калибровка

// --------------------------------------------------------------- Яркость ----
// 0-255, линейный множитель поверх гамма-корректированного цвета
#define BRIGHT_ACTIVE           (tun.bright_active)
#define BRIGHT_IDLE             10
#define BRIGHT_IDLE_AMBIENT     25              // заставки с плавными переходами: огонь, сияние, звёзды...
#define BRIGHT_DICE             120
#define BRIGHT_SERVICE          40              // калибровка / ошибки
#define BRIGHT_RAMP_STEP        (tun.bright_ramp)       // скорость смены яркости за кадр

#define LED_GAMMA               2.2f            // 1.0 = без гамма-коррекции
#define LED_SMOOTHING           (tun.led_smoothing)     // плавность смены цвета за кадр

// ---------------------------------------------------------------- Тайминги ---
// Режим «Веселка»
// Значення за замовчуванням і межі — у tunables.h
#define RAINBOW_CYCLE_MS        (tun.rb_cycle_s * 1000.0f)   // повне коло кольорів
#define RAINBOW_ROTATE_MS       (tun.rb_rotate_s * 1000.0f)  // оберт градієнта навколо кубика
#define RAINBOW_TILT_MS         (tun.rb_tilt_s * 1000.0f)    // період гойдання нахилу
#define RAINBOW_SPREAD_MS       (tun.rb_breath_s * 1000.0f)  // період «дихання» ширини
#define RAINBOW_SPREAD          (tun.rb_spread)
#define RAINBOW_SPREAD_SWING    (tun.rb_swing)
#define FRAME_DELAY_MS          10
#define SETTINGS_SAVE_DELAY_MS  3000            // запись режима в NVS после последнего переключения

// ------------------------------------------------------------- Гравитация ---
#define IDLE_TIMEOUT_MS         10000
#define IDLE_CHANGE_INTERVAL_MS (2 * 60 * 1000)
#define MOVE_THRESHOLD          4               // скорость поворота «двигают» (несколько кадров подряд)
#define IDLE_TILT_COS           0.9986f         // наклон больше ~3° от положения покоя — куб тронули
#define IDLE_LINACC_G           0.15f           // толчок, g (несколько кадров подряд)
#define IDLE_MOVE_FRAMES        3               // сколько кадров подряд, чтобы не будили одиночные выбросы
#define IMU_SILENCE_MS          1000            // датчик молчит дольше — перезапуск DMP
#define INERTIA_FACTOR          (tun.grav_inertia)
#define GRAVITY_DEADZONE_DEG    (tun.grav_deadzone)

// -------------------------------------------------------------- Заставки ----
#define SCRAMBLE_SPEED_MS       400
#define MATRIX_SPEED_MS         120
#define SPARKLE_SPEED_MS        50
#define BREATH_PERIOD_MS        4000            // один вдох-выдох

// ------------------------------------------------------- Кубик / Да-Нет -----
#define SHAKE_THRESHOLD         (tun.shake_thr)         // по скорости вращения
#define SHAKE_LINACC_G          (tun.shake_g)           // по линейному ускорению, g
#define SHAKE_LINACC_HITS       3               // сколько кадров подряд (примерно) выше порога

#define DICE_CHAOS_TIME_MS      2000
#define DICE_DEMO_ON_MS         250
#define DICE_DEMO_OFF_MS        150
#define DICE_CHAOS_SPEED_MS     80

#define YESNO_INTRO_TIME_MS     (tun.yn_intro_s * 1000.0f)
#define YESNO_THINK_TIME_MS     (tun.yn_think_s * 1000.0f)
#define YESNO_THINK_BLINK_MS    50

// ------------------------------------------------------------- Калибровка ---
#define CALIB_STILL_TIME_MS     1500            // сколько куб должен лежать неподвижно
#define CALIB_STILL_GYRO_RAW    300             // размах гироскопа (±250°/с шкала), ~2.3°/с
#define CALIB_STILL_ACCEL_RAW   800             // размах акселерометра (±2g шкала), ~0.05g
#define CALIB_SAMPLES           200
#define CALIB_SETTLE_MS         100             // пауза после записи офсетов перед замером
#define CALIB_ITERATIONS        8

// ------------------------------------------------------- Раскладка граней ---
// 1 = внутри грани строки идут «змейкой» (0 1 2 / 5 4 3 / 6 7 8)
#define LED_SERPENTINE          1
// Тестовая прошивка поиска светодиодов: 1 = вместо режимов светодиоды загораются
// по одному, отмечать их на развёртке программой tools/led_mapper.py
#define LED_MAP_TEST            0
#define LED_MAP_STEP_MS         1000            // пауза автоперебора
// Тестовая прошивка заставок: 1 = куб показывает только заставки,
// короткое нажатие кнопки — следующая (по порядку, без ожидания)
#define SCREENSAVER_TEST        0

// ------------------------------------------------------- Грани и змейка ---
#define FACE_UP_COS             0.80f           // грань «сверху», если отклонение < ~37°
// Яскравість переворотом (лампа, веселка). Кубик стоїть на підставці на куті —
// тоді жодна грань не дивиться вгору, і яскравість не змінюється.
#define FLIP_FACE_COS           0.90f           // грань «явно зверху», якщо відхилення < ~25°
#define FLIP_STABLE_MS          (tun.flip_stable_ms)    // скільки грань має втриматись зверху
#define FLIP_WINDOW_MS          (tun.flip_window_ms)    // переворот: нова грань має стати зверху не пізніше, ніж через стільки
#define FACE_STABLE_MS          300             // сколько грань должна быть сверху

#define SNAKE_START_MS          450             // шаг змейки в начале
#define SNAKE_MIN_MS            180             // самый быстрый шаг
#define SNAKE_SPEEDUP_MS        15              // ускорение за каждую еду
#define SNAKE_TILT              0.35f           // наклон для поворота (~20°)

// ----------------------------------------------------------------- Лампа ----
// Яскравість рівнів лампи й веселки — lamp_level(0..5) у tunables.h
#define LAMP_HUE_DEADBAND       0.004f          // рад/кадр: медленный дрейф гироскопа не меняет цвет

#define STILL_LINACC_G          0.10f           // ниже — куб считается неподвижным

// ------------------------------------------------------------------ Wi‑Fi ----
// Потрійне натискання кнопки вмикає/вимикає Wi‑Fi. Кубик створює свою мережу,
// сторінка налаштувань — http://192.168.4.1 (телефон зазвичай відкриває її сам)
#define WIFI_AP_SSID_PREFIX     "CubeArt-"      // + 4 символи MAC
// Пароль мережі — у main/secrets.h (не потрапляє в git). Якщо файлу немає,
// збірка створює його з прикладу secrets.example.h; змініть пароль у secrets.h.
#include "secrets.h"
#define WIFI_TX_POWER           34              // ×0.25 дБм = 8.5 дБм: на ESP32-C3 Super Mini так стабільніше
#define TRIPLE_CLICK_MS         1200            // три короткі натискання за цей час
