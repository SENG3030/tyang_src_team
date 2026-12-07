#pragma once

#include <Arduino.h>
#include "receiver_config.h"

enum class Page : uint8_t { Qmp, Sht30, Imu };
enum class ReadingStatus : uint8_t { Waiting, Fresh, Stale };
constexpr size_t sourceUserIdCapacity = 193;
// Any topic that fits the shared MQTT packet buffer fits here without truncation.
constexpr size_t displayTopicCapacity = audio_config::mqttBufferBytes > receiver_config::mqttBufferBytes
                                           ? audio_config::mqttBufferBytes : receiver_config::mqttBufferBytes;

struct ScalarReading {
    float value = 0;
    uint32_t updatedAt = 0;
    bool valid = false;
};

struct ImuReading {
    float values[6] = {};
    uint32_t updatedAt = 0;
    bool valid = false;
};

struct ReceiverState {
    Page page = Page::Qmp;
    ScalarReading environment[4];
    ImuReading imu;
    // Independent publisher IDs for QMP, SHT30 and IMU; no heap allocation.
    char sourceUsers[3][sourceUserIdCapacity] = {};
    // Anchor topic for the selected publisher/sensor group (paired scalar fields).
    char displayTopic[displayTopicCapacity] = {};
    bool displayLocked = false;
    uint32_t revision = 0;
};

const char *pageName(Page page);
Page nextPage(Page page);
void selectPage(ReceiverState &state, Page page, const char *source);
void clearReadings(ReceiverState &state);
// Keep the current reading visible; the next valid sensor message acquires the lock.
bool unlockDisplay(ReceiverState &state);
// Valid messages outside the selected publisher/sensor group return true but
// do not mutate visible readings. Audio/control bypass this display-only state.
bool applyMessage(ReceiverState &state, size_t topic, const uint8_t *payload, size_t length, uint32_t now,
                  const char *sourceTopic = nullptr);
ReadingStatus readingStatus(bool valid, uint32_t updatedAt, uint32_t now);
