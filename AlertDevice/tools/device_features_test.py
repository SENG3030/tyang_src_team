"""Cooperative MQTT/serial test: QMP, SHT30, IMU, shake, power and microphone."""

import argparse
from collections import deque
import json
import math
from pathlib import Path
import re
import struct
import threading
import time

from subscription_control import SerialMonitor, cpp_string
from receive_audio import AudioAssembler, save_wav


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", default="COM3")
    parser.add_argument("--wait", type=float, default=600)
    parser.add_argument("--config", type=Path, default=Path(__file__).resolve().parents[1] / "include/secrets.h")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--beep-only", action="store_true", help="Retest shake feedback and subscription restoration only")
    args = parser.parse_args()
    import paho.mqtt.client as mqtt

    args.output.mkdir(parents=True, exist_ok=True)
    source = args.config.read_text(encoding="utf-8-sig")
    config = (args.config.parent / "subscription_config.h").read_text(encoding="utf-8-sig")
    username = cpp_string(source, "mqttUsername")
    base = cpp_string(source, "mqttBase").rstrip("/")
    namespace = cpp_string(config, "controlNamespace") or base.rpartition("/")[0]
    namespace = namespace.rstrip("/") + "/" if namespace else ""
    device = cpp_string(config, "deviceId") or username
    subscribe_topic = f"{namespace}{device}/subscribe"
    unsubscribe_topic = f"{namespace}{device}/unsubscribe"
    root = f"{base}/_features_test/{time.time_ns()}"
    qmp_temp, qmp_pressure = root + "/qmp/temperature", root + "/qmp/pressure"
    sht_temp, sht_humidity = root + "/sht30/temperature", root + "/sht30/humidity"
    imu = root + "/imu/sample"
    sensor_topics = [base + "/" + suffix for suffix in (
        "qmp/temperature", "qmp/pressure", "sht30/temperature", "sht30/humidity", "imu/sample")]
    watch_topics = sensor_topics + [base + "/mic/meta", base + "/mic/bytes"]
    events, clips = deque(maxlen=20000), []
    event_lock = threading.Lock()
    assembler = AudioAssembler()
    ready = threading.Event()
    connection_errors = []
    monitor = None
    selected = set()
    results = []
    phase = "starting"

    def progress(name, detail=""):
        results.append({"test": name, "detail": detail})
        print(f"PASS {name}" + (f": {detail}" if detail else ""), flush=True)

    def action(name, expected):
        nonlocal phase
        phase = name
        (args.output / "status.json").write_text(json.dumps({
            "phase": name, "expected": expected, "passed": results,
        }, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"ACTION {name}: {expected}", flush=True)

    def on_connect(client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            connection_errors.append(str(reason_code))
            ready.set()
            return
        client.subscribe([(topic, 0) for topic in watch_topics])

    def on_subscribe(client, userdata, mid, reason_codes, properties):
        if any(code.is_failure for code in reason_codes):
            connection_errors.append(f"Observer subscriptions rejected: {reason_codes}")
        ready.set()

    def on_message(client, userdata, message):
        stamp = time.monotonic()
        with event_lock:
            events.append((stamp, message.topic, bytes(message.payload)))
            if message.topic == base + "/mic/bytes":
                try:
                    clip = assembler.add(message.topic, message.payload)
                    if clip:
                        clips.append((stamp, clip))
                except ValueError as error:
                    connection_errors.append(f"Outgoing audio decode failed: {error}")

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"m5-all-features-{time.time_ns()}")
    client.username_pw_set(username, cpp_string(source, "mqttPassword"))
    client.tls_set()
    client.on_connect = on_connect
    client.on_subscribe = on_subscribe
    client.on_message = on_message
    port = re.search(r"\bmqttPort\s*=\s*(\d+)", source)
    if not port:
        raise ValueError("Missing MQTT port")
    client.connect(cpp_string(source, "mqttHost"), int(port.group(1)), keepalive=60)
    client.loop_start()

    def publish(topic, payload):
        message = client.publish(topic, payload, qos=1, retain=False)
        message.wait_for_publish(timeout=5)
        if message.rc != mqtt.MQTT_ERR_SUCCESS or not message.is_published():
            raise RuntimeError(f"Publish failed: {topic}")

    def observed(since, topics=None):
        with event_lock:
            return [(stamp, topic, payload) for stamp, topic, payload in events
                    if stamp >= since and (topics is None or topic in topics)]

    def sensors_present(since, minimum=1, timeout=8):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            found = observed(since, sensor_topics)
            counts = {topic: sum(t == topic for _, t, _ in found) for topic in sensor_topics}
            if all(count >= minimum for count in counts.values()):
                return {topic[len(base) + 1:]: count for topic, count in counts.items()}
            time.sleep(0.05)
        raise RuntimeError(f"Missing periodic sensor data: {counts}")

    def command(enabled, topic_filter):
        mark = monitor.mark()
        if enabled:
            selected.add(topic_filter)
        publish(subscribe_topic if enabled else unsubscribe_topic, topic_filter)
        monitor.wait(f"CONTROL {'SUBSCRIBE' if enabled else 'UNSUBSCRIBE'} ACCEPTED {topic_filter}", mark)
        monitor.wait(f"{'SUB' if enabled else 'UNSUB'} DATA {topic_filter} SENT", mark)
        if not enabled:
            selected.discard(topic_filter)
        time.sleep(0.2)

    def display_message(topic, payload, event):
        mark = monitor.mark()
        publish(topic, payload)
        if event == "APPLY":
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                if any(f"DISPLAY {kind} {topic}" in line
                       for line in monitor.since(mark) for kind in ("LOCK", "UPDATE")):
                    return
                time.sleep(0.03)
            raise RuntimeError(f"Display neither locked nor updated {topic}")
        monitor.wait(f"DISPLAY {event} {topic}", mark)

    def ignored_message(topic, payload):
        mark = monitor.mark()
        publish(topic, payload)
        monitor.wait(f"RX {topic} ", mark)
        monitor.assert_absent("DISPLAY LOCK ", mark, seconds=0.2)
        monitor.assert_absent("DISPLAY UPDATE ", mark, seconds=0.1)

    def receive_audio():
        samples = 800
        pcm = struct.pack("<" + "h" * samples, *[
            int(1600 * math.sin(2 * math.pi * 440 * i / 16000)) for i in range(samples)
        ])
        packet = struct.pack("<4sIIIIHBB", b"M5A1", time.time_ns() & 0xffffffff,
                             16000, samples, 0, samples, 1, 16) + pcm
        mark = monitor.mark()
        publish(root + "/mic/meta", f"numbytes: {len(pcm)}")
        publish(root + "/mic/bytes", packet)
        monitor.wait("AUDIO PLAY DONE", mark)
        monitor.assert_absent("DISPLAY LOCK ", mark, seconds=0.1)

    def shake_after_page(name, expected, check_audio=True):
        mark = monitor.mark()
        action(name, expected + "; confirm the screen, then shake back/forth for about 1 second and listen for a beep")
        monitor.wait("SHAKE DETECTED: display unlocked", mark, timeout=args.wait)
        monitor.wait("SHAKE BEEP START", mark)
        monitor.wait("SHAKE BEEP DONE", mark)
        progress(name + " physical shake and readiness beep")
        # Neither a duplicate control command nor audio may consume readiness.
        check = monitor.mark()
        publish(subscribe_topic, root + "/#")
        monitor.wait(f"CONTROL SUBSCRIBE UNCHANGED {root}/#", check)
        if check_audio:
            receive_audio()
        monitor.assert_absent("DISPLAY LOCK ", check, seconds=0.1)
        progress(name + " audio/control preserve readiness")

    try:
        if not ready.wait(10) or connection_errors:
            raise RuntimeError(f"Broker observer failed: {connection_errors}")
        monitor = SerialMonitor(args.serial, args.output / "serial.log")
        monitor.reset(subscribe_topic, unsubscribe_topic)
        sensor_start = time.monotonic()
        counts = sensors_present(sensor_start, minimum=2)
        progress("control-only startup and all 5 periodic sensor topics", str(counts))
        command(True, root + "/#")

        if args.beep_only:
            display_message(qmp_temp, "24.75", "LOCK")
            display_message(qmp_pressure, "101325.25", "UPDATE")
            shake_after_page("BEEP_250MS", "QMP visible; readiness tone is now 250 ms", check_audio=False)
            display_message(imu, "0.25,-0.50,0.75,1.25,-2.50,3.75", "LOCK")
            command(False, root + "/#")
            check = monitor.mark()
            publish(imu, "9,9,9,9,9,9")
            monitor.assert_absent(f"RX {imu} ", check, seconds=1)
            command(True, root + "/#")
            display_message(imu, "0.50,-0.75,1.00,2.50,-3.75,5.00", "APPLY")
            progress("unsubscribe blocks data and resubscribe restores display delivery")
            phase = "complete"
            print("TARGETED RETEST PASSED: shake/beep and subscription restore; final page IMU", flush=True)
            return

        display_message(qmp_temp, "24.50", "LOCK")
        display_message(qmp_pressure, "101325.25", "UPDATE")
        display_message(qmp_temp, "24.75", "UPDATE")
        ignored_message(sht_temp, "99.00")
        ignored_message(imu, "9,9,9,9,9,9")
        receive_audio()
        progress("QMP paired-field refresh, lock isolation and audio reception")
        shake_after_page("QMP_VIEW_SHAKE", "QMP: temperature=24.75 C, pressure=101325.25 Pa, publisher=" + username)

        display_message(sht_temp, "22.25", "LOCK")
        display_message(sht_humidity, "55.50", "UPDATE")
        display_message(sht_temp, "22.75", "UPDATE")
        display_message(sht_humidity, "56.25", "UPDATE")
        ignored_message(qmp_pressure, "99999.00")
        progress("SHT30 paired-field refresh and lock isolation")
        shake_after_page("SHT30_VIEW_SHAKE", "SHT30: temperature=22.75 C, humidity=56.25 % RH, publisher=" + username)

        display_message(imu, "0.12,-0.34,1.00,12.34,-5.67,0.89", "LOCK")
        display_message(imu, "0.25,-0.50,0.75,1.25,-2.50,3.75", "APPLY")
        ignored_message(sht_humidity, "99.00")
        receive_audio()
        progress("IMU six-value refresh, lock isolation and audio reception")

        mark = monitor.mark()
        action("IMU_VIEW_POWER_OFF", "IMU: ACCEL=(0.25,-0.50,0.75) g, GYRO=(1.25,-2.50,3.75) deg/s; confirm screen, then SHORT press power: green -> blue")
        monitor.wait("DATA SENDING OFF", mark, timeout=args.wait)
        time.sleep(1.3)
        stopped_at = time.monotonic()
        time.sleep(2.2)
        if observed(stopped_at, sensor_topics):
            raise RuntimeError("Periodic sensor MQTT messages continued after power OFF")
        display_message(imu, "0.50,-0.75,1.00,2.50,-3.75,5.00", "UPDATE")
        receive_audio()
        progress("power OFF stops periodic sends while data reception and audio remain active")

        mark = monitor.mark()
        action("POWER_ON", "IMU should still be visible on BLUE; SHORT press power again: blue -> green")
        monitor.wait("DATA SENDING ON", mark, timeout=args.wait)
        counts = sensors_present(time.monotonic())
        progress("power ON resumes all 5 sensor topics", str(counts))

        command(True, base + "/mic/#")
        mark = monitor.mark()
        outgoing_start = time.monotonic()
        action("FRONT_A_RECORD_SEND", "IMU remains visible on GREEN; press the FRONT M5/A button once; latest recording should send and MQTT echo should play")
        monitor.wait("Audio sent:", mark, timeout=args.wait)
        monitor.wait("AUDIO PLAY DONE", mark, timeout=20)
        with event_lock:
            completed = [item for stamp, item in clips if stamp >= outgoing_start]
        if not completed:
            raise RuntimeError("Device reported send, but broker observer did not assemble a complete audio clip")
        clip_id, rate, pcm = completed[-1]
        metadata = [payload for _, topic, payload in observed(outgoing_start)
                    if topic == base + "/mic/meta"]
        if rate != 16000 or not pcm or len(pcm) > 48000 or f"numbytes: {len(pcm)}".encode() not in metadata:
            raise RuntimeError("Outgoing PCM format or metadata size mismatch")
        path = args.output / f"device_recording_{clip_id:08x}.wav"
        save_wav(path, rate, pcm)
        progress("front A recording publish, complete MQTT assembly, metadata and echo playback", f"{len(pcm)} bytes, {rate} Hz, {path}")
        monitor.assert_absent("DISPLAY LOCK ", mark, seconds=0.1)
        command(False, base + "/mic/#")

        command(False, root + "/#")
        check = monitor.mark()
        publish(imu, "9,9,9,9,9,9")
        monitor.assert_absent(f"RX {imu} ", check, seconds=1)
        command(True, root + "/#")
        display_message(imu, "0.25,-0.50,0.75,1.25,-2.50,3.75", "APPLY")
        progress("unsubscribe blocks test data, subscribe restores it without changing the display lock")
        phase = "complete"
        print("ALL AUTOMATED CHECKS PASSED; QMP/SHT30/IMU were selected in sequence; final page IMU, sending ON", flush=True)
    except Exception as error:
        print(f"FAIL in phase {phase}: {error}", flush=True)
        raise
    finally:
        for topic_filter in list(selected):
            try:
                command(False, topic_filter)
            except Exception as error:
                print(f"Cleanup failed for {topic_filter}: {error}", flush=True)
        if monitor:
            monitor.close()
        client.disconnect()
        client.loop_stop()
        (args.output / "results.json").write_text(json.dumps({
            "phase": phase, "passed": results, "root": root,
        }, ensure_ascii=False, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
