"""Send subscription commands, or verify an AlertDevice over MQTT and serial."""

import argparse
import ast
from collections import deque
import math
from pathlib import Path
import re
import struct
import threading
import time


def cpp_string(source, name):
    match = re.search(r"\b" + re.escape(name) + r'\s*=\s*("(?:\\.|[^"\\])*")', source)
    if not match:
        raise ValueError(f"Missing string setting: {name}")
    return ast.literal_eval(match.group(1))


class SerialMonitor:
    def __init__(self, port, log_path=None):
        import serial

        self.port = serial.Serial(port=None, baudrate=115200, timeout=0.1)
        self.port.port = port
        self.port.dtr = False
        self.port.rts = False
        self.port.open()
        self.lines = deque(maxlen=20000)
        self.lock = threading.Lock()
        self.sequence = 0
        self.stopping = threading.Event()
        self.log = open(log_path, "w", encoding="utf-8") if log_path else None
        self.thread = threading.Thread(target=self.read, daemon=True)
        self.thread.start()

    def read(self):
        pending = b""
        while not self.stopping.is_set():
            pending += self.port.read(self.port.in_waiting or 1)
            while b"\n" in pending:
                raw, pending = pending.split(b"\n", 1)
                line = raw.decode("utf-8", errors="replace").strip()
                with self.lock:
                    self.sequence += 1
                    self.lines.append((self.sequence, line))
                if self.log:
                    self.log.write(line + "\n")
                    self.log.flush()

    def mark(self):
        with self.lock:
            return self.sequence

    def since(self, mark):
        with self.lock:
            return [line for seq, line in self.lines if seq > mark]

    def wait(self, text, mark, timeout=10):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if any(text in line for line in self.since(mark)):
                return
            time.sleep(0.03)
        recent = "\n".join(self.since(mark)[-15:])
        raise RuntimeError(f"Serial timeout waiting for {text!r}\n{recent}")

    def assert_absent(self, text, mark, seconds=1.2):
        time.sleep(seconds)
        if any(text in line for line in self.since(mark)):
            raise RuntimeError(f"Unexpected serial event: {text}")

    def reset(self, subscribe_topic, unsubscribe_topic):
        mark = self.mark()
        # DTR stays deasserted so RTS pulses EN without entering the bootloader.
        self.port.rts = True
        time.sleep(0.15)
        self.port.rts = False
        self.wait("DATA SUBSCRIPTIONS: empty at boot", mark, timeout=30)
        self.wait(f"SUB CONTROL {subscribe_topic} SENT", mark, timeout=45)
        self.wait(f"SUB CONTROL {unsubscribe_topic} SENT", mark, timeout=10)
        self.assert_absent("SUB DATA ", mark, seconds=1)
        return mark

    def close(self):
        self.stopping.set()
        self.thread.join(timeout=2)
        self.port.close()
        if self.log:
            self.log.close()


def self_test(publish, args, base, subscribe_topic, unsubscribe_topic):
    monitor = SerialMonitor(args.serial, args.log)
    # Use an isolated topic subtree under this account; all messages are non-retained.
    root = base.rstrip("/") + f"/_subscription_test/{time.time_ns()}"
    qmp = root + "/qmp/#"
    exact = root + "/qmp/temperature"
    sht = root + "/sht30/+"
    imu = root + "/imu/#"
    mic = root + "/mic/#"
    requested = set()

    def command(enabled, topic_filter):
        mark = monitor.mark()
        if enabled:
            requested.add(topic_filter)
        publish(subscribe_topic if enabled else unsubscribe_topic, topic_filter)
        operation = "SUBSCRIBE" if enabled else "UNSUBSCRIBE"
        monitor.wait(f"CONTROL {operation} ACCEPTED {topic_filter}", mark)
        monitor.wait(f"{'SUB' if enabled else 'UNSUB'} DATA {topic_filter} SENT", mark)
        if not enabled:
            requested.discard(topic_filter)
        time.sleep(0.2)

    def receive(topic, payload, expected=None):
        mark = monitor.mark()
        publish(topic, payload)
        monitor.wait(expected or f"RX {topic} ", mark)
        return mark

    def reject_data(topic, payload):
        mark = monitor.mark()
        publish(topic, payload)
        monitor.assert_absent(f"RX {topic} ", mark)

    try:
        monitor.reset(subscribe_topic, unsubscribe_topic)
        reject_data(exact, "20.25")
        print("PASS startup has only control subscriptions; unsolicited data is ignored", flush=True)

        command(True, qmp)
        receive(exact, "21.50")
        receive(root + "/qmp/pressure", "101325.25")
        mark = monitor.mark()
        publish(subscribe_topic, qmp)
        monitor.wait(f"CONTROL SUBSCRIBE UNCHANGED {qmp}", mark)
        monitor.assert_absent(f"SUB DATA {qmp}", mark, seconds=0.3)
        print("PASS subscribe, # filter, sensor decoding and duplicate command", flush=True)

        command(True, exact)
        command(False, qmp)
        receive(exact, "22.50")
        reject_data(root + "/qmp/pressure", "101300")
        command(False, exact)
        reject_data(exact, "99")
        print("PASS overlapping filters and unsubscribe", flush=True)

        command(True, sht)
        receive(root + "/sht30/temperature", "24.25")
        receive(root + "/sht30/humidity", "51.75")
        command(False, sht)
        command(True, imu)
        receive(root + "/imu/sample", "0.1,0.2,1,2,3,4")
        command(False, imu)
        print("PASS + filter, SHT30 and IMU payload routing", flush=True)

        mark = monitor.mark()
        publish(subscribe_topic, root + "/#/invalid")
        monitor.wait("CONTROL REJECT: invalid", mark)
        publish(unsubscribe_topic, subscribe_topic)
        monitor.wait("CONTROL REJECT: control channels are reserved", mark)
        command(True, qmp)
        command(False, qmp)
        print("PASS malformed filters are rejected and control channels remain available", flush=True)

        command(True, mic)
        samples = 800
        pcm = struct.pack("<" + "h" * samples, *[
            int(2000 * math.sin(2 * math.pi * 440 * i / 16000)) for i in range(samples)
        ])
        clip_id = time.time_ns() & 0xffffffff
        header = struct.pack("<4sIIIIHBB", b"M5A1", clip_id, 16000, samples, 0, samples, 1, 16)
        mark = monitor.mark()
        publish(root + "/mic/meta", f"numbytes: {len(pcm)}")
        publish(root + "/mic/bytes", header + pcm)
        monitor.wait("AUDIO RX COMPLETE:", mark)
        monitor.wait("AUDIO PLAY:", mark)
        monitor.wait("AUDIO PLAY DONE", mark)
        command(False, mic)
        reject_data(root + "/mic/bytes", header + pcm)
        print("PASS subscribed microphone clip is received and playback completes", flush=True)

        command(True, qmp)
        monitor.reset(subscribe_topic, unsubscribe_topic)
        requested.clear()
        reject_data(exact, "88")
        print("PASS reboot clears data subscriptions and retains only control channels", flush=True)
        print("All device subscription tests passed; final state: control channels only", flush=True)
    finally:
        for topic_filter in requested:
            try:
                publish(unsubscribe_topic, topic_filter)
            except Exception as error:
                print(f"Cleanup failed for {topic_filter}: {error}", flush=True)
        monitor.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("subscribe", "unsubscribe", "self-test"))
    parser.add_argument("filter", nargs="?", help="Full MQTT topic filter, without added whitespace")
    parser.add_argument("--config", type=Path, default=Path(__file__).resolve().parents[1] / "include/secrets.h")
    parser.add_argument("--device", help="Target user/device ID; defaults to subscription_config.h or MQTT username")
    parser.add_argument("--serial", help="Required by self-test; the device is reset twice")
    parser.add_argument("--log", type=Path, help="Write device serial output during self-test")
    args = parser.parse_args()
    if args.action == "self-test" and not args.serial:
        parser.error("self-test requires --serial COM3 (and resets the device)")
    if args.action != "self-test" and not args.filter:
        parser.error("subscribe/unsubscribe requires a topic filter")
    try:
        import paho.mqtt.client as mqtt
    except ImportError:
        parser.error("Install dependencies: python -m pip install -r tools/requirements.txt")

    source = args.config.read_text(encoding="utf-8-sig")
    username = cpp_string(source, "mqttUsername")
    port_match = re.search(r"\bmqttPort\s*=\s*(\d+)", source)
    if not port_match:
        raise ValueError("Missing MQTT port setting")
    ids = args.config.parent / "subscription_config.h"
    config = ids.read_text(encoding="utf-8-sig") if ids.exists() else ""
    device = args.device or (cpp_string(config, "deviceId") if config else "") or username
    if any(c in device for c in "/+#") or not device:
        raise ValueError("Device/user ID must be a single MQTT topic level")
    base = cpp_string(source, "mqttBase")
    prefix = (cpp_string(config, "controlNamespace") if config else "") or base.rstrip("/").rpartition("/")[0]
    prefix = prefix.rstrip("/") + "/" if prefix else ""
    subscribe_topic = f"{prefix}{device}/subscribe"
    unsubscribe_topic = f"{prefix}{device}/unsubscribe"
    ready = threading.Event()
    errors = []

    def on_connect(client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            errors.append(f"MQTT connect failed: {reason_code}")
        ready.set()

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"m5-controller-{time.time_ns()}")
    client.username_pw_set(username, cpp_string(source, "mqttPassword"))
    client.tls_set()
    client.on_connect = on_connect
    client.connect(cpp_string(source, "mqttHost"), int(port_match.group(1)), keepalive=60)
    client.loop_start()

    def publish(topic, payload):
        info = client.publish(topic, payload, qos=1, retain=False)
        info.wait_for_publish(timeout=5)
        if info.rc != mqtt.MQTT_ERR_SUCCESS or not info.is_published():
            raise RuntimeError(f"MQTT publish failed: {topic}")

    try:
        if not ready.wait(10):
            raise RuntimeError("MQTT connection timed out")
        if errors:
            raise RuntimeError(errors[0])
        if args.action == "self-test":
            self_test(publish, args, base, subscribe_topic, unsubscribe_topic)
        else:
            topic = subscribe_topic if args.action == "subscribe" else unsubscribe_topic
            publish(topic, args.filter)
            print(f"Sent {topic}: {args.filter} (non-retained; check device serial for acceptance)")
    finally:
        client.disconnect()
        client.loop_stop()


if __name__ == "__main__":
    main()
