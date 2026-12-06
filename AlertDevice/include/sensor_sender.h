#pragma once

#include <stdint.h>

void sensor_sender_begin();
// Periodic acquisition, with SHT30 conversion waiting split across loop calls.
void sensor_sender_loop(uint32_t now);
