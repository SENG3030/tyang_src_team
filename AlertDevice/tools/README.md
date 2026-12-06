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
logged as `RX OTHER`; arbitrary payload display and the shake-to-unlock GUI are
separate features. The existing `control/display/mode` decoder remains available
only if its topic is explicitly subscribed.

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
