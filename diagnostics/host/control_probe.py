import asyncio
import collections
import math
import re
import struct
import time
import sys

import websockets

URI = "ws://" + (sys.argv[1] if len(sys.argv) > 1 else "192.168.137.91:50001") + "/"
TONE_SECONDS = float(sys.argv[2]) if len(sys.argv) > 2 else 3
if not 0 < TONE_SECONDS <= 30:
    raise ValueError("Tone duration must be greater than zero and at most 30 seconds")
if len(sys.argv) > 3 and sys.argv[3] not in ("half-duplex", "full-duplex"):
    raise ValueError("Audio behavior must be half-duplex or full-duplex")
EXPECT_RX_MUTED = len(sys.argv) > 3 and sys.argv[3] == "half-duplex"
if len(sys.argv) > 4 and sys.argv[4] != "receive-stall":
    raise ValueError("Optional diagnostic must be receive-stall")
TEST_RECEIVE_STALL = len(sys.argv) > 4


async def receive(ws, state, timeout=3):
    message = await asyncio.wait_for(ws.recv(), timeout)
    if isinstance(message, str):
        for command in message.split(";"):
            match = re.fullmatch(r"vfo:0,0,(\d+)", command)
            if match:
                state["hz"] = int(match[1])
            match = re.fullmatch(r"modulation:0,(\w+)", command)
            if match:
                state["mode"] = match[1]
            match = re.fullmatch(r"trx:0,(true|false)", command)
            if match:
                state["ptt"] = match[1] == "true"
            match = re.fullmatch(r"tx_enable:0,(true|false)", command)
            if match:
                state["tx_ready"] = match[1] == "true"
    return message


async def wait_state(ws, state, key, expected, timeout=3):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        await receive(ws, state, deadline - time.monotonic())
        if state.get(key) == expected:
            return
    raise AssertionError(f"{key} did not become {expected}: {state}")


async def connect(wait_for_rx=False):
    ws = await websockets.connect(URI, max_size=32768, ping_interval=None)
    state = {}
    await receive(ws, state, 5)
    print(f"Handshake: {state}", flush=True)
    assert state.get("hz") and state.get("mode") and state.get("tx_ready")
    if wait_for_rx and state.get("ptt") is True:
        await wait_state(ws, state, "ptt", False, 1.5)
    assert state.get("ptt") is False
    return ws, state


async def main():
    ws, state = await connect()
    original_hz = state["hz"]
    original_mode = state["mode"]
    mode_changed = False
    try:
        target = original_hz + 1000
        await ws.send(f"vfo:0,0,{target};")
        await wait_state(ws, state, "hz", target)
        print(f"VFO write/readback passed: {original_hz} -> {target}", flush=True)
        await ws.send(f"vfo:0,0,{original_hz};")
        await wait_state(ws, state, "hz", original_hz)

        if original_mode in ("lsb", "usb", "am", "nfm", "digu", "digl"):
            target_mode = "lsb" if original_mode == "usb" else "usb"
            await ws.send(f"modulation:0,{target_mode};")
            mode_changed = True
            await wait_state(ws, state, "mode", target_mode)
            await ws.send(f"modulation:0,{original_mode};")
            await wait_state(ws, state, "mode", original_mode)
            mode_changed = False
            print(f"Mode write/readback passed and restored: {original_mode}", flush=True)
        else:
            print("Skipping mode switch because TCI cannot preserve CW reverse.", flush=True)

        await ws.send("audio_start:0;")
        rx_frames = 0
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            message = await receive(ws, state)
            if isinstance(message, bytes):
                header = struct.unpack_from("<16I", message)
                if header[6] == 1:
                    assert header[1] == 48000 and header[2] == 3 and header[7] == 2
                    assert len(message) == 64 + header[5] * 4
                    rx_frames += header[5] // 2
        print(f"Live receive: {rx_frames} stereo frames in approximately 20 seconds", flush=True)

        await ws.send("trx:0,true;")
        await wait_state(ws, state, "ptt", True)
        await ws.send("trx:0,false;")
        await wait_state(ws, state, "ptt", False)
        print("CAT PTT ON/OFF readback passed.", flush=True)

        await ws.send("trx:0,true,tci;")
        await wait_state(ws, state, "ptt", True)
        header = [0] * 16
        header[1], header[2], header[5], header[6], header[7] = 48000, 3, 1920, 2, 2
        packet_cache = {}
        count = 0
        tx_frames = 0
        rx_during_tx = 0
        tone_started = time.perf_counter()
        previous_chrono = None
        deferred_messages = collections.deque()
        stall_chronos = 0
        deadline = time.monotonic() + TONE_SECONDS
        while time.monotonic() < deadline:
            if deferred_messages:
                message, received_at = deferred_messages.popleft()
            else:
                message = await receive(ws, state)
                received_at = time.perf_counter()
            if isinstance(message, bytes):
                chrono = struct.unpack_from("<16I", message)
                if chrono[6] == 1:
                    rx_during_tx += chrono[5] // 2
                if chrono[6] == 3:
                    chrono_at = received_at
                    prepare_at = time.perf_counter()
                    chrono_gap = 0 if previous_chrono is None else chrono_at - previous_chrono
                    previous_chrono = chrono_at
                    floats = chrono[5]
                    assert len(message) == 64 and 0 < floats <= 4096 and floats % 2 == 0
                    assert chrono[1] == 48000 and chrono[2] == 3 and chrono[7] == 2
                    key = (floats, tx_frames % 48)
                    if key not in packet_cache:
                        tx_header = header.copy()
                        tx_header[5] = floats
                        samples = [0.02 * math.sin(2 * math.pi * ((tx_frames + i) % 48) / 48)
                                   for i in range(floats // 2)]
                        packet_cache[key] = struct.pack("<16I", *tx_header) + struct.pack(
                            f"<{floats}f", *(sample for sample in samples for _ in range(2))
                        )
                    send_at = time.perf_counter()
                    if TEST_RECEIVE_STALL and count == 24:
                        from websockets.frames import Frame, Opcode

                        wire = Frame(Opcode.BINARY, packet_cache[key]).serialize(mask=True)
                        ws.transport.write(wire[:4096])
                        stall_deadline = time.perf_counter() + 0.120
                        print(f"Partial TX frame started wall={time.time():.6f}", flush=True)
                        try:
                            while time.perf_counter() < stall_deadline:
                                try:
                                    queued = await receive(ws, state, stall_deadline - time.perf_counter())
                                except TimeoutError:
                                    break
                                arrival = time.perf_counter()
                                deferred_messages.append((queued, arrival))
                                if isinstance(queued, bytes) and struct.unpack_from("<16I", queued)[6] == 3:
                                    stall_chronos += 1
                                    print(f"Chrono before TX frame tail: delay_ms={(arrival-send_at)*1000:.1f}",
                                          flush=True)
                        finally:
                            ws.transport.write(wire[4096:])
                            print(f"Partial TX frame tail sent wall={time.time():.6f}; "
                                  f"chronos_during_stall={stall_chronos}", flush=True)
                    else:
                        await ws.send(packet_cache[key])
                    sent_at = time.perf_counter()
                    count += 1
                    tx_frames += floats // 2
                    if count <= 5 or count % 50 == 0 or chrono_gap > 0.080 or sent_at - chrono_at > 0.010:
                        print(f"Client TX n={count} wall={time.time():.6f} "
                              f"tone_ms={(sent_at - tone_started) * 1000:.1f} "
                              f"chrono_gap_ms={chrono_gap * 1000:.1f} "
                              f"deferred_ms={(prepare_at - chrono_at) * 1000:.1f} "
                              f"prepare_ms={(send_at - prepare_at) * 1000:.1f} "
                              f"send_ms={(sent_at - send_at) * 1000:.1f}", flush=True)
        await ws.send("trx:0,false;")
        await wait_state(ws, state, "ptt", False)
        print(f"TX audio: {count} packets, {tx_frames} stereo frames in {TONE_SECONDS:g}s; CAT RX confirmed.", flush=True)
        if EXPECT_RX_MUTED:
            print(f"Network RX during TX: {rx_during_tx} frames (expected zero).", flush=True)
            resumed_frames = 0
            deadline = time.monotonic() + 2
            while time.monotonic() < deadline:
                message = await receive(ws, state)
                if isinstance(message, bytes):
                    rx_header = struct.unpack_from("<16I", message)
                    if rx_header[6] == 1:
                        assert rx_header[1] == 48000 and rx_header[7] == 2
                        assert len(message) == 64 + rx_header[5] * 4
                        resumed_frames += rx_header[5] // 2
            assert resumed_frames >= 91200, f"RX did not resume at 48 kHz: {resumed_frames} frames"
            print(f"RX resumed: {resumed_frames} stereo frames in approximately two seconds.", flush=True)
        minimum_frames = int(48000 * TONE_SECONDS * 0.98)
        if tx_frames < minimum_frames:
            print(f"FAILED TX pacing threshold: {tx_frames} < {minimum_frames} frames; continuing fail-safe checks.", flush=True)

        await ws.send("trx:0,true,tci;")
        await wait_state(ws, state, "ptt", True)
        credits = 0
        while credits < 2048:
            message = await receive(ws, state)
            if isinstance(message, bytes):
                chrono = struct.unpack_from("<16I", message)
                if chrono[6] == 3:
                    credits += chrono[5] // 2
        large_header = header.copy()
        large_header[5] = 4096
        large_samples = [0.02 * math.sin(2 * math.pi * i / 48) for i in range(2048)]
        await ws.send(struct.pack("<16I", *large_header) + struct.pack(
            "<4096f", *(sample for sample in large_samples for _ in range(2))
        ))
        await wait_state(ws, state, "ptt", False, 2)
        print("Maximum-size TX frame accepted; missing subsequent audio watchdog unkeyed the radio.", flush=True)

        await ws.send("trx:0,true,tci;")
        await wait_state(ws, state, "ptt", True)
        await wait_state(ws, state, "ptt", False, 2)
        print("No-audio startup watchdog unkeyed the radio.", flush=True)

        await ws.send("trx:0,true;")
        await wait_state(ws, state, "ptt", True)
        disconnect_at = time.monotonic()
        await ws.close()
        await asyncio.sleep(0.5)
        ws, state = await connect(wait_for_rx=True)
        disconnect_seconds = time.monotonic() - disconnect_at
        assert disconnect_seconds < 2, f"Disconnect RX confirmation took {disconnect_seconds:.3f}s"
        print(f"Disconnect fail-safe: CAT RX confirmed in {disconnect_seconds:.3f}s.", flush=True)
    finally:
        try:
            await ws.send(f"trx:0,false;vfo:0,0,{original_hz};")
            if mode_changed:
                await ws.send(f"modulation:0,{original_mode};")
            await asyncio.sleep(0.6)
        except websockets.ConnectionClosed:
            print("Control socket closed; disconnect fail-safe must provide RX.", flush=True)
        finally:
            await ws.close()
    assert tx_frames >= minimum_frames, f"TX pacing too slow: {tx_frames} stereo frames in {TONE_SECONDS:g} seconds"
    if TEST_RECEIVE_STALL:
        assert count >= 25 and stall_chronos > 0, "No chrono arrived during the controlled payload stall"
    if EXPECT_RX_MUTED:
        assert rx_during_tx == 0, f"Network RX did not pause: {rx_during_tx} frames during TX"
    print("Controlled hardware checks completed; radio left in RX.", flush=True)


asyncio.run(main())
