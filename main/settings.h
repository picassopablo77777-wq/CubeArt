#pragma once
#include <stdint.h>

// Офсеты MPU6050 в формате регистров
struct ImuOffsets {
    int16_t accel[3];
    int16_t gyro[3];
};

void settings_init();

bool settings_load_mode(uint8_t *mode);
void settings_save_mode(uint8_t mode);

struct LampSettings {
    uint16_t hue;       // 0..419: 0..359 — цвет, 360..419 — тёплый белый
    uint8_t level;      // 0..5
};
bool settings_load_lamp(LampSettings *out);
void settings_save_lamp(const LampSettings &lamp);

bool settings_load_rainbow_level(uint8_t *level);
void settings_save_rainbow_level(uint8_t level);

bool settings_load_imu_offsets(ImuOffsets *out);
void settings_save_imu_offsets(const ImuOffsets &offsets);
