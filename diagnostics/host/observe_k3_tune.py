import argparse
import sys
import time
import wave
from pathlib import Path

import numpy as np


def observe_uart(seconds, serial_port):
    import serial

    sys.stdout.reconfigure(encoding="utf-8")
    port = serial.Serial(port=None, baudrate=115200, timeout=0.2)
    port.dtr = False
    port.rts = False
    port.port = serial_port
    port.open()
    with port:
        print(f"UART ready wall={time.time():.6f} DTR=false RTS=false", flush=True)
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            line = port.readline()
            if line:
                print(
                    f"wall={time.time():.6f} {line.decode('utf-8', errors='backslashreplace').rstrip()}",
                    flush=True,
                )
    print(f"UART closed wall={time.time():.6f}", flush=True)


def observe_audio(seconds, output, device_name):
    import sounddevice as sd

    devices = [
        device
        for device in sd.query_devices()
        if device["name"] == device_name
        and sd.query_hostapis(device["hostapi"])["name"] == "Windows WASAPI"
    ]
    if len(devices) != 1:
        raise RuntimeError(
            f"Expected exactly one {device_name!r} WASAPI input, found {devices}"
        )
    device = devices[0]["index"]
    sd.check_input_settings(
        device=device, channels=1, dtype="int16", samplerate=48000
    )
    with open(output, "xb") as file, wave.open(file, "wb") as recording:
        recording.setnchannels(1)
        recording.setsampwidth(2)
        recording.setframerate(48000)
        with sd.RawInputStream(
            device=device,
            channels=1,
            dtype="int16",
            samplerate=48000,
            blocksize=4800,
        ) as stream:
            print(
                f"Audio ready wall={time.time():.6f} device={devices[0]['name']!r} "
                f"rate=48000 channels=1 latency={stream.latency} output={output}",
                flush=True,
            )
            frames = 0
            target = round(seconds * 48000)
            while frames < target:
                count = min(4800, target - frames)
                data, overflow = stream.read(count)
                if overflow:
                    raise RuntimeError(f"Audio input overflow at frame {frames}")
                values = np.frombuffer(data, dtype=np.int16).astype(np.float64)
                if len(values) != count:
                    raise RuntimeError(f"Short audio read: {len(values)} != {count}")
                recording.writeframesraw(data)
                print(
                    f"wall={time.time():.6f} frame={frames} count={count} "
                    f"peak={np.abs(values).max():.0f} "
                    f"rms={np.sqrt(np.mean(values * values)):.3f}",
                    flush=True,
                )
                frames += count
    print(f"Audio closed frames={frames} overflows=0 wall={time.time():.6f}", flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", choices=("uart", "audio"))
    parser.add_argument("--seconds", type=float, default=180)
    parser.add_argument("--output")
    parser.add_argument("--work-dir", type=Path, default=Path.cwd())
    parser.add_argument("--serial-port", default="COM52")
    parser.add_argument(
        "--audio-device-name",
        default="K3-VHF USB Audio In (3- USB Audio Device)",
    )
    args = parser.parse_args()
    if not 0 < args.seconds <= 180:
        parser.error("--seconds must be greater than zero and at most 180")
    if args.mode == "audio":
        if not args.output:
            parser.error("audio mode requires --output")
        output = Path(args.output)
        if not output.is_absolute():
            output = args.work_dir / output
        observe_audio(args.seconds, output, args.audio_device_name)
    else:
        observe_uart(args.seconds, args.serial_port)


if __name__ == "__main__":
    main()
