#pragma once

#include <stdint.h>

namespace heap_monitor_config {
constexpr bool enabled = false;
constexpr uint32_t intervalMs = 1000;
constexpr uint32_t taskStackBytes = 4096;
constexpr unsigned taskPriority = 1;
static_assert(intervalMs >= 10, "Heap monitoring interval must be at least 10 ms");
}
