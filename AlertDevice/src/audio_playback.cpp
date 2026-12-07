/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include "audio_playback.h"

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "audio_config.h"
#include "audio_recorder.h"
#include "heap_monitor.h"
#include "shake_config.h"

namespace {
enum class Phase { Idle, Receiving, Ready, Playing };

struct ReceiveState {
    Phase phase = Phase::Idle;
    int16_t *buffer = nullptr;
    uint32_t id = 0;
    uint32_t rate = 0;
    size_t samples = 0;
    size_t chunks = 0;
    bool seen[audio_config::receiveMaxChunks] = {};
    uint32_t lastPacket = 0;
    uint32_t playbackStarted = 0;
} incoming;

size_t expectedBytes = 0;
uint32_t metadataAt = 0;
bool haveLastClip = false;
uint32_t lastClipId = 0;
uint32_t lastClipAt = 0;
uint8_t pendingBeeps = 0;
bool beepPlaying = false;
uint32_t beepStarted = 0;
uint8_t previousVolume = 0;

uint16_t readU16(const uint8_t *data)
{
    return uint16_t(data[0]) | (uint16_t(data[1]) << 8);
}

uint32_t readU32(const uint8_t *data)
{
    return uint32_t(data[0]) | (uint32_t(data[1]) << 8) |
           (uint32_t(data[2]) << 16) | (uint32_t(data[3]) << 24);
}

void rememberClip(uint32_t id)
{
    haveLastClip = true;
    lastClipId = id;
    lastClipAt = millis();
}

void finish()
{
    const bool wasPlaying = incoming.phase == Phase::Playing;
    if (incoming.phase != Phase::Idle) rememberClip(incoming.id);
    // The speaker reads this buffer asynchronously: stop it before freeing PCM.
    if (wasPlaying && M5.Speaker.isRunning()) {
        M5.Speaker.end();
        heap_monitor_snapshot("speaker_stopped");
    }
    if (incoming.buffer) {
        heap_caps_free(incoming.buffer);
        heap_monitor_snapshot("rx_buffer_freed");
    }
    incoming = ReceiveState{};
    expectedBytes = 0;
    // Receive cancellation must not restart a frozen outgoing recording.
    if (wasPlaying) audio_resume_after_playback();
}

int16_t *allocateReceiveBuffer(size_t samples)
{
    constexpr uint32_t internalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    const size_t bytes = samples * sizeof(int16_t);
    heap_monitor_snapshot("before_rx_buffer_alloc");
    int16_t *buffer = static_cast<int16_t *>(heap_caps_malloc(bytes, internalCaps));
    if (!buffer) {
        Serial.printf("AUDIO RX ALLOC FAILED: need=%u internal_free=%u internal_largest=%u bytes\n",
                      unsigned(bytes), unsigned(heap_caps_get_free_size(internalCaps)),
                      unsigned(heap_caps_get_largest_free_block(internalCaps)));
        heap_monitor_snapshot("rx_buffer_alloc_failed");
        return nullptr;
    }
    Serial.printf("AUDIO RX BUFFER: %u bytes in internal RAM\n", unsigned(bytes));
    heap_monitor_snapshot("rx_buffer_allocated");
    return buffer;
}

void finishBeep()
{
    if (M5.Speaker.isRunning()) M5.Speaker.end();
    M5.Speaker.setVolume(previousVolume);
    beepPlaying = false;
    audio_resume_after_playback();
    Serial.println("SHAKE BEEP DONE");
}

void startBeep()
{
    if (!audio_suspend_for_feedback()) return;
    --pendingBeeps;
    previousVolume = M5.Speaker.getVolume();
    M5.Speaker.setVolume(shake_config::beepVolume);
    beepStarted = millis();
    beepPlaying = true;
    if (!M5.Speaker.isEnabled() || !M5.Speaker.begin() ||
        !M5.Speaker.tone(shake_config::beepFrequencyHz, shake_config::beepDurationMs, 0, false)) {
        Serial.println("SHAKE BEEP ERROR: speaker start failed");
        finishBeep();
        return;
    }
    Serial.println("SHAKE BEEP START");
}
}

void audio_receive_meta(const uint8_t *payload, size_t length, uint32_t now)
{
    if (incoming.phase != Phase::Idle) return;
    expectedBytes = 0;
    constexpr char prefix[] = "numbytes: ";
    constexpr size_t prefixLength = sizeof(prefix) - 1;
    if (!payload || length <= prefixLength || length > prefixLength + 6 ||
        memcmp(payload, prefix, prefixLength)) {
        Serial.println("AUDIO RX REJECT: invalid metadata");
        return;
    }
    size_t bytes = 0;
    for (size_t i = prefixLength; i < length; ++i) {
        if (payload[i] < '0' || payload[i] > '9') {
            Serial.println("AUDIO RX REJECT: invalid byte count");
            return;
        }
        bytes = bytes * 10 + payload[i] - '0';
    }
    if (!bytes || bytes > audio_config::receiveCapacitySamples * sizeof(int16_t) || bytes % 2) {
        Serial.println("AUDIO RX REJECT: unsupported clip size");
        return;
    }
    expectedBytes = bytes;
    metadataAt = now;
    Serial.printf("AUDIO RX META: numbytes: %u\n", unsigned(bytes));
}

void audio_receive_bytes(const uint8_t *payload, size_t length, uint32_t now)
{
    using namespace audio_config;
    if (incoming.phase == Phase::Ready || incoming.phase == Phase::Playing) return;
    if (!payload || length < headerBytes || memcmp(payload, "M5A1", 4) ||
        payload[22] != channels || payload[23] != bitsPerSample) {
        Serial.println("AUDIO RX REJECT: expected M5A1 PCM16 mono");
        return;
    }
    const uint32_t id = readU32(payload + 4);
    const uint32_t rate = readU32(payload + 8);
    const size_t samples = readU32(payload + 12);
    const size_t offset = readU32(payload + 16);
    const size_t count = readU16(payload + 20);
    if (rate < 8000 || rate > 48000 || !samples || samples > receiveCapacitySamples ||
        offset >= samples || offset % chunkSamples ||
        count != min(chunkSamples, samples - offset) ||
        length != headerBytes + count * sizeof(int16_t)) {
        Serial.println("AUDIO RX REJECT: invalid audio chunk");
        return;
    }
    if (incoming.phase == Phase::Receiving && id != incoming.id) return;
    if (incoming.phase == Phase::Idle) {
        if (haveLastClip && id == lastClipId && now - lastClipAt < receiveTimeoutMs) return;
        if (expectedBytes && now - metadataAt < receiveTimeoutMs &&
            samples * sizeof(int16_t) != expectedBytes) {
            expectedBytes = 0;
            Serial.println("AUDIO RX REJECT: metadata/header size mismatch");
            return;
        }
        incoming.buffer = allocateReceiveBuffer(samples);
        expectedBytes = 0;
        if (!incoming.buffer) {
            // Drop the rest of this clip without repeatedly attempting malloc.
            rememberClip(id);
            return;
        }
        incoming.phase = Phase::Receiving;
        incoming.id = id;
        incoming.rate = rate;
        incoming.samples = samples;
        Serial.printf("AUDIO RX START: clip=%08lx samples=%u rate=%lu\n",
                      static_cast<unsigned long>(id), unsigned(samples),
                      static_cast<unsigned long>(rate));
        heap_monitor_snapshot("audio_rx_begin");
    }
    if (incoming.rate != rate || incoming.samples != samples) {
        Serial.println("AUDIO RX REJECT: inconsistent clip header");
        finish();
        return;
    }
    const size_t chunk = offset / chunkSamples;
    const uint8_t *pcm = payload + headerBytes;
    int16_t *destination = incoming.buffer + offset;
    if (incoming.seen[chunk]) {
        if (memcmp(destination, pcm, count * sizeof(int16_t))) {
            Serial.println("AUDIO RX REJECT: conflicting duplicate chunk");
            finish();
        }
        return;
    }
    memcpy(destination, pcm, count * sizeof(int16_t));
    incoming.seen[chunk] = true;
    ++incoming.chunks;
    incoming.lastPacket = now;
    if (incoming.chunks == (samples + chunkSamples - 1) / chunkSamples) {
        incoming.phase = Phase::Ready;
        Serial.printf("AUDIO RX COMPLETE: samples=%u chunks=%u\n",
                      unsigned(samples), unsigned(incoming.chunks));
        heap_monitor_snapshot("audio_rx_complete");
    }
}

void audio_playback_reset()
{
    finish();
}

void audio_playback_loop(uint32_t now)
{
    if (beepPlaying) {
        if (!M5.Speaker.isPlaying() || now - beepStarted >= shake_config::beepDurationMs + 1000) finishBeep();
        else return;
    }
    if (incoming.phase == Phase::Receiving) {
        if (now - incoming.lastPacket >= audio_config::receiveTimeoutMs) {
            Serial.println("AUDIO RX TIMEOUT: incomplete clip discarded");
            finish();
        }
    } else if (incoming.phase == Phase::Ready) {
        // Reception leaves recording running. Only hardware playback pauses it.
        audio_suspend_for_playback();
        incoming.phase = Phase::Playing;
        incoming.playbackStarted = millis();
        M5.Speaker.setVolume(audio_config::playbackVolume);
        heap_monitor_snapshot("before_speaker_start");
        const bool started = M5.Speaker.isEnabled() && M5.Speaker.begin() &&
            M5.Speaker.playRaw(incoming.buffer, incoming.samples, incoming.rate, false, 1, 0);
        if (!started) {
            Serial.println("AUDIO PLAY ERROR: speaker start failed");
            heap_monitor_snapshot("speaker_start_failed");
            finish();
            return;
        }
        Serial.printf("AUDIO PLAY: samples=%u rate=%lu\n", unsigned(incoming.samples),
                      static_cast<unsigned long>(incoming.rate));
        heap_monitor_snapshot("playback_started");
    } else if (incoming.phase == Phase::Playing) {
        const uint32_t limit = uint32_t(incoming.samples * 1000 / incoming.rate) + 3000;
        if (!M5.Speaker.isPlaying()) {
            Serial.println("AUDIO PLAY DONE");
            finish();
        } else if (now - incoming.playbackStarted >= limit) {
            Serial.println("AUDIO PLAY ERROR: playback timed out");
            finish();
        }
    }
    // Metadata, receiving bytes and PCM playback all take priority over feedback.
    // A shake never cancels an incoming clip to make room for the readiness beep.
    const bool metadataPending = expectedBytes && now - metadataAt < audio_config::receiveTimeoutMs;
    if (pendingBeeps && !beepPlaying && incoming.phase == Phase::Idle && !metadataPending)
        startBeep();
}

void audio_request_beep()
{
    if (pendingBeeps != UINT8_MAX) ++pendingBeeps;
    Serial.println("SHAKE BEEP QUEUED");
}
