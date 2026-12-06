/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include "display_ui.h"

#include <M5Unified.h>
#include <cstring>

#include "receiver_config.h"
#include "telemetry.h"

namespace {
// Keep RGB565 values typed as uint16_t through the M5GFX calls.
constexpr uint16_t waitingColor = TFT_LIGHTGREY;
constexpr uint32_t redrawIntervalMs = 80;
constexpr uint8_t textSize = 2;
M5Canvas canvas(&M5.Display);
bool canvasReady = false;

void drawText(lgfx::LGFXBase &display, int x, int y, const char *value, uint16_t color,
              bool alignRight = false)
{
    display.setTextSize(textSize);
    display.setTextColor(color);
    display.setTextDatum(alignRight ? top_right : top_left);
    display.drawString(value, x, y);
}

void drawHeader(lgfx::LGFXBase &display, const char *userId, const char *sensor, uint16_t color)
{
    display.setTextSize(textSize);
    const int available = display.width() - 24 - display.textWidth(sensor);
    char visible[sourceUserIdCapacity + 3];
    snprintf(visible, sizeof(visible), "%s", userId[0] ? userId : "--");
    if (display.textWidth(visible) > available) {
        size_t length = strlen(visible);
        do {
            --length;
            while (length && (uint8_t(visible[length]) & 0xc0) == 0x80) --length;
            memcpy(visible + length, "...", 4);
        } while (length && display.textWidth(visible) > available);
    }
    drawText(display, 6, 8, visible, color);
    drawText(display, display.width() - 6, 8, sensor, color, true);
}

uint16_t foregroundColor(bool sendingEnabled)
{
    return sendingEnabled ? TFT_BLACK : TFT_WHITE;
}

uint16_t valueColor(ReadingStatus status, bool sendingEnabled)
{
    switch (status) {
    case ReadingStatus::Fresh: return foregroundColor(sendingEnabled);
    case ReadingStatus::Stale: return sendingEnabled ? TFT_MAROON : TFT_YELLOW;
    case ReadingStatus::Waiting: return sendingEnabled ? uint16_t(TFT_BLACK) : waitingColor;
    }
    return foregroundColor(sendingEnabled);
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
                 const char *unit, uint32_t now, bool sendingEnabled)
{
    const ReadingStatus quality = status(reading, now);
    char value[32] = "--";
    if (reading.valid) snprintf(value, sizeof(value), "%.2f %s", reading.value, unit);
    // Separate label and value rows leave room for full-size text and units.
    drawText(display, 12, y, label, foregroundColor(sendingEnabled));
    drawText(display, display.width() - 12, y + 20, value, valueColor(quality, sendingEnabled), true);
}

void drawImu(lgfx::LGFXBase &display, const ImuReading &imu, uint32_t now, bool sendingEnabled)
{
    const uint16_t color = valueColor(readingStatus(imu.valid, imu.updatedAt, now), sendingEnabled);
    const uint16_t labelColor = foregroundColor(sendingEnabled);
    const int accelRight = display.width() / 2 - 4;
    const int gyroRight = display.width() - 6;
    const int separator = display.width() / 2 + 8;
    // A shared source header stays at the same position as on the other pages.
    // Separate column names and units keep the six readings easy to compare.
    display.drawFastHLine(6, 28, display.width() - 12, labelColor);
    drawText(display, accelRight, 32, "ACCEL", labelColor, true);
    drawText(display, gyroRight, 32, "GYRO", labelColor, true);
    drawText(display, accelRight, 50, "g", labelColor, true);
    drawText(display, gyroRight, 50, "deg/s", labelColor, true);
    display.drawFastHLine(6, 69, display.width() - 12, labelColor);
    display.drawLine(separator, 32, separator, display.height() - 6, labelColor);
    const int firstRow = 74;
    const int rowStep = (display.height() - firstRow - 16 - 4) / 2;
    for (size_t axis = 0; axis < 3; ++axis) {
        const char label[] = {"XYZ"[axis], '\0'};
        char accel[16] = "--";
        char gyro[16] = "--";
        if (imu.valid) {
            snprintf(accel, sizeof(accel), "%.2f", imu.values[axis]);
            snprintf(gyro, sizeof(gyro), "%.2f", imu.values[axis + 3]);
        }
        const int y = firstRow + int(axis) * rowStep;
        drawText(display, 6, y, label, labelColor);
        drawText(display, accelRight, y, accel, color, true);
        drawText(display, gyroRight, y, gyro, color, true);
    }
}

void draw(const ReceiverState &state, bool sendingEnabled, uint32_t now)
{
    using namespace receiver_config;
    lgfx::LGFXBase &display = canvasReady ? static_cast<lgfx::LGFXBase &>(canvas) : M5.Display;
    display.startWrite();
    const uint16_t background = sendingEnabled ? TFT_GREEN : TFT_BLUE;
    display.fillScreen(background);
    const char *sensor = state.page == Page::Imu ? "IMU" : state.page == Page::Qmp ? "QMP" : "SHT30";
    drawHeader(display, state.sourceUsers[size_t(state.page)], sensor, foregroundColor(sendingEnabled));
    if (state.page == Page::Imu) {
        drawImu(display, state.imu, now, sendingEnabled);
    } else {
        const bool qmp = state.page == Page::Qmp;
        const size_t first = qmp ? QmpTemperature : ShtTemperature;
        const int firstRow = 36;
        const int rowStep = (display.height() - firstRow - 8) / 2;
        drawReading(display, state.environment[first], firstRow, "Temperature", "C", now, sendingEnabled);
        drawReading(display, state.environment[first + 1], firstRow + rowStep,
                    qmp ? "Pressure" : "Humidity", qmp ? "Pa" : "% RH", now, sendingEnabled);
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

void refreshDisplay(const ReceiverState &state, bool sendingEnabled, uint32_t now)
{
    static bool initialized = false;
    static Page lastPage = Page::Qmp;
    static bool lastSending = false;
    static uint32_t lastRevision = 0;
    static uint32_t lastDraw = 0;
    static unsigned lastStatus = 0;

    const unsigned quality = visibleStatus(state, now);
    const bool layoutChanged = !initialized || state.page != lastPage || sendingEnabled != lastSending;
    const bool dataChanged = state.revision != lastRevision || quality != lastStatus;
    if (!layoutChanged && (!dataChanged || now - lastDraw < redrawIntervalMs)) return;

    draw(state, sendingEnabled, now);
    initialized = true;
    lastPage = state.page;
    lastSending = sendingEnabled;
    lastRevision = state.revision;
    lastDraw = now;
    lastStatus = quality;
}
