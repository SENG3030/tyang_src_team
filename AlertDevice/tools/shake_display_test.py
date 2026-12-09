"""Verify topic display locking on hardware; shake once when prompted."""

import argparse
import math
from pathlib import Path
import re
import struct
import threading
import time

from subscription_control import SerialMonitor, cpp_string


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", default="COM3")
    parser.add_argument("--wait", type=float, default=120, help="Seconds allowed for the physical shake")
    parser.add_argument("--config", type=Path, default=Path(__file__).resolve().parents[1] / "include/secrets.h")
    parser.add_argument("--log", type=Path)
    args = parser.parse_args()
    import paho.mqtt.client as mqtt

    source = args.config.read_text(encoding="utf-8-sig")
    config = (args.config.parent / "subscription_config.h").read_text(encoding="utf-8-sig")
    username = cpp_string(source, "mqttUsername")
    base = cpp_string(source, "mqttBase").rstrip("/")
    namespace = cpp_string(config, "controlNamespace") or base.rpartition("/")[0]
    namespace = namespace.rstrip("/") + "/" if namespace else ""
    device = cpp_string(config, "deviceId") or username
    subscribe_topic = f"{namespace}{device}/subscribe"
    unsubscribe_topic = f"{namespace}{device}/unsubscribe"
    root = f"{base}/_shake_test/{time.time_ns()}"
    temperature = root + "/sht30/temperature"
    humidity = root + "/sht30/humidity"
    qmp_temperature = root + "/qmp/temperature"
    pressure = root + "/qmp/pressure"
    ready = threading.Event()
    connection_errors = []

    def on_connect(client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            connection_errors.append(str(reason_code))
        ready.set()

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"m5-shake-test-{time.time_ns()}")
    client.username_pw_set(username, cpp_string(source, "mqttPassword"))
    client.tls_set()
    client.on_connect = on_connect
    port = re.search(r"\bmqttPort\s*=\s*(\d+)", source)
    if not port:
        raise ValueError("Missing MQTT port")
    client.connect(cpp_string(source, "mqttHost"), int(port.group(1)), keepalive=60)
    client.loop_start()
    monitor = None
    selected = False

    def publish(topic, payload):
        message = client.publish(topic, payload, qos=1, retain=False)
        message.wait_for_publish(timeout=5)
        if message.rc != mqtt.MQTT_ERR_SUCCESS or not message.is_published():
            raise RuntimeError(f"MQTT publish failed: {topic}")

    def display_message(topic, payload, event):
        mark = monitor.mark()
        publish(topic, payload)
        monitor.wait(f"DISPLAY {event} {topic}", mark)

    def ignored_message(topic, payload):
        mark = monitor.mark()
        publish(topic, payload)
        monitor.wait(f"RX {topic} ", mark)
        monitor.assert_absent("DISPLAY LOCK ", mark, seconds=0.3)
        monitor.assert_absent("DISPLAY UPDATE ", mark, seconds=0.1)

    def audio_test():
        samples = 800
        pcm = struct.pack("<" + "h" * samples, *[
            int(1200 * math.sin(2 * math.pi * 440 * i / 16000)) for i in range(samples)
        ])
        packet = struct.pack("<4sIIIIHBB", b"M5A1", time.time_ns() & 0xffffffff,
                             16000, samples, 0, samples, 1, 16) + pcm
        mark = monitor.mark()
        publish(root + "/mic/meta", f"numbytes: {len(pcm)}")
        publish(root + "/mic/bytes", packet)
        monitor.wait("AUDIO PLAY DONE", mark)
        monitor.assert_absent("DISPLAY LOCK ", mark, seconds=0.1)

    try:
        if not ready.wait(10) or connection_errors:
            raise RuntimeError(f"MQTT connection failed: {connection_errors}")
        monitor = SerialMonitor(args.serial, args.log)
        monitor.reset(subscribe_topic, unsubscribe_topic)
        mark = monitor.mark()
        selected = True
        publish(subscribe_topic, root + "/#")
        monitor.wait(f"SUB DATA {root}/# SENT", mark)
        time.sleep(0.2)

        display_message(temperature, "21.50", "LOCK")
        display_message(temperature, "22.25", "UPDATE")
        display_message(humidity, "55.00", "UPDATE")
        ignored_message(pressure, "100000.00")
        audio_test()
        display_message(temperature, "22.50", "UPDATE")
        print("PASS combined SHT30 temperature/humidity refresh, block QMP, and do not block audio", flush=True)

        mark = monitor.mark()
        print("ACTION: Shake the device back and forth for about one second; listen for one beep.", flush=True)
        monitor.wait("SHAKE DETECTED: display unlocked", mark, timeout=args.wait)
        monitor.wait("SHAKE BEEP START", mark)
        monitor.wait("SHAKE BEEP DONE", mark)
        # Control and audio traffic between shake and sensor data cannot acquire the lock.
        check = monitor.mark()
        publish(subscribe_topic, root + "/#")
        monitor.wait(f"CONTROL SUBSCRIBE UNCHANGED {root}/#", check)
        audio_test()
        display_message(pressure, "101325.25", "LOCK")
        display_message(qmp_temperature, "24.50", "UPDATE")
        ignored_message(temperature, "99.00")
        print("PASS physical shake unlocks and beeps; next QMP page locks and both fields refresh", flush=True)
        print("PASS audio/control do not consume readiness; SHT30 cannot replace locked QMP", flush=True)
        print("All shake/display checks passed. The combined QMP page remains visible.", flush=True)
    finally:
        if selected:
            try:
                mark = monitor.mark()
                publish(unsubscribe_topic, root + "/#")
                monitor.wait(f"UNSUB DATA {root}/# SENT", mark, timeout=3)
            except Exception as error:
                print(f"Test-filter cleanup failed: {error}", flush=True)
        if monitor:
            monitor.close()
        client.disconnect()
        client.loop_stop()


if __name__ == "__main__":
    main()
