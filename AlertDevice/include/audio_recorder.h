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
