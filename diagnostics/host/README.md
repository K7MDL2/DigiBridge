# Host diagnostics

These are standalone diagnostic scripts, collected without capture files,
recordings, vendor packages, or credentials. Run them with Python 3.11 or
another compatible Python and install only the dependencies needed by the
script (`..\requirements.txt`). This collection does not install dependencies
or execute scripts automatically.

## Offline analysis

For capture-based tools, `--work-dir` defaults to the current directory and
names the directory containing the input files. Relative `--iq` paths are
resolved from that directory; `--iq` is explicit wherever IQ analysis is
requested. Absolute paths remain absolute.

* `analyze_hl2_data.py --prefix hl2-data --work-dir <capture-dir> --iq <IQ.wav>`
  reads `<prefix>-client.txt`, `<prefix>-audio.txt`,
  `<prefix>-k3-vhf.wav`, and the explicitly supplied IQ WAV. It prints metrics
  and writes `<prefix>-k3-vhf-clip.wav` with exclusive-create semantics; it
  will not overwrite an existing clip.
* `correlate_hcd_rf.py --prefix <prefix> --work-dir <capture-dir>` reads
  `<prefix>-uart.txt`. Add `--rf --iq <IQ.wav>` to also read
  `<prefix>-analysis.json` and correlate RF dips. RF mode requires explicit
  IQ input.
* `correlate_usb_rf_windows.py --prefix <prefix> --work-dir <capture-dir> --iq <IQ.wav>`
  reads `<prefix>-analysis.json`, `<prefix>-uart.txt`, and
  `<prefix>-k3-vhf.wav`, plus the explicit IQ WAV.
* `packet_headers.py <capture.pcapng> <start-epoch> <end-epoch> --work-dir <capture-dir>`
  reads a header-only pcapng capture. It accepts only the documented limited
  link types, rejects captured frames over 72 bytes, and restricts selected
  traffic to the configured TCI endpoint.

RF analysis expects the IQ format validated by the scripts: a 384 ksample/s
float32 complex WAV. The analysis thresholds, timing windows, assertions,
packet formats, output metrics, and existing TX duration limits are retained.
Keep source evidence separate from generated output; the analyzer refuses to
replace its clip, and the observer also creates its output exclusively.

## Observation and active checks

These commands interact with live devices or start capture processes. They are
not offline analysis and were not run as part of this collection.

* `observe_k3_tune.py uart --seconds 180 --serial-port COM52` passively reads
  the selected serial port (default `COM52`, 115200 baud, DTR/RTS low). Audio
  mode captures from the named Windows WASAPI device (default
  `K3-VHF USB Audio In (3- USB Audio Device)`) and writes a WAV:
  `observe_k3_tune.py audio --seconds 180 --output tune.wav --work-dir <dir>`.
  Relative output names are placed in `--work-dir`; the 180-second ceiling,
  positive-duration check, sample format, and exclusive-create behavior remain
  unchanged. `--audio-device-name` selects a different exact device name.
* `control_probe.py [host:port] [seconds] [half-duplex|full-duplex] [receive-stall]`
  is an active TCI control/TX test, not a passive probe. Its default endpoint
  is `192.168.137.91:50001`; TCI uses port 50001. It changes VFO/mode, sends
  CAT PTT commands and synthetic TX audio, exercises watchdog/disconnect
  behavior, and attempts to unkey/restore settings in its cleanup. It can key
  a connected radio and transmit; use only with an authorized, safely
  configured test station. Its TX tone-duration limit remains 30 seconds.
  Adapt the endpoint and hardware-specific expectations before use.
* `check_tx_padding.py` runs a local loopback WebSocket test: it binds
  `127.0.0.1` on an ephemeral port and launches the Windows native
  `sdroxide` `tx_check.exe`. It does not connect to a radio. The current script
  expects that executable at
  `D:\Documents\GitHub\sdroxide\target\x86_64-pc-windows-gnu\debug\examples\tx_check.exe`
  and prepends `D:\msys64\mingw64\bin` and `D:\msys64\usr\bin` to the child
  process PATH. These are adaptation points for another Windows host. It
  requires `websockets` and the matching native client; it is not a project
  build command.
* `baseline_tci_observer.py --work-dir <output-dir>` launches Wireshark
  `tshark.exe` to passively capture loopback WebSocket traffic for up to 300
  seconds. It uses the fixed `\Device\NPF_Loopback` interface and TCP port
  40004, requires Wireshark/Npcap, and creates
  `sdroxide-deskhpsdr-baseline.jsonl` exclusively in the work directory.
  The executable path (`C:\Program Files\Wireshark\tshark.exe`), interface,
  and port are host-specific adaptation points. It records protocol/header
  metadata and aggregate TX levels, not audio samples.

`numpy` is used by RF/audio analysis and observation; `websockets` by the
control and loopback tools; `pyserial` and `sounddevice` by serial/audio
observation. `tshark.exe`, Npcap, and the native TX client are external
Windows dependencies and are not Python packages. No hardware, serial port,
network endpoint, RF path, package installation, flashing, or project build
was accessed for this collection.

## Windows Packet Monitor

The two PowerShell tools use Windows `pktmon.exe`, not Wireshark. Run from a
directory reserved for new evidence, or specify `-WorkDir <existing-dir>`;
they refuse to replace their reports/captures.

* `pktmon-inspect.ps1` reads global capture status, filters and component IDs.
* `pktmon-capture.ps1 -Address <bridge-IP> -Component <ID>` requires elevated
  privileges and exclusive use of Packet Monitor. It refuses an existing
  capture or filters, adds one IPv4/TCP/50001 filter, captures 40-byte headers
  for 65 seconds with a 64 MB circular ETL, stops its capture, checks that its
  filters have not changed before removing them, and converts the chosen
  component to pcapng. A zero-packet result is an error. Packet Monitor is
  machine-global: coordinate its use with other users before running it.
  Status/filter parsing expects the English Windows messages of the original
  test host.

These scripts were syntax-checked only; no Packet Monitor command was run
while collecting the suite.
