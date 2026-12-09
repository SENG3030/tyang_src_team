#pragma once

#include <stdint.h>

namespace audio_feedback_config {
// A low "doo" followed by a higher "beep", distinct from the shake's single tone.
constexpr uint32_t sendSuccessLowHz = 650;
constexpr uint32_t sendSuccessLowMs = 220;
constexpr uint32_t sendSuccessGapMs = 60;
constexpr uint32_t sendSuccessHighHz = 1300;
constexpr uint32_t sendSuccessHighMs = 140;
constexpr uint8_t sendSuccessVolume = 128;
}
