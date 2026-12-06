/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include "sensor_sender.h"

#include <M5Unified.h>
#include <QMP6988.h>
#include <Wire.h>
#include <cmath>
#include <stdio.h>

#include "mqtt_receiver.h"
#include "receiver_config.h"
#include "sensor_config.h"

namespace {
QMP6988 qmp;
bool qmpReady = false;
bool shtReady = false;
bool shtPending = false;
uint32_t lastSample = 0;
uint32_t shtStarted = 0;

void publishPayload(size_t topic, const char *payload)
{
    // Keep sampling during a network outage; send fresh readings next cycle.
    if (!mqtt_is_connected()) return;
    const bool sent = mqtt_publish_telemetry(topic, payload);
    Serial.printf("TX %s %s %s\n", receiver_config::topics[topic], payload, sent ? "OK" : "FAILED");
}

void publishScalar(size_t topic, float value)
{
    if (!std::isfinite(value)) return;
    char payload[32];
    const int length = snprintf(payload, sizeof(payload), "%.2f", value);
    if (length > 0 && static_cast<size_t>(length) < sizeof(payload))
        publishPayload(topic, payload);
}

uint8_t shtCrc(const uint8_t *bytes)
{
    uint8_t crc = 0xff;
    for (size_t i = 0; i < 2; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc & 0x80) ? uint8_t((crc << 1) ^ 0x31) : uint8_t(crc << 1);
    }
    return crc;
}

void startShtMeasurement()
{
    // SHT3x-DIS: high-repeatability single shot, no clock stretching (0x2400).
    // Do not call legacy SHT3X::update(), which blocks for about 250 ms.
    const uint8_t command[] = {0x24, 0x00};
    Wire.beginTransmission(sensor_config::shtAddress);
    const size_t written = Wire.write(command, sizeof(command));
    const uint8_t status = Wire.endTransmission();
    if (written != sizeof(command) || status != 0) {
        Serial.println("SENSOR READ FAILED: SHT30 measurement command");
        return;
    }
    shtPending = true;
    shtStarted = millis();
}

void finishShtMeasurement()
{
    shtPending = false;
    constexpr uint8_t length = 6;
    if (Wire.requestFrom(sensor_config::shtAddress, length) != length || Wire.available() < length) {
        Serial.println("SENSOR READ FAILED: SHT30 incomplete response");
        return;
    }
    uint8_t bytes[length];
    for (auto &value : bytes) value = static_cast<uint8_t>(Wire.read());
    if (shtCrc(bytes) != bytes[2] || shtCrc(bytes + 3) != bytes[5]) {
        Serial.println("SENSOR READ FAILED: SHT30 CRC");
        return;
    }
    const uint16_t rawTemperature = (uint16_t(bytes[0]) << 8) | bytes[1];
    const uint16_t rawHumidity = (uint16_t(bytes[3]) << 8) | bytes[4];
    const float temperature = -45.0f + 175.0f * rawTemperature / 65535.0f;
    const float humidity = 100.0f * rawHumidity / 65535.0f;
    publishScalar(receiver_config::ShtTemperature, temperature);
    publishScalar(receiver_config::ShtHumidity, humidity);
}

void sampleQmp()
{
    if (!qmpReady) return;
    // calcPressure() returns zero on an I2C read error. update() in this
    // library returns true unconditionally, so check the actual results.
    const float pressure = qmp.calcPressure();
    if (!std::isfinite(pressure) || pressure <= 0) {
        Serial.println("SENSOR READ FAILED: QMP6988 pressure");
        return;
    }
    const float temperature = qmp.calcTemperature();
    if (!std::isfinite(temperature)) {
        Serial.println("SENSOR READ FAILED: QMP6988 temperature");
        return;
    }
    publishScalar(receiver_config::QmpTemperature, temperature);
    publishScalar(receiver_config::QmpPressure, pressure); // Pa, as expected by the display.
}

void sampleImu()
{
    if (!M5.Imu.isEnabled()) return;
    constexpr unsigned required = m5::IMU_Class::sensor_mask_accel | m5::IMU_Class::sensor_mask_gyro;
    const unsigned updated = M5.Imu.update();
    if ((updated & required) != required) {
        Serial.println("SENSOR READ FAILED: IMU incomplete sample");
        return;
    }
    const auto data = M5.Imu.getImuData();
    const float values[] = {data.accel.x, data.accel.y, data.accel.z,
                            data.gyro.x, data.gyro.y, data.gyro.z};
    for (float value : values) {
        if (!std::isfinite(value)) {
            Serial.println("SENSOR READ FAILED: IMU non-finite sample");
            return;
        }
    }
    char payload[96];
    const int length = snprintf(payload, sizeof(payload), "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f",
                                values[0], values[1], values[2], values[3], values[4], values[5]);
    if (length > 0 && static_cast<size_t>(length) < sizeof(payload))
        publishPayload(receiver_config::ImuSample, payload);
}
}

void sensor_sender_begin()
{
    using namespace sensor_config;
    qmpReady = qmp.begin(&Wire, qmpAddress, envSda, envScl, i2cFrequency);
    Wire.setTimeOut(i2cTimeoutMs);
    Wire.beginTransmission(shtAddress);
    shtReady = Wire.endTransmission() == 0;
    shtPending = false;
    lastSample = millis();
    Serial.printf("SENSORS: SDA=%u SCL=%u QMP6988=%s SHT30=%s IMU=%s interval=%lu ms\n",
                  unsigned(envSda), unsigned(envScl), qmpReady ? "OK" : "UNAVAILABLE",
                  shtReady ? "OK" : "UNAVAILABLE", M5.Imu.isEnabled() ? "OK" : "UNAVAILABLE",
                  static_cast<unsigned long>(sampleIntervalMs));
}

void sensor_sender_loop(uint32_t now)
{
    if (shtPending && now - shtStarted >= sensor_config::shtConversionMs)
        finishShtMeasurement();
    if (now - lastSample < sensor_config::sampleIntervalMs) return;
    lastSample = now;
    sampleQmp();
    sampleImu();
    if (shtReady && !shtPending) startShtMeasurement();
}
