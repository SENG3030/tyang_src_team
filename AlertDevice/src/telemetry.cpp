/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include "telemetry.h"
#include "receiver_config.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {
bool parseValues(const uint8_t *payload, size_t length, float *values, size_t count)
{
    char text[96];
    if (length == 0 || length >= sizeof(text) || memchr(payload, '\0', length))
        return false;
    memcpy(text, payload, length);
    text[length] = '\0';

    const char *next = text;
    for (size_t i = 0; i < count; ++i) {
        char *end = nullptr;
        const float value = strtof(next, &end);
        if (end == next || !std::isfinite(value) || *end != (i + 1 == count ? '\0' : ','))
            return false;
        values[i] = value;
        next = end + 1;
    }
    return true;
}

bool matches(const uint8_t *payload, size_t length, const char *name)
{
    return length == strlen(name) && memcmp(payload, name, length) == 0;
}
}

const char *pageName(Page page)
{
    switch (page) {
    case Page::Qmp: return "qmp";
    case Page::Sht30: return "sht30";
    case Page::Imu: return "imu";
    }
    return "qmp";
}

Page nextPage(Page page)
{
    switch (page) {
    case Page::Qmp: return Page::Sht30;
    case Page::Sht30: return Page::Imu;
    case Page::Imu: return Page::Qmp;
    }
    return Page::Qmp;
}

void selectPage(ReceiverState &state, Page page, const char *source)
{
    state.page = page;
    ++state.revision;
    Serial.printf("PAGE %s %s\n", pageName(page), source);
}

void clearReadings(ReceiverState &state)
{
    for (auto &reading : state.environment) reading.valid = false;
    state.imu.valid = false;
    ++state.revision;
}

bool applyMessage(ReceiverState &state, size_t topic, const uint8_t *payload, size_t length, uint32_t now)
{
    using namespace receiver_config;
    if (topic == DisplayMode) {
        const Page pages[] = {Page::Qmp, Page::Sht30, Page::Imu};
        for (Page page : pages) {
            if (matches(payload, length, pageName(page))) {
                selectPage(state, page, "remote");
                return true;
            }
        }
        return false;
    }

    if (topic == ImuSample) {
        float values[6];
        if (!parseValues(payload, length, values, 6)) return false;
        memcpy(state.imu.values, values, sizeof(values));
        state.imu.updatedAt = now;
        state.imu.valid = true;
    } else if (topic < ImuSample) {
        float value;
        if (!parseValues(payload, length, &value, 1)) return false;
        auto &reading = state.environment[topic];
        reading.value = value;
        reading.updatedAt = now;
        reading.valid = true;
    } else {
        return false;
    }
    ++state.revision;
    return true;
}

ReadingStatus readingStatus(bool valid, uint32_t updatedAt, uint32_t now)
{
    if (!valid) return ReadingStatus::Waiting;
    return now - updatedAt > receiver_config::staleAfterMs ? ReadingStatus::Stale : ReadingStatus::Fresh;
}
