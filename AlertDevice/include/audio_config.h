#pragma once

#include <stddef.h>
#include <stdint.h>

namespace audio_config {
// Fixed PCM16 mono format shared by capture, M5A1 publishing and playback.
constexpr uint32_t sampleRate = 16000;
constexpr uint8_t channels = 1;
constexpr uint8_t bitsPerSample = sizeof(int16_t) * 8;
static_assert(channels == 1 && bitsPerSample == 16, "Audio capture/playback requires PCM16 mono");
constexpr uint8_t playbackVolume = 255;
constexpr uint32_t receiveTimeoutMs = 15000;
constexpr size_t blockSamples = 240;
// 24000 PCM16 samples = 48000 bytes = 1.5 seconds at 16 kHz.
constexpr size_t blockCount = 100;
constexpr size_t capacitySamples = blockSamples * blockCount;
// Independent receive/playback limit; allocation uses the actual clip size.
constexpr size_t receiveCapacitySamples = 24000;
constexpr uint32_t drainTimeoutMs = 2000;
constexpr size_t chunkSamples = 1024;
constexpr size_t headerBytes = 24;
constexpr size_t receiveMaxChunks = (receiveCapacitySamples + chunkSamples - 1) / chunkSamples;
constexpr uint16_t mqttBufferBytes = 2304;
constexpr const char *metaTopicSuffix = "mic/meta";
constexpr const char *bytesTopicSuffix = "mic/bytes";
}
