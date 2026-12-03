/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include "mqtt_receiver.h"

#include <Arduino.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "receiver_config.h"
#include "secrets.h"
#include "telemetry.h"

namespace
{
    using namespace receiver_config;

    WiFiClientSecure transport;
    PubSubClient client(transport);
    ReceiverState *receiver = nullptr;
    String fullTopics[topicCount];
    bool subscriptions[topicCount] = {};
    bool mqtt_receiving = true;
    bool subscriptionsPending = true;
    uint32_t lastSubscriptionAttempt = 0;

    void syncSubscriptions(uint32_t now)
    {
        lastSubscriptionAttempt = now;
        subscriptionsPending = false;
        for (size_t i = 0; i < topicCount; ++i)
        {
            if (subscriptions[i] == mqtt_receiving)
                continue;
            const bool sent = mqtt_receiving
                                  ? client.subscribe(fullTopics[i].c_str(), 0)
                                  : client.unsubscribe(fullTopics[i].c_str());
            if (sent)
            {
                subscriptions[i] = mqtt_receiving;
            }
            else
            {
                subscriptionsPending = true;
            }
            Serial.printf("%s %s %s\n", mqtt_receiving ? "SUB" : "UNSUB", topics[i], sent ? "OK" : "RETRY");
        }
    }

}

void mqtt_bind_receiver(ReceiverState &state)
{
    receiver = &state;
}

void setup_wifi(void)
{
    Serial.println();
    Serial.print("Connecting to ");
    Serial.println(local_config::wifiSsid);

    WiFi.begin(local_config::wifiSsid, local_config::wifiPassword);
    WiFi.setAutoReconnect(true);
}

void connectToMQTTBroker(void)
{
    static bool attempted = false;
    static uint32_t last_attempt = 0;
    if (client.connected() || WiFi.status() != WL_CONNECTED) return;
    if (attempted && millis() - last_attempt < receiver_config::mqttRetryMs) return;
    attempted = true;
    last_attempt = millis();

    String client_id = "esp32-client-" + String(WiFi.macAddress());
    client_id.replace(":", "");
    Serial.printf("Connecting to MQTT Broker as %s.....\n", client_id.c_str());
    if (client.connect(client_id.c_str(), local_config::mqttUsername, local_config::mqttPassword))
    {
        // Each clean session starts with no subscriptions.
        for (auto &subscribed : subscriptions)
            subscribed = false;
        Serial.printf("MQTT CONNECTED %s receiving=%u\n", client_id.c_str(), unsigned(mqtt_receiving));
        syncSubscriptions(millis());
    }
    else
    {
        Serial.print("Failed to connect to MQTT broker, rc=");
        Serial.print(client.state());
        Serial.println("; next attempt in 5 seconds");
    }
}

void mqttCallback(char *topic, byte *payload, unsigned int length)
{
    using namespace receiver_config;
    if (!mqtt_receiving) return;
    for (size_t i = 0; i < topicCount; ++i)
    {
        if (fullTopics[i] != topic)
            continue;
        if (applyMessage(*receiver, i, payload, length, millis()))
        {
            if (i != DisplayMode)
                Serial.printf("RX %s %.*s\n", topics[i], int(length), reinterpret_cast<const char *>(payload));
        }
        else
        {
            Serial.printf("REJECT %s\n", topics[i]);
        }
        return;
    }
}

void setup_mqtt(void)
{
    Serial.println("MQTT SETUP");
    for (size_t i = 0; i < receiver_config::topicCount; ++i)
    {
        fullTopics[i] = String(local_config::mqttBase) + "/" + receiver_config::topics[i];
    }
    transport.setCACert(local_config::mqttCa);
    transport.setHandshakeTimeout(4);
    client.setServer(local_config::mqttHost, local_config::mqttPort);
    client.setKeepAlive(60);
    client.setSocketTimeout(3);
    client.setCallback(mqttCallback);
    if (!client.setBufferSize(receiver_config::mqttBufferBytes))
    {
        Serial.println("MQTT BUFFER ERROR");
    }

    connectToMQTTBroker();
}

void mqtt_loop(void)
{
    if (!client.connected())
    {
        connectToMQTTBroker();
    }
    if (!client.connected())
    {
        return;
    }
    const uint32_t now = millis();
    if (subscriptionsPending && now - lastSubscriptionAttempt >= receiver_config::subscriptionRetryMs)
        syncSubscriptions(now);
    if (!client.loop())
    {
        Serial.println("MQTT DISCONNECTED");
    }
}

bool mqtt_is_receiving()
{
    return mqtt_receiving;
}

void mqtt_set_receiving(bool enabled)
{
    if (mqtt_receiving == enabled)
    {
        return;
    }
    mqtt_receiving = enabled;
    if (enabled)
    {
        clearReadings(*receiver);
    }
    Serial.printf("RECEIVING %s page=%s\n", enabled ? "ON" : "OFF", pageName(receiver->page));
    if (client.connected())
    {
        syncSubscriptions(millis());
    }
}
