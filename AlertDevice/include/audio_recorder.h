#pragma once

#include <stddef.h>
#include <stdint.h>

// Frozen circular buffer in chronological order. Lengths are PCM samples.
struct RecordedAudio {
    const int16_t *first = nullptr;
    size_t firstSamples = 0;
    const int16_t *second = nullptr;
    size_t secondSamples = 0;
};

bool audio_begin();
void audio_loop();

bool audio_pause(RecordedAudio &clip);
bool audio_resume();

// Only playback needs to stop capture to switch the shared audio hardware.
// Receiving audio never reads or writes the recording buffer.
void audio_suspend_for_playback();
// Drain the short capture queue and preserve completed recording blocks for a beep.
bool audio_suspend_for_feedback();
void audio_resume_after_playback();
