# Device subscription control

The device starts with **no data subscriptions**. It listens only on:

```
<namespace>/<userId>/subscribe
<namespace>/<userId>/unsubscribe
```

Each command's payload is one full MQTT topic filter. Commands are non-retained.
Namespace and the target user/device ID are configurable in `include/subscription_config.h`. An empty
namespace derives the parent of `mqttBase` (`SENG3030/Wednesday/` currently);
an empty `deviceId` defaults to the MQTT username from `include/secrets.h`. The control
channels are `SENG3030/Wednesday/zdong3119/subscribe` and
`SENG3030/Wednesday/zdong3119/unsubscribe` with current settings. The user ID
appears only once; no controller ID is inserted in the path. This namespace is
permitted by the current broker's topic permissions.

Install the script dependencies, then run from the AlertDevice project directory:

```powershell
python -m pip install -r tools/requirements.txt
python tools/subscription_control.py subscribe 'SENG3030/Wednesday/zdong3119/qmp/#'
python tools/subscription_control.py subscribe 'SENG3030/Thursday/anotherUser/mic/#'
python tools/subscription_control.py unsubscribe 'SENG3030/Wednesday/zdong3119/qmp/#'
```

The script reads broker credentials from the local, untracked `include/secrets.h`.
Credentials are not printed or passed on the command line. Use `--device` when
targeting a different configured user/device ID.

Up to 8 filters, each at most 192 UTF-8 bytes, can be selected concurrently.
`+` and `#` follow MQTT topic-level matching. Duplicate requests are harmless.
Unsubscribe removes exactly the supplied filter; another overlapping filter may
still deliver the same topics. Control channels cannot be removed by data commands.
Runtime selections are restored after network reconnection, and cleared on reboot.
Sensor acquisition/sending and the power-button sending switch are independent
of receive subscriptions.

Incoming topic suffixes `qmp/temperature`, `qmp/pressure`, `sht30/temperature`,
`sht30/humidity`, `imu/sample`, `mic/meta` and `mic/bytes` use the existing
decoders, regardless of publisher prefix. Other selected topics are received and
logged as `RX OTHER`; arbitrary payload display is not implemented. The legacy
`control/display/mode` command cannot override the automatic topic display lock.

## Audio-send confirmation

When the front M5/A button's send operation finishes successfully, the device
queues a low-high confirmation: 650 Hz for 220 ms, a 60 ms gap, then 1300 Hz for
140 ms. Settings are in `include/audio_feedback_config.h`. This is distinct from
the shake's single tone; failed sends do not queue the confirmation.

Success means the existing QoS 0 publisher wrote the metadata and every chunk
and its MQTT loop calls succeeded. It is not an acknowledgement that a remote
subscriber received the clip. Incoming audio takes priority before feedback
starts. During feedback, MQTT reception stays active and completed clips wait
for the two-note sequence to finish. Recording history and the previous speaker
volume are preserved, and the microphone resumes after feedback.

## Shake display lock

The first valid supported sensor message selects its existing QMP, SHT30 or IMU
page and locks the full publisher/sensor parent topic. QMP temperature/pressure
and SHT30 temperature/humidity retain their existing two-value pages and both
continue updating within that group. IMU is locked by its full `imu/sample` topic.
Other publishers, sensors or namespace streams remain received without changing
the visible readings. Thus locking is intentionally by the existing sensor page
group rather than by a single scalar leaf topic.

A physical shake unlocks the display and leaves the current readings visible
until the next valid sensor message arrives and acquires the lock. Shake neither
adds/removes subscriptions nor changes audio buffers or receive state. Audio and
subscription-control messages never consume the ready-to-display state. Readiness
feedback is queued once per recognized shake whenever the display is unlocked,
including when it was already waiting for the next message. It waits for any
incoming clip to finish before beeping; completed recording history is preserved.

Shake thresholds, gesture timing and beep settings are in `include/shake_config.h`.
The detector samples at 50 Hz independently of the data-sending switch. Sensor
publishing reads the same fresh IMU cache instead of polling the IMU a second time.

For a cooperative hardware test, upload the firmware, close other serial monitors,
then start the following and shake only when it prints `ACTION`:

```powershell
python tools/shake_display_test.py --serial COM3 --wait 180 --log shake-test.log
```

This test resets the device, uses an isolated non-retained test subtree, checks
page-group locking/live refresh and audio reception, then waits for a real physical
shake. It verifies that control/audio traffic after the shake does not select a
display topic, and that the next supported sensor message does. Its temporary
subscription is removed on exit. It does not change the data-page layout.

## Hardware test

Upload the firmware, close any other serial monitor, then run:

```powershell
python tools/subscription_control.py self-test --serial COM3 --log subscription-test.log
```

This resets the device twice and publishes isolated, non-retained test data below
the account's MQTT base. It verifies control-only startup, subscribe/unsubscribe,
overlapping filters, both wildcards, QMP/SHT30/IMU routing, duplicate and malformed
commands, audio reception/playback completion, and clearing subscriptions on reboot.
The audio check sends a quiet 50 ms test tone. Success leaves the device listening
only on control channels. Device serial output, rather than a broker publish ACK
alone, is used to verify the device accepted commands and processed data.

`SUB ... SENT` means PubSubClient wrote the SUBSCRIBE packet; its public API does
not expose SUBACK/UNSUBACK acceptance. The hardware test additionally checks actual
data delivery. A reboot with retained control commands on the broker can reapply
those commands: always send control messages with retain disabled.
