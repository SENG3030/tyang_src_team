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
