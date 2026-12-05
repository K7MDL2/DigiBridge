import argparse
import json
import re
import struct
import wave
from pathlib import Path

import numpy as np


def report_fields(text, marker):
    lines = [line for line in text.splitlines() if marker in line]
    if len(lines) != 1:
        raise ValueError(f"Expected one {marker} report, found {len(lines)}")
    fields = re.findall(
        r"(\w+)=(-?0x[\da-fA-F]+|-?\d+)", lines[0].split(marker, 1)[1]
    )
    return {
        key: int(value, 16) if "0x" in value.lower() else int(value)
        for key, value in fields
    }


def tone_end_ms(values, median):
    if median <= 0 or len(values) < 12000:
        raise ValueError("Insufficient positive-level tone data")
    quiet = (values[9500:12000] < median * 0.25).astype(int)
    ends = np.flatnonzero(np.convolve(quiet, np.ones(20, dtype=int), mode="valid") == 20)
    if not len(ends):
        raise ValueError("No sustained tone end between 9.5 and 12 seconds")
    return 9500 + int(ends[0])


def iq_envelopes(path, metrics):
    with path.open("rb") as file:
        header = file.read(12)
        assert header[:4] == b"RIFF" and header[8:] == b"WAVE"
        assert struct.unpack_from("<I", header, 4)[0] + 8 == path.stat().st_size
        fmt = None
        while True:
            chunk = file.read(8)
            if len(chunk) != 8:
                raise ValueError("I/Q data chunk missing")
            kind, size = struct.unpack("<4sI", chunk)
            if kind == b"fmt ":
                fmt = struct.unpack("<HHIIHH", file.read(size)[:16])
            elif kind == b"data":
                offset, data_bytes = file.tell(), size
                break
            else:
                file.seek(size, 1)
            if size & 1:
                file.seek(1, 1)
    assert fmt == (3, 2, 384000, 3072000, 8, 32)
    assert data_bytes == metrics["iq_frames"] * 8
    assert offset + data_bytes == path.stat().st_size
    iq = np.memmap(path, dtype="<c8", mode="r", offset=offset, shape=(metrics["iq_frames"],))
    first_frame = round(metrics["iq_onset_seconds"] * 384000)
    assert 0 <= first_frame and first_frame + 12000 * 384 <= len(iq)
    oscillator = np.exp(-2j * np.pi * metrics["tone_offset_hz"] * np.arange(384) / 384000)
    carrier = np.empty(12000)
    wide = np.empty(12000)
    for first in range(0, 12000, 1000):
        block = iq[first_frame + first * 384:first_frame + (first + 1000) * 384].reshape(-1, 384)
        assert np.isfinite(block).all()
        carrier[first:first + 1000] = np.abs(np.mean(block * oscillator, axis=1))
        wide[first:first + 1000] = np.sqrt(np.mean(np.abs(block) ** 2, axis=1))
    return carrier, wide


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--prefix", required=True)
    parser.add_argument("--work-dir", type=Path, default=Path.cwd())
    parser.add_argument("--iq", type=Path, required=True)
    args = parser.parse_args()
    iq_path = args.iq if args.iq.is_absolute() else args.work_dir / args.iq
    metrics = json.loads((args.work_dir / f"{args.prefix}-analysis.json").read_text())
    uart = (args.work_dir / f"{args.prefix}-uart.txt").read_text()
    timing = report_fields(uart, "TX USB timing: ")
    maxima = report_fields(uart, "TX USB timing maxima: ")
    header = report_fields(uart, "TX USB timing windows: ")
    assert header["out_of_range"] == 0, "Incomplete timing range"
    rows = [
        tuple(map(int, match))
        for match in re.findall(
            r"timing window: index=(\d+) kind=(\d+) count=(\d+) at_us=(\d+) "
            r"delta_us=(\d+) sequence=(\d+) ring_bytes=(\d+)", uart
        )
    ]
    assert len({(row[0], row[1]) for row in rows}) == len(rows)
    assert all(
        0 <= i < header["used"] <= header["capacity"] and 0 <= kind < 4
        and count > 0 and i * header["width_us"] <= at < (i + 1) * header["width_us"]
        for i, kind, count, at, delta, sequence, ring in rows
    )
    count_keys = ("complete_gaps", "submit_gaps", "resubmit_delays", "slow_calls")
    max_keys = ("complete_gap_us", "submit_gap_us", "resubmit_delay_us", "submit_call_us")
    rf = np.asarray(metrics["iq_dips_relative_seconds"]).reshape(-1, 2)
    comparisons = {}
    for kind in range(4):
        selected = [row for row in rows if row[1] == kind]
        assert sum(row[2] for row in selected) == maxima[count_keys[kind]]
        if selected:
            assert max(row[4] for row in selected) == maxima[max_keys[kind]]
        pairs = []
        for i, _, count, at, delta, sequence, ring in selected:
            start = (at - delta) / 1000000
            if not 0.5 <= start < 9.5:
                continue
            nearest = int(np.argmin(np.abs(rf[:, 0] - start))) if len(rf) else None
            error_ms = (float(rf[nearest, 0]) - start) * 1000 if nearest is not None else None
            pairs.append({
                "window": i, "threshold_count": count,
                "interval_start_seconds": start, "interval_us": delta,
                "sequence": sequence, "ring_bytes": ring,
                "nearest_rf_dip": nearest, "start_error_ms": error_ms,
                "matched_within_1ms": error_ms is not None and abs(error_ms) <= 1,
            })
        matches = [pair for pair in pairs if pair["matched_within_1ms"]]
        assert len({pair["nearest_rf_dip"] for pair in matches}) == len(matches)
        comparisons[str(kind)] = {"matched": len(matches), "selected": len(pairs), "pairs": pairs}

    carrier, wide = iq_envelopes(iq_path, metrics)
    rf_end = tone_end_ms(carrier, metrics["iq_tone_median"])
    with wave.open(str(args.work_dir / f"{args.prefix}-k3-vhf.wav"), "rb") as file:
        assert (file.getnchannels(), file.getsampwidth(), file.getframerate()) == (1, 2, 48000)
        audio = np.frombuffer(file.readframes(file.getnframes()), dtype="<i2").astype(float)
    rms = np.sqrt(np.mean(audio.reshape(-1, 48) ** 2, axis=1))
    first = round(metrics["audio_onset_seconds"] * 1000)
    audio_segment = rms[first:first + 12000]
    audio_end = tone_end_ms(audio_segment, metrics["audio_tone_median_rms"])
    actual_us = timing["last_complete_us"] - timing["first_complete_us"]
    nominal_us = (timing["completed"] - 1) * timing["urb_us"]
    result = {
        "alignment": "RF detected-onset-relative; USB resume-relative; no fitted offset or slope",
        "limitation": "Relative pattern test, not absolute clock/pipeline calibration or USB bus measurement",
        "window_records": len(rows), "comparisons": comparisons,
        "source_duration_seconds": metrics["source_frames"] / 48000,
        "rf_tone_duration_seconds": rf_end / 1000,
        "audio_tone_duration_seconds": audio_end / 1000,
        "full_tone_carrier_low_ms": int(np.count_nonzero(carrier[:rf_end] < metrics["iq_tone_median"] / 2)),
        "full_tone_wide_low_ms": int(np.count_nonzero(wide[:rf_end] < metrics["iq_wide_rms_median"] / 2)),
        "full_tone_audio_low_ms": int(np.count_nonzero(audio_segment[:audio_end] < metrics["audio_tone_median_rms"] / 2)),
        "usb_complete_span_us": actual_us, "usb_nominal_span_us": nominal_us,
        "usb_excess_span_us": actual_us - nominal_us,
    }
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
