#pragma once

#include <stdint.h>

struct ReceiverState;

void setupDisplay();
void refreshDisplay(const ReceiverState &state, bool sendingEnabled, uint32_t now);
