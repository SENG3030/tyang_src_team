#pragma once

#include <Arduino.h>
#include "audio_config.h"

namespace receiver_config {
constexpr uint32_t serialBaud = 115200;
constexpr uint32_t staleAfterMs = 5000;
constexpr uint32_t mqttRetryMs = 5000;
constexpr uint32_t subscriptionRetryMs = 1000;
constexpr uint16_t mqttBufferBytes = 512;

constexpr const char *topics[] = {
    "qmp/temperature",
    "qmp/pressure",
    "sht30/temperature",
    "sht30/humidity",
    "imu/sample",
    "control/display/mode",
    audio_config::metaTopicSuffix,
    audio_config::bytesTopicSuffix,
};
constexpr size_t topicCount = sizeof(topics) / sizeof(topics[0]);

enum Topic : size_t { QmpTemperature, QmpPressure, ShtTemperature, ShtHumidity, ImuSample, DisplayMode, MicMeta, MicBytes };
}
