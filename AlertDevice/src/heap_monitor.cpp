/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include "heap_monitor.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdio.h>

#include "heap_monitor_config.h"

namespace {
constexpr uint32_t internalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
// ESP-IDF specifies task stack depth in bytes (StackType_t is uint8_t here).
alignas(16) StackType_t monitorStack[heap_monitor_config::taskStackBytes];
StaticTask_t monitorControl;
TaskHandle_t monitorTask = nullptr;

void monitor(void *)
{
    TickType_t lastWake = xTaskGetTickCount();
    const TickType_t interval = pdMS_TO_TICKS(heap_monitor_config::intervalMs);
    for (;;) {
        vTaskDelayUntil(&lastWake, interval);
        heap_monitor_snapshot("periodic");
    }
}
}

bool heap_monitor_begin()
{
    if (!heap_monitor_config::enabled) return true;
    if (monitorTask) return true;
    Serial.println("[HEAP] All sizes are bytes; int=internal 8-bit RAM");
    Serial.println("[HEAP] min=boot low-water mark; largest=largest single allocatable block");
    monitorTask = xTaskCreateStatic(monitor, "heap_monitor",
                                  heap_monitor_config::taskStackBytes, nullptr,
                                  heap_monitor_config::taskPriority,
                                  monitorStack, &monitorControl);
    if (!monitorTask) Serial.println("[HEAP] ERROR: monitor task could not start");
    return monitorTask != nullptr;
}

void heap_monitor_snapshot(const char *event)
{
    if (!heap_monitor_config::enabled) return;
    multi_heap_info_t internal = {};
    heap_caps_get_info(&internal, internalCaps);

    // A stack buffer plus a single Serial.write avoids Print::printf's malloc
    // for lines longer than 63 characters, which would perturb heap readings.
    char line[320];
    const int length = snprintf(line, sizeof(line),
        "[HEAP] t=%lu event=%.32s int{total=%u used=%u free=%u min=%u largest=%u}\n",
        static_cast<unsigned long>(millis()), event ? event : "manual",
        unsigned(heap_caps_get_total_size(internalCaps)),
        unsigned(internal.total_allocated_bytes), unsigned(internal.total_free_bytes),
        unsigned(internal.minimum_free_bytes), unsigned(internal.largest_free_block));
    if (length > 0) {
        const size_t bytes = min(static_cast<size_t>(length), sizeof(line) - 1);
        Serial.write(reinterpret_cast<const uint8_t *>(line), bytes);
    }
}
