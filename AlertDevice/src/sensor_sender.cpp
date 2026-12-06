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
#include <esp_system.h>

#include "mqtt_receiver.h"
#include "receiver_config.h"
#include "sensor_config.h"

namespace {
QMP6988 qmp;
bool sendingEnabled = true;
bool qmpReady = false;
bool shtReady = false;
bool shtPending = false;
uint32_t lastSample = 0;
uint32_t shtStarted = 0;
uint32_t lastQmpAttempt = 0;
uint8_t qmpReadFailures = 0;

uint8_t probeAddress(uint8_t address)
{
    Wire.beginTransmission(address);
    return Wire.endTransmission();
}

bool readQmpRegister(uint8_t reg, uint8_t &value)
{
    Wire.beginTransmission(sensor_config::qmpAddress);
    if (Wire.write(&reg, 1) != 1 || Wire.endTransmission() != 0) return false;
    if (Wire.requestFrom(sensor_config::qmpAddress, uint8_t(1)) != 1 || Wire.available() != 1)
        return false;
    value = static_cast<uint8_t>(Wire.read());
    return true;
}

void logQmpDiagnostics(bool driverReady)
{
    using namespace sensor_config;
    // Post-init probes: distinguish them from the driver's initial address probe.
    const uint8_t qmpStatus = probeAddress(qmpAddress);
    const uint8_t shtStatus = probeAddress(shtAddress);
    if (qmpStatus != 0) {
        // Failure-only checks: test address selection and clock sensitivity, then restore the bus.
        const uint8_t alternate = qmpAddress == QMP6988_SLAVE_ADDRESS_L
                                    ? QMP6988_SLAVE_ADDRESS_H : QMP6988_SLAVE_ADDRESS_L;
        const uint8_t alternateStatus = probeAddress(alternate);
        Wire.setClock(100000);
        const uint8_t slowStatus = probeAddress(qmpAddress);
        const uint8_t slowAlternateStatus = probeAddress(alternate);
        Wire.setClock(i2cFrequency);
        const uint8_t fastAgainStatus = probeAddress(qmpAddress);
        Serial.printf("QMP PROBE fast_rc=%u slow100k_rc=%u fast_again_rc=%u alternate=0x%02X alt_fast_rc=%u alt_slow_rc=%u\n",
                      unsigned(qmpStatus), unsigned(slowStatus), unsigned(fastAgainStatus), unsigned(alternate),
                      unsigned(alternateStatus), unsigned(slowAlternateStatus));
    }
    uint8_t chipId = 0, status = 0, control = 0;
    // Try a real register transaction even after an address-only probe failed.
    const bool idRead = readQmpRegister(QMP6988_CHIP_ID_REG, chipId);
    const bool statusRead = idRead && readQmpRegister(QMP6988_DEVICE_STAT_REG, status);
    const bool controlRead = idRead && readQmpRegister(QMP6988_CTRLMEAS_REG, control);
    Serial.printf("QMP DIAG t=%lu reset=%u driver=%u hz=%lu post_qmp_rc=%u post_sht_rc=%u SDA=%d SCL=%d\n",
                  static_cast<unsigned long>(millis()), unsigned(esp_reset_reason()), unsigned(driverReady),
                  static_cast<unsigned long>(i2cFrequency), unsigned(qmpStatus), unsigned(shtStatus),
                  digitalRead(envSda), digitalRead(envScl));
    Serial.printf("QMP REG id_read=%u id=0x%02X expected=0x%02X status_read=%u status=0x%02X ctrl_read=%u ctrl=0x%02X\n",
                  unsigned(idRead), unsigned(chipId), unsigned(QMP6988_CHIP_ID), unsigned(statusRead),
                  unsigned(status), unsigned(controlRead), unsigned(control));
    // begin() only checks address ACK; never accept a different chip or unreadable identity.
    qmpReady = driverReady && idRead && chipId == QMP6988_CHIP_ID;
}

void initializeQmp()
{
    using namespace sensor_config;
    // The legacy driver restarts Wire. Only call while no SHT conversion is pending.
    qmpReady = qmp.begin(&Wire, qmpAddress, envSda, envScl, i2cFrequency);
    Wire.setTimeOut(i2cTimeoutMs);
    logQmpDiagnostics(qmpReady);
    lastQmpAttempt = millis();
    qmpReadFailures = 0;
    Serial.printf("QMP INIT address=0x%02X %s\n", unsigned(qmpAddress),
                  qmpReady ? "OK" : "FAILED; will retry");
}

void qmpReadFailed(const char *field)
{
    ++qmpReadFailures;
    Serial.printf("SENSOR READ FAILED: QMP6988 %s (%u/%u)\n", field,
                  unsigned(qmpReadFailures), unsigned(sensor_config::qmpReadFailureLimit));
    if (qmpReadFailures >= sensor_config::qmpReadFailureLimit) {
        qmpReady = false;
        lastQmpAttempt = millis();
        Serial.println("QMP REINITIALIZE scheduled");
    }
}

void publishPayload(size_t topic, const char *payload)
{
    // Keep sampling during a network outage; send fresh readings next cycle.
    if (!sendingEnabled || !mqtt_is_connected()) return;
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
        qmpReadFailed("pressure");
        return;
    }
    const float temperature = qmp.calcTemperature();
    if (!std::isfinite(temperature)) {
        qmpReadFailed("temperature");
        return;
    }
    qmpReadFailures = 0;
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
    shtPending = false;
    initializeQmp();
    Wire.beginTransmission(shtAddress);
    shtReady = Wire.endTransmission() == 0;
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
    if (!qmpReady && !shtPending && now - lastQmpAttempt >= sensor_config::qmpRetryMs) {
        initializeQmp();
        // Allow a new normal-mode conversion before reading on the next cycle.
    } else {
        sampleQmp();
    }
    sampleImu();
    if (shtReady && !shtPending) startShtMeasurement();
}

bool sensor_sender_is_enabled()
{
    return sendingEnabled;
}

void sensor_sender_set_enabled(bool enabled)
{
    if (sendingEnabled == enabled) return;
    sendingEnabled = enabled;
    Serial.printf("DATA SENDING %s\n", enabled ? "ON" : "OFF");
}
