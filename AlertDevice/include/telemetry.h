#pragma once

#include <Arduino.h>

enum class Page : uint8_t { Qmp, Sht30, Imu };
enum class ReadingStatus : uint8_t { Waiting, Fresh, Stale };
constexpr size_t sourceUserIdCapacity = 193;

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
    uint32_t revision = 0;
};

const char *pageName(Page page);
Page nextPage(Page page);
void selectPage(ReceiverState &state, Page page, const char *source);
void clearReadings(ReceiverState &state);
bool applyMessage(ReceiverState &state, size_t topic, const uint8_t *payload, size_t length, uint32_t now,
                  const char *sourceTopic = nullptr);
ReadingStatus readingStatus(bool valid, uint32_t updatedAt, uint32_t now);
