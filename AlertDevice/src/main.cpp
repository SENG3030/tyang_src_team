/*
 * Team members
 * Debbie Elibe
 * Tian Yang
 * Zhizheng Dong
 */

#include <M5Unified.h>

#include "audio_config.h"
#include "audio_playback.h"
#include "audio_recorder.h"
#include "display_ui.h"
#include "device_motion.h"
#include "heap_monitor.h"
#include "mqtt_audio.h"
#include "mqtt_receiver.h"
#include "receiver_config.h"
#include "sensor_sender.h"
#include "telemetry.h"

namespace
{
    ReceiverState state;
}

void setup()
{
    auto config = M5.config();
    config.internal_imu = true;
    config.internal_mic = true;
    config.internal_spk = true;
    M5.begin(config);
    Serial.begin(receiver_config::serialBaud);
    heap_monitor_begin();
    heap_monitor_snapshot("boot");
    setupDisplay();
    refreshDisplay(state, sensor_sender_is_enabled(), millis());
    heap_monitor_snapshot("display_ready");
    sensor_sender_begin();
    device_motion_begin();
    heap_monitor_snapshot("sensors_ready");
    audio_begin();
    mqtt_bind_receiver(state);
    setup_wifi();
    setup_mqtt();
    heap_monitor_snapshot("setup_done");
    selectPage(state, Page::Qmp, "startup");
    Serial.println("AUDIO TEST: A sends; received mic/bytes clips play automatically");
}

void loop()
{
    M5.update();
    if (device_motion_loop(millis()))
    {
        const bool unlocked = unlockDisplay(state);
        if (!state.displayLocked)
        {
            Serial.println(unlocked ? "SHAKE DETECTED: display unlocked"
                                    : "SHAKE DETECTED: display already unlocked");
            audio_request_beep();
        }
    }
    if (M5.BtnPWR.wasClicked())
    {
        sensor_sender_set_enabled(!sensor_sender_is_enabled());
    }
    else if (M5.BtnA.wasClicked())
    {
        RecordedAudio clip;
        bool sent = false;
        if (audio_pause(clip))
        {
            Serial.printf("AUDIO SNAPSHOT: %u samples\n",
                          unsigned(clip.firstSamples + clip.secondSamples));
            sent = mqtt_publish_audio(clip, audio_config::sampleRate);
        }
        audio_resume();
        if (sent) audio_request_send_success();
    }
    mqtt_loop();
    audio_playback_loop(millis());
    audio_loop();
    sensor_sender_loop(millis());
    refreshDisplay(state, sensor_sender_is_enabled(), millis());
    delay(1);
}
