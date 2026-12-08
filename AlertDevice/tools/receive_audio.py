"""Subscribe to M5A1 MQTT audio chunks and save complete PCM clips as WAV."""
import argparse
import getpass
import os
from pathlib import Path
import struct
import time
import wave

HEADER = struct.Struct("<4sIIIIHBB")
CHUNK_SAMPLES = 1024
MAX_SAMPLES = 24000


class AudioAssembler:
    """Only return a clip after every expected chunk has arrived."""

    def __init__(self):
        self.pending = {}

    def add(self, topic, payload):
        if len(payload) < HEADER.size:
            raise ValueError("truncated audio header")
        magic, clip, rate, total, offset, count, channels, bits = HEADER.unpack_from(payload)
        if magic != b"M5A1" or channels != 1 or bits != 16:
            raise ValueError("expected M5A1 signed PCM16 mono")
        if not 1 <= rate <= 192000 or not 1 <= total <= MAX_SAMPLES:
            raise ValueError("invalid sample rate or clip length")
        if offset >= total or offset % CHUNK_SAMPLES or count != min(CHUNK_SAMPLES, total - offset):
            raise ValueError("invalid chunk position or length")
        if len(payload) != HEADER.size + count * 2:
            raise ValueError("truncated or oversized PCM chunk")

        now = time.monotonic()
        self.pending = {key: value for key, value in self.pending.items() if now - value[0] < 15}
        key = (topic, clip)
        if key not in self.pending:
            if len(self.pending) >= 8:
                del self.pending[min(self.pending, key=lambda k: self.pending[k][0])]
            self.pending[key] = (now, rate, total, {})
        _, old_rate, old_total, chunks = self.pending[key]
        if (old_rate, old_total) != (rate, total):
            del self.pending[key]
            raise ValueError("inconsistent clip metadata")
        pcm = payload[HEADER.size:]
        if offset in chunks and chunks[offset] != pcm:
            del self.pending[key]
            raise ValueError("conflicting duplicate chunk")
        chunks[offset] = pcm
        if len(chunks) != (total + CHUNK_SAMPLES - 1) // CHUNK_SAMPLES:
            return None
        del self.pending[key]
        return clip, rate, b"".join(chunks[index] for index in sorted(chunks))


def save_wav(path, rate, pcm):
    with wave.open(str(path), "wb") as output:
        output.setnchannels(1)
        output.setsampwidth(2)
        output.setframerate(rate)
        output.writeframes(pcm)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", required=True)
    parser.add_argument("--port", type=int, default=8883)
    parser.add_argument("--username", required=True)
    parser.add_argument("--topic", help="Default: SENG3030/Wednesday/<username>/mic/bytes")
    parser.add_argument("--output", type=Path, default=Path("recordings"))
    parser.add_argument("--ca", help="Optional PEM CA file; otherwise use system CAs")
    args = parser.parse_args()
    try:
        import paho.mqtt.client as mqtt
    except ImportError:
        parser.error("Install dependencies: python -m pip install -r tools/requirements.txt")
    password = os.environ.get("MQTT_PASSWORD") or getpass.getpass("MQTT password: ")
    topic = args.topic or f"SENG3030/Wednesday/{args.username}/mic/bytes"
    args.output.mkdir(parents=True, exist_ok=True)
    assembler = AudioAssembler()

    def on_connect(client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            print(f"MQTT connection failed: {reason_code}")
            return
        result, _ = client.subscribe(topic, qos=0)
        if result != mqtt.MQTT_ERR_SUCCESS:
            print(f"Subscribe failed: {result}")

    def on_subscribe(client, userdata, mid, reason_codes, properties):
        if any(code.is_failure for code in reason_codes):
            print(f"Subscription rejected: {reason_codes}")
        else:
            print(f"Listening on {topic}; press A on the AlertDevice to send audio")

    def on_message(client, userdata, message):
        try:
            completed = assembler.add(message.topic, message.payload)
            if completed:
                clip, rate, pcm = completed
                path = args.output / f"audio_{time.time_ns()}_{clip:08x}.wav"
                save_wav(path, rate, pcm)
                print(f"Saved {path} ({len(pcm) // 2} samples, {rate} Hz)")
        except (ValueError, OSError, wave.Error) as error:
            print(f"Audio rejected: {error}")

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"m5-audio-pc-{time.time_ns()}")
    client.username_pw_set(args.username, password)
    client.tls_set(ca_certs=args.ca)
    client.on_connect = on_connect
    client.on_subscribe = on_subscribe
    client.on_message = on_message
    client.connect(args.host, args.port, keepalive=60)
    try:
        client.loop_forever()
    except KeyboardInterrupt:
        client.disconnect()


if __name__ == "__main__":
    main()
