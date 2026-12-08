#pragma once

#include <stdint.h>

namespace sensor_config {
// Same external ENV-III connection as the M5StickSensors project.
constexpr uint8_t envSda = 32;
constexpr uint8_t envScl = 33;
constexpr uint32_t i2cFrequency = 400000;
constexpr uint16_t i2cTimeoutMs = 20;
constexpr uint8_t shtAddress = 0x44;
constexpr uint8_t qmpAddress = 0x70;
constexpr uint32_t sampleIntervalMs = 1000;
// Print every successful telemetry publish; failed publishes are always printed.
constexpr bool logTelemetry = false;
constexpr uint32_t qmpRetryMs = 2000;
constexpr uint8_t qmpReadFailureLimit = 3;
constexpr uint32_t shtConversionMs = 20;
}
