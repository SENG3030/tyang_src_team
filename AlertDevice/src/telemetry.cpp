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

void updateSourceUser(ReceiverState &state, size_t topic, const char *sourceTopic)
{
    if (!sourceTopic) return;
    const size_t page = topic == receiver_config::ImuSample ? size_t(Page::Imu)
                        : topic < receiver_config::ShtTemperature ? size_t(Page::Qmp) : size_t(Page::Sht30);
    const char *start = nullptr;
    const char *end = nullptr;
    constexpr char prefix[] = "SENG3030/";
    if (strncmp(sourceTopic, prefix, sizeof(prefix) - 1) == 0) {
        // SENG3030/<day>/<publisher userId>/...; retain the publisher even
        // when a test or another namespace level is inserted before the sensor.
        const char *day = sourceTopic + sizeof(prefix) - 1;
        const char *separator = strchr(day, '/');
        if (separator && separator != day) {
            start = separator + 1;
            end = strchr(start, '/');
        }
    } else {
        // Also support <publisher>/qmp/temperature and similar short topics.
        const size_t length = strlen(sourceTopic);
        const size_t suffixLength = strlen(receiver_config::topics[topic]);
        if (length > suffixLength && sourceTopic[length - suffixLength - 1] == '/') {
            end = sourceTopic + length - suffixLength - 1;
            start = end;
            while (start != sourceTopic && start[-1] != '/') --start;
        }
    }
    char user[sourceUserIdCapacity] = {};
    if (start && end && end > start) {
        size_t length = size_t(end - start);
        if (length >= sizeof(user)) length = sizeof(user) - 1;
        // Keep a truncated UTF-8 ID well-formed.
        while (length && start + length < end && (uint8_t(start[length]) & 0xc0) == 0x80) --length;
        memcpy(user, start, length);
    }
    if (strcmp(state.sourceUsers[page], user) == 0) return;
    memcpy(state.sourceUsers[page], user, sizeof(user));
    // Never label the previous publisher's other reading as this publisher's.
    if (page == size_t(Page::Imu)) state.imu.valid = false;
    else {
        const size_t first = page == size_t(Page::Qmp) ? receiver_config::QmpTemperature : receiver_config::ShtTemperature;
        state.environment[first].valid = false;
        state.environment[first + 1].valid = false;
    }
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
    memset(state.sourceUsers, 0, sizeof(state.sourceUsers));
    ++state.revision;
}

bool applyMessage(ReceiverState &state, size_t topic, const uint8_t *payload, size_t length, uint32_t now,
                  const char *sourceTopic)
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
        updateSourceUser(state, topic, sourceTopic);
        memcpy(state.imu.values, values, sizeof(values));
        state.imu.updatedAt = now;
        state.imu.valid = true;
    } else if (topic < ImuSample) {
        float value;
        if (!parseValues(payload, length, &value, 1)) return false;
        updateSourceUser(state, topic, sourceTopic);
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
