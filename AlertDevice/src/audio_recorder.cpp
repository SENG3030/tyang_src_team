/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include "audio_recorder.h"

#include <M5Unified.h>
#include <esp_heap_caps.h>

#include "audio_config.h"
#include "heap_monitor.h"

namespace {
int16_t *recording = nullptr;
size_t nextBlock = 0;
size_t validBlocks = 0;
bool micReady = false;
bool pausedForPlayback = false;
}

bool audio_begin()
{
    if (!recording) {
        heap_monitor_snapshot("before_record_buffer_alloc");
        recording = static_cast<int16_t *>(heap_caps_malloc(
            audio_config::capacitySamples * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        heap_monitor_snapshot(recording ? "record_buffer_allocated" : "record_buffer_alloc_failed");
    }
    if (!recording) {
        M5.Mic.end();
        micReady = false;
        Serial.printf("AUDIO ERROR: cannot allocate %u-byte recording buffer\n",
                      unsigned(audio_config::capacitySamples * sizeof(int16_t)));
        return false;
    }
    // Configure only while the asynchronous capture task is stopped.
    M5.Mic.end();
    micReady = false;
    nextBlock = validBlocks = 0;
    auto config = M5.Mic.config();
    config.sample_rate = audio_config::sampleRate;
    M5.Mic.config(config);
    return audio_resume();
}

bool audio_resume()
{
    if (pausedForPlayback) return false;
    if (micReady) return true;
    if (M5.Speaker.isRunning()) M5.Speaker.end();
    micReady = recording && M5.Mic.begin();
    Serial.println(micReady ? "AUDIO REC: recording"
                            : "AUDIO ERROR: microphone start failed");
    heap_monitor_snapshot(micReady ? "recording_started" : "recording_start_failed");
    return micReady;
}

void audio_loop()
{
    // M5Unified has two asynchronous request slots. Do not wait for space in
    // the queue here, so the main loop can keep receiving and displaying data.
    if (!micReady || M5.Mic.isRecording() >= 2) return;
    if (!M5.Mic.record(recording + nextBlock * audio_config::blockSamples,
                       audio_config::blockSamples, audio_config::sampleRate)) {
        M5.Mic.end();
        micReady = false;
        nextBlock = validBlocks = 0;
        Serial.println("AUDIO ERROR: capture failed");
        return;
    }
    if (validBlocks < audio_config::blockCount) ++validBlocks;
    nextBlock = (nextBlock + 1) % audio_config::blockCount;
}

// Waits for outstanding captures, then stops the microphone. The view remains
// valid until recording resumes. A timeout discards the incomplete recording.
bool audio_pause(RecordedAudio &clip)
{
    clip = RecordedAudio{};
    if (!micReady) {
        Serial.println("AUDIO SKIP: microphone not ready");
        return false;
    }
    const uint32_t started = millis();
    while (M5.Mic.isRecording()) {
        if (millis() - started >= audio_config::drainTimeoutMs) {
            M5.Mic.end();
            micReady = false;
            nextBlock = validBlocks = 0;
            Serial.println("AUDIO ERROR: capture timed out; incomplete clip discarded");
            return false;
        }
        delay(1);
    }
    M5.Mic.end();
    micReady = false;

    heap_monitor_snapshot("recording_paused");
    const size_t samples = validBlocks * audio_config::blockSamples;
    if (!samples) {
        Serial.println("AUDIO SKIP: no audio recorded yet");
        return false;
    }
    // Once full, the next block to overwrite is the oldest recorded block.
    const size_t start = validBlocks == audio_config::blockCount
                             ? nextBlock * audio_config::blockSamples : 0;
    clip.first = recording + start;
    clip.firstSamples = min(samples, audio_config::capacitySamples - start);
    clip.second = recording;
    clip.secondSamples = samples - clip.firstSamples;
    return true;
}

void audio_suspend_for_playback()
{
    // The recording buffer stays allocated and belongs only to the recorder.
    // Discard capture counters because end() can stop an unfinished request.
    M5.Mic.end();
    micReady = false;
    nextBlock = validBlocks = 0;
    pausedForPlayback = true;
    heap_monitor_snapshot("recording_paused_for_playback");
}

void audio_resume_after_playback()
{
    pausedForPlayback = false;
    audio_resume();
}

bool audio_suspend_for_feedback()
{
    if (pausedForPlayback) return false;
    if (micReady) {
        RecordedAudio ignored;
        // Unlike PCM playback, a short readiness beep preserves recorded history.
        audio_pause(ignored);
    }
    pausedForPlayback = true;
    return true;
}
