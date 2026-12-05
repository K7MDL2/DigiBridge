# Reusable diagnostics

This folder collects the project-created diagnostics for adaptation to another
USB-audio/network bridge. It contains source, not captured audio/IQ, firmware
images, logs, credentials, or copied vendor packages.

## Layout

* [usb](usb): UAC, HCD and submission-stage CMake instrumentation plus two
  bounded C timing-state headers.
* [tests/uac_tx_timing_test.c](tests/uac_tx_timing_test.c): host-side C tests
  covering timing aggregation, rearm/path retention, ordering and saturation.
* [tests/tci_control_test.cpp](tests/tci_control_test.cpp): existing offline
  CAT/control, packet and transmit-watchdog tests.
* [config](config): test-only sdkconfig overlays.
* [Kconfig](Kconfig): diagnostic menu sourced by the application Kconfig.
* [host](host/README.md): eight Python tools and two Windows Packet Monitor
  scripts for capture, analysis, RF/USB correlation and legacy control probes.
* [requirements.txt](requirements.txt): Python dependencies; install only the
  packages required by the tool being used.

## USB instrumentation

The root CMake file includes `usb/uac_tx_diagnostics.cmake` for TCI TX builds.
The generators copy and instrument build-local component sources; they must
not edit `managed_components`. Checked source anchors fail configuration when
the matching upstream source changes. The current integration was validated
against Espressif USB 1.6.1 and UAC 1.5.1 on ESP-IDF 6.1 / ESP32-S3.

Keep all five USB files together. The generated UAC target receives this
directory as an include path. HCD/submission diagnostics copy the private URB
layout; that copied private-header directory must precede the managed original
for **all nine USB translation units**, not just the generated ones. Mixing
private layouts is an ABI bug. Preserve ISR IRAM placement, ROM-safe helper
calls, internal-DRAM state and deferred post-suspend reporting.

Application settings remain in `main/Kconfig.projbuild`, which uses `rsource`
to include this folder's `Kconfig` in a diagnostic submenu. Both files are
explicit CMake regeneration dependencies. Symbol names, defaults, ranges and
dependencies are unchanged; tests are not enabled just because this folder
exists. Diagnostic switches remain default-off:

* `DIGIBRIDGE_USB_HCD_TIMING`: selected OUT endpoint completion, dispatch and
  empty-pipeline rearm observations.
* `DIGIBRIDGE_USB_SUBMIT_TIMING`: same-URB callback-to-submit stage timestamps;
  requires HCD timing.
* `DIGIBRIDGE_UAC_PRIORITY_TEST` / `DIGIBRIDGE_UAC_TEST_PRIORITY`: independent
  scheduling comparison; flag-off priority stays 5, enabled default stays 10,
  and the explicit priority-20 overlay selects 20.

The UAC timing aggregation remains part of existing TCI TX diagnostics.
Detailed HCD retention is bounded to 64 rearms and 32 event windows. Elapsed
stage times include preemption, not solely lock contention. ISR observations
are not bus traces, hardware completion times, or codec/DAC timestamps. The
DigiRig OUT endpoint is adaptive; these tests do not implement asynchronous
USB feedback.

## Offline tests

From the repository root, with GCC available:

```powershell
gcc -std=c11 -Wall -Wextra -Werror -O2 diagnostics\tests\uac_tx_timing_test.c -o "$env:TEMP\digibridge-timing-test.exe"
& "$env:TEMP\digibridge-timing-test.exe"
gcc -std=c11 -Wall -Wextra -Werror -O2 -DCONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING=1 diagnostics\tests\uac_tx_timing_test.c -o "$env:TEMP\digibridge-timing-test.exe"
& "$env:TEMP\digibridge-timing-test.exe"
Remove-Item -LiteralPath "$env:TEMP\digibridge-timing-test.exe"
```

Both modes must pass: nine cases without submission tracing and ten with it.
These tests require no ESP32, serial connection or RF operation.

For firmware validation in VS Code, use the ESP-IDF extension's Build command.
Select an isolated `idf.buildPath`, `idf.sdkconfigFilePath` and
`idf.sdkconfigDefaults`; do not implicitly reuse another board's configuration.
The priority-20 comparison uses, in order:

```text
sdkconfig.defaults
config/sdkconfig.otg
config/sdkconfig.tci-rx
config/sdkconfig.tci-tx
diagnostics/config/sdkconfig.uac-priority-test
diagnostics/config/sdkconfig.hcd-timing
diagnostics/config/sdkconfig.submit-timing
diagnostics/config/sdkconfig.uac-priority20-test
```

This is the tested **USB-OTG board** profile, not a DevKitC-1 profile.

Paths above are relative to the repository root, not this README. For example,
use `build-tci-submit-priority20` as `idf.buildPath` and
`build-tci-submit-priority20/sdkconfig` as `idf.sdkconfigFilePath`. Keeping
generated configuration inside the ignored build folder avoids new root
clutter. Existing ignored legacy generated files are not published.

For the existing C++ host tests:

```powershell
g++ -std=c++17 -Wall -Wextra -Werror -I main diagnostics\tests\tci_control_test.cpp -o "$env:TEMP\digibridge-control-test.exe"
& "$env:TEMP\digibridge-control-test.exe"
Remove-Item -LiteralPath "$env:TEMP\digibridge-control-test.exe"
```

On Linux, the portable host tests can be built without a radio:

```bash
gcc -std=c11 -Wall -Wextra -Werror -O2 diagnostics/tests/uac_tx_timing_test.c -o /tmp/digibridge-timing-test
/tmp/digibridge-timing-test
gcc -std=c11 -Wall -Wextra -Werror -O2 -DCONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING=1 diagnostics/tests/uac_tx_timing_test.c -o /tmp/digibridge-timing-test
/tmp/digibridge-timing-test
g++ -std=c++17 -Wall -Wextra -Werror -I main diagnostics/tests/tci_control_test.cpp -o /tmp/digibridge-control-test
/tmp/digibridge-control-test
rm /tmp/digibridge-timing-test /tmp/digibridge-control-test
```

Actual Linux execution remains pending. Offline Python analysis uses explicit
input paths and can be adapted independently; WASAPI audio capture, Packet
Monitor, Wireshark executable paths and the native Windows TX client remain
Windows-specific. Firmware building on Linux uses the ESP-IDF extension and
the same repository-relative profiles.

After the USB-source relocation, validation passed both ESP-IDF extension app builds: normal
priority 5 and experimental priority 20, plus both strict optimized C test
modes. All four generated diagnostic C sources and the generated private URB
header are byte-identical to the pre-relocation submission-tracing build.
All nine USB compilation units retain the required private include order,
and the four original managed USB source/header fingerprints are unchanged.
Python syntax/CLI and saved HCD/header-parser checks passed; both PowerShell
tools passed syntax parsing without executing Packet Monitor.

Those app builds precede the subsequent profile/Kconfig reorganization.
Host C/C++ tests passed from their relocated paths. Fresh IDE build
verification of the final layout is pending: the IDE-selected SDK Python
environment failed while importing the component manager with
`ModuleNotFoundError: No module named 'requests'`, before application
compilation. The local IDE settings were restored and no SDK packages were
installed. This is a private experimental source snapshot, not a freshly
qualified firmware release.

The rebuilt priority-20 image includes the read-only Wi-Fi cap log: 922,240
bytes, SHA256
`e93adceddeecb552a4de536c4b2561df188902e1e099cb10a3d21b9d54e6e09b`.
It has **not been flashed or RF-tested**. The installed, independently tested
921,824-byte priority-20 image (`fc932574...`) was preserved separately; its
hardware qualification does not automatically apply to this rebuilt image.

## Adaptation and safety

Change explicit host paths/endpoints/device selectors before live use.
Correlation tools require evidence filenames and explicit IQ inputs; preserve
their thresholds and time-coordinate definitions when comparing results.
The hardware-specific analyzers expect 48 kHz K3-VHF audio and 384 ksample/s
float32 IQ, with the recorded ten-second source and sixty-second observations.
They are diagnostic validators, not general-purpose WAV utilities.

Legacy `control_probe.py` can change radio state, key PTT and send TX audio.
UART opening can affect control lines even though the observer requests low
DTR/RTS. Packet Monitor is machine-global and needs coordinated exclusive use.
Read [host usage and safety](host/README.md) before running any live tool.
No script executes automatically when building firmware.

Flash, USB enumeration, no-RF bench tests and RF tests require separately
coordinated operator readiness. Preserve radio gains, sample rate, buffers,
affinity and automatic unkey for controlled comparisons. Verify native USB
pins, board VBUS current/power routing, flash/PSRAM and partition layout before
adapting to another board; do not enable the USB-OTG power GPIO overlay on a
stock DevKitC-1.
