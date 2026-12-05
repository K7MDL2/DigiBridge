import argparse
import datetime
import json
import os
import re
import struct
import wave
from pathlib import Path

import numpy as np


parser = argparse.ArgumentParser()
parser.add_argument("--prefix", default="hl2-data")
parser.add_argument("--work-dir", type=Path, default=Path.cwd())
parser.add_argument("--iq", type=Path, required=True)
args = parser.parse_args()
PREFIX = args.prefix
WORK_DIR = args.work_dir
IQ_PATH = args.iq if args.iq.is_absolute() else WORK_DIR / args.iq


def groups(mask, first, last):
    indices = np.flatnonzero(mask[first:last]) + first
    return [
        (int(part[0]), int(part[-1]) + 1)
        for part in np.split(indices, np.flatnonzero(np.diff(indices) > 1) + 1)
        if len(part)
    ]


def onset(values, expected, median):
    first = max(0, round(expected * 1000) - 1500)
    last = min(len(values), round(expected * 1000) + 2000)
    candidates = np.flatnonzero(
        np.convolve((values[first:last] > median * 0.25).astype(int),
                    np.ones(20, dtype=int), mode="valid") == 20
    )
    if not len(candidates):
        raise ValueError("No sustained tone onset in the expected interval")
    start = first + int(candidates[0])
    limit = max(first, start - 100)
    high = values > median * 0.25
    # Confirm a sustained tone, then recover an initial burst interrupted by a short dropout.
    while start > limit:
        end = start
        while end > limit and not high[end - 1] and start - end < 10:
            end -= 1
        if end == limit or not high[end - 1]:
            break
        previous = end
        while previous > limit and high[previous - 1]:
            previous -= 1
        if end - previous < 5:
            break
        start = previous
    return start


client = re.sub(r"\x1b\[[0-9;]*m", "", (WORK_DIR / f"{PREFIX}-client.txt").read_text())
assert "Mode(Digu)" in client
tx_time = datetime.datetime.fromisoformat(
    re.search(r"(\S+)\s+DEBUG.*TCI TX on", client)[1].replace("Z", "+00:00")
).timestamp()
traces = []
for line in client.splitlines():
    if "TCI TX packet padding " in line:
        traces.append(dict(re.findall(r"(\w+)=(\w+)", line)))
assert [int(t["packet"]) for t in traces] == list(range(1, len(traces) + 1))
assert sum(int(t["source_frames"]) for t in traces) == 480000
assert all(
    int(t["source_frames"]) + int(t["padding_frames"]) == int(t["frames"])
    and (int(t["padding_frames"]) == 0 or t["draining"] == "true")
    for t in traces
)

with IQ_PATH.open("rb") as file:
    header = file.read(12)
    assert header[:4] == b"RIFF" and header[8:] == b"WAVE"
    assert struct.unpack_from("<I", header, 4)[0] + 8 == os.stat(IQ_PATH).st_size
    while True:
        kind, size = struct.unpack("<4sI", file.read(8))
        if kind == b"fmt ":
            fmt = struct.unpack("<HHIIHH", file.read(size)[:16])
        elif kind == b"auxi":
            aux = file.read(size)
            center = struct.unpack_from("<I", aux, 32)[0]
            fields = struct.unpack_from("<8H", aux)
            iq_start = datetime.datetime(
                fields[0], fields[1], fields[3], fields[4], fields[5], fields[6],
                fields[7] * 1000, tzinfo=datetime.timezone.utc
            ).timestamp()
        elif kind == b"data":
            offset, data_bytes = file.tell(), size
            break
        else:
            file.seek(size, 1)
        if size & 1:
            file.seek(1, 1)
assert fmt == (3, 2, 384000, 3072000, 8, 32)
assert data_bytes % 8 == 0 and offset + data_bytes == os.stat(IQ_PATH).st_size
frames = data_bytes // 8
iq = np.memmap(IQ_PATH, dtype="<c8", mode="r", offset=offset, shape=(frames,))
mid = round((tx_time + 5 - iq_start) * 384000)
assert 0 <= mid and mid + 384000 <= frames
fft = np.abs(np.fft.fft(iq[mid:mid + 384000] * np.hanning(384000)))
frequencies = np.fft.fftfreq(384000, 1 / 384000)
expected_offset = 14075000 - center
candidates = np.flatnonzero(
    (np.abs(frequencies - expected_offset) < 1500)
    | (np.abs(frequencies + expected_offset) < 1500)
)
tone_frequency = float(frequencies[candidates[np.argmax(fft[candidates])]])
bins = frames // 384
envelope = np.empty(bins)
wide_power = np.empty(bins)
zero_bins = 0
component_peak = 0.0
oscillator = np.exp(-2j * np.pi * tone_frequency * np.arange(384) / 384000)
for first in range(0, bins, 1000):
    last = min(bins, first + 1000)
    block = iq[first * 384:last * 384].reshape(-1, 384)
    assert np.isfinite(block).all()
    envelope[first:last] = np.abs(np.sum(block * oscillator, axis=1) / 384)
    wide_power[first:last] = np.sqrt(np.mean(np.abs(block) ** 2, axis=1))
    zero_bins += int(np.count_nonzero(np.all(block == 0, axis=1)))
    component_peak = max(component_peak, float(np.abs(block.real).max()),
                         float(np.abs(block.imag).max()))
assert np.isfinite(iq[bins * 384:]).all()

audio_log = (WORK_DIR / f"{PREFIX}-audio.txt").read_text()
assert "Audio closed frames=2880000 overflows=0" in audio_log
audio_start = float(re.search(r"Audio ready wall=(\d+\.\d+)", audio_log)[1])
with wave.open(str(WORK_DIR / f"{PREFIX}-k3-vhf.wav"), "rb") as file:
    assert (file.getnchannels(), file.getsampwidth(), file.getframerate()) == (1, 2, 48000)
    audio_bytes = file.readframes(file.getnframes())
audio = np.frombuffer(audio_bytes, dtype="<i2").astype(float)
assert len(audio) == 2880000
rms = np.sqrt(np.mean(audio.reshape(-1, 48) ** 2, axis=1))
iq_expected = tx_time - iq_start
audio_expected = tx_time - audio_start
iq_window = slice(round((iq_expected + 1) * 1000), round((iq_expected + 9) * 1000))
audio_window = slice(round((audio_expected + 1) * 1000), round((audio_expected + 9) * 1000))
iq_median = float(np.median(envelope[iq_window]))
audio_median = float(np.median(rms[audio_window]))
iq_onset = onset(envelope, iq_expected, iq_median)
audio_onset = onset(rms, audio_expected, audio_median)
assert min(iq_median, audio_median) > 0

comparison_first, comparison_last = 500, 9500
audio_segment = rms[audio_onset + comparison_first:audio_onset + comparison_last]
correlations = []
for lag in range(-100, 101):
    rf_segment = envelope[iq_onset + comparison_first + lag:iq_onset + comparison_last + lag]
    correlations.append(float(np.corrcoef(rf_segment, audio_segment)[0, 1]))
best_lag = int(np.argmax(correlations)) - 100
rf_first = iq_onset + comparison_first + best_lag
rf_last = iq_onset + comparison_last + best_lag
audio_first = audio_onset + comparison_first
audio_last = audio_onset + comparison_last
rf_dips = groups(envelope < iq_median / 2, rf_first, rf_last)
audio_dips = groups(rms < audio_median / 2, audio_first, audio_last)
wide_median = float(np.median(wide_power[rf_first:rf_last]))
wide_dips = groups(wide_power < wide_median / 2, rf_first, rf_last)
result = {
    "iq_start_epoch": iq_start, "audio_start_epoch": audio_start,
    "tx_on_epoch": tx_time,
    "iq_frames": frames, "iq_seconds": frames / 384000, "iq_center_hz": center,
    "iq_component_peak": component_peak, "iq_zero_full_ms_bins": zero_bins,
    "tone_offset_hz": tone_frequency, "expected_offset_hz": expected_offset,
    "iq_onset_seconds": iq_onset / 1000,
    "audio_onset_seconds": audio_onset / 1000,
    "onset_method": "20ms confirmation; <=100ms backtrack across <=10ms gaps to >=5ms initial bursts",
    "alignment_adjustment_ms": best_lag,
    "envelope_correlation": max(correlations),
    "wide_power_audio_correlation": float(np.corrcoef(
        wide_power[rf_first:rf_last], audio_segment)[0, 1]),
    "iq_tone_median": iq_median,
    "iq_tone_minimum": float(envelope[rf_first:rf_last].min()),
    "iq_wide_rms_median": wide_median,
    "iq_wide_rms_minimum": float(wide_power[rf_first:rf_last].min()),
    "iq_dips_relative_seconds": [
        [(a - iq_onset - best_lag) / 1000, (b - iq_onset - best_lag) / 1000]
        for a, b in rf_dips
    ],
    "audio_dips_relative_seconds": [
        [(a - audio_onset) / 1000, (b - audio_onset) / 1000]
        for a, b in audio_dips
    ],
    "wide_dips_relative_seconds": [
        [(a - iq_onset - best_lag) / 1000, (b - iq_onset - best_lag) / 1000]
        for a, b in wide_dips
    ],
    "audio_peak": float(np.abs(audio).max()), "audio_tone_median_rms": audio_median,
    "audio_tone_minimum_rms": float(audio_segment.min()),
    "source_frames": 480000, "tx_packets": len(traces),
    "drain_padding_frames": sum(int(t["padding_frames"]) for t in traces),
}
print(json.dumps(result, indent=2))
clip_first, clip_last = max(0, audio_onset - 250), audio_onset + 10250
with (WORK_DIR / f"{PREFIX}-k3-vhf-clip.wav").open("xb") as output:
    with wave.open(output, "wb") as file:
        file.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
        file.writeframes(audio_bytes[clip_first * 96:clip_last * 96])
