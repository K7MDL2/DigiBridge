import argparse
import bisect
import collections
import datetime
import pathlib
import socket
import struct


def packets(path):
    interfaces = []
    with pathlib.Path(path).open("rb") as stream:
        while header := stream.read(8):
            if len(header) != 8:
                raise ValueError("Truncated pcapng block header")
            kind, length = struct.unpack("<II", header)
            if length < 12 or length % 4:
                raise ValueError("Invalid pcapng block length")
            body = stream.read(length - 8)
            if len(body) != length - 8 or struct.unpack_from("<I", body, len(body) - 4)[0] != length:
                raise ValueError("Truncated or inconsistent pcapng block")
            if kind == 0x0A0D0D0A:
                if struct.unpack_from("<I", body)[0] != 0x1A2B3C4D:
                    raise ValueError("Only little-endian capture sections are supported")
                interfaces = []
            elif kind == 1:
                link, _, snap = struct.unpack_from("<HHI", body)
                resolution = 1e-6
                offset = 8
                while offset + 4 < len(body) - 4:
                    code, size = struct.unpack_from("<HH", body, offset)
                    if code == 0:
                        break
                    if offset + 4 + size > len(body) - 4:
                        raise ValueError("Invalid pcapng interface option")
                    if code == 9:
                        value = body[offset + 4]
                        resolution = 2 ** -(value & 127) if value & 128 else 10 ** -value
                    offset += 4 + ((size + 3) & ~3)
                interfaces.append((link, resolution, snap))
            elif kind == 6:
                interface, high, low, captured, original = struct.unpack_from("<5I", body)
                link, resolution, _ = interfaces[interface]
                if link not in (1, 101, 228):
                    raise ValueError(f"Unsupported capture link type {link}")
                if captured > 72:
                    raise ValueError(f"Header-only capture limit exceeded: {captured}")
                frame = body[20:20 + captured]
                if frame[0] >> 4 == 4:
                    ip = 0
                elif struct.unpack_from("!H", frame, 12)[0] == 0x0800:
                    ip = 14
                else:
                    control = struct.unpack_from("<H", frame)[0]
                    if (control >> 2) & 3 != 2:
                        raise ValueError("Expected raw Wi-Fi data frame")
                    wifi_header = 30 if (control >> 8) & 3 == 3 else 24
                    if (control >> 4) & 8:
                        wifi_header += 2
                        if control & 0x8000:
                            wifi_header += 4
                    if frame[wifi_header:wifi_header + 8] != bytes.fromhex("aaaa030000000800"):
                        raise ValueError("Expected Wi-Fi LLC/SNAP IPv4 header")
                    ip = wifi_header + 8
                ip_header = (frame[ip] & 15) * 4
                tcp = ip + ip_header
                if frame[ip + 9] != 6 or tcp + 16 > len(frame):
                    raise ValueError("Capture lacks TCP sequence/ACK/window headers")
                source = socket.inet_ntoa(frame[ip + 12:ip + 16])
                destination = socket.inet_ntoa(frame[ip + 16:ip + 20])
                sport, dport, sequence, ack, offset_flags, window = struct.unpack_from("!HHIIHH", frame, tcp)
                tcp_header = (offset_flags >> 12) * 4
                if captured > tcp + tcp_header:
                    raise ValueError("Capture extends beyond TCP headers")
                ip_length = struct.unpack_from("!H", frame, ip + 2)[0]
                payload = ip_length - ip_header - tcp_header
                if payload < 0 or original < ip + ip_length:
                    raise ValueError("Invalid original packet lengths")
                yield {
                    "time": ((high << 32) | low) * resolution,
                    "source": source, "destination": destination,
                    "sport": sport, "dport": dport, "seq": sequence,
                    "ack": ack, "flags": offset_flags & 511,
                    "window": window, "payload": payload,
                }


def add_range(ranges, start, end):
    index = bisect.bisect_left(ranges, (start,))
    if index and ranges[index - 1][1] >= start:
        index -= 1
    stop = index
    overlap = 0
    left, right = start, end
    while stop < len(ranges) and ranges[stop][0] <= end:
        low, high = ranges[stop]
        overlap += max(0, min(end, high) - max(start, low))
        left, right = min(left, low), max(right, high)
        stop += 1
    ranges[index:stop] = [(left, right)]
    return overlap


def analyze(path, start, end):
    records = list(packets(path))
    if not records:
        raise ValueError("Capture contains no packets")
    print(f"Captured {len(records)} header-only packets; "
          f"UTC {datetime.datetime.fromtimestamp(records[0]['time'], datetime.timezone.utc).isoformat()} "
          f"through {datetime.datetime.fromtimestamp(records[-1]['time'], datetime.timezone.utc).isoformat()}")
    selected = [item for item in records if start <= item["time"] <= end]
    flows = collections.defaultdict(list)
    for item in selected:
        if item["source"] == "192.168.137.213" and item["sport"] == 50001:
            key = (item["dport"], "ESP->PC")
        elif item["destination"] == "192.168.137.213" and item["dport"] == 50001:
            key = (item["sport"], "PC->ESP")
        else:
            raise ValueError("Capture contains traffic outside the approved TCI endpoint")
        flows[key].append(item)
    if not selected:
        raise ValueError("No packets in requested time window")
    for key, flow in sorted(flows.items()):
        data = [item for item in flow if item["payload"]]
        ranges = []
        repeated = []
        base = data[0]["seq"] if data else 0
        for item in data:
            relative = (item["seq"] - base) & 0xFFFFFFFF
            overlap = add_range(ranges, relative, relative + item["payload"])
            if overlap:
                repeated.append((item["time"], item["payload"], overlap))
        gaps = sorted(
            ((b["time"] - a["time"], a["time"], b["time"])
             for a, b in zip(data, data[1:])), reverse=True)
        windows = [item["window"] for item in flow]
        covered = sum(high - low for low, high in ranges)
        span = ranges[-1][1] - ranges[0][0] if ranges else 0
        print(f"Flow {key}: packets={len(flow)} data_packets={len(data)} "
              f"data_bytes={sum(item['payload'] for item in data)} "
              f"repeated_range_candidates={len(repeated)} "
              f"zero_windows={windows.count(0)} raw_window_min={min(windows)} "
              f"sequence_span={span} observed_unique_bytes={covered} capture_holes={span-covered}")
        print("Payload length counts:", collections.Counter(item["payload"] for item in data).most_common(8))
        for gap, before, after in gaps[:5]:
            print(f"  data gap={gap * 1000:.3f} ms wall={before:.6f}..{after:.6f}")
        for timestamp, length, overlap in repeated[:12]:
            print(f"  repeated-range wall={timestamp:.6f} length={length} overlap={overlap}")
    return records


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=pathlib.Path)
    parser.add_argument("start", type=float)
    parser.add_argument("end", type=float)
    parser.add_argument("--work-dir", type=pathlib.Path, default=pathlib.Path.cwd())
    args = parser.parse_args()
    capture = args.capture
    if not capture.is_absolute():
        capture = args.work_dir / capture
    analyze(capture, args.start, args.end)
