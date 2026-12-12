#include "imu.h"

#include <string.h>
#include "config.h"
#include "driver/i2c.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "I2Cdev.h"
#include "MPU6050_6Axis_MotionApps20.h"

static const char *TAG = "imu";
static MPU6050 mpu;
static uint16_t packet_size = 42;
static ImuOffsets saved_offsets = {};
static uint8_t misaligned = 0;
static uint32_t resets = 0;

bool imu_hw_init() {
    static bool driver_installed = false;
    if (!driver_installed) {
        i2c_config_t c;
        memset(&c, 0, sizeof(c));
        c.mode = I2C_MODE_MASTER;
        c.sda_io_num = PIN_SDA;
        c.scl_io_num = PIN_SCL;
        c.sda_pullup_en = GPIO_PULLUP_ENABLE;
        c.scl_pullup_en = GPIO_PULLUP_ENABLE;
        c.master.clk_speed = I2C_FREQ_HZ;
        if (i2c_param_config(I2C_NUM_0, &c) != ESP_OK ||
            i2c_driver_install(I2C_NUM_0, c.mode, 0, 0, 0) != ESP_OK) {
            ESP_LOGE(TAG, "не удалось запустить I2C");
            return false;
        }
        driver_installed = true;
    }

    mpu.initialize();
    if (!mpu.testConnection()) {
        ESP_LOGE(TAG, "MPU6050 не отвечает");
        return false;
    }
    return true;
}

bool imu_dmp_start(const ImuOffsets &offsets) {
    uint8_t rc = mpu.dmpInitialize();
    if (rc != 0) {
        ESP_LOGE(TAG, "dmpInitialize вернул %d", rc);
        return false;
    }
    saved_offsets = offsets;
    imu_set_offsets(offsets);
    mpu.setDMPEnabled(true);
    packet_size = mpu.dmpGetFIFOPacketSize();
    mpu.resetFIFO();
    ESP_LOGI(TAG, "DMP запущен, пакет %d байт", packet_size);
    return true;
}

bool imu_read(ImuSample *out) {
    uint8_t fifo[64];
    uint16_t count = mpu.getFIFOCount();
    if (count < packet_size) return false;
    if (count >= 1024) {           // переполнение — данные битые
        ESP_LOGW(TAG, "FIFO переполнен, сброс");
        mpu.resetFIFO();
        resets++;
        return false;
    }
    // Не целое число пакетов: DMP как раз дописывает пакет в конец FIFO.
    // DMP пишет на 200 Гц, мы читаем раз в 10 мс, часы немного расходятся —
    // поэтому раз в несколько секунд чтение несколько кадров подряд попадает
    // на запись. Это нормально: читаем только целые пакеты, недописанный
    // остаётся в FIFO. Настоящий сдвиг потока ловит проверка кватерниона ниже;
    // сброс по невыровненности — только если она держится долго.
    if (count % packet_size) {
        if (++misaligned >= 100) {  // ~1 с подряд — поток действительно сдвинут
            ESP_LOGW(TAG, "FIFO не выровнен (%d байт), сброс", count);
            mpu.resetFIFO();
            misaligned = 0;
            resets++;
            return false;
        }
        count -= count % packet_size;
    } else {
        misaligned = 0;
    }
    while (count >= packet_size) {  // берём самый свежий пакет
        mpu.getFIFOBytes(fifo, packet_size);
        count -= packet_size;
    }

    Quaternion q;
    mpu.dmpGetQuaternion(&q, fifo);
    // Кватернион DMP единичный. Если «длина» далека от 1 — пакет битый (сдвиг потока)
    float n2 = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
    if (n2 < 0.8f || n2 > 1.2f) {
        ESP_LOGW(TAG, "битый пакет (|q|² = %.2f), сброс FIFO", n2);
        mpu.resetFIFO();
        resets++;
        return false;
    }

    VectorInt16 accel, lin;
    VectorFloat gravity;
    mpu.dmpGetAccel(&accel, fifo);
    mpu.dmpGetGravity(&gravity, &q);
    mpu.dmpGetLinearAccel(&lin, &accel, &gravity);

    out->q = {q.w, q.x, q.y, q.z};
    quat_normalize(&out->q);
    // В пакете DMP 1g = 8192
    out->lin_acc = {lin.x / 8192.0f, lin.y / 8192.0f, lin.z / 8192.0f};
    out->lin_acc_g = sqrtf(vec_dot(out->lin_acc, out->lin_acc));
    return true;
}

bool imu_recover() {
    ESP_LOGW(TAG, "датчик молчит — перезапуск DMP");
    if (!imu_hw_init()) return false;
    return imu_dmp_start(saved_offsets);
}

uint32_t imu_reset_count() { return resets; }

void imu_prepare_raw() {
    mpu.setDMPEnabled(false);
    mpu.setFullScaleGyroRange(MPU6050_GYRO_FS_250);
    mpu.setFullScaleAccelRange(MPU6050_ACCEL_FS_2);
    mpu.setDLPFMode(MPU6050_DLPF_BW_42);
    mpu.setRate(4);  // 200 Гц
}

void imu_read_raw(int16_t accel[3], int16_t gyro[3]) {
    mpu.getMotion6(&accel[0], &accel[1], &accel[2], &gyro[0], &gyro[1], &gyro[2]);
}

void imu_get_offsets(ImuOffsets *out) {
    out->accel[0] = mpu.getXAccelOffset();
    out->accel[1] = mpu.getYAccelOffset();
    out->accel[2] = mpu.getZAccelOffset();
    out->gyro[0] = mpu.getXGyroOffset();
    out->gyro[1] = mpu.getYGyroOffset();
    out->gyro[2] = mpu.getZGyroOffset();
}

void imu_set_offsets(const ImuOffsets &o) {
    mpu.setXAccelOffset(o.accel[0]);
    mpu.setYAccelOffset(o.accel[1]);
    mpu.setZAccelOffset(o.accel[2]);
    mpu.setXGyroOffset(o.gyro[0]);
    mpu.setYGyroOffset(o.gyro[1]);
    mpu.setZGyroOffset(o.gyro[2]);
}
