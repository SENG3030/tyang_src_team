#pragma once

#include <stdint.h>

// Pure motion detector: several opposite acceleration peaks form one gesture.
// A fresh quiet interval is required before another gesture can trigger.
class ShakeDetector {
public:
    bool update(float x, float y, float z, uint32_t now);
    void reset();

private:
    float gravity[3] = {};
    float previousPeak[3] = {};
    float previousMagnitude = 0;
    uint32_t lastSample = 0, firstPeak = 0, lastPeak = 0, quietSince = 0, lastTrigger = 0;
    uint8_t peaks = 0;
    bool initialized = false, armed = false, quiet = false, triggered = false;
};
