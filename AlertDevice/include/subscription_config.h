#pragma once

#include <stddef.h>

namespace subscription_config {
// Empty derives the namespace from mqttBase's parent, e.g. SENG3030/Wednesday/.
// This keeps control channels within the broker's permitted topic namespace.
constexpr const char *controlNamespace = "";
// Control panel user whose commands this device accepts.
constexpr const char *controllerId = "tyang2896";
// Target user/device ID. Empty defaults to local_config::mqttUsername.
constexpr const char *deviceId = "";
constexpr size_t maxFilters = 8;
constexpr size_t maxFilterBytes = 192;
}
