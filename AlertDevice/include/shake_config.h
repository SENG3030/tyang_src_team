#pragma once

#include <stdint.h>

namespace shake_config {
constexpr uint32_t sampleIntervalMs = 20;
constexpr uint32_t sampleMaxAgeMs = 200;
constexpr uint32_t sampleGapMs = 250;
constexpr float gravityAlpha = 0.1f;
constexpr float triggerG = 1.1f;
constexpr float quietG = 0.35f;
constexpr float reversalCosine = -0.25f;
constexpr uint8_t requiredPeaks = 3;
constexpr uint32_t minPeakIntervalMs = 80;
constexpr uint32_t gestureWindowMs = 700;
constexpr uint32_t quietRearmMs = 400;
constexpr uint32_t cooldownMs = 1000;
constexpr uint32_t beepFrequencyHz = 1800;
constexpr uint32_t beepDurationMs = 250;
constexpr uint8_t beepVolume = 128;
}
