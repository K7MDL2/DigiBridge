# DigiBridge

DigiBridge is an experimental ESP32-S3 TCI server that bridges a DigiRig Mobile's
USB CAT serial and bidirectional audio to a conventional radio over Wi-Fi.
The current hardware validation uses an ESP32-S3-USB-OTG board and Elecraft K3.
Other boards and radios are not yet qualified.

This is a private development repository for short-term board comparisons and
Linux testing, not a production release.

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
| [main](main) | Working USB, CAT, TCI and audio application code |
| [config](config) | Board and application profiles, not test experiments |
| [diagnostics](diagnostics/README.md) | Test profiles, diagnostic Kconfig, USB instrumentation and host tools/tests |
| [docs/development.md](docs/development.md) | Detailed design history, measurements and qualification records |

ESP-IDF entry files, the base [sdkconfig.defaults](sdkconfig.defaults), dependency
lock and partition tables remain at the root. Local builds, generated
configurations, managed components and editor settings are ignored by Git.

## Build configuration

The tested toolchain is ESP-IDF 6.1 for `esp32s3`. In VS Code, use the ESP-IDF
extension to configure and build. Choose an isolated build directory and
generated configuration for each profile; defaults do not override an existing
generated configuration.

For **receive-only TCI on the tested USB-OTG board**, set:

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
[config/sdkconfig.tci-tx](config/sdkconfig.tci-tx) to explicitly enable
experimental PTT/TX audio and half-duplex network receive muting.

Kconfig exposes application settings under **DigiBridge** and test settings
under **DigiBridge -> Diagnostics and scheduling experiments**. Test presets
live in [diagnostics/config](diagnostics/config); their existing symbol names,
dependencies and default-off safety gates are preserved.

The base configuration alone builds the initial USB-host diagnostic, not a
TCI server. It defaults to a 16 MB flash/OTA layout. The USB-OTG profile selects
the tested board's 8 MB layout and GPIO-controlled host power; **do not apply
that board profile to a stock DevKitC-1 or another board**.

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

## Serial audio levels

In the TX-enabled profile, after entering Wi-Fi credentials privately, use:

```text
audio
audio help
audio rx 50
audio tx 70
```

These examples **change and save levels**. RX is software attenuation:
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
