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
#include <cstring>

#include "audio_config.h"
#include "audio_playback.h"
#include "heap_monitor.h"
#include "receiver_config.h"
#include "secrets.h"
#include "subscription_config.h"
#include "telemetry.h"

namespace
{
    using namespace receiver_config;

    WiFiClientSecure transport;
    PubSubClient client(transport);
    ReceiverState *receiver = nullptr;
    String controlTopics[2];
    bool controlSubscriptions[2] = {};
    struct Subscription {
        char filter[subscription_config::maxFilterBytes + 1] = {};
        bool wanted = false;
        bool subscribed = false;
    } subscriptions[subscription_config::maxFilters];
    bool mqttBufferReady = false;
    bool subscriptionsPending = true;
    uint32_t lastSubscriptionAttempt = 0;

    bool validFilter(const uint8_t *payload, size_t length)
    {
        if (!payload || !length || length > subscription_config::maxFilterBytes) return false;
        for (size_t i = 0; i < length; ++i) {
            const uint8_t ch = payload[i];
            if (ch < 0x20 || ch == 0x7f) return false;
            if (ch == '#' && (i + 1 != length || (i && payload[i - 1] != '/'))) return false;
            if (ch == '+' && ((i && payload[i - 1] != '/') ||
                              (i + 1 < length && payload[i + 1] != '/'))) return false;
            // MQTT topic filters must be well-formed UTF-8, without U+0000.
            if (ch >= 0x80) {
                size_t extra;
                uint32_t code;
                uint32_t minimum;
                if (ch >= 0xc2 && ch <= 0xdf) { extra = 1; code = ch & 0x1f; minimum = 0x80; }
                else if (ch >= 0xe0 && ch <= 0xef) { extra = 2; code = ch & 0x0f; minimum = 0x800; }
                else if (ch >= 0xf0 && ch <= 0xf4) { extra = 3; code = ch & 7; minimum = 0x10000; }
                else return false;
                if (i + extra >= length) return false;
                while (extra--) {
                    const uint8_t next = payload[++i];
                    if ((next & 0xc0) != 0x80) return false;
                    code = (code << 6) | (next & 0x3f);
                }
                if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
            }
        }
        return true;
    }

    bool matchesFilter(const char *filter, const char *topic)
    {
        // Wildcards at the root do not match MQTT system topics.
        if (*topic == '$' && (*filter == '#' || *filter == '+')) return false;
        for (;;) {
            if (*filter == '#') return true;
            const char *filterEnd = strchr(filter, '/');
            const char *topicEnd = strchr(topic, '/');
            const size_t filterLength = filterEnd ? size_t(filterEnd - filter) : strlen(filter);
            const size_t topicLength = topicEnd ? size_t(topicEnd - topic) : strlen(topic);
            if (!(filterLength == 1 && *filter == '+') &&
                (filterLength != topicLength || memcmp(filter, topic, filterLength))) return false;
            if (!filterEnd) return !topicEnd;
            if (!topicEnd) return strcmp(filterEnd, "/#") == 0;
            filter = filterEnd + 1;
            topic = topicEnd + 1;
        }
    }

    void requestSubscription(bool subscribe, const uint8_t *payload, size_t length)
    {
        if (!validFilter(payload, length)) {
            Serial.println("CONTROL REJECT: invalid or oversized topic filter");
            return;
        }
        char filter[subscription_config::maxFilterBytes + 1];
        memcpy(filter, payload, length);
        filter[length] = '\0';
        if (controlTopics[0] == filter || controlTopics[1] == filter) {
            Serial.println("CONTROL REJECT: control channels are reserved");
            return;
        }
        Subscription *entry = nullptr;
        Subscription *available = nullptr;
        for (auto &candidate : subscriptions) {
            if (strcmp(candidate.filter, filter) == 0) entry = &candidate;
            if (!candidate.filter[0] && !available) available = &candidate;
        }
        if (!entry && !subscribe) {
            Serial.printf("CONTROL UNSUBSCRIBE UNCHANGED %s\n", filter);
            return;
        }
        if (!entry) {
            if (!available) {
                Serial.println("CONTROL REJECT: subscription table full");
                return;
            }
            entry = available;
            memcpy(entry->filter, filter, length + 1);
        }
        if (entry->wanted == subscribe) {
            Serial.printf("CONTROL %s UNCHANGED %s\n", subscribe ? "SUBSCRIBE" : "UNSUBSCRIBE", filter);
            return;
        }
        entry->wanted = subscribe;
        subscriptionsPending = true;
        lastSubscriptionAttempt = millis() - subscriptionRetryMs;
        Serial.printf("CONTROL %s ACCEPTED %s\n", subscribe ? "SUBSCRIBE" : "UNSUBSCRIBE", filter);
        // Only update desired state here. PubSubClient uses the same packet
        // buffer for callbacks and subscribe writes, so sync outside callbacks.
    }

    void syncSubscriptions(uint32_t now)
    {
        lastSubscriptionAttempt = now;
        subscriptionsPending = false;
        for (size_t i = 0; i < 2; ++i)
        {
            if (controlSubscriptions[i]) continue;
            controlSubscriptions[i] = client.subscribe(controlTopics[i].c_str(), 0);
            Serial.printf("SUB CONTROL %s %s\n", controlTopics[i].c_str(), controlSubscriptions[i] ? "SENT" : "RETRY");
        }
        if (!controlSubscriptions[0] || !controlSubscriptions[1]) {
            subscriptionsPending = true;
            return;
        }
        for (auto &entry : subscriptions) {
            if (!entry.filter[0]) continue;
            if (entry.subscribed != entry.wanted) {
                const bool sent = entry.wanted ? client.subscribe(entry.filter, 0) : client.unsubscribe(entry.filter);
                if (sent) entry.subscribed = entry.wanted;
                else subscriptionsPending = true;
                Serial.printf("%s DATA %s %s\n", entry.wanted ? "SUB" : "UNSUB", entry.filter, sent ? "SENT" : "RETRY");
            }
            if (!entry.wanted && !entry.subscribed) entry = Subscription{};
        }
    }

    bool acceptsDataTopic(const char *topic)
    {
        for (const auto &entry : subscriptions)
            if (entry.wanted && entry.subscribed && matchesFilter(entry.filter, topic)) return true;
        return false;
    }

    size_t dataTopicIndex(const char *topic)
    {
        const size_t length = strlen(topic);
        for (size_t i = 0; i < topicCount; ++i) {
            const size_t suffixLength = strlen(topics[i]);
            if (length >= suffixLength && strcmp(topic + length - suffixLength, topics[i]) == 0 &&
                (length == suffixLength || topic[length - suffixLength - 1] == '/')) return i;
        }
        return topicCount;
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
    heap_monitor_snapshot("before_tls");
    const bool connected = client.connect(client_id.c_str(), local_config::mqttUsername, local_config::mqttPassword);
    heap_monitor_snapshot(connected ? "tls_connected" : "tls_failed");
    if (connected)
    {
        // Each clean session starts with no subscriptions.
        for (auto &subscribed : controlSubscriptions) subscribed = false;
        for (auto &entry : subscriptions) {
            entry.subscribed = false;
            if (!entry.wanted) entry = Subscription{};
        }
        Serial.printf("MQTT CONNECTED %s\n", client_id.c_str());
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
    if (controlTopics[0] == topic) { requestSubscription(true, payload, length); return; }
    if (controlTopics[1] == topic) { requestSubscription(false, payload, length); return; }
    if (!acceptsDataTopic(topic)) return;
    const size_t i = dataTopicIndex(topic);
    if (i == MicMeta) {
        Serial.printf("RX %s bytes=%u\n", topic, length);
        audio_receive_meta(payload, length, millis());
        return;
    }
    if (i == MicBytes) {
        Serial.printf("RX %s bytes=%u\n", topic, length);
        audio_receive_bytes(payload, length, millis());
        return;
    }
    if (i == topicCount) {
        Serial.printf("RX OTHER %s bytes=%u (no display decoder)\n", topic, length);
        return;
    }
    if (receiver && applyMessage(*receiver, i, payload, length, millis()))
    {
        if (i != DisplayMode)
            Serial.printf("RX %s %.*s\n", topic, int(length), reinterpret_cast<const char *>(payload));
    }
    else
    {
        Serial.printf("REJECT %s\n", topic);
    }
}

void setup_mqtt(void)
{
    Serial.println("MQTT SETUP");
    const char *controller = subscription_config::controllerId[0] ? subscription_config::controllerId : local_config::mqttUsername;
    const char *device = subscription_config::deviceId[0] ? subscription_config::deviceId : local_config::mqttUsername;
    size_t prefixLength = strlen(local_config::mqttBase);
    while (prefixLength && local_config::mqttBase[prefixLength - 1] == '/') --prefixLength;
    while (prefixLength && local_config::mqttBase[prefixLength - 1] != '/') --prefixLength;
    String controlNamespace = subscription_config::controlNamespace[0]
                                  ? String(subscription_config::controlNamespace)
                                  : String(local_config::mqttBase).substring(0, prefixLength);
    if (controlNamespace.length() && !controlNamespace.endsWith("/")) controlNamespace = controlNamespace + "/";
    const String controlBase = controlNamespace + controller + "/" + device + "/";
    controlTopics[0] = controlBase + "subscribe";
    controlTopics[1] = controlBase + "unsubscribe";
    Serial.printf("CONTROL CHANNELS: %s ; %s\n", controlTopics[0].c_str(), controlTopics[1].c_str());
    Serial.printf("DATA SUBSCRIPTIONS: empty at boot; limit=%u filter_bytes=%u\n",
                  unsigned(subscription_config::maxFilters), unsigned(subscription_config::maxFilterBytes));
    transport.setCACert(local_config::mqttCa);
    transport.setHandshakeTimeout(4);
    client.setServer(local_config::mqttHost, local_config::mqttPort);
    client.setKeepAlive(60);
    client.setSocketTimeout(3);
    client.setCallback(mqttCallback);
    const uint16_t bufferBytes = max(receiver_config::mqttBufferBytes, audio_config::mqttBufferBytes);
    mqttBufferReady = client.setBufferSize(bufferBytes);
    if (!mqttBufferReady)
    {
        Serial.println("MQTT BUFFER ERROR");
    }

    connectToMQTTBroker();
}

bool mqtt_publish_binary(const char *topicSuffix, const uint8_t *payload, size_t length)
{
    if (!mqttBufferReady || !client.connected()) {
        Serial.println("MQTT PUBLISH SKIP: buffer or broker unavailable");
        return false;
    }
    const String topic = String(local_config::mqttBase) + topicSuffix;
    // MQTT's maximum fixed header is five bytes, plus two for topic length.
    if (!payload || !length || length + topic.length() + 7 > client.getBufferSize()) {
        Serial.println("MQTT PUBLISH ERROR: packet exceeds buffer");
        return false;
    }
    if (!client.publish(topic.c_str(), payload, static_cast<unsigned int>(length), false)) {
        transport.stop();
        Serial.println("MQTT PUBLISH ERROR: publish failed; transport closed");
        return false;
    }
    // Keep existing receive callbacks and MQTT keepalive active while sending.
    return client.loop();
}

void mqtt_loop(void)
{
    if (!client.connected())
    {
        audio_playback_reset();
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

bool mqtt_is_connected()
{
    return client.connected();
}

bool mqtt_publish_telemetry(size_t topicIndex, const char *payload)
{
    if (topicIndex > receiver_config::ImuSample || !payload || !*payload) return false;
    return mqtt_publish_binary(receiver_config::topics[topicIndex],
                               reinterpret_cast<const uint8_t *>(payload), std::strlen(payload));
}
