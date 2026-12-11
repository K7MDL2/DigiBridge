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

Application production settings remain in `main/Kconfig.projbuild`, which uses
`rsource` to include this folder's `Kconfig` under **DigiBridge -> Diagnostics**
with three submenus (**CAT and audio bench diagnostics**, **Synthetic audio
diagnostics**, and **USB and scheduling experiments**). Both files are
explicit CMake regeneration dependencies. Symbol names, defaults, ranges and
dependencies are unchanged; tests are not enabled just because this folder
exists. Diagnostic switches remain default-off:

* `DIGIBRIDGE_UAC_TX_VERBOSE_DUMP`: opt-in per-event/per-window UAC timing
  output during TX suspend. Leave off for normal operation: the synchronous
  dump can delay resumed RX audio. Compact summaries/errors and timing
  collection are unchanged.

* `DIGIBRIDGE_USB_HCD_TIMING`: selected OUT endpoint completion, dispatch and
  empty-pipeline rearm observations.
* `DIGIBRIDGE_USB_SUBMIT_TIMING`: same-URB callback-to-submit stage timestamps;
  requires HCD timing.
* `DIGIBRIDGE_UAC_PRIORITY_TEST` / `DIGIBRIDGE_UAC_TEST_PRIORITY`: independent
  scheduling comparison; flag-off priority stays 5, enabled default stays 10,
  and the explicit priority-20 overlay selects 20.

The UAC timing aggregation remains part of existing TCI TX diagnostics.
With bulk UAC timing output disabled, the operator reported clean TX-to-RX
audio at priority 5. Two logged handoffs completed suspend in 90/70 ms,
versus approximately 1.49 seconds before; following RX intervals had zero
audio drops and queue maxima 80/21 ms, versus 803 ms previously.
TX underruns and reported USB failures were zero. This is a short controlled
comparison, not endurance qualification. Timing-summary `dropped` counts
unretained diagnostic records, not lost audio.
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

After building the P4 USB/IP profile, test the generated adapter's endpoint
cache with a host C++20 compiler (`g++` or `clang++`) available:

```powershell
cmake -DUSBIP_BUILD_DIR="$PWD\build-p4-usbip" -DIDF_PATH="D:\esp-idf\digibridge-release-v6.1\release-v6.1\esp-idf" -P diagnostics\tests\usbip_endpoint_type_test.cmake
```

This checks ISO synchronization/usage flags without changing ordinary
control, bulk, or interrupt endpoints. Adjust the ESP-IDF path as needed.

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
Host C/C++ tests passed from their relocated paths. Initial fresh IDE builds
were blocked by missing SDK Python dependencies. After operator approval,
`requests`, `colorama`, `typing-extensions`, `pyserial` and `pyelftools` were
restored in the IDE-selected SDK environment; imports and `pip check` passed.
Fresh Windows IDE builds now pass for normal priority 5 and the priority-20
codec verification profile. Configuration comparison against the older
profiles found only the newly introduced codec-check flag. The normal
generated UAC source is unchanged; all nine USB private include orders and
the original managed USB fingerprints remain intact. The strict timing tests
pass in both modes. Temporary IDE settings were restored, including the
compile-command path updated by the build extension.

The rebuilt priority-20 image includes the read-only Wi-Fi cap log: 922,240
bytes, SHA256
`e93adceddeecb552a4de536c4b2561df188902e1e099cb10a3d21b9d54e6e09b`.
It has **not been flashed or RF-tested**. The earlier independently tested
921,824-byte priority-20 image (`fc932574...`) was preserved separately; its
hardware qualification does not automatically apply to this rebuilt image.

## Adaptation and safety

### Read-only codec volume verification

Append `diagnostics/config/sdkconfig.codec-volume-check` to the priority-20
TX-enabled profile to report RX/TX hardware volume ranges (minimum, maximum,
resolution), actual current dB values and mute state at startup. The range log
comes from the driver's existing successful USB range requests; current dB
readback bypasses the percentage getter's requested-value cache. Unsupported
controls or failed requests are reported explicitly. The flag is default-off.

This verification does not set volume/mute, scale samples, or save settings.
User-requested serial controls will use the codec's 0-100% range and
automatically persist changes only after actual RX/TX support and valid ranges
are verified. Hardware 100% means the codec's maximum, not necessarily unity;
0% means its minimum, not necessarily mute. No new level defaults should
replace the currently working gains.

The approved app image was **924,336 bytes**, SHA256
`19e582328cc2e012d5f26185db048089cc8ca912520843b26daf4144742a404e`.
After releasing a busy COM52 serial monitor, app-only deployment wrote
`0x10000` and passed flash hash verification. Bootloader and partitions were
not written. Two monitored startups reported RX interface 2: minimum 0 dB,
maximum +23.8125 dB, resolution 0.1875 dB (raw 0/6096/48), actual current
0 dB (raw 0), mute false. RX hardware volume is boost-only and already at
minimum; it cannot attenuate the current input. Software attenuation would
need an explicit design change and cannot repair clipping at the ADC.

Both startups failed to open stereo TX with `ESP_ERR_INVALID_STATE`; TX
volume/mute capabilities remain unverified. RX/TX owner tasks could race
the SDK's shared physical-device registration. Open/start/readback and
close now share a lifecycle mutex; streaming priorities, buffers and gains
are unchanged. The revised app builds successfully: **930,704 bytes**,
SHA256 `56f54c952b5879aa8195db976afacbc52f735169db0763ebf5f157d481bba451`.
After fresh operator approval, this revised image was flashed only at
`0x10000` and passed write/hash verification. The monitored startup opened
both interfaces and reported TCI TX output ready. TX interface 1 reported
minimum -28.375 dB, maximum -0.0625 dB, resolution 0.1875 dB (raw
-7264/-16/48), actual current -0.25 dB (raw -64), mute false.
The startup fix has one successful live check; endurance/RF qualification
is not implied. The revised image fits the 1 MB factory slot. Each new
deployment requires separate app-only flash approval and radio/console
readiness.

### Persisted serial audio controls

The operator approved software RX attenuation and TX mute at 0%. The new
TX-enabled console is available after private Wi-Fi provisioning:
`audio`, `audio help`, `audio rx N`, `audio tx N` (integer N, 0-100).
RX 100% preserves the existing float32 conversion; 0% sends silence.
TX 0% mutes without raising volume; 1-100% selects a quantized hardware dB
level and unmutes. Status distinguishes the requested percentage from the
last actual dB/mute readback.
The actual dB/mute state and requested percentage are saved together in a
versioned TX record. Startup restores that actual state, not a recalculated
ideal level. Earlier percentage-only prototype settings are still readable.

A build-local UAC adapter queries actual minimum/maximum/resolution and
updates the driver's range cache only after all three USB reads succeed.
Invalid/unsupported ranges are reported, not replaced by guessed values.
The console's work runs on the HTTP server owner alongside TCI PTT requests.
Changes reject active/pending TX and an unsuspended USB output stream.
NVS writes may briefly disturb RX timing: adjust between radio activity
cycles, not during critical reception. Failed TX application/readback/save
attempts restore and verify the previous hardware state; failed rollback
disables TCI-source TX. A saved TX level that cannot be restored rejects
TX startup. Wi-Fi credentials remain RAM-only and are not saved.

Focused host test (no hardware or RF):

```sh
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I main \
  diagnostics/tests/audio_level_test.cpp -o /tmp/digibridge-audio-level-test
/tmp/digibridge-audio-level-test
```

Parser validation, RX scaling endpoints/intermediate level, and hardware
quantization/range validation tests pass. Windows builds pass for normal
priority 5 (919,728 bytes) and priority-20/readback (936,496 bytes).
The latter, SHA256
`3804eb8f6dd5538bdd601b388c97c65e1b78ddb1903e494756c1aa0f082f4c56`,
was approved and flashed only at `0x10000`, with write/hash verification
passing. Original managed USB fingerprints remain unchanged.
Normal-network startup confirmed a Wi-Fi driver ceiling of 20 dBm
(raw 80 quarter-dBm), PHY ceiling 20 dBm. This is a configured driver
ceiling, not a measured RF output. Initial operator-entered commands applied/saved RX 50% and TX 0%
with actual mute readback true and volume unchanged at -0.25 dB.
Testing TX 50% exposed device quantization: ideal -14.125 dB read back as
-13.75 dB. The initial exact-target check rejected it and successfully
restored the muted state; it did not save the failed request.
The revised code accepts an in-range, correctly muted/unmuted actual
readback, re-applies that actual dB/mute and requires an exact stable
round-trip before saving. This avoids guessing a wider error tolerance.
The revised app builds (937,248 bytes; SHA256
`0d1bb5b8211e53ae37fb66fdfecabf3ab9a0941a68102ff68d6c35b46ae4d99e`)
and focused quantized-readback/TX-record tests pass. After separate approval,
this revision was flashed app-only at `0x10000`, with write/hash verification.
RF-inhibited operator tests applied/saved TX 100% (actual -0.25 dB), TX 50%
(actual -13.75 dB), and TX 0% mute after stable actual-state round-trips.
Startup logs confirmed RX software 50% and TX 0%, -13.75 dB, mute=true
restored after reboot; both audio interfaces and CP210x opened.
The latest normal-priority-5 build also passed (920,464 bytes; SHA256
`6fb0461b171d63f6f51e2dcd8f5e196b10abe43c77fed1d6039153ad6edc8e70`);
it was not flashed. Managed USB fingerprints and the dependency lock remain
unchanged. The reboot bench checks ended at RX 50%, TX 0% muted.
The operator subsequently applied/saved TX 90%, actual -2.5 dB, unmuted;
RX remained 50%. This is now the saved operating state. These checks do
not requalify RF operation or long-run streaming.

The startup warning `USB device with addr(3) is not UAC device` is expected
when that address belongs to DigiRig's CP210x CAT serial function, which
the audio driver ignores. The serial driver subsequently opens it. USB
addresses can change; identify devices by the surrounding VID/PID logs.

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
