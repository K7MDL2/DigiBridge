import asyncio
import os
import re
import struct

import websockets


async def main():
    wire_padding = []
    header = [0] * 16
    header[1], header[2], header[5], header[6], header[7] = 48000, 3, 3840, 3, 2
    chrono = struct.pack("<16I", *header)

    async def serve(ws):
        await ws.send(
            "protocol:ExpertSDR3,1.9;device:DigiBridge;receive_only:false;"
            "trx_count:1;channels_count:1;audio_samplerate:48000;"
            "audio_stream_sample_type:float32;audio_stream_channels:2;"
            "vfo:0,0,14074000;modulation:0,digu;start;ready;"
        )
        keyed = False
        next_credit = 0.0
        try:
            while True:
                now = asyncio.get_running_loop().time()
                if keyed and now >= next_credit:
                    await ws.send(chrono)
                    next_credit = now + 0.04
                try:
                    message = await asyncio.wait_for(ws.recv(), 0.01)
                except asyncio.TimeoutError:
                    continue
                if isinstance(message, str):
                    for command in message.split(";"):
                        if command.startswith("trx:0,true"):
                            keyed = True
                        elif command.startswith("trx:0,false"):
                            keyed = False
                else:
                    words = struct.unpack("<16I", message[:64])
                    assert words[6] == 2 and words[7] == 2
                    assert len(message) == 64 + words[5] * 4
                    values = struct.unpack(f"<{words[5]}f", message[64:])
                    assert values[::2] == values[1::2]
                    trailing = 0
                    for value in reversed(values[::2]):
                        if value != 0:
                            break
                        trailing += 1
                    wire_padding.append(trailing)
        except websockets.ConnectionClosed:
            return

    async with websockets.serve(serve, "127.0.0.1", 0) as server:
        port = server.sockets[0].getsockname()[1]
        env = dict(os.environ)
        env["RUST_LOG"] = "sdroxide_tci=trace"
        env["PATH"] = r"D:\msys64\mingw64\bin;D:\msys64\usr\bin;" + env["PATH"]
        process = await asyncio.create_subprocess_exec(
            r"D:\Documents\GitHub\sdroxide\target\x86_64-pc-windows-gnu\debug\examples\tx_check.exe",
            f"127.0.0.1:{port}", "0.5", "--yes",
            env=env, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT,
        )
        stdout, _ = await asyncio.wait_for(process.communicate(), 10)
        assert process.returncode == 0, stdout.decode()
    text = re.sub(r"\x1b\[[0-9;]*m", "", stdout.decode())
    print(text)
    records = [
        dict(re.findall(r"\b([a-z_]+)=(\d+|true|false)", line))
        for line in text.splitlines() if "TCI TX packet padding" in line
    ]
    summary_lines = [line for line in text.splitlines() if "TCI TX padding summary" in line]
    assert len(summary_lines) == 1
    summary = dict(re.findall(r"\b([a-z_]+)=(\d+)", summary_lines[0]))
    assert len(records) == len(wire_padding) == int(summary["packets"])
    assert [int(record["padding_frames"]) for record in records] == wire_padding
    written = int(re.search(r"; (\d+) samples ", text).group(1))
    assert sum(int(record["source_frames"]) for record in records) == written
    assert int(summary["source_frames"]) == written
    for phase in ("startup", "stream", "drain"):
        selected = [
            record for record in records
            if ("startup" if record["from_ring"] == "false"
                else "drain" if record["draining"] == "true" else "stream") == phase
        ]
        assert int(summary[f"{phase}_padding_frames"]) == sum(
            int(record["padding_frames"]) for record in selected
        )
    assert int(summary["drain_padding_frames"]) > 0
    assert int(summary["stream_padding_frames"]) == 0
    print(f"PASS: {len(records)} packet traces match wire padding and phase totals; "
          f"{written} source frames preserved. Loopback only; no radio connection.")


asyncio.run(main())
