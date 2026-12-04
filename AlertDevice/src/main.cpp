/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include <M5Unified.h>

#include "audio_config.h"
#include "audio_recorder.h"
#include "display_ui.h"
#include "mqtt_audio.h"
#include "mqtt_receiver.h"
#include "receiver_config.h"
#include "telemetry.h"

namespace
{
    ReceiverState state;
}

void setup()
{
    auto config = M5.config();
    config.internal_imu = false;
    config.internal_mic = true;
    config.internal_spk = false;
    M5.begin(config);
    Serial.begin(receiver_config::serialBaud);
    setupDisplay();
    audio_begin();
    mqtt_bind_receiver(state);
    setup_wifi();
    setup_mqtt();
    selectPage(state, Page::Qmp, "startup");
}

void loop()
{
    M5.update();
    if (M5.BtnPWR.wasClicked())
    {
        mqtt_set_receiving(!mqtt_is_receiving());
    }
    else if (mqtt_is_receiving() && M5.BtnB.wasClicked())
    {
        selectPage(state, nextPage(state.page), "local");
    }
    else if (mqtt_is_receiving() && M5.BtnA.wasClicked())
    {
        RecordedAudio clip;
        if (audio_pause(clip))
        {
            Serial.printf("AUDIO SNAPSHOT: %u samples\n",
                          unsigned(clip.firstSamples + clip.secondSamples));
            mqtt_publish_audio(clip, audio_config::sampleRate);
        }
        audio_resume();
    }
    mqtt_loop();
    audio_loop();
    refreshDisplay(state, mqtt_is_receiving(), millis());
    delay(1);
}
