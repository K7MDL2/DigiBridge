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

The Hamlib/K3 USB transport test needs CMake, a host C++17 compiler, and the
pinned Hamlib source fetched by the diagnostic firmware build. It compiles
the actual adapter with mocked USB/RTOS boundaries and the actual upstream
host/path parser, checking the diagnostic's configured serial path as well.
It needs no connected radio or ESP32:

```powershell
cmake "-DTEST_BUILD_DIR=$env:TEMP\digibridge-hamlib-tests" -P diagnostics\tests\hamlib_usb_port_test.cmake
```

For a different firmware build directory, also pass
`-DHAMLIB_SOURCE_DIR=<build-directory>\_deps\hamlib_upstream-src`.

The CAT protocol tests compile against the pinned Hamlib headers with mocked
radio operations. Optional localhost interoperability uses the currently
installed D-drive WSJT-X client (not the older C-drive installation).
Node.js is required only for this optional client test:

```powershell
cmake "-DTEST_BUILD_DIR=$env:TEMP\digibridge-hamlib-tests" "-DRIGCTL_EXECUTABLE=D:\WSJT\wsjtx\bin\rigctl-wsjtx.exe" -P diagnostics\tests\hamlib_cat_protocol_test.cmake
```

Omit `RIGCTL_EXECUTABLE` for offline protocol/server tests only. These cover discovery,
response framing, read/write operations, strict argument/error handling,
receive/unkey dispatch, split enable/disable, separate RX/TX frequency/mode
state, and rejection of transmit-on/raw commands. Split commands include
`S/s`, `I/i`, `X/x`, and combined `K/k`; backend errors are propagated.
The installed Hamlib client also tests discovery and read-only `l SWR` and
`l RFPOWER_METER_WATTS` through NET rigctl. Meter values are mocked; hardware
readback and transmit safety are not established by these tests.
The opt-in PTT controller is tested at the exact 30-second boundary,
including repeated key commands, normal release/rekey, stuck/readback
failures, emergency release retry, and reboot-only fault latching. Actual
server code is also compiled with deterministic socket/clock/log stubs
and mock radio operations: EOF, Ethernet state/epoch loss, deadline,
malformed input, stalled output, stop, and rejection of an additional
client exercise the production teardown paths. These are not lwIP, real
USB/radio, physical disconnect, or scheduling-latency tests.
The localhost client runs two successive sessions and checks verbose Hamlib
diagnostics for close errors as well as the process exit code. Quit must send
`RPRT 0` before closing; a successful client exit alone does not detect a
missing acknowledgement.
The localhost test includes PTT on/off using the production controller and
a mock radio, not the
ESP TCP socket loop or real K3; no RF or radio access occurs.

For the opt-in firmware and RF-inhibited hardware steps, see the
[Hamlib/K3 diagnostic procedure](../docs/development.md#hamlibk3-portability-diagnostic).
That profile provides local polling, Ethernet CAT, and explicitly enabled
bench PTT with a three-minute ceiling, and opt-in native RX/TX audio.
Disable `DIGIBRIDGE_HAMLIB_AUDIO_TX` before disabling `DIGIBRIDGE_HAMLIB_CAT_PTT` to retain
the transmit-on rejection baseline.

### Native Hamlib RX client

The installed WSJT-X DLL has no native streaming API. This isolated build
uses the firmware's pinned upstream Hamlib source and leaves WSJT-X untouched.
It requires 64-bit MinGW GCC/C++, CMake, and Node.js for the loopback tests:

```powershell
cmake -S diagnostics\hamlib-stream-client -B build-hamlib-stream-client -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-hamlib-stream-client --parallel 6
ctest --test-dir build-hamlib-stream-client --output-on-failure
```

Tests compile the production RX/TX streams and CAT dispatcher with a mock radio
and timed source. They check strict negotiation, UDP token/port binding,
close, source/keepalive deadlines, real upstream NET streaming, exact
two-second WAV shapes/tone samples, repeated sessions, and ERROR propagation.
TX tests cover mono/stereo, explicit PTT, bounded queues, stale playback epochs,
exact startup/starvation/drain deadlines, sink faults, and normal close/unkey.
The native TX probe verifies all 96,000 output frames while RX continues.
It refuses non-loopback endpoints and must not be forwarded to real hardware.
They use loopback only; they do not prove physical USB or lwIP fault recovery.
The NET-only registry rejects physical probing and CI-V framing. Its checked
build-local parser fix skips the normal ERP capability echo; managed/fetched
source is not edited. Hamlib license notices are copied beside the binaries.

For a real-board receive capture, manually flash the active Hamlib overlay
using ESP-IDF and wait for USB capture/DHCP/CAT listening. Close or disconnect
WSJT-X CAT first: there is only one CAT owner. Keep RF inhibited and automatic
TX disabled. From the repository root:

```powershell
.\build-hamlib-stream-client\hamlib-rx.exe 192.168.2.54:4532 .\build-hamlib-stream-client\receive.wav 10
```

This calls the real native Hamlib API with `require_native=ALL` for 48 kHz
mono PCM16 and saves exactly the requested duration (default 10 seconds;
accepted range 1..3600). It never requests PTT or frequency changes. Read,
file, close, and reported stream-loss errors produce a nonzero exit; a failed
capture may leave a partial WAV. The upstream `rigstreamtest.exe` can also
exercise native receive streaming without a WAV:

```powershell
.\build-hamlib-stream-client\rigstreamtest.exe -m 2 -r 192.168.2.54:4532 -t audio_rx -s 48000 -c 1 --format s16 --require-native -d 10
```

Do not pass upstream TX/PTT options for this receive-only capture.
Native TX requires its separate firmware option and RF-inhibited operator
testing; see [native TX streaming](../docs/development.md#native-hamlib-transmit-streaming).
Host tests do not establish physical TX audio or sustained/fault qualification.

### WSJT-X beta13 direct receive audio

WSJT-X 3.3.0-beta13 includes optional native Hamlib audio. Its ordinary
Windows build can contain an unavailable stub even though the audio controls
exist. Build WSJT-X with `WSJT_HAMLIB_STREAMING=ON` and matching streaming
Hamlib headers/library; replacing the stock DLL alone is insufficient.
The beta13 streaming CI pins Hamlib
`f8a546b94ba5f8735b29aea7551a635a7925b0ed`. Qt5 5.15 remains supported;
the Qt6 configuration requires Qt 6.12.

The **Network login** fields are not a separate build option. WSJT-X shows
them only for a network backend advertising both `net_username` and
`net_password`; **NET rigctl** does not advertise those options. Native
audio remains separately controlled by `WSJT_HAMLIB_STREAMING` and the
selected backend's stream capabilities.
At this Hamlib revision, `net_tx_lead_ms` is exposed by the direct Icom
network backend, not NET rigctl. Leave optional network TX lead at its
default zero for DigiBridge; it is separate from the firmware prebuffer.

For a receive-only check, use a separate WSJT-X settings profile, close other
CAT owners, and select **Hamlib NET rigctl** with the DigiBridge endpoint
(for example `192.168.2.54:4532`). In **Settings > Audio**, enable
**Receive from Hamlib network audio**, use mono input, and leave
**Transmit through Hamlib network audio** and TCI audio disabled.
Start Monitor and check the receive meter, waterfall, and decodes.
No virtual audio cable is required for this route. Keep RF inhibited and
automatic TX disabled for this RX-only check.
The operator has confirmed direct RX/FT8 decoding with the custom build.
For TX, first manually flash the TX-enabled Hamlib overlay and follow the
[guarded TX bench procedure](../docs/development.md#native-hamlib-transmit-streaming).
No WSJT-X rebuild is needed just to expose its existing native TX checkbox.
The local custom build additionally corrects a demonstrated duplex CAT race:
ordinary frequency/mode/split/poll/PTT/Tune transactions and audio stream
open/close/drain use the same existing per-RIG recursive API lock. Some
upstream split APIs do not acquire that lock themselves, and NET TX drain
also sends a CAT command. Without complete transaction serialization,
concurrent readers can consume each other's TCP replies. Do not hold the
CAT lock while attaching/detaching sessions or joining audio workers; UDP
PCM delivery does not need it. Three focused offline regressions reproduce
the overlap without the corresponding fixes and pass with them; the six
selected CAT/audio/configuration test groups passed the initial correction.

The subsequent polling correction releases that lock between complete CAT
API calls, allowing stream close/drain between queries rather than blocking
behind an entire poll cycle. Its offline regression measured an 810 ms wait
with the whole-cycle lock and passes the under-500 ms bound with individual
transaction locks. The corrected build passes the transceiver, stream-session,
and audio-output groups and is installed in the isolated custom WSJT-X.
This is demonstrated client-side latency, not proof of the hardware fault's
sole cause. Firmware deadlines and safety guards are unchanged.

For bench testing, retain **Rig** split. Switching to **Fake It** requires
the K3's hardware split to be off; its simplex-mode validation error is
separate from the reply race. Occasional RX queue warnings during Test CAT
do not establish complete audio failure: the operator reports RX audio
continued. These checks do not qualify physical TX audio.

The operator subsequently heard a clean short Tune tone at reported 0.1 W.
RX waterfall pauses resumed, but a later cycle tripped the firmware's combined
startup/starvation/drain deadline warning, forced RX, and locked TX until
reboot; physical RX was confirmed. The exact guard phase is not established.
TX-to-RX continuity, sustained TX, and fault timing remain unqualified.
Keep automatic TX off; do not clear the latch merely to repeat Tune tests.

The post-reboot retest confirmed Test PTT and immediate K3 RX on Tune release.
One normal output suspension was at 70.109 s, followed by an RX overrun at
71.137 s. A later cycle returned `stream_drain 6` timeout at 118.032 s,
tripped the audio guard at 119.036 s, and disconnected CAT at 119.557 s.
The desktop reported the matching stream failure; USB capture continued.

Two further desktop NET corrections are installed: simple stream commands
consume their complete extended reply and honor the final `RPRT` status;
remote stream close is sent before joining the UDP receiver, whose wait can
otherwise consume the one-second drain grace. Session memory is still freed
only after that thread exits. Real NET loopback regressions fail without each
fix and pass with them, as do the three targeted WSJT-X test groups.
Firmware guards are unchanged; hardware handoff/fault retesting is pending.
The second Tune itself lasted approximately seven seconds. Waterfall black
bands include intentional RX suspension during TX and alone do not measure
post-release recovery latency.

The targeted desktop RX log subsequently captured a real post-Tune stall:
TX stopped at 01:02:50.241 UTC, RX reopened at 01:02:50.492, and the detector
rejected a -260.447 ms timing error at 01:02:50.537. It quarantined input until
01:03:00.040, discarding 449,760 frames. This identifies the period-boundary
wait as detector resynchronization, not delayed K3 unkey. Counted network gaps
also occurred; USB capture continued with zero reported timeouts.

The P4 Hamlib firmware now services RX UDP in an application-lifetime
`hamlib_rx` task (priority 5, 4096-byte stack, 10 ms polling), independently of
blocking CAT calls. Startup logs `Independent Hamlib RX UDP service started`;
task creation failure is reported and prevents CAT startup. Stream lifecycle
and PCM delivery retain their existing mutex, queues, rates, and formats.
The CAT owner remains the sole radio writer; TX safety limits and desktop
detector timing protection are unchanged.

The CAT-owner regression fails before removing its RX pump and passes after
separation. Native audio tests deliver at least 30 continuous 10 ms PCM packets
with no overruns during a simulated 600 ms CAT block; all three RX/TX native
test groups and CAT/PTT guard tests pass. The fixture models independent
servicing; it does not test actual FreeRTOS scheduling.
The ESP-IDF extension built the active P4 RX/TX profile successfully:
`build-p4-hamlib/digibridge.bin`, 868,704 bytes, SHA256
`9e1303dcc96c08c1d89b92db1b98a976ba8cf43d4142f1ce61721630c7247dad`.
The operator subsequently flashed the independent-service image and confirmed
the startup line. Repeated Tune and FT8 cycles returned to RX on time without
stutter, with prompt physical K3 unkey. Several calls and a few completed QSOs
followed, with clean TX tone heard on a monitor receiver. The desktop log shows
RX reopening about 1-10 ms after the tested Tune stops, without the previous
timing-quarantine messages. Waterfall black-fill/catch-up remains a separate
desktop timeline behavior. Long-idle CAT, endurance and deliberate hardware
fault-path qualification remain pending.
See [the local WSJT-X/Hamlib change report](../docs/wsjtx-upstream-change-report.md)
before sharing beta patches or executables.

A green **Settings > Test CAT** does not clear WSJT-X's separate frequency
recovery state after a failed/rejected frequency request. If the main-window
CAT indicator beside the frequency display is orange while ESP32 K3 polls
and RX audio still work, retry synchronization using that indicator. This
may retune the radio to WSJT-X's remembered frequency; keep automatic TX off
and RF inhibited. The operator confirmed that this restored dial tracking
after an idle-period report. An earlier split-frequency/mode command had
returned Hamlib `-9`, but the reason for that rejection remains unestablished.
Do not weaken the frequency-recovery guard or change firmware idle limits
based solely on the stale display.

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
