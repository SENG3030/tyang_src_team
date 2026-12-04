#pragma once

#include <stdint.h>

struct RecordedAudio;

bool mqtt_publish_audio(const RecordedAudio &clip, uint32_t sampleRate);
