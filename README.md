# DigiBridge

DigiBridge is an ESP32-S3 TCI server that bridges a DigiRig Mobile's
USB CAT serial and bidirectional audio to a conventional radio over Wi-Fi.
The initial hardware validation used an ESP32-S3-USB-OTG board and Elecraft K3;
ESP32-S3-DevKitC-1 board support is now selectable in `menuconfig` alongside
ESP32-S3-USB-OTG. Other boards and radios are not yet qualified.

## Current capabilities and limits

* DigiRig USB hub, CP210x CAT serial and 48 kHz USB audio hosting.
* K3 frequency/mode readback, optional tuning, and separately gated CAT PTT.
* 48 kHz stereo float32 TCI receive/transmit audio on WebSocket port 50001,
  with one client. The K3 USB receive source is mono.
* Bounded transmit buffering and automatic RX requests on missing audio,
  connection loss and control/output failure. These are not hardware interlocks.
* A priority-20 scheduling experiment passed independent ten-second RF/audio
  validation without the previously reproduced dropouts. Normal flag-off UAC
  priority remains 5; longer client reliability and measured FT8 TX-tail
  qualification remain pending.
* On 2026-12-05, the operator reported a successful 40 m FT8 contact with
  clean-looking and clean-sounding monitoring on K3-VHF. This is a real
  application-contact milestone, not a timed waveform or endurance test.
  The operator also reports 44 decodes per cycle, including weak and overlapping
  signals, providing additional functional receive-path evidence.

No IQ stream, authentication or encryption is implemented. Use only on a
trusted LAN; do not expose the TCI port to the internet. Keep transmission
safely inhibited until the entire hardware/radio configuration is verified.

## Repository layout

| Location | Purpose |
| --- | --- |
| [main](main) | Application entry point (`main.cpp`), board config (`board_config.h`), USB, CAT, TCI and audio code |
| [config](config) | Board (`sdkconfig.devkitc1`, `sdkconfig.otg`) and application profiles |
| [diagnostics](diagnostics/README.md) | Retained diagnostic/experimental profiles, Kconfig, USB instrumentation and host tools/tests |
| [docs/development.md](docs/development.md) | Changelog, design history, measurements and qualification records |

ESP-IDF entry files, the base [sdkconfig.defaults](sdkconfig.defaults), dependency
lock and partition tables remain at the root. Local builds, generated
configurations, managed components and editor settings are ignored by Git.

## Build configuration

The tested toolchain is ESP-IDF 6.1 for `esp32s3`. In VS Code, use the ESP-IDF
extension to configure and build. Choose an isolated build directory and
generated configuration for each profile; defaults do not override an existing
generated configuration.

For **TCI RX and TX on ESP32-S3-DevKitC-1**, select `ESP32-S3-DevKitC-1` under
**DigiBridge -> Target board** (or layer [config/sdkconfig.devkitc1](config/sdkconfig.devkitc1)
with [config/sdkconfig.tci-rx](config/sdkconfig.tci-rx) and [config/sdkconfig.tci-tx](config/sdkconfig.tci-tx)).

For **receive-only TCI on the ESP32-S3-USB-OTG board**, set:

```json
{
    "idf.buildPath": "build-tci",
    "idf.sdkconfigFilePath": "build-tci/sdkconfig",
    "idf.sdkconfigDefaults": [
        "sdkconfig.defaults",
        "config/sdkconfig.otg",
        "config/sdkconfig.tci-rx"
    ]
}
```

Append [config/sdkconfig.tci-control](config/sdkconfig.tci-control) for tuning
and mode control without PTT/TX audio. Instead append
[config/sdkconfig.tci-tx](config/sdkconfig.tci-tx) to enable CAT PTT, TCI
transmit audio, and half-duplex network receive muting.

Kconfig separates normal production settings from diagnostics:

* **DigiBridge**: target board (`ESP32-S3-DevKitC-1` or `ESP32-S3-USB-OTG`),
  TCI RX audio, CAT frequency/mode control, CAT PTT, TCI TX audio, and
  half-duplex RX muting.
* **DigiBridge -> Diagnostics**: retained bench diagnostics and experiments,
  grouped into **CAT and audio bench diagnostics**, **Synthetic audio
  diagnostics**, and **USB and scheduling experiments**. Test presets live in
  [diagnostics/config](diagnostics/config); their existing symbol names,
  dependencies, and default-off safety gates are preserved.

The base configuration alone builds USB-host idle mode without TCI enabled and
defaults to `partitions.csv` (16 MB flash default in `sdkconfig.defaults`).
The `config/sdkconfig.devkitc1` profile selects `ESP32-S3-DevKitC-1` (no
software host VBUS/mux GPIOs, UART0 console only with secondary USB-Serial/JTAG
disabled) and `partitions.csv`. The `config/sdkconfig.otg` profile selects
`ESP32-S3-USB-OTG` with its 8 MB layout (`partitions-otg.csv`) and
GPIO-controlled host power; **do not apply `config/sdkconfig.otg` to a stock
DevKitC-1 or another board**.

Before flashing, verify flash/PSRAM, partition table, native USB routing and
VBUS supply. A full flash can replace the bootloader and partition table;
an app-only update requires confirmed compatibility. Use the USB-UART console
while native USB hosts DigiRig, and follow the firmware's Wi-Fi setup prompts.

## Diagnostics and next hardware check

See [diagnostic usage and safety](diagnostics/README.md) for offline tests,
capture/analysis tools and controlled scheduling profiles. Some legacy probes
can key a radio; they do not run automatically during a build.

The ESP32-S3 supports software Wi-Fi TX limiting. The installed test profile's
PHY ceiling is 20 dBm (100 mW), with no power-reduction option enabled. A new
read-only log in the installed verification image reports the runtime driver
cap after IP acquisition; normal-network startup readback confirmed 20 dBm
(driver raw 80 quarter-dBm). Actual
transmitted power also depends on rate and regulatory limits.

Next hardware TODO: retry a stock ESP32-S3-DevKitC-1 after identifying its exact
module/revision and verifying the soldered jumper's VBUS supply/current and
backfeed protection. Flash, RF-inhibited bench work and RF validation require
separate operator readiness. No power change or new flash is implied by this
repository reorganization.

After restoring missing local SDK Python prerequisites, fresh Windows IDE
builds passed for normal priority 5 and an opt-in priority-20 codec readback
profile. That profile reads hardware volume/mute settings without changing
them. Live RX readback found boost-only hardware volume (0 to +23.8125 dB),
already at its 0 dB minimum. TX startup exposed a shared USB-device open race;
a lifecycle serialization fix built, flashed app-only and opened both streams
in a monitored startup. TX hardware attenuation was verified (-28.375 to
-0.0625 dB, initially -0.25 dB). No gains were changed during that read-only
verification. Serial controls and reboot restoration are now bench-verified;
Linux execution remains untested.

## Serial console commands

In the TX-enabled profile, after entering Wi-Fi credentials privately, use:

```text
help
status
log off
log error
log warn
log tci
log info
tci
tci disconnect
wifi
wifi txpower 2-20
wifi txpower auto
wifi clear
audio
audio rx 50
audio tx 70
```

`help` (or `?`) displays all console commands. `status` prints a rolled-up
snapshot of board/uptime/heap/log level, Wi-Fi, TCI endpoint/client/last
interval, and audio RX/TX state. `log [off|error|warn|tci|info]`
controls background log verbosity so console output and menus do not scroll off
screen (`off` suppresses all logs; `error` shows errors only; `warn` shows
warnings and errors; `tci` shows `tci_rx` info plus warnings/errors; `info`
shows all logs). `tci` prints the server endpoint, connected client IP:port,
streaming state, and K3 VFO status. `tci disconnect` immediately drops the
active TCI client connection. `wifi` shows the associated AP, BSSID, channel,
RSSI, and Wi-Fi TX power mode/limit; `wifi txpower N` pins and saves the Wi-Fi
max TX power (2-20 dBm); `wifi txpower auto` enables automatic close-range
backoff (`20 -> 14 -> 11 -> 8 dBm` when `RSSI >= -45 dBm` and TCI audio drops
exceed 20% with `send` stalls, reverting if ineffective and stepping back up if
`RSSI <= -70 dBm`); `wifi clear` erases saved Wi-Fi SSID/password from NVS so
the next boot prompts for new credentials. Wi-Fi credentials entered on first
boot are saved to NVS and restored automatically on subsequent boots; if Wi-Fi
does not connect within 15 seconds on boot, the console automatically prompts
for new credentials (with background logs muted while typing).

The `audio` examples **change and save levels**. RX is software attenuation:
0% silence, 100% unchanged. TX is USB codec control: 0% mute, 1-100%
quantized within the device's reported dB range; 100% is its maximum, not
the previous setting. Successful changes are saved in NVS and restored
at startup. With no saved settings, existing gains are preserved.
Set commands reject active/pending TX; adjust between radio activity cycles.
The commands are built, host-tested and installed app-only. RF-inhibited
bench checks verified TX 50% (-13.75 dB), TX 100% (-0.25 dB), and TX 0% mute,
including stable actual-state readback and saving. Reboot restored RX 50%
and TX 0%, muted, with underlying TX volume -13.75 dB. TX remains muted
until explicitly set to a nonzero level. These checks do not requalify RF
operation or long-run streaming.
