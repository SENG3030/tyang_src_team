#pragma once

#include <stddef.h>
#include <stdint.h>

namespace audio_config {
// Match M5Stick_Mic so its PC receiver can reconstruct these clips unchanged.
constexpr uint32_t sampleRate = 44100;
constexpr size_t blockSamples = 240;
constexpr size_t blockCount = 200;
constexpr size_t capacitySamples = blockSamples * blockCount;
constexpr uint32_t drainTimeoutMs = 2000;
constexpr size_t chunkSamples = 1024;
constexpr size_t headerBytes = 24;
constexpr uint16_t mqttBufferBytes = 2304;
constexpr const char *topicSuffix = "audio";
}
