import argparse
import json
from pathlib import Path

import numpy as np

from correlate_usb_rf_windows import iq_envelopes, report_fields, tone_end_ms


def records(text, marker):
    return [report_fields(line, marker) for line in text.splitlines() if marker in line]


def validate(text):
    summary = report_fields(text, "TX HCD summary: ")
    maxima = report_fields(text, "TX HCD maxima: ")
    header = report_fields(text, "TX HCD windows: ")
    rearms = records(text, "TX HCD rearm: ")
    windows = records(text, "TX HCD window: ")
    usb = report_fields(text, "TX USB timing: ")
    assert summary["completed"] == summary["dispatched"] > 0
    assert summary["stale"] == maxima["dropped"] == header["out_of_range"] == 0
    assert summary["start_us"] == usb["start_us"]
    assert maxima["retained"] == maxima["rearms"] == len(rearms)
    assert summary["ep"] & 0x80 == 0
    assert header["width_us"] == 500000 and header["capacity"] == 32
    assert len({(e["index"], e["kind"]) for e in windows}) == len(windows)
    assert 0 <= header["used"] <= 32
    for event in windows:
        assert event["kind"] in (0, 1) and 0 <= event["index"] < header["used"]
        assert event["count"] > 0 and event["at_us"] // 500000 == event["index"]
        assert 0 < event["sequence"] <= summary["completed"]
        threshold = summary["frame_us"] + (summary["urb_us"] if event["kind"] == 0 else 0)
        assert event["delta_us"] > threshold
    for kind, count_key, max_key in (
        (0, "done_gaps", "done_gap_us"),
        (1, "dispatch_delays", "dispatch_delay_us"),
    ):
        selected = [e for e in windows if e["kind"] == kind]
        assert sum(e["count"] for e in selected) == maxima[count_key]
        if selected:
            assert max(e["delta_us"] for e in selected) == maxima[max_key]
    assert rearms and rearms[0]["completed"] == 0
    assert rearms[0]["last_done_us"] == rearms[0]["last_dispatch_us"] == -1
    assert [e["index"] for e in rearms] == list(range(len(rearms)))
    assert all(a["at_us"] < b["at_us"] for a, b in zip(rearms, rearms[1:]))
    for event in rearms:
        assert event["start_index"] == (event["frame"] + 4) % 64
        assert event["core"] in (0, 1)
        assert event["at_us"] >= 0 and event["pending"] >= 0 and event["done"] >= 0
        if event["completed"]:
            assert 0 <= event["last_done_us"] <= event["at_us"]
            assert -1 <= event["last_dispatch_us"] <= event["at_us"]
    return summary, maxima, rearms, windows, usb


def match(rearms, dips, field, offset_us=0, bounds=(0.5, 9.5)):
    pairs = []
    for event in rearms:
        start = event[field] / 1000000
        if not event["completed"] or not bounds[0] <= start < bounds[1]:
            continue
        shifted = start + offset_us / 1000000
        nearest = min(range(len(dips)), key=lambda i: abs(dips[i][0] - shifted)) if dips else None
        error = (dips[nearest][0] - shifted) * 1000 if nearest is not None else None
        pairs.append({
            "rearm_index": event["index"], "completed": event["completed"],
            "observation_seconds": shifted, "nearest_rf_dip": nearest,
            "start_error_ms": error,
            "matched_within_1ms": error is not None and abs(error) <= 1,
        })
    matched = [p for p in pairs if p["matched_within_1ms"]]
    return {
        "matched": len(matched), "selected": len(pairs),
        "unique_rf_matches": len({p["nearest_rf_dip"] for p in matched}),
        "pairs": pairs,
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--prefix", required=True)
    parser.add_argument("--work-dir", type=Path, default=Path.cwd())
    parser.add_argument("--rf", action="store_true")
    parser.add_argument("--iq", type=Path)
    args = parser.parse_args()
    if args.rf and args.iq is None:
        parser.error("--rf requires --iq for full-tone correlation")
    text = (args.work_dir / f"{args.prefix}-uart.txt").read_text()
    summary, maxima, rearms, windows, usb = validate(text)
    result = {
        "summary": summary, "maxima": maxima, "rearms": rearms,
        "window_records": len(windows),
        "hcd_excess_us": summary["last_done_us"] - summary["first_done_us"]
        - (summary["completed"] - 1) * summary["urb_us"],
        "usb_excess_us": usb["last_complete_us"] - usb["first_complete_us"]
        - (usb["completed"] - 1) * usb["urb_us"],
        "limitation": "ISR observation, not hardware/interrupt-entry latency or a USB bus trace",
    }
    if args.rf:
        metrics = json.loads((args.work_dir / f"{args.prefix}-analysis.json").read_text())
        assert metrics["source_frames"] == 480000
        dips = metrics["iq_dips_relative_seconds"]
        result["alignment"] = "RF detected-onset-relative; USB resume-relative; no fitted offset or slope"
        result["rf_dip_groups"] = len(dips)
        result["comparisons"] = {
            field: match(rearms, dips, field)
            for field in ("last_done_us", "at_us", "last_dispatch_us")
        }
        packet_origin_adjust_us = summary["urb_us"] - (
            summary["first_done_us"] - summary["start_us"]
        )
        result["packet_timeline_model"] = {
            "origin_adjust_us": packet_origin_adjust_us,
            "derivation": "First packet ~= first ISR done - (URB duration - frame); "
            "first missing packet ~= last ISR done + frame",
            "limitation": "Nominal packet timing inferred from ISR observations, not measured bus/DAC timing",
        }
        result["packet_timeline_comparison"] = match(
            rearms, dips, "last_done_us", packet_origin_adjust_us
        )
        iq_path = args.iq if args.iq.is_absolute() else args.work_dir / args.iq
        carrier, _ = iq_envelopes(iq_path, metrics)
        end = tone_end_ms(carrier, metrics["iq_tone_median"])
        mask = carrier[:end] < metrics["iq_tone_median"] / 2
        edges = np.diff(np.r_[False, mask, False].astype(int))
        full_dips = [
            [int(a) / 1000, int(b) / 1000]
            for a, b in zip(np.flatnonzero(edges == 1), np.flatnonzero(edges == -1))
        ]
        result["full_rf_dips_seconds"] = full_dips
        result["full_packet_timeline_comparison"] = match(
            rearms, full_dips, "last_done_us", packet_origin_adjust_us, (0, end / 1000)
        )
        result["fixed_offset_controls"] = {
            str(offset): match(rearms, dips, "last_done_us", packet_origin_adjust_us + offset)["matched"]
            for offset in (-250000, -100000, -50000, 50000, 100000, 250000)
        }
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
