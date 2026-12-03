/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include <M5Unified.h>

#include "display_ui.h"
#include "mqtt_receiver.h"
#include "receiver_config.h"
#include "telemetry.h"

namespace {
ReceiverState state;
}

void setup()
{
    auto config = M5.config();
    config.internal_imu = false;
    config.internal_mic = false;
    config.internal_spk = false;
    M5.begin(config);
    Serial.begin(receiver_config::serialBaud);
    setupDisplay();
    mqtt_bind_receiver(state);
    setup_wifi();
    setup_mqtt();
    selectPage(state, Page::Qmp, "startup");
}

void loop()
{
    M5.update();
    if (M5.BtnB.wasHold()) {
        mqtt_set_receiving(!mqtt_is_receiving());
    } else if (mqtt_is_receiving() && M5.BtnA.wasClicked()) {
        selectPage(state, nextPage(state.page), "local");
    }
    mqtt_loop();
    refreshDisplay(state, mqtt_is_receiving(), millis());
}
