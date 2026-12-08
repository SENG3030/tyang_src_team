#pragma once

// Start one low-priority task with a static stack/control block. Call after
// Serial.begin(). All figures include the monitoring code's own RAM cost.
bool heap_monitor_begin();

// Immediate snapshot for a lifecycle event. Thread-safe heap queries; no
// String or Serial.printf temporary heap allocation is used for formatting.
void heap_monitor_snapshot(const char *event);
