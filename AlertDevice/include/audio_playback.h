#pragma once

#include <stddef.h>
#include <stdint.h>

void audio_receive_meta(const uint8_t *payload, size_t length, uint32_t now);
void audio_receive_bytes(const uint8_t *payload, size_t length, uint32_t now);
void audio_playback_loop(uint32_t now);
void audio_playback_reset();
// Queued readiness feedback; never resets incoming audio or interrupts a clip.
void audio_request_beep();
// Queue the low-high confirmation after metadata and all audio chunks send.
// This uses the existing QoS 0 send result, not a subscriber acknowledgement.
void audio_request_send_success();
