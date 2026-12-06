#pragma once

#include <stddef.h>

namespace subscription_config {
// Empty derives the namespace from mqttBase's parent, e.g. SENG3030/Wednesday/.
// This keeps control channels within the broker's permitted topic namespace.
constexpr const char *controlNamespace = "";
// Empty IDs default to local_config::mqttUsername. Override either ID here
// when a different controller or device name is needed.
constexpr const char *controllerId = "";
constexpr const char *deviceId = "";
constexpr size_t maxFilters = 8;
constexpr size_t maxFilterBytes = 192;
}
