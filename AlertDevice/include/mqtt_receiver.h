#pragma once

#include <Arduino.h>

struct ReceiverState;

void mqtt_bind_receiver(ReceiverState &state);
void setup_wifi(void);
void connectToMQTTBroker(void);
void mqttCallback(char *topic, byte *payload, unsigned int length);
void setup_mqtt(void);
void mqtt_loop(void);
bool mqtt_is_receiving();
void mqtt_set_receiving(bool enabled);
bool mqtt_is_connected();
// Only sensor indices QmpTemperature through ImuSample are accepted. Topics
// come from receiver_config, matching the existing subscribed payload formats.
bool mqtt_publish_telemetry(size_t topicIndex, const char *payload);

// Publishes binary data below the existing MQTT base, using the same client.
// Services incoming messages between chunks; never reconnects midway through
// a clip. A failed write closes the transport to discard partial MQTT frames.
bool mqtt_publish_binary(const char *topicSuffix, const uint8_t *payload, size_t length);
