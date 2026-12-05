/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include "mqtt_audio.h"

#include <Arduino.h>
#include <esp_system.h>
#include <string.h>

#include "audio_config.h"
#include "audio_recorder.h"
#include "heap_monitor.h"
#include "mqtt_receiver.h"

namespace {
void writeU16(uint8_t *out, uint16_t value)
{
    out[0] = value;
    out[1] = value >> 8;
}

void writeU32(uint8_t *out, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) out[i] = value >> (8 * i);
}
}

bool mqtt_publish_audio(const RecordedAudio &clip, uint32_t sampleRate)
{
    using namespace audio_config;
    if (!sampleRate || !clip.first || !clip.firstSamples ||
        clip.firstSamples > capacitySamples ||
        clip.secondSamples > capacitySamples - clip.firstSamples ||
        (clip.secondSamples && !clip.second)) {
        Serial.println("AUDIO ERROR: invalid recording");
        return false;
    }

    mqtt_loop();
    const uint32_t clipId = esp_random();
    heap_monitor_snapshot("audio_send_begin");
    const size_t total = clip.firstSamples + clip.secondSamples;
    char metadata[32];
    const int metadataLength = snprintf(metadata, sizeof(metadata), "numbytes: %u",
                                        unsigned(total * sizeof(int16_t)));
    if (!mqtt_publish_binary(metaTopicSuffix,
                             reinterpret_cast<const uint8_t *>(metadata),
                             static_cast<size_t>(metadataLength))) {
        Serial.println("AUDIO SEND FAILED: microphone metadata");
        heap_monitor_snapshot("audio_send_failed");
        return false;
    }

    static uint8_t packet[headerBytes + chunkSamples * sizeof(int16_t)];
    memcpy(packet, "M5A1", 4);
    writeU32(packet + 4, clipId);
    writeU32(packet + 8, sampleRate);
    writeU32(packet + 12, total);
    packet[22] = channels;
    packet[23] = bitsPerSample;

    // Publish independent chunks to keep the MQTT buffer small without
    // allocating another full-clip copy.
    for (size_t offset = 0; offset < total; offset += chunkSamples) {
        const size_t count = min(chunkSamples, total - offset);
        writeU32(packet + 16, offset);
        writeU16(packet + 20, count);
        const size_t fromFirst = offset < clip.firstSamples
                                    ? min(count, clip.firstSamples - offset) : 0;
        if (fromFirst) {
            memcpy(packet + headerBytes, clip.first + offset,
                   fromFirst * sizeof(int16_t));
        }
        if (count > fromFirst) {
            memcpy(packet + headerBytes + fromFirst * sizeof(int16_t),
                   clip.second + (offset + fromFirst - clip.firstSamples),
                   (count - fromFirst) * sizeof(int16_t));
        }
        if (!mqtt_publish_binary(bytesTopicSuffix, packet,
                                 headerBytes + count * sizeof(int16_t))) {
            Serial.printf("AUDIO SEND FAILED: clip=%08lx sample=%u\n",
                          static_cast<unsigned long>(clipId), unsigned(offset));
            heap_monitor_snapshot("audio_send_failed");
            return false;
        }
        delay(1);
    }
    heap_monitor_snapshot("audio_send_end");
    Serial.printf("Audio sent: clip=%08lx, samples=%u, rate=%lu, chunks=%u\n",
                  static_cast<unsigned long>(clipId), unsigned(total),
                  static_cast<unsigned long>(sampleRate),
                  unsigned((total + chunkSamples - 1) / chunkSamples));
    // QoS 0: successful local writes do not confirm receipt by a subscriber.
    return true;
}
