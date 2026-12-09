#pragma once

#include <stdint.h>

void sensor_sender_begin();
// Periodic acquisition, with SHT30 conversion waiting split across loop calls.
void sensor_sender_loop(uint32_t now);
// Controls periodic sensor publishing only. Sampling and MQTT reception remain
// active; manual microphone sending is independent. Enabled at startup.
bool sensor_sender_is_enabled();
void sensor_sender_set_enabled(bool enabled);
