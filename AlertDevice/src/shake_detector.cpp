/*
 * Team members: Debbie Elibe, Tian Yang, Zhizheng Dong
 */
#include "shake_detector.h"

#include <cmath>
#include "shake_config.h"

void ShakeDetector::reset()
{
    *this = ShakeDetector{};
}

bool ShakeDetector::update(float x, float y, float z, uint32_t now)
{
    using namespace shake_config;
    const float acceleration[] = {x, y, z};
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
        reset();
        return false;
    }
    if (!initialized || now - lastSample > sampleGapMs) {
        for (unsigned i = 0; i < 3; ++i) gravity[i] = acceleration[i];
        initialized = true;
        armed = quiet = false;
        peaks = 0;
    }
    lastSample = now;
    float linear[3], squared = 0;
    for (unsigned i = 0; i < 3; ++i) {
        gravity[i] += gravityAlpha * (acceleration[i] - gravity[i]);
        linear[i] = acceleration[i] - gravity[i];
        squared += linear[i] * linear[i];
    }
    const float magnitude = std::sqrt(squared);
    if (!armed) {
        if (magnitude <= quietG) {
            if (!quiet) { quiet = true; quietSince = now; }
            if (now - quietSince >= quietRearmMs && (!triggered || now - lastTrigger >= cooldownMs)) armed = true;
        } else {
            quiet = false;
        }
        return false;
    }
    if (peaks && now - firstPeak > gestureWindowMs) peaks = 0;
    if (magnitude < triggerG || (peaks && now - lastPeak < minPeakIntervalMs)) return false;
    if (peaks) {
        float dot = 0;
        for (unsigned i = 0; i < 3; ++i) dot += linear[i] * previousPeak[i];
        if (dot > reversalCosine * magnitude * previousMagnitude) return false;
    } else {
        firstPeak = now;
    }
    for (unsigned i = 0; i < 3; ++i) previousPeak[i] = linear[i];
    previousMagnitude = magnitude;
    lastPeak = now;
    if (++peaks < requiredPeaks) return false;
    peaks = 0;
    armed = quiet = false;
    triggered = true;
    lastTrigger = now;
    return true;
}
