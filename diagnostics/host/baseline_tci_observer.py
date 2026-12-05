import argparse
import collections
import json
import math
import pathlib
import struct
import subprocess
import threading
import time


TSHARK = r"C:\Program Files\Wireshark\tshark.exe"
CONTROLS = {
    "protocol", "device", "ready", "trx", "audio_start", "audio_stop",
    "audio_samplerate", "audio_stream_samples", "audio_stream_channels",
    "audio_stream_sample_type", "tx_stream_audio_buffering",
}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--work-dir", type=pathlib.Path, default=pathlib.Path.cwd())
    args = parser.parse_args()
    output_path = args.work_dir / "sdroxide-deskhpsdr-baseline.jsonl"
    counts = collections.Counter()
    shapes = collections.Counter()
    lock = threading.Lock()
    with output_path.open("x", encoding="utf-8") as output:
        def record(event):
            with lock:
                output.write(json.dumps(event) + "\n")
                output.flush()

        record({"event": "starting", "wall": time.time()})
        command = [
            TSHARK, "-l", "-i", r"\Device\NPF_Loopback",
            "-f", "tcp port 40004", "-a", "duration:300",
            "-d", "tcp.port==40004,http", "-Y", "websocket", "-T", "ek",
            "-e", "frame.time_epoch", "-e", "tcp.srcport", "-e", "tcp.dstport",
            "-e", "websocket.opcode", "-e", "websocket.payload",
            "-e", "websocket.payload.text",
        ]
        process = subprocess.Popen(
            command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True, encoding="utf-8", errors="strict",
        )

        def status():
            for line in process.stderr:
                message = line.strip()
                record({"event": "capture_status", "message": message})
                if "Capturing on" in message:
                    record({"event": "ready", "wall": time.time()})
                    print("Passive deskHPSDR/WSJT-X observer ready.", flush=True)

        reader = threading.Thread(target=status)
        reader.start()
        for line in process.stdout:
            packet = json.loads(line)
            fields = packet.get("layers")
            if fields is None:
                continue
            wall = float(fields["frame_time_epoch"][0])
            source = int(fields["tcp_srcport"][0])
            destination = int(fields["tcp_dstport"][0])
            client_port = destination if source == 40004 else source
            direction = "server->client" if source == 40004 else "client->server"
            for text in fields.get("websocket_payload_text", []):
                for command in text.split(";"):
                    if command.split(":", 1)[0].lower() in CONTROLS:
                        counts["control"] += 1
                        record({
                            "event": "control", "wall": wall,
                            "direction": direction, "client_port": client_port,
                            "command": command,
                        })
            for encoded in fields.get("websocket_payload", []):
                data = bytes.fromhex(encoded.replace(":", ""))
                if len(data) < 64:
                    continue
                header = struct.unpack_from("<16I", data)
                receiver, rate, fmt = header[:3]
                length, dtype, channels, counter = header[5:9]
                counts[f"type{dtype}:{direction}"] += 1
                shape = (direction, dtype, rate, fmt, length, channels, len(data))
                shapes[shape] += 1
                event = {
                    "event": "binary", "wall": wall, "direction": direction,
                    "client_port": client_port,
                    "receiver": receiver, "rate": rate, "format": fmt,
                    "length": length, "type": dtype, "channels": channels,
                    "counter": counter, "message_bytes": len(data),
                }
                if dtype == 2 and fmt == 3 and len(data) > 64:
                    if (len(data) - 64) % 4:
                        raise ValueError("Incomplete float32 TX payload")
                    payload_values = (len(data) - 64) // 4
                    if length == 0 or length > payload_values:
                        raise ValueError("Invalid declared TX sample count")
                    samples = [
                        v[0] for v in struct.iter_unpack("<f", data[64:64 + length * 4])
                    ]
                    event["payload_values"] = payload_values
                    event["unused_payload_values"] = payload_values - length
                    if not all(math.isfinite(v) for v in samples):
                        raise ValueError("Nonfinite baseline TX sample")
                    event["peak"] = max(abs(v) for v in samples)
                    event["rms"] = math.sqrt(sum(v * v for v in samples) / len(samples))
                    event["nonzero_values"] = sum(v != 0 for v in samples)
                    counts["tx_float_values"] += len(samples)
                # Only headers and aggregate TX levels persist, never audio samples.
                if dtype in (2, 3) or shapes[shape] == 1:
                    record(event)
        code = process.wait()
        reader.join()
        summary = {
            "event": "finished", "exit_code": code, "counts": dict(counts),
            "shapes": [{"shape": list(k), "count": v} for k, v in shapes.items()],
        }
        record(summary)
        print(json.dumps(summary), flush=True)
        if code != 0:
            raise RuntimeError(f"Passive capture failed with exit code {code}")
        if not shapes:
            raise RuntimeError("No decoded TCI frames; baseline is unverified")


if __name__ == "__main__":
    main()
