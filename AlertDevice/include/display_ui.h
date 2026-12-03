#pragma once

#include <stdint.h>

struct ReceiverState;

void setupDisplay();
void refreshDisplay(const ReceiverState &state, bool receiving, uint32_t now);
