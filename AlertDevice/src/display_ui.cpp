/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include "display_ui.h"

#include <M5Unified.h>

#include "receiver_config.h"
#include "telemetry.h"

namespace {
// Keep RGB565 values typed as uint16_t through the M5GFX calls.
constexpr uint16_t waitingColor = TFT_LIGHTGREY;
constexpr uint16_t labelColor = TFT_WHITE;
constexpr uint16_t backgroundColor = TFT_BLACK;
constexpr uint32_t redrawIntervalMs = 80;
M5Canvas canvas(&M5.Display);
bool canvasReady = false;

void drawText(lgfx::LGFXBase &display, int x, int y, const char *value, uint16_t color,
              uint8_t size = 1, bool alignRight = false)
{
    display.setTextSize(size);
    display.setTextColor(color);
    display.setTextDatum(alignRight ? top_right : top_left);
    display.drawString(value, x, y);
}

uint16_t valueColor(ReadingStatus status)
{
    switch (status) {
    case ReadingStatus::Fresh: return TFT_GREEN;
    case ReadingStatus::Stale: return TFT_RED;
    case ReadingStatus::Waiting: return waitingColor;
    }
    return waitingColor;
}

ReadingStatus status(const ScalarReading &value, uint32_t now)
{
    return readingStatus(value.valid, value.updatedAt, now);
}

unsigned visibleStatus(const ReceiverState &state, uint32_t now)
{
    using namespace receiver_config;
    if (state.page == Page::Imu)
        return unsigned(readingStatus(state.imu.valid, state.imu.updatedAt, now));
    const size_t first = state.page == Page::Qmp ? QmpTemperature : ShtTemperature;
    return unsigned(status(state.environment[first], now)) * 3 + unsigned(status(state.environment[first + 1], now));
}

void drawReading(lgfx::LGFXBase &display, const ScalarReading &reading, int y, const char *label,
                 const char *unit, uint32_t now)
{
    const ReadingStatus quality = status(reading, now);
    char value[32] = "--";
    if (reading.valid) snprintf(value, sizeof(value), "%.2f %s", reading.value, unit);
    drawText(display, 12, y + 4, label, labelColor);
    drawText(display, display.width() - 12, y, value, valueColor(quality), 2, true);
}

void drawImu(lgfx::LGFXBase &display, const ImuReading &imu, uint32_t now)
{
    const uint16_t color = valueColor(readingStatus(imu.valid, imu.updatedAt, now));
    const int middle = display.width() / 2;
    drawText(display, 12, 12, "ACCEL (g)", labelColor);
    drawText(display, middle + 12, 12, "GYRO (deg/s)", labelColor);
    for (size_t axis = 0; axis < 3; ++axis) {
        const char label[] = {"XYZ"[axis], '\0'};
        char accel[16] = "--";
        char gyro[16] = "--";
        if (imu.valid) {
            snprintf(accel, sizeof(accel), "%.2f", imu.values[axis]);
            snprintf(gyro, sizeof(gyro), "%.2f", imu.values[axis + 3]);
        }
        const int y = 38 + int(axis) * 29;
        drawText(display, 8, y + 4, label, labelColor);
        drawText(display, middle - 8, y, accel, color, 2, true);
        drawText(display, middle + 8, y + 4, label, labelColor);
        drawText(display, display.width() - 8, y, gyro, color, 2, true);
    }
}

void draw(const ReceiverState &state, bool receiving, uint32_t now)
{
    using namespace receiver_config;
    lgfx::LGFXBase &display = canvasReady ? static_cast<lgfx::LGFXBase &>(canvas) : M5.Display;
    display.startWrite();
    display.fillScreen(backgroundColor);
    if (!receiving) {
        drawText(display, 12, 55, "DATA PAUSED", labelColor, 2);
    } else if (state.page == Page::Imu) {
        drawImu(display, state.imu, now);
    } else {
        const bool qmp = state.page == Page::Qmp;
        const size_t first = qmp ? QmpTemperature : ShtTemperature;
        drawText(display, 12, 13, qmp ? "QMP" : "SHT30", labelColor, 2);
        drawReading(display, state.environment[first], 50, "Temperature", "C", now);
        drawReading(display, state.environment[first + 1], 91,
                    qmp ? "Pressure" : "Humidity", qmp ? "Pa" : "% RH", now);
    }
    display.endWrite();
    if (canvasReady) canvas.pushSprite(0, 0);
}
}

void setupDisplay()
{
    M5.Display.setRotation(1);
    canvasReady = false;
    // canvas.setColorDepth(16);
    // canvasReady = canvas.createSprite(M5.Display.width(), M5.Display.height()) != nullptr;
}

void refreshDisplay(const ReceiverState &state, bool receiving, uint32_t now)
{
    static bool initialized = false;
    static Page lastPage = Page::Qmp;
    static bool lastReceiving = false;
    static uint32_t lastRevision = 0;
    static uint32_t lastDraw = 0;
    static unsigned lastStatus = 0;

    const unsigned quality = receiving ? visibleStatus(state, now) : 0;
    const bool layoutChanged = !initialized || state.page != lastPage || receiving != lastReceiving;
    const bool dataChanged = receiving && (state.revision != lastRevision || quality != lastStatus);
    if (!layoutChanged && (!dataChanged || now - lastDraw < redrawIntervalMs)) return;

    draw(state, receiving, now);
    initialized = true;
    lastPage = state.page;
    lastReceiving = receiving;
    lastRevision = state.revision;
    lastDraw = now;
    lastStatus = quality;
}
