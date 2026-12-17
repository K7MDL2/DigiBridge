# DigiBridge development and validation record

This preserves the engineering history, including earlier limitations and
subsequent test results. Start with the [project README](../README.md) for the
current overview. Build commands below are run from the repository root;
profiles under `diagnostics/config` are diagnostics and experiments, not
production defaults.

## Hamlib/K3 portability diagnostic

The USB/IP rollback checkpoint is commit `31a6dc9` on
`test/p4-usbip-hamlib`. The separate opt-in diagnostic is
`DIGIBRIDGE_HAMLIB_SPIKE`, under **DigiBridge** in menuconfig. Disable USB/IP
first to make this option available. It is exclusive of USB/IP, TCI, and
the local CAT/audio bench modes. Nothing is flashed automatically.

Use the ESP-IDF VS Code extension with the P4 `release/v6.1` environment
described below. Select these workspace settings, then run **ESP-IDF: Build
your project**:

```json
{
  "idf.buildPath": "build-p4-hamlib",
  "idf.sdkconfigFilePath": "sdkconfig.p4-hamlib.generated",
  "idf.sdkconfigDefaults": [
    "config/sdkconfig.p4-wifi6-poe-eth",
    "config/sdkconfig.p4-hamlib"
  ]
}
```

The overlay disables USB/IP/ESP-Hosted/Wi-Fi Remote and gives the main
diagnostic task a 24 KiB stack. Ethernet DHCP is started and a restricted
rigctld-compatible CAT service listens on TCP 4532 once the K3 opens.
Reconfiguration may update `dependencies.lock` for the
selected profile, removing USB/IP-only dependencies in this mode and
resolving them again when switching back. Restore the USB/IP build directory,
generated sdkconfig, and overlay names to rebuild that rollback profile.

`components/hamlib/CMakeLists.txt` downloads
[Hamlib commit 9cab68931351eb619cc0e7d4b3314cad021698cd](https://github.com/Hamlib/Hamlib/tree/9cab68931351eb619cc0e7d4b3314cad021698cd)
only when enabled, checking archive SHA256
`926ebf40b5e486683dac4c372a23b694e98e5a11d29aaae1bfbf5a47dc4a3642`.
It compiles selected core/streaming sources and Kenwood/Elecraft helpers,
but registers only the real K3 backend. There is no dynamic backend loader,
all-model registry, netrigctl client, full upstream rigctld application, or
advertised audio capability. K3 CAT support does not itself supply
USB/network audio support. The local protocol adapter uses the pinned
Hamlib runtime state for capability discovery; it is not an ABI-independent
adapter to arbitrary desktop Hamlib libraries.

Build-local source copies adapt timezone calculation, network discovery,
numeric DNS errors, the ESP filename macro, and stream capability lists
(`int32_t` is `long`, not `int`, on this target). Checked patch anchors fail
configuration if the pinned source no longer matches. The transport replaces
desktop serial/I/O with synchronous CP210x reads/writes and a 4096-byte receive
buffer. Overflow invalidates the session; timeouts and unterminated full
responses fail explicitly. Writes return Hamlib's `RIG_OK` contract.
Unsupported async/modem-line operations and multicast pipes report failure;
no unsupported feature is represented as successful. Upstream warnings remain
visible but nonfatal; local adapter sources retain warnings-as-errors.
Upstream library sources retain their LGPL-2.1-or-later notices and license
files in the fetched tree. Distributions must retain applicable notices and
provide corresponding source and local adaptations under the relevant licenses.

Validation on ESP-IDF 6.1.1 / ESP32-P4: the diagnostic builds and links actual
`rig_init`, `rig_open`, `rig_get_freq`, `rig_get_mode`, and `elecraft_open`.
The native-RX Ethernet CAT application binary is 855,040 bytes (`0xd0c00`),
with 74% of the smallest app partition free. Reported static DIRAM use is
292,626 bytes; this is not a
runtime heap/stack measurement or the incremental cost of Hamlib alone.
The host regression compiles the actual USB adapter with deterministic USB
and RTOS mocks, checking writes, framing, bounded timeouts, overflow, and
reconnection. It also compiles upstream `parse_hoststr` against the actual
pathname initialization extracted from the diagnostic. The USB/IP profile
also rebuilds with Hamlib disabled and no Hamlib backend in its link map.
Build and host-test results alone do not establish hardware CAT operation,
disconnect reliability, streaming interoperability, or TX safety.

The first hardware run found the DigiRig CP210x but failed `rig_open` with
`-RIG_ENAVAIL` before CAT I/O: upstream classified the bare label `digirig`
as a network hostname and changed the port type. The diagnostic now uses
`/dev/digirig`, a logical serial path explicitly excluded by Hamlib's host
parser. No ESP filesystem device is opened: the local USB adapter still owns
all I/O. Open errors now distinguish a wrong port type from a missing USB
device. The parser/transport regression and firmware rebuild pass. After
manual flashing, the operator confirmed that turning the K3 VFO knob updates
the frequency in the DigiBridge log. This establishes local Hamlib/K3
frequency polling, not mode accuracy, control writes, or reconnect endurance.
The boot log also contains a USB EP0 STALL, but that is not the reason for
this particular port-type rejection.

Before the Ethernet service was added, WSJT-X 3.3.0-beta13 **Test CAT**
timed out opening TCP `192.168.2.54:4532` (Windows network error 10060).
That earlier profile started neither Ethernet nor a rigctld server. The
secondary `rig_close` invalid-parameter message follows the failed open; the
TCP connection failure was the relevant blocker.

After manually flashing the Ethernet CAT build, the operator confirmed
WSJT-X CAT connected and band changes occurred. Logs show frequency changing
from 10,136,000 to 3,573,000 Hz with PKTUSB/3200 Hz readings. Both RIG and
Fake It split settings were tried. `S 1 VFOB` (enable split) was rejected
as intentionally unsupported; `T 0` was also rejected by the first version.
The operator explicitly did not request PTT: `T 0` means receive/unkey,
not transmit, and split setup is not a keying request either.
The corrected version allows `T 0` through the real Hamlib unkey call,
propagating failure rather than assuming release. Transmit-on values
remain blocked. At that stage RIG/Fake It split operation was not
implemented; None was the initial bench setting.
The operator subsequently reported WSJT-X's "Frequency application could
not be established" message (2026-12-11T12:33:30.857Z). No matching device
trace or confirmation of the corrected build/None split setting accompanied
that report, so its specific cause and frequency-recovery behavior remain
unresolved. A subsequent latest-build trace confirmed another rejected
`S 1 VFOB`, and the saved active configuration was later changed to None.
Initial CAT connection/band changes do not qualify recovery.

The WSJT-X error log also exposed a close-protocol defect: the server closed
on `q` without acknowledging it, while the NET rigctl client waits for
`RPRT 0`. Upstream rigctld sends that acknowledgement before closing.
The dispatcher now does the same; the socket loop sends the queued reply
before closing. An installed-client regression reproduced
`netrigctl_close: close error` before this correction and passes afterward,
including two successive localhost sessions. The earlier VFO response and
TCP connection timeouts are not explained by this close defect alone.
During inspection, WSJT-X held an established CAT connection and local K3
polling continued, but its status indicator was amber. The operator
subsequently confirmed frequency/band changes work with Split Operation
None and fail with Rig, consistent with the deliberate split-enable
rejection. This establishes the no-split band-change bench case, not
hardware disconnect/reconnect recovery after the close correction.

### Restricted Ethernet CAT service

The service provides `chk_vfo`, `dump_state`, frequency/mode/VFO get/set,
split enable/disable and TX frequency/mode get/set, PTT read, receive/unkey,
power-state read, SWR and RF-output-power meter reads,
mode-lock read, and server information. It supports short and long commands
and `+` extended responses. Discovery exposes only the implemented subset:
no TX ranges, optional functions, level setters, or audio formats. CAT PTT capability
is advertised only when the separate bench PTT option is enabled.
`+\\stream_caps` returns an empty successful capability list unless the
separate native receive-audio option is enabled. Unsupported
commands, including raw CAT, return explicit errors. Transmit-on is rejected
unless the bench PTT option is enabled and its guard has not tripped.

`l SWR` and `l RFPOWER_METER_WATTS` are advertised only when the K3 backend
supports them, and forward actual Hamlib reads and errors. The installed
WSJT-X build requests these meters while transmitting when its PWR and SWR
option is enabled. The K3 power reading is Hamlib's estimate from the
radio's coarse bargraph, not a calibrated wattmeter; it may fail if the
radio's transmit meter is set to ALC rather than power. Meter readings
and WSJT-X's SWR protection are not validated on hardware and must not
replace independent RF monitoring or protection. These synchronous CAT
reads can delay unkey and deadline servicing if the radio is slow.
An invalid-argument error on an RF-power read logs the ALC/CMP meter
selection as a possible cause. DigiBridge does not change that selection:
WSJT-X does not signal whether its SWR-protection option is enabled.
RF power/drive and microphone-gain setters remain unsupported.

Split support forwards `S/s`, `I/i`, `X/x`, and combined `K/k` to actual
Hamlib split APIs. It does not simulate success or keep a separate network
split state. Split frequency/mode operations use `RIG_VFO_TX`, matching
upstream rigctld; the K3 backend addresses VFO B and verifies split assignment
through CAT. `None` mode and `-1` passband preserve split mode/width where
the upstream API supports them. Ordinary receive frequency/mode calls and
the protocol's existing no-VFO-argument mode remain unchanged. The backend's
emulated VFO selection supports NET rigctl's assisted split operations.
Client receive-frequency queries temporarily disable Hamlib's shared cache
timeout and read the K3, so a recent poll does not hide a front-panel band
change. The timeout is restored even if the read fails. This does not eliminate
in-flight network delays or CAT communication errors.
The server logs incoming receive/split frequency writes before execution and
logs successful completion or rejection afterward, to correlate client writes
with front-panel changes and CAT delays. These logs do not prove physical
readback.
Rejected or failed CAT commands log their descriptive command name, original
request, Hamlib error code and description; unrecognized commands are labeled
`unknown`. A pending TX audio drain is reported as an informational retry,
not a command failure; actual drain faults remain warnings.
The installed client can use ordinary `M` with B selected rather than `X`.
The pinned K3 ordinary mode setter can synchronize both VFO modes while
split is active; this port preserves that backend policy. Cross-mode K3
independence is not established by the mock A/B isolation test.
Split preparation is separate from keying and introduces no audio.

The operator then exercised several band changes and Rig/Fake It setting
changes on the split-enabled build. The posted ELF hash prefix `ff71d835b`
matches the built image. Its trace shows 7.074, 18.100, 24.915, and 3.573 MHz,
PKTUSB/3200 Hz, and client disconnect/reconnect events, without the previous
`S 1 VFOB` rejection. This is initial band/settings bench coverage; the
periodic log reads VFO A only and does not establish physical VFO-B frequency
or split-state readback. The operator subsequently confirmed Rig split and
physically observed VFO B changing, completing that initial bench check.
The WSJT-X syslog still contains a VFO timeout at
12:54:49 around the firmware rebuild; that entry alone does not establish
whether it occurred during flashing/startup or normal service.

Only one client is accepted. Network parsing and all radio operations share
the local CAT owner's main task, so no TCP worker races USB reads or radio
cleanup. Input lines are bounded to 255 bytes and responses to 8191 bytes;
partial input/output is handled without blocking the task on a slow client.
Incomplete lines/stalled output expire after five seconds, idle clients after
60 seconds unless PTT or a native audio stream is active (its UDP subscribe and
keepalive deadline is 30 seconds). Ethernet loss/IP changes invalidate the socket session even if
the link returns quickly; radio loss closes the client before rig cleanup.
There is no authentication or encryption: use a trusted LAN only.

The default-off `DIGIBRIDGE_HAMLIB_CAT_PTT` option is explicitly enabled by
`config/sdkconfig.p4-hamlib` for RF-inhibited PTT bench testing. Startup must
send RX and confirm receive before accepting a client. `T 1/2/3` use actual
Hamlib CAT keying; `T 0` unkeys. Both directions require fresh PTT readback,
temporarily disabling and restoring Hamlib's cache timeout (the pinned
implementation shares that timeout across selections).

The first key request starts a 180-second monotonic deadline; repeated
commands do not extend it. Successful normal `T 0` permits the next cycle.
Timeout, owner disconnect/quit, Ethernet loss/IP generation change,
invalid-byte/oversized/stalled clients, service shutdown, or PTT execution/
readback errors attempt RX and lock further TX requests until reboot.
Frequency/mode/VFO/split writes are rejected
while a bridge-owned TX/unconfirmed release is active. Failed releases
remain pending and are retried about once a second while the CAT owner can
run; no new client is served until RX is confirmed. Unkey failure is logged
explicitly and requires manual intervention, not an assumed safe state.
The trip latch survives CAT reconnection and radio reopening; only a reboot
re-arms it. It is not cleared by the application's automatic `T 0`.

The limit was raised from 30 seconds to three minutes at the operator's
request to accommodate modes such as WSPR. The new limit is host-tested;
the previous 30-second limit has the hardware observations below.

This is a task-serviced software deadline, not a hard 180-second RF limit:
in-flight CAT calls, a wedged owner task, failed USB/radio I/O, reset/power
loss, or a severed CAT cable can delay or prevent unkey. No concurrent
watchdog task writes into the shared serial stream. An independent radio
TX timer/hardware interlock is still required for stronger guarantees.
The optional native TX audio path adds the audio fault handling described below.
The operator confirmed basic CAT PTT works on the bench build and PTT
released at 30 seconds. A subsequent `T 3` request returned `RPRT -11`,
confirming post-timeout TX rejection. After restarting DigiBridge, the
operator confirmed a short PTT cycle works again. Removing the Ethernet
cable during PTT returned the radio to RX immediately, as observed by the
operator; this is not an instrumented latency measurement. The device log
records Ethernet loss at 76,081 ms and the forcing-RX/TX-lockout action at
76,093 ms: 12 ms to start handling the loss, not a measured physical unkey
time. The client disconnected, and the listener and client connection
returned after Ethernet was restored. CAT-client-only
disconnect unkey and failed-CAT handling remain unqualified on hardware.

Protocol regressions use the actual pinned headers and production dispatcher
with mock radio operations. The D-drive client
`D:\WSJT\wsjtx\bin\rigctl-wsjtx.exe` reports Hamlib 4.7.3~rc,
2026-12-08, SHA `9fd07b45f`, 64-bit, matching the operator's screenshot.
It successfully performs discovery, frequency/mode/VFO reads, frequency/mode
changes, split enable/disable, split frequency/mode writes and readback,
combined split updates, band changes, and checked PTT on/off against a localhost
test endpoint. Distinct mock A/B state checks that split updates leave RX
frequency/mode and selected VFO intact. This is not K3 hardware validation:
these tests do not replace the operator's physical split/VFO-B checks.
This caught the required two-line `get_lock_mode` response used during mode
changes. Verbose client diagnostics are checked for close errors even when
the client process exits successfully. These are host protocol tests, not
real TCP/lwIP fault/endurance or real-radio unkey verification. Additional
deterministic tests compile the production socket loop with OS/clock and
radio mocks to exercise deadline and teardown unkey paths.

### Native Hamlib receive streaming

The default-off `DIGIBRIDGE_HAMLIB_AUDIO_RX` option is enabled in the active
Hamlib bench overlay. It reuses the DigiRig UAC capture path for
48 kHz mono PCM16 input. RX alone never opens USB output or keys PTT. USB
capture publishes to a bounded 32-packet queue; the CAT owner services
nonblocking UDP without adding another radio writer. Long CAT calls can
still delay this task-serviced stream and cause explicitly counted overruns.

The control service offers one `AUDIO_RX` / `PCM_S16` / 48000 Hz / mono
stream through `stream_caps`, `stream_open`, `stream_status`, and
`stream_close`. Unsupported formats/rates, IQ streams, TX without its separate
option, and unsupported
options fail explicitly; there is no server-side conversion or resampling.
Headers and capability lines use the pinned upstream serializers. UDP
requires the opened stream ID and fresh random token, the CAT owner's IPv4
address, and a SUBSCRIBE handshake. The first valid UDP port is pinned until
close; valid pings receive PONG. Subscribe/keepalive expiry is 30 seconds.
CAT teardown/network invalidation closes the UDP stream and discards queued
samples. Missing PCM for one second or a source disconnect/epoch change
stops samples and sends upstream ERROR frames to the subscriber.

The original installed D-drive Hamlib 4.7.3~rc DLL has no `rig_stream_*`
exports, and that WSJT-X executable contains the unavailable streaming stub.
WSJT-X 3.3.0-beta13 source does include direct Hamlib audio, enabled with
`WSJT_HAMLIB_STREAMING=ON` and compatible streaming Hamlib headers/library.
Replacing the original DLL alone cannot enable the compiled-out feature.
An ordinary NET rigctl connection without that audio integration does not
deliver streaming audio into WSJT-X. An isolated 64-bit MinGW
build in `diagnostics/hamlib-stream-client` compiles the pinned upstream
core/NET backend, the upstream `rigstreamtest`, and a receive-only
`hamlib-rx` WAV capture tool. It does not replace any installed DLL.
Physical probing/CI-V framing are explicitly unavailable in this NET-only
build. A checked build-local NET parser adjustment skips the legitimate
`stream_caps:` ERP echo instead of warning that the echo lacks `type=`.
Upstream sources and license notices are retained; this is a diagnostic
subset build, not a general Hamlib installation.

After the operator flashed the RX build, a real-board native API capture
from `192.168.2.54:4532` succeeded: exactly 240,000 frames / 5 seconds,
48 kHz mono PCM16, 480,044 WAV bytes. Sample peak was 15,063 and RMS
3,248.23, establishing nonzero audio; the client reported no stream loss.
After a subsequent operator flash, another five-second native API capture
succeeded with the corrected desktop client and no capability-parser warning.
A subsequent 65-second receive-only capture produced exactly 3,120,000
native frames (6,240,044 WAV bytes), with nonzero PCM and no reported stream
loss. This also exercised reception beyond the 60-second TCP idle threshold.
The rebuilt firmware ELF SHA256 starts `64636e552749`; the installed image
was operator-flashed, not written by the assistant.
The operator confirmed proper-sounding audio, then direct FT8 reception and
decoding in the custom streaming-enabled WSJT-X build, including working band
and frequency changes. Extended endurance and audio-specific reconnect
behavior remain unqualified. Existing CAT/PTT host regressions still pass.

Native host tests exercise the production stream/dispatcher against loopback
UDP and a mock radio/source: unsupported shapes, token/port binding,
SUBSCRIBE/ACK, close, exact source/subscribe deadlines, and source epoch
invalidation. The real pinned upstream NET client receives a native stream,
and two successive native API WAV captures verify exact frame counts,
amplitude, frequency, close/reconnect, and source-error propagation. No host
test keys a physical radio. Build/run commands are in
[the diagnostic instructions](../diagnostics/README.md#native-hamlib-rx-client).

RX UDP servicing runs in the application-lifetime `hamlib_rx` task, independently
of the CAT/radio owner and USB capture. It polls every 10 ms with priority 5 and
a 4096-byte stack; creation failure is explicitly reported before CAT startup.
The existing stream mutex protects polling, PCM ingestion, and CAT-controlled
attach/open/close. No radio APIs run in this worker, and the queue, native PCM
shape, TX guards, and sole radio-writer ownership are unchanged.

This separates a demonstrated transport coupling: blocking K3 calls previously
delayed RX UDP pumping on the CAT owner. A targeted WSJT-X log showed input
timing rejection after Tune release (-260.447 ms), followed by detector
quarantine until the next 15-second period. That timing protection is retained.
A failing-before/passing-after CAT-owner regression verifies removal of the
owner's RX pump. The independent native fixture delivers at least 30 continuous
PCM packets without overruns during a 600 ms simulated CAT block; all three
native RX/TX test groups and CAT/PTT guard tests pass. The active P4 RX/TX
firmware builds through the ESP-IDF extension. The operator subsequently flashed
it and confirmed prompt K3 unkey and on-time, stutter-free RX across repeated
Tune and FT8 cycles, followed by several calls and a few completed QSOs with
clean TX tone on a monitor receiver. The prior timing quarantine did not
reproduce in these tests; black-filled waterfall catch-up remains separate
desktop behavior. Long-idle stability, endurance and hardware fault-path
qualification remain pending.
See [the captured timing evidence and retest procedure](../diagnostics/README.md#wsjt-x-beta13-direct-receive-audio).
Desktop changes and likely upstream destinations are summarized in
[the WSJT-X/Hamlib change report](wsjtx-upstream-change-report.md).

### Native Hamlib transmit streaming

The default-off `DIGIBRIDGE_HAMLIB_AUDIO_TX` option is enabled in the active
Hamlib overlay and depends on native RX and bench CAT PTT. One `AUDIO_TX`
stream can coexist with RX. It accepts 48 kHz PCM16 mono or stereo; mono is
duplicated bit-for-bit into both DigiRig USB output channels and explicitly
reported as `CHANNELS` conversion. Native stereo is passed through. There is
no resampling, automatic keying, or support for timed bursts/IQ/other formats.
`require_native` requests that prohibit the required conversion are rejected.
The USB output is prepared suspended; the existing codec gain is retained,
and unmute is set and verified. Set conservative WSJT-X attenuation before TX.

TX uses a separate UDP socket, fresh token, and distinct stream ID bound to
the owning CAT IPv4 session. Unlike RX, the upstream NET TX client begins
with data rather than SUBSCRIBE. The first valid data, PING, or SUBSCRIBE
pins its UDP source port. Authenticated malformed PCM, sequence/timestamp
discontinuity, and queue overflow fail the stream instead of concealing loss.
A 64-packet bounded queue carries at most 640 ms mono or 320 ms stereo.
The USB playback task pumps TX UDP independently of blocking CAT operations;
it never calls radio APIs. Playback waits for explicit bridge-owned PTT and
approximately 40 ms of PCM (a drain can start a shorter final buffer).
Playback generations invalidate queued/in-flight samples on unkey, fault,
close, and session replacement; USB suspend flushes accepted queued output.

When a TX stream exists during bridge-owned TX, initial PCM has a one-second
grace, followed by a 500 ms maximum network-audio gap. USB disconnect/transfer
or write failures and stream faults stop playback and notify the CAT owner.
The CAT owner attempts checked RX, tears down the session, and latches TX off
until reboot. The 180-second nonrenewable PTT deadline remains independent.
No new radio writer or hard-real-time safety guarantee is introduced.

`stream_drain` returns retryable timeout until queued/in-flight writes and
their estimated playback duration plus a 20 ms quiet margin have elapsed.
It does not prove DAC/RF completion. A fixed one-second drain/tail allowance
lets the client finish and close; repeated drains do not extend it.
A normal explicit TX stream close requests checked RX without a lockout;
closing an already faulted stream during TX cannot bypass the safety latch.
RX close does not stop TX. Unexpected CAT/network loss retains the existing
unkey/lockout behavior. Standalone CAT Test PTT without a TX audio stream is
still allowed and uses the three-minute PTT limit, not the audio watchdog.

Host tests cover exact startup/gap/drain deadlines, owner/token/port binding,
mono duplication/stereo pass-through, prebuffer, explicit PTT, drain/close,
stale generations, sequence loss, overflow, and USB sink failure. Production
stream/PTT tests also advance a deterministic clock through a 120-second
transmission, verifying all 5,760,000 playback frames, keepalives, the drained
tail, and normal RX release without the former 30-second cutoff. Production
CAT-owner tests verify audio-fault unkey, playback invalidation, teardown, and
post-fault TX rejection. A real upstream NET API probe sends exactly 96,000
mono source frames while receiving RX, and the mock USB sink verifies every
stereo sample and the final frame count. The same probe passes when linked
against the exact Hamlib used by the custom WSJT-X build. These tests use no
physical radio and do not establish analog TX quality or hardware timing.

The operator subsequently heard a clean short WSJT-X Tune tone at reported
0.1 W. RX waterfall pauses resumed, but a later cycle tripped the combined
startup/starvation/drain deadline, forced RX, and latched TX off until reboot;
the operator confirmed physical RX. The triggering guard phase is not known.
A desktop-only polling correction now permits stream close/drain between
complete CAT transactions; its offline latency regression and targeted CAT,
stream-session, and audio-output tests pass. This does not yet establish the
hardware fault's cause or qualify TX-to-RX continuity, endurance, or fault
timing. Firmware guards are unchanged; keep automatic TX off.

After reboot, the operator confirmed Test PTT and immediate K3 RX on Tune
release, but a later cycle returned retryable `stream_drain 6` timeout at
118.032 s and tripped the audio guard at 119.036 s. The desktop NET helper
was incorrectly treating the extended reply header as drain success, leaving
its final status unread. NET close also joined its potentially one-second
UDP receiver before sending remote close. Both are now corrected in the
isolated WSJT-X build, with failing-before/passing-after NET loopback tests
and passing targeted application tests. Firmware limits are unchanged.
Physical recovery timing remains unqualified; black waterfall bands include
intentional RX suspension during TX, not solely post-release delay.

After manually flashing, keep RF inhibited and automatic transmission off.
Confirm `Hamlib TX output ready`, normal RX/FT8, and CAT. In the custom
WSJT-X build, enable **Transmit through Hamlib network audio** alongside its
working native RX setting; use mono and initially leave the TX lead at its
default. Set high attenuation before a short, operator-initiated Tune test.
Confirm audio at the DigiRig/radio and immediate normal return to RX, then
repeat a short cycle to verify normal close did not latch TX off. Stop and
manually unkey on any failure. Do not start automatic RF operation or WSPR
until TX audio, the extended PTT timer, and fault handling are qualified on
the bench. CAT cannot release through a disconnected USB/CAT cable.

### Bench procedure

1. Keep RF physically inhibited and automatic transmission disabled. Close
   PC USB/IP imports. Connect the DigiRig/K3 to the P4 USB-A host and set K3
   CAT to **38400 baud, 8N1, no flow control**.
2. Manually flash the **Hamlib** profile and monitor the programming UART.
   Expect `Waiting for DigiRig CP210x`, a `rig_open` result/timing, then K3
   frequency, mode, width, and poll timing approximately every two seconds.
   Log heap delta and stack high-water values as well.
3. Tune the K3 front panel and change mode; confirm the logged values follow.
   Capture the first failing command/error if opening or polling fails.
4. With RF still inhibited, disconnect/reconnect DigiRig USB. Confirm a
   stopped session and a fresh open, with no stale replies or repeated heap
   loss. Do not test USB removal while keyed: CAT cannot release through a
   disconnected cable.
5. After DHCP, wait for `CAT listening on TCP 4532`. In WSJT-X select
   **Hamlib NET rigctl**, server `<DigiBridge-IP>:4532`, and
   **Split Operation: None**. Test CAT and change bands/mode; confirm the
   radio and log follow. Do not click Test PTT or enable transmission.
6. With RF inhibited, test Ethernet reconnect and reconnect the application
   explicitly. Confirm no old socket commands resume after reconnection.
   Record failures rather than treating a new DHCP address as proof of
   application recovery.
7. After the None baseline passes, select **Split Operation: Rig** and keep
   automatic TX disabled. Test CAT, change bands, and check VFO A/RX frequency
   against the requested dial frequency and VFO B against the application's
   split frequency. Confirm the radio's split indication/readback and that
   it remains in receive. Do not click Test PTT or enable transmission.
   Record the exact command/error and physical A/B readings on failure.
   Revert to None and confirm ordinary band changes still work. Fake It
   behavior is not qualified by this Rig-split test.
8. For PTT testing, physically inhibit RF before flashing and leave
   automatic TX disabled. Confirm the startup RX check and the
   `Bench CAT PTT: 180s TX deadline` warning. Briefly toggle WSJT-X **Test PTT**
   on then off; check the radio returns to receive. No network audio is
   expected. Stop immediately and manually unkey if RX cannot be confirmed.
9. With RF inhibited, test the 180-second trip and a CAT-client/Ethernet
   disconnect in separate runs. Watch the physical radio return to receive
   and the TX lockout log. Reboot between trip tests; reconnecting or sending
   `T 0` must not re-arm TX. Keep a working manual unkey method available.
   These physical failure tests remain unqualified until observed.

This is not strictly read-only radio initialization: upstream `rig_open`
changes CAT settings (for example `K22;` extended-command mode), and normal
close attempts to restore them. Unplugging can prevent restoration. The
application's bench PTT guard is not a safety interlock. Local polling,
initial WSJT-X CAT, and physical Rig-split/VFO-B changes are operator-confirmed;
Basic CAT PTT, release at 30 seconds, and subsequent TX rejection are also
operator-confirmed, as are re-arming after restart and immediate observed
RX on Ethernet cable removal during PTT. CAT-client-only disconnect unkey
and sustained operation remain unqualified. Initial native receive streaming
now has real-board capture coverage; listening/endurance and physical PTT
safety qualification remain separate milestones.

## Experimental P4 USB/IP profile

Select **DigiBridge -> USB/IP physical device forwarding** with the P4 board
and Ethernet enabled. `config/sdkconfig.p4-usbip` supplies the USB/IP-specific
settings on top of `config/sdkconfig.p4-wifi6-poe-eth`; it enables C++ RTTI and
disables ESP-Hosted and Wi-Fi Remote. The profile builds with the separate
ESP-IDF `release/v6.1` checkout described below. The profile was flashed to the
P4 on COM57 and obtained `192.168.2.54` by DHCP. A USB/IP device-list request
returned the DigiRig audio device (`0d8c:013c`, bus ID `1-1`) and CP210x
serial device (`10c4:ea60`, bus ID `1-2`). The boot log also reported a USB
EP0 STALL and socket-buffer option warnings. On Linux Mint, attaching the
CP210x with `sudo usbip attach` created `/dev/ttyUSB0`. The operator confirmed
SDRoxide tunes the K3 after correcting CAT baud from 19200 to 38400.
Initial audio attachment reached enumeration but the session ended with
`Unknown transfer type for endpoint 82: 9`. After manually flashing the
endpoint-type fix below, the operator reported CAT and audio working in
SDRoxide on Windows with usbip-win2 (CAT on COM2, 38400 baud).
The supplied log still shows repeated `tweak_clear_halt_cmd` failures:
`usb_host_endpoint_clear` returns `ESP_ERR_INVALID_STATE`, and the adapter
reports the special control request as failed. Pending-read cancellations
on endpoint 130 (`0x82`) also appear. Their trigger and operational impact
are not yet established; this is not an error-free or endurance-qualified
result. The operator subsequently confirmed CAT PTT works, but has not yet
verified TX audio at the radio. Audio quality, sustained operation, and
disconnect recovery need separate validation.

In the subsequent Windows TX disconnect test, the operator reported SDRoxide
hung and the K3 stayed in TX. The firmware logged Ethernet loss and returned
both audio and CAT devices to the available pool as their session threads
exited. DHCP and later imports of both devices succeeded after reconnection,
but that does not establish application recovery or PTT release. This is a
confirmed disconnect-safety failure: USB/IP session cleanup does not unkey
the radio. Stop TX disconnect tests, keep RF physically inhibited, and do not
use this mode for unattended or on-air TX. The operator confirmed CAT is the
PTT method and RTS/DTR PTT does not work with this setup. A local release
path would therefore need CAT access rather than merely clearing modem lines.
Repeated endpoint clear-halt errors also remain unresolved; the log does not
establish that they caused either the application hang or retained TX.

USB/IP is exclusive of TCI, Icom LAN, and local CAT/audio host drivers.
The server listens on TCP 3240 without authentication. Use only a trusted LAN,
and keep RF physically inhibited: PC control bypasses the DigiBridge PTT
watchdog, and network loss does not guarantee that the radio unkeys. The
DigiRig hub requires full/low-speed host mode, excluding high-speed USB.
The operator's Windows USB/IP client is
[vadimgrn/usbip-win2](https://github.com/vadimgrn/usbip-win2); initial CAT/audio
operation is operator-confirmed, with the limitations above.

USB/IP diagnostics are translated to English by
`cmake/usbip_english_logs.cmake` when USB/IP mode is enabled. It builds translated
copies of the pinned component sources and headers inside the build directory,
without modifying the managed dependency, its comments, or license notices.
Only string literals change; log levels, format arguments, and protocol handling
are preserved. Rebuild and flash to use the English messages. The earlier Linux
sysfs attach error was resolved by running the attach command with `sudo`.

`cmake/usbip_endpoint_type.cmake` fixes the pinned adapter's endpoint cache:
`UsbEndpoint.attributes` must contain only the low two transfer-type bits of
`bmAttributes`, matching the core's libusb backend. Otherwise adaptive ISO
audio (`0x09`) is misclassified as an unknown type instead of isochronous
(`0x01`), disconnecting the session. The original descriptors are unchanged,
so ESP-IDF retains the synchronization/usage bits for hardware configuration.
The host regression test exercises the actual generated endpoint constructor
with asynchronous/adaptive/synchronous ISO, implicit-feedback, and ordinary
control/bulk/interrupt descriptors. The subsequent Windows CAT/audio result
is recorded above; Linux audio has not been operator-confirmed.

The component manager fetches the pinned
[usbipdcpp_esp32 adapter](https://github.com/yunsmall/usbipdcpp_esp32)
(Apache-2.0) and its pinned
[usbipdcpp core](https://github.com/yunsmall/usbipdcpp) (LGPL-3.0).
Distributions must retain applicable upstream license notices and source.

## ESP32-P4 Wi-Fi migration (in progress)

The Waveshare ESP32-P4-WIFI6-POE-ETH profile uses the onboard ESP32-C6 over
SDIO for Wi-Fi. Its USB-A host is forced to full/low speed for the DigiRig:
the host stack cannot use a high-speed hub's transaction translator for the
DigiRig's full-speed devices. This disables high-speed USB operation in this
profile. The workaround requires `espressif/usb` 1.6.1 or later and an ESP-IDF
USB DWC HAL that provides `usb_dwc_hal_init_with_config`; ESP-IDF v6.1.0 does
not provide it. A separate `release/v6.1` checkout at commit `f055aa28` and
ESP-Hosted 2.13.1 built successfully.

On the P4, the user confirmed SDRoxide Icom LAN CAT, receive audio, and PTT
with the radio in test mode and RF inhibited. The log shows DigiRig audio
capture without timeouts, CAT tuning, and USB TX audio transfers. Two PTT
attempts without TX audio were stopped by the 1.5-second audio watchdog; a
later TX session reported seven end-of-stream underruns and another reported
none. The ESP-Hosted co-processor version warning remains unresolved. The web
server responded with its authentication-setup lock. This short test does not
establish sustained operation, on-air TX audio quality, or Ethernet. Keep
transmission physically inhibited until coordinated testing; on startup the K3
briefly reported TX/pseudo-TX before reporting RX. An Ethernet DHCP path has
been added. On the first Ethernet boot, the link came up, DHCP assigned an
address, the Icom LAN server started, DigiRig USB audio and CAT enumerated,
and the locked web UI returned HTTP 403. During RF-inhibited tests, receive
audio resumed after cable reconnection; on a cable pull during PTT the logs
showed an RX command and the operator reported the K3 stopped transmitting.
SDRoxide did not immediately detect the loss and cancelled the FT8 QSO.
The K3 subsequently reported a brief TX/pseudo-TX state before RX; disconnect
safety remains unresolved. After a later TX attempt, USB errors preceded an
interrupt watchdog reset; its cause is not yet established. ESP-Hosted also
starts automatically in Ethernet mode despite Wi-Fi not being connected, so
the coprocessor is not yet fully disabled. Keep RF inhibited and automatic TX
off while investigating. The experimental USB/IP profile is separate from
this legacy Ethernet firmware and does not resolve its watchdog issue.

In one repeated cable-pull test the operator reported recovery without another
reboot. After audio stopped, link loss was logged about 1.2 seconds later and
the K3 was requested to return to RX; the link and DHCP subsequently
recovered. Another brief `TQ1` followed the second RX command, then `TQ0`;
previous tests showed `TQ1` alone does not establish physical transmission.
This repeat does not resolve the earlier watchdog or establish a worst-case
disconnect response time.

## 2026-12-07: PSRAM audio rings, Core 1 UAC 10 ms URBs, Icom LAN (RS-BA1), and `proto`/`rig` controls

* **PSRAM SPSC RX ring & Core 1 UAC 10 ms URBs**: Enabled 8 MB Octal PSRAM on
  ESP32-S3-DevKitC-1 (`CONFIG_SPIRAM_USE_CAPS_ALLOC=y`), moved the TCI RX audio
  queue to a 64-slot (`1280 ms`) lock-free SPSC PSRAM ring with coalesced
  `httpd_queue_work` draining, pinned `uac-host` (prio 12) and `audio_output`
  (prio 7) to Core 1, and set `CONFIG_UAC_NUM_ISOC_URBS=4` /
  `CONFIG_UAC_NUM_PACKETS_PER_URB=10` (20 ms DWC2 QTD margin). Eliminated
  constant-rate ~28 Hz USB TX crackle (`underruns=0`, `starved=0`,
  `complete_gaps=0..1`, `dropped=0`).
* **Icom LAN (RS-BA1) UDP server** (`main/icom_lan.h`, `main/icom_lan.cpp`):
  Emulates an IC-705 (`0xA4`) on UDP `50001`/`50002`/`50003` with 48 kHz 16-bit
  mono LPCM audio (`768 kbps`, 4× lighter than TCI) and CI-V ↔ Elecraft K3 CAT
  translation, 6-byte 10 GHz+ BCD frequency encoding, 16-slot PSRAM TX packet
  queue + 12-block prebuffer, redundant-CAT-write suppression for fast PTT
  key-down, NVS credentials (`icom auth`), and `< 15 s` Wi-Fi blip session
  persistence.
* **Live `proto` & `rig` switching + Web UI / LWIP / Wi-Fi fixes**:
  - Added live NVS-persisted `proto [tci|icom|both]` and `rig [K3|RigTBD]`
    commands to both serial console and Web UI (`main/web_ui.cpp`), with `audio`
    and `status` continuing to work when TCI is disabled.
  - Raised `CONFIG_LWIP_MAX_SOCKETS=16` in `sdkconfig.defaults` to prevent
    `httpd_accept_conn` `ENFILE (23)` when Web UI + TCI + Icom LAN run together.
  - Changed `wifi txpower auto` initial ceiling from `20 dBm` to `14 dBm`
    (stepping down `14 -> 11 -> 8` on stalls, up to `20 dBm` if RSSI `<= -70 dBm`).
  - Made `wifi bssid auto` (when already auto) and pinning the already-associated
    AP clean no-ops, and ensured `apply_live_wifi_config()` always reconnects.

### Current Status Summary (2026-12-07)

* **Icom LAN (CI-V ↔ K3 CAT)**:
  - **Working**: VFO A/B (`0x03`/`0x05` ↔ `FA`, 5- & 6-byte BCD), Mode/DATA
    (`0x04`/`0x06`/`0x1A 06` ↔ `MD`/`DT`), PTT (`0x1C 00` ↔ `TX`/`RX`/`TQ`),
    TUNE (`0x1C 01` ↔ `SWH16`/`RX`), Drive (`0x14 0A` ↔ `PC`), Squelch
    (`0x14 03` ↔ `SQ`), S-meter (`0x15 02` ↔ `SM`, piecewise K30 scale),
    ANT1/2 (`0x12` ↔ `AN1`/`AN2`), RX ANT (`0x12` byte 2 ↔ `AR0`/`AR1`), RIT
    (`0x21`), and bidirectional 48 kHz mono UDP audio.
  - **Implemented (untested / not yet emitted by SDRoxide)**: RF Gain
    (`0x14 02` ↔ `RG`), Preamp (`0x16 02` ↔ `PA`), Attenuator (`0x11` ↔ `RA`).
  - **Handled in SDRoxide software**: Split / repeater offset (`0x0F 00` +
    software VFO A retune) and Mic Gain (PC audio scaling).
  - **Not working / not yet implemented**: CTCSS (SDRoxide mixes 67–250 Hz into
    TX audio rather than sending CI-V `0x16 42`/`0x1B 00`; blocked by K3's
    ~300 Hz FM HPF — set PL tone on K3) and TX meters `0x15 11/12/13` (PO/SWR/ALC
    currently return `0`).
* **TCI v1.9 (WebSocket TCP `50001`)**: RX/TX 48 kHz stereo audio, VFO A, Mode,
  DATA, and PTT all working (`underruns=0`, `dropped=0`).
* **Console & Web UI**: `status`, `help`, `log`, `proto`, `rig`, `tci`,
  `tci port`, `tci disconnect`, `icom`, `icom auth`, `wifi`, `wifi set`,
  `wifi ip`, `wifi bssid`, `wifi txpower`, `wifi clear`, `audio`, `web`,
  `web auth`, `web clear`, and `reboot` all working.

## 2026-12-06: Production layout, `main.cpp` rename, and ESP32-S3-DevKitC-1 board selection

* Renamed the application entry point from `main/usb_diagnostic.cpp` to
  `main/main.cpp` and the CMake project from `digibridge_usb_diagnostic` to
  `digibridge`.
* Added **DigiBridge -> Target board** (`choice DIGIBRIDGE_BOARD`) in
  `main/Kconfig.projbuild` with `ESP32-S3-DevKitC-1` (default) and
  `ESP32-S3-USB-OTG` (preserving `CONFIG_DIGIBRIDGE_ESP32_S3_USB_OTG`).
* Isolated board USB host / pinout initialization into `main/board_config.h`:
  `ESP32-S3-DevKitC-1` uses native USB host on GPIO19/20 and UART0 console
  (GPIO43/44) with no software host VBUS power-control or USB mux GPIOs;
  `ESP32-S3-USB-OTG` retains GPIO12/13/17/18 mux and current-limited host power.
* Added `config/sdkconfig.devkitc1` (`CONFIG_DIGIBRIDGE_BOARD_ESP32_S3_DEVKITC_1=y`,
  UART0 primary console with `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y`, and
  `partitions.csv`).
* Promoted normal TCI RX/TX and CAT settings in `main/Kconfig.projbuild` out of
  experimental wording, and reorganized all retained diagnostic and experimental
  options under **DigiBridge -> Diagnostics** (**CAT and audio bench
  diagnostics**, **Synthetic audio diagnostics**, and **USB and scheduling
  experiments**) in `diagnostics/Kconfig` without changing symbol names.
* Added TCI client `IP:port` display to `tci` status and `TCI interval:` logs,
  plus `tci disconnect` to drop an active client immediately.
* Added NVS persistence for Wi-Fi SSID/password (`wifi_cfg`, cleared with
  `wifi clear`) and Wi-Fi TX power control (`wifi`, `wifi txpower <2-20|auto>`).
  On ESP32-S3-DevKitC-1 (N16R8, bridged USB-OTG 5 V jumper powering DigiRig
  Mobile, RSSI `-29` to `-31 dBm`), lowering Wi-Fi TX power from `20 dBm` to
  `8 dBm` eliminated ~85-95% TCI RX audio packet drops (`send avg` dropped from
  `169-284 ms` to `5 ms`, `max` from `1.9-4.1 s` to `10 ms`, `0` dropped frames).
  Auto TX-power mode now steps `20 -> 14 -> 11 -> 8 dBm` on that close-range
  stall signature, saves the settled level to NVS for subsequent boots, reverts
  if ineffective, and steps back up at `RSSI <= -70 dBm`.
* Added `help`, `status` (rolled-up system/Wi-Fi/TCI/audio snapshot), `log`
  presets (`off`, `error`, `warn`, `tci`, `info`), interrupt-driven UART RX
  with echo and `>` prompt, and a 15-second boot Wi-Fi fallback prompt.
* Added latest-wins CAT frequency coalescing (`pending_freq`) and tightened
  CAT inter-command pacing from `100 ms` to `40 ms` in `main/main.cpp` so rapid
  mouse-wheel tuning in SDRoxide jumps directly to the final VFO frequency
  without FIFO backlog or dial snap-back.
* **2026-12-07 resilience & soak checks**: A 59-minute continuous Windows soak
  with pinned BSSID (`22:87:ba:74:d3:88`), `LWIP_TCP_RTO_TIME=400`,
  `LWIP_TCP_SACK_OUT=y`, and the non-blocking TCI client socket fix in
  `sdroxide` (`dividebysandwich/sdroxide#1048`) ran with zero WebSocket
  disconnects and zero USB audio read timeouts. Intentionally shielding the
  ESP32-S3-DevKitC-1 Wi-Fi antenna by hand produced expected short audio gaps
  in SDRoxide with no DigiRig/USB errors and immediate clean recovery upon
  removing the hand.
* Added an isolated lower-priority LAN Web UI (`main/web_ui.h`, `main/web_ui.cpp`,
  `CONFIG_DIGIBRIDGE_WEB_UI`, port `80`) with HTTP Basic Auth backed by a
  16-byte random salt and 1000-round PSA Crypto `SHA-256` hash in NVS
  (fail-closed `403` until configured via USB serial `web auth`), plus live
  `wifi set` (USB serial only), `wifi tx` alias, and `reboot` commands.

### Relocated validation notes (from README)

* **2026-12-05 FT8 milestone**: Operator reported a successful 40 m FT8 contact
  with clean monitoring on K3-VHF and 44 decodes per cycle (including weak and
  overlapping signals). A priority-20 scheduling experiment passed independent
  10-second RF/audio validation without the previously reproduced dropouts
  (normal flag-off UAC priority remains 5).
* **Codec readback & serial audio bench checks**: Live RX readback found
  boost-only hardware volume (`0` to `+23.8125 dB`, already at `0 dB` minimum).
  TX hardware attenuation was verified (`-28.375` to `-0.0625 dB`, initially
  `-0.25 dB`). RF-inhibited bench checks verified TX `50%` (`-13.75 dB`), TX
  `100%` (`-0.25 dB`), and TX `0%` mute, plus NVS persistence and reboot
  restoration (`RX 50%`, `TX 0%` muted with underlying `-13.75 dB`). Linux host
  execution remains untested.

### Future consideration: GPA-100 BLE (CI-V), Band IO, and PTT IO

Feasibility and performance impact assessment for integrating a Xiegu GPA-100
BLE CI-V client (`0xFFE0`/`0xFFE1`), Band IO, and PTT IO (as implemented in
[K7MDL2/TCI-BLE-CI-V-Bridge](https://github.com/K7MDL2/TCI-BLE-CI-V-Bridge))
into DigiBridge:

* **Band IO and PTT IO (GPIOs)**: Trivial with negligible performance impact
  (`< 10 us` on frequency/PTT change, `~0 B` RAM, no RF conflict). Avoid
  `GPIO12`/`13`/`17`/`18` on `ESP32-S3-USB-OTG` (used for USB mux/VBUS power);
  those pins are free on `ESP32-S3-DevKitC-1`.
* **Internal DRAM constraint (primary hardware limit)**: Current DigiBridge
  streaming leaves `~52-64 KB` free internal DRAM (`31.7 KB` largest block),
  and ESP-IDF native NimBLE requires `~45-65 KB` internal DRAM. Adding NimBLE
  without PSRAM would starve Wi-Fi/LwIP allocations. On `ESP32-S3-DevKitC-1`
  (N16R8, 8 MB embedded PSRAM), enabling `CONFIG_SPIRAM=y` with
  `CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y` (and optionally moving large
  non-DMA buffers such as `audio_packets[]` / `ws_payload` to PSRAM) provides
  ample headroom. On `ESP32-S3-USB-OTG`, adding NimBLE (`~200 KB` flash) would
  also exceed the 1 MB `partitions-otg.csv` factory slot (`943 KB` current vs.
  `3.3 MB` `ota_0` slot on `partitions.csv`).
* **2.4 GHz Wi-Fi + BLE coexistence**: ESP32-S3 shares a single 2.4 GHz radio.
  In steady-state connected operation (small ~10-byte CI-V frames on band/PTT
  change at a 20–40 ms BLE connection interval), BLE uses `< 2-3%` airtime and
  should keep RX audio drop-free within the 400 ms queue. Active BLE scanning
  and aggressive 1 s reconnect loops (`kRetryMs = 1000`) consume 30–50%+ of
  radio time and will cause TCI audio drops; mitigate with
  `esp_coex_preference_set(ESP_COEX_PREFER_WIFI)`, console-only scanning, and
  a 10–15 s reconnect backoff paused during active TX.
* **CPU and USB audio timing**: Pin the NimBLE host task to Core 1 below
  `usb_events` (priority 10) and `tcpip` (priority 18). Because the BLE
  controller runs at high priority on Core 0 alongside Wi-Fi, re-validate TCI
  TX audio (FT8) under coexistence before qualifying RF transmit.
* **Porting, gating, and licensing**: Use ESP-IDF's native `bt` (NimBLE,
  Apache-2.0) rather than Arduino/`NimBLE-Arduino`, and gate behind opt-in
  Kconfig flags (`DIGIBRIDGE_GPA100_BLE` depending on `SPIRAM &&
  BT_NIMBLE_ENABLED`, and a separate `DIGIBRIDGE_BAND_PTT_IO`). Both
  `DigiBridge` and `TCI-BLE-CI-V-Bridge` are licensed under
  `GPL-3.0-or-later`, so `gpa100_civ`, `gpa100_ble`, and `antenna_switch`
  code can be shared directly between the two repositories.

DigiBridge is an exploratory TCI server for connecting a conventional radio's
CAT and audio through a DigiRig Mobile. Hardware and protocol choices are not
yet settled. The ESP32-S3-USB-OTG board is the initial development platform;
long-term stability and suitability for other boards remain to be verified.

Radio audio must operate in both directions. Half duplex is sufficient for the
Elecraft K3, which cannot transmit and receive simultaneously. Preserve full
duplex capability where feasible for radios such as the Icom IC-9700 in
satellite operation. CAT control should remain available in either state.

## Wired hardware candidate

The [Waveshare ESP32-S3-ETH](https://docs.waveshare.com/ESP32-S3-ETH) is a
possible wired alternative: ESP32-S3R8, 8 MB PSRAM, 16 MB flash, and onboard
10/100 Ethernet through a W5500 SPI controller. Its
[ESP-IDF examples](https://docs.waveshare.com/ESP32-S3-ETH/Development-Environment-Setup-ESP-IDF)
use the Ethernet MAC/PHY driver with `esp_netif`, making reuse of the TCI
WebSocket server feasible. Actual simultaneous Ethernet and DigiRig USB
streaming performance has not been tested.

The [vendor schematic](https://files.waveshare.com/wiki/ESP32-S3-ETH/ESP32-S3-ETH-Schematic.pdf)
routes native USB D-/D+ on GPIO19/20 to both Type-C and the headers. It shows
5.1 kOhm CC pull-downs (a USB-C power sink), and VBUS feeding VSYS through
a diode, not a switched/current-limited host VBUS supply. A simple adapter
therefore does not establish a complete, protected USB host power arrangement.
Before using this board with DigiRig, validate a powered host interface and
avoid backfeeding another USB supply. UART0 TX/RX are exposed on GPIO43/44
for a separate 3.3 V USB-UART console while native USB is occupied by DigiRig.
Do not use the current USB-OTG board GPIO/power configuration on this board:
Waveshare assigns GPIO12 and GPIO13 to W5500 MISO and SCLK. The board also
requires its own flash/partition configuration. PoE requires the optional
module or a kit that includes it.

## Experimental K3 TCI

The `config/sdkconfig.tci-rx` overlay builds a first K3-specific receive prototype.
It polls `FA;` every 500 ms at 38400 8N1, reports VFO A, and streams 48 kHz mono
USB input as stereo float32 TCI audio on WebSocket port 50001. It accepts one
client. It does **not** implement tuning, mode changes, PTT, transmit audio,
or IQ. Unsupported controls are not applied, so the client UI may not
reflect the radio's actual settings. A missing or timed-out CAT response closes
the TCI connection instead of presenting a stale frequency.

The WebSocket has no authentication or encryption: use only on a trusted LAN,
and do not expose port 50001 to the internet. This is an experimental
receive-only feature, not a radio safety interlock. Keep PTT and transmission
safely inhibited during testing.

### Bidirectional control and transmit audio

**Experimental TX audio, not yet gap-free:** RF-inhibited hardware tests have
verified tuning, mode selection, CAT PTT ON/OFF, missing-audio unkey, and
disconnect unkey. Initial prebuffering eliminated startup silence, and output
now respects UAC's low-buffer notification. The 160 ms reserve passed one
ten-second tone without silence, but a repeat inserted fifteen 20 ms silence
blocks during a run with a 201 ms TX payload receive stall. Passing the network
sample-count threshold alone does not establish clean playback.
Actual SDRoxide TX integration and analog/RF quality remain unverified.
PTT and transmit audio remain separately gated and disabled in the normal
control overlay.

Append `config/sdkconfig.tci-control` in a fresh configuration to enable VFO A tuning
and mode selection only:

```bash
idf.py -B build-tci-control -D SDKCONFIG=build-tci-control/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/sdkconfig.otg;config/sdkconfig.tci-rx;config/sdkconfig.tci-control" build
```

This overlay is for the tested USB-OTG board, not the Waveshare Ethernet board.
Keep the existing app-only flashing procedure and factory partition.

For explicit RF-inhibited TX testing, use `config/sdkconfig.tci-tx` instead of the
control overlay in a fresh configuration:

```bash
idf.py -B build-tci-tx -D SDKCONFIG=build-tci-tx/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/sdkconfig.otg;config/sdkconfig.tci-rx;config/sdkconfig.tci-tx" build
```

Defaults do not override an existing generated configuration. This experimental
overlay reproduces the tested 16 KB TCP receive window, 16-slot receive mailbox,
periodic-OUT FIFO bias, and network RX mute during TCI-source TX. It removes
TCI radio-monitor audio while transmitting; USB capture continues, and CAT-only
PTT does not mute network RX.

* `vfo:0,0,<Hz>` writes K3 `FA` with eleven frequency digits.
* `modulation:0,<mode>` covers every TCI mode token emitted by SDRoxide,
  plus its `fm` alias. The K3 mappings are:

  | TCI mode | K3 mode | CAT selection |
  | --- | --- | --- |
  | `lsb` | LSB | `MD1;` |
  | `usb` | USB | `MD2;` |
  | `cw` | CW | `MD3;` |
  | `nfm`, `fm`, `wfm` | FM | `MD4;` |
  | `am`, `sam`, `dsb` | AM | `MD5;` |
  | `digu` | DATA A, upper sideband | `MD6;` and `DT0;` |
  | `digl` | DATA A, lower sideband | `MD9;` and `DT0;` |

  SAM/DSB select AM and WFM selects FM as the closest available K3 modes;
  noncanonical mappings are logged. These requests no longer fail mode
  parsing and disconnect TCI. Status still reports actual radio readback
  (`am` or `nfm`), not the requested approximation.
  SDRoxide already maps DRM to `am`, ISB to `dsb`, HD Radio and other
  wideband modes to `wfm`, and its digital modes to `digu`/`digl`.
  These mappings do not add synchronous detection, independent sidebands,
  wideband reception, or HD Radio capability; client bandwidth/capability
  gating still applies. Unknown or malformed mode requests remain rejected.
  Digital selection uses DATA A (`DT0`), not direct FSK/PSK.
  CW reverse is reported as `cw`; TCI does not distinguish it here.
* `trx:0,true` requests CAT PTT without network audio; `trx:0,true,tci`
  additionally enables TCI audio. `trx:0,false` requests RX.
* Control-only polling queries `FA`, `MD`, and `DT` every 500 ms. Experimental
  PTT additionally queries `TQ`. DTR/RTS are explicitly deasserted in control
  builds; CAT PTT must not rely on modem-line keying. USB CAT writes
  run through one owner task; WebSocket callbacks never block on serial.
  Status reports use radio readback, not an optimistic command echo. Radio
  tuning resolution, valid bands/transverters, and band-change delays still
  apply. Unsupported receiver/channel/mode or malformed controls are rejected.
* TX packets must have a 64-byte little-endian TCI header, receiver 0,
  48 kHz, format 3, type 2, and two channels. The length field counts floats.
  Packets contain at most 2,048 stereo frames. Finite float samples are
  clipped to PCM16 and sent to DigiRig's stereo USB output; NaN/Inf and
  inconsistent headers or lengths are rejected.
* USB output drives header-only type-3 chronos requesting 1,920 stereo frames
  (40 ms), with a bounded four-request (160 ms) lookahead. USB queue entries
  remain 960-frame (20 ms) blocks. Credit includes
  requested frames waiting on the network or queued for USB; it is released
  only after USB accepts those frames. Bounded buffering and USB write
  backpressure prevent the producer from running arbitrarily ahead. USB playback
  now waits for the eight-block queue to fill (160 ms with normal full blocks),
  or for 200 ms of initial prebuffering with some audio available, before
  resuming. This is a task-polled deadline, not a hard real-time bound:
  short-burst tests resumed at approximately 201-213 ms.
  Short valid bursts therefore still play; with no data, USB stays
  suspended and the existing 500 ms missing-audio watchdog requests RX. Gaps
  insert silence and are counted, but an empty application queue alone does
  not require silence: playback waits while UAC still has buffered audio.
  The driver's `TX_DONE` notification signals its low-buffer threshold.
  The event counter preserves notifications raised inside a USB write.
  500 ms without TX audio requests RX.
  The TX-enabled build retains 20 RX packets (400 ms), rather than the
  receive-only build's 64 packets (1.28 seconds), to leave SRAM for USB output
  and networking. This is a memory tradeoff, not a fix for mesh-network stalls.
* RX is requested on startup/reconnection, TCI client loss, Wi-Fi loss,
  stale CAT status, or control/output failure. Queued controls are scoped to
  the client session; cancelled PTT requests cannot rekey after unkeying.
  USB output is suspended and flushed at the end of each transmit period.
  TCP keepalive detects silent peer loss, but is not an immediate interlock.
  Failure to confirm CAT PTT within 1.5 seconds also requests RX.
* Ten-second CAT diagnostics report poll counts, reply bytes, and available
  heap/largest allocation, alongside the USB and network audio counters.
  TX diagnostics separate startup silence (before any network audio reaches
  USB) from stream silence, and timestamp the first ten underruns and first
  accepted audio.

For a bounded RF-inhibited polling diagnosis, append `diagnostics/config/sdkconfig.cat-isolation`
instead of the control overlay, using a fresh build/configuration. It polls
`FA`, `MD`, `DT`, `TQ`, and `RX` individually for ten seconds each, prints
phase markers and their replies, then returns to `FA` only. It deasserts
DTR/RTS and never sends `TX` or starts USB audio output. Observe the actual
radio TX indicator, not just `TQ1`: that reply includes pseudo-transmit states
such as TX TEST. This diagnostic deliberately allows the FA freshness timeout
to close TCI while testing other commands; use the UART rather than SDRoxide.
On hardware, all five isolated phases completed without front-panel TX
switching, as confirmed by the user. Replies were `MD5` (AM), `DT0`, and
`TQ0`; polling measured 20 polls per ten seconds. DTR/RTS were deasserted and
no network control client was involved. This does not distinguish modem-line
state from a client/control interaction as the original cause.
A subsequent CAT-only startup, with USB playback disabled and no network client,
reproduced the display activity and `TQ1`. The old cancellation path sent
`RX;FA;MD;DT;TQ;` every 500 ms while waiting for `TQ0`. CAT dispatch now sends
one command per USB write, with 100 ms spacing, and sends `RX` once per
cancellation followed by a separate `TQ` query. Regular polling retains its
500 ms interval. The paced CAT-only build maintained 20 polls per ten seconds
and zero capture timeouts. Startup briefly reported `TQ1`, then `TQ0`; the
user confirmed recurring flashing stopped and the dedicated TX indicator was
off. Neither the display message nor `TQ1` alone proves physical TX; the exact
radio-internal meaning of "end" remains unproven.

The first paced network test verified tuning by 1 kHz and restoration, USB/LSB
mode changes and restoration, 960,000 stereo RX frames in 20 seconds, and CAT
PTT ON/OFF readback. The user observed the dedicated TX indicator turn on and
off. TX audio failed its pacing threshold: 61 chronos in three seconds versus
a minimum of 120, with USB underruns. The radio returned to RX; watchdog and
disconnect checks were not reached. Subsequent tests used three-packet lookahead
and shorter output queue waits to address the stop-and-wait bottleneck, with
radio controls untouched.
The first three-packet test accepted 595,200 USB output bytes in approximately
three seconds, but still received only 91 network packets and inserted silence
64 times. Subsequent tests increased the TCP receive window to 16,384 bytes:
the previous 5,760-byte window was smaller than a 7,744-byte TCI audio frame.
TX network diagnostics report payload receive timing and current/minimum heap.
The larger-window test stalled after three packets; the 500 ms audio watchdog
requested RX and subsequent queued audio was ignored. The receive mailbox was
still six slots. ESP-IDF recommends approximately receive-window/MSS + 2;
the TX test now pairs the 16 KB window with 16 mailbox slots. The probe now
measures stereo sample frames and continues independent fail-safe checks
after a pacing failure. Disconnect readback allows up to two seconds for the
K3's transient `TQ1` after `RX`; it never substitutes a fabricated RX state.
The matched window/mailbox test reached 120 packets in three seconds and
verified both the missing-audio watchdog and disconnect RX readback (0.812 s).
It still inserted silence 33 times and minimum heap fell to 9,868 bytes, so
TX audio is not yet considered clean. TX queue entries now hold 20 ms of PCM
instead of the maximum network frame; larger valid frames are split with
bounded queue backpressure. Six entries initially provided 120 ms lookahead, and the
TX-build RX queue is reduced to 400 ms to recover SRAM. Ordinary RX-only
buffering remains 1.28 seconds.
The compact-queue ten-second test received 456 twenty-millisecond packets,
inserted silence 49 times, and retained at least 29,204 bytes of heap. The
maximum 2,048-frame network packet was split and all 8,192 PCM bytes were
accepted by USB; watchdog and disconnect checks passed again (0.828 s).
To reduce WebSocket/TCP overhead, chronos now request 40 ms rather than 20 ms,
still below the maximum network frame size. The probe follows the requested
float count and requires at least 98% of nominal 48 kHz stereo sample frames;
packet count alone is not a sample-rate test.
The first 40 ms run reached 470,400 stereo frames in ten seconds (98%), but
still inserted silence and briefly stalled at teardown. Minimum heap stayed
above 39 KB. The user then selected half-duplex network audio:
`DIGIBRIDGE_TCI_MUTE_RX_DURING_TX` pauses only network RX during TCI-source TX.
USB capture continues, RX resumes on unkey, and intentional muted frames are
counted separately from drops. This option defaults off and does not affect
CAT-only PTT. It removes TCI radio-monitor audio during network-source TX.

The half-duplex hardware test sent 250 packets / 480,000 stereo frames in ten
seconds. Network RX delivered zero frames during that tone and resumed with
96,000 frames in approximately two seconds. Normal RX delivered 960,000 frames
in twenty seconds. USB capture continued without timeouts, and network RX
reported zero drops; intentional muting was counted separately. Minimum heap
was 48,564 bytes and maximum TX payload receive time was 86 ms.

USB output accepted 1,931,520 total bytes, including 1,904,640 network-audio
bytes, with seven 20 ms silence insertions including startup. Thus nominal
network pacing does not establish gap-free playback; the remaining underruns
need further investigation. The separate maximum-size-frame test delivered all
8,192 PCM bytes to USB, then deliberately withheld audio: the 500 ms watchdog
requested RX. Disconnect RX readback completed in 0.812 seconds. Tuning/mode
restoration and CAT PTT ON/OFF passed again, and the probe left the radio in RX.

The timestamped repeat found seven startup silence blocks before the first
network audio was accepted at 98 ms, followed by ten stream silence blocks.
The maximum observed TX payload stall was 108 ms. This motivated the bounded
initial prebuffering above, approved by the user. That test eliminated startup
silence (six blocks prebuffered at 101 ms) but retained seven stream silence
blocks, sometimes only 5-10 ms after an audio write. Short maximum-size playback
and no-audio startup watchdog checks passed; no-data USB remained suspended.
The output loop previously inserted silence after any 10 ms application queue
timeout, even though UAC has a separate 64 ms buffer. It now uses the driver's
20 ms low-buffer notification to distinguish buffered waits from silence.
The first run accepted 1,912,320 USB bytes, all network audio, with zero silence
insertions. A repeat accepted the same network byte count but inserted one
20 ms stream silence block and deferred nine empty-queue waits while USB still
had audio. Both sent 481,920 network stereo frames in ten seconds and passed RX
muting/resumption, short-packet and no-data watchdog tests, and disconnect unkey
(0.797/0.812 seconds). Startup silence stayed zero.
The user approved increasing the queue and credit window from six/120 ms to
eight/160 ms to cover the remaining jitter, adding approximately 7.5 KB of
queue RAM without changing the 200 ms startup deadline or 500 ms watchdog.
The two 160 ms reserve tests sent 485,760 and 470,400 stereo frames in ten seconds.
The first accepted 1,923,840 USB bytes, all network audio, with zero startup or
stream silence and three buffered waits. The repeat accepted 1,916,160 total
bytes, including 1,858,560 network bytes: fifteen 20 ms stream silence blocks,
zero startup silence, and twenty-four buffered waits. Its maximum observed
TX payload receive stall was 201 ms; minimum heap across both runs was
31,448 bytes. This is a remaining transport-timing problem, not evidence that
larger buffers alone guarantee clean TX. The cause of the stalls is unproven;
TCP_NODELAY and Wi-Fi modem sleep disabling were already enabled.
Both tests retained zero network RX during the tone, zero RX drops/capture
timeouts, 48 kHz RX resumption, successful maximum-size and no-audio watchdog
checks, and disconnect RX readback in 0.797 seconds. The radio was left in RX.

#### Packet-timing diagnosis

Windows Packet Monitor's hotspot miniport exposed raw Wi-Fi frames, despite
its pcapng converter labelling them Ethernet. A 54-byte snapshot omitted TCP
sequence/ACK fields. Increasing it to 72 bytes recovered those fields without
audio payload, but sequence coverage still showed approximately 40-45% of
transmitted bytes missing from that capture view. Its zero reported logger
drops therefore did not establish complete packet observation. The tested
TCP/IPv4 L3/L4 capture point recorded no packets. Neither trace can rule out
retransmissions. The corresponding tones were clean, so they also did not
reproduce the earlier 201 ms stall.

The installed Wireshark `dumpcap`/Npcap tools provided a verified Ethernet
capture point on the hotspot interface. A bounded, non-promiscuous capture
filtered only bridge IPv4 TCP port 50001 and saved 54-byte packet headers, not
audio payloads. It captured 17,191 packets with zero capture drops. During
the ten-second tone, both TCP directions had complete observed sequence
coverage (zero holes); five PC-to-ESP repeated-data segments were independently
classified as TCP retransmissions by Wireshark.

That run reproduced one 20 ms stream silence insertion, with startup silence
still zero. Near the underrun, two 1,440-byte retransmissions had Wireshark
RTO estimates of approximately 35 and 59 ms, and the client observed a 180 ms
gap between chrono requests. Audio generation/send calls following those
requests took approximately 0.1-0.3 ms, excluding the initial packet preparation.
Thus the observed delay is associated with TCP transport recovery rather than
slow tone generation. This does not identify whether the underlying cause is
Wi-Fi delivery, the ESP receive path, or TCP flow control; it does not reproduce
the exact earlier 201 ms event.

The probe now uses Windows `QueryPerformanceCounter` via `time.perf_counter()`
for duration measurements. The previous `time.monotonic()` clock used
`GetTickCount64()` with 15.625 ms resolution, so apparent 15-16 ms send delays
from that first timing run were not reliable sub-millisecond measurements.
The Npcap run accepted 1,908,480 USB bytes, including 1,904,640 network bytes;
RX mute/resumption, maximum-size playback, both missing-data watchdog cases,
and disconnect unkey (0.813 seconds) passed. No firmware settings were changed
for these traces. Captures and sockets were closed, Packet Monitor's owned
filter was removed, COM52 was closed, and the radio was left in RX.

The next diagnostic build separates WebSocket payload receive time from
blocking PCM enqueue time, and measures chrono work-queue delay and send-work
duration. It was validated with two separate ten-second half-duplex tones:
250 packets / 480,000 stereo frames each. Both started without silence; the
first had zero stream silence, the second one 20 ms insertion. USB accepted
1,896,960 network bytes in each run; the second additionally accepted 3,840
silence bytes. Unkey deliberately flushes queued tail audio, so network frame
receipt alone is not the playback-quality criterion.

Payload receive maxima were 44 and 79 ms respectively. PCM enqueue maxima
were 1 and 0 ms (integer-millisecond reporting), ruling out substantial USB
application-queue backpressure in these runs. The failing run logged a 59 ms
chrono work-queue wait immediately after the 79 ms payload receive, near its
stream underrun; a later queue wait was 40 ms. No chrono send-work duration
exceeded the 40 ms warning threshold. The HTTP server handles payload reads
and queued chrono sends on the same task, so receive stalls can also delay
replenishment requests. This identifies scheduling coupling, not the cause
of the original transport delay.

The accompanying scoped Ethernet-header capture recorded 34,348 packets,
zero capture drops, and zero observed sequence holes in both directions
during each tone. Wireshark classified 14 and 12 PC-to-ESP segments as
retransmissions during the respective tones. The failing run's receive-window
advertisements stayed positive around the underrun, but two outbound chrono
segments later advertised zero at approximately 57-58 ms after its UART
observation; a positive-window ACK followed approximately 5 ms later.
Thus zero-window advertisements did occur in this newer trace, unlike the
earlier capture, but do not establish that a zero window initiated the
underrun. No TCP window or audio reserve settings were changed.

Both diagnostic runs retained zero network RX during tone, RX resumption,
zero reported RX drops/capture timeouts, maximum-size playback, both
missing-data watchdog checks, and disconnect unkey (0.828 / 0.812 seconds).
The radio was restored to RX at 14,074,000 Hz / DATA A, COM52 and sockets
were closed, and the bounded capture completed. Gap-free sustained TX,
actual SDRoxide TX integration, and analog/RF quality remain unverified.

#### Chrono dispatch during receive stalls

The experimental TX build now installs an ESP-IDF session receive override.
It checks pending chrono work between socket reads and during nominal 10 ms
readiness waits, retaining the original five-second receive timeout. Chrono
assistance runs on the HTTP-server task, not a competing socket writer; all
WebSocket frame writes remain serialized. The queued callback alone releases
the pending-work flag, preventing receive assistance from accumulating control
wakeups. Request publication/snapshots use the existing credit lock; session,
TX-epoch, confirmed-PTT and 160 ms credit-window checks still apply. The 200 ms
task-polled prebuffer deadline, 500 ms missing-audio watchdog and normal
control-only PTT/TX gates are unchanged. This does not bound TCP send stalls
or eliminate Wi-Fi retransmissions.

TX and control-only builds passed, and the app-only image was flashed and
hardware-tested. One normal ten-second tone and a second with a deliberate
120 ms pause after the first 4,096 bytes of one masked WebSocket audio frame
each sent 252 packets / 483,840 stereo frames. Both had zero startup and stream
silence. USB accepted 1,912,320 and 1,916,160 bytes respectively, all network
audio; buffered waits were zero and eight. Queued tail audio was flushed at
unkey as before.

The partial-frame test received a chrono 51.8 ms after starting the frame,
before its withheld tail. UART receive-assist events and the header capture
corroborate dispatch while the payload read remained incomplete: the captured
chrono header arrived at wall time 1796420922.693184, and PC-to-ESP tail data
started at 1796420922.762480. Payload receive maxima were 50 ms in the normal
run and 132 ms in the deliberate-stall run; enqueue maxima rounded to zero
milliseconds. Queued callback waits can still be long (127 ms in the forced
stall), but assistance now dispatches chronos without waiting for that callback.

The scoped Ethernet-header capture recorded 34,387 packets with zero capture
drops and zero observed TCP sequence holes in both directions for both tones.
Both retained zero network RX during TX, RX resumption, zero reported RX
drops/capture timeouts, maximum-size playback, both missing-data watchdog
checks, and disconnect unkey (0.813 seconds each). Minimum observed heap was
43,304 bytes. The radio was restored to RX at 14,074,000 Hz / DATA A; capture,
sockets and COM52 were closed. This validates receive-side chrono assistance
and two clean short runs, not sustained gap-free operation or analog/RF quality.

#### First real SDRoxide TX check

The next check used SDRoxide directly, with RF inhibited and no competing
probe client. Receive audio and tuning worked, but the user's short TUNE/test
attempt stopped after approximately one to two seconds. UART recorded
`TX audio exceeds outstanding chrono credit or belongs to inactive TX`,
then client disconnection and a CAT RX request. There was no confirmed TX,
accepted TX-audio packet, or USB-output prebuffer before rejection.
The later TQ1 followed the RX command and is not proof of actual transmission.
SDRoxide reconnected and receive audio returned.

This is a startup interoperability failure, not a reproduced USB stream
underrun. SDRoxide's current TCI client resends mode before requesting PTT and
falls back to unrequested, self-paced audio if no chrono arrives within
150 ms. DigiBridge paces CAT commands approximately 100 ms apart; its DATA A
mode sequence alone includes four commands before queued PTT can run.
The header trace shows the first large client burst approximately 148 ms
after the preceding small control burst, corroborating the premature-fallback
explanation. The bridge must retain its confirmed-TX and credit checks;
client startup synchronization needs attention before another real-client
TX attempt.

The scoped capture completed with 79,057 packets and zero capture drops.
COM52 and the capture were closed; SDRoxide remained connected in RX at the
operator-selected 14,070,000 Hz. Real SDRoxide TX and analog playback remain
unvalidated despite the earlier passing controlled-probe tests.

#### SDRoxide startup fix and monitored retest

The local SDRoxide client now recognizes `device:DigiBridge`, waits for
chrono credit instead of using its 150 ms self-paced fallback, and coalesces
duplicate mode requests. Missing initial credit for two seconds requests RX
and closes the connection. Other servers retain their previous behavior.
Five audio-only tests, twelve loopback tests and two multi-receiver tests
passed. The desktop was rebuilt with `sdroxide-local.code-workspace`:
GNU target, both MSYS PATH directories, and
`CARGO_PROFILE_DEV_STRIP=debuginfo`. The normal workspace Run task launches
the rebuilt application; bridge firmware and credit safeguards were unchanged.

The December 4 monitored retest recorded two short TX windows with actual
CAT `TX;`, subsequent TQ confirmation, credited network audio, eight-block
prebuffering, USB write acceptance, CAT `RX;` and RX resumption. Accepted PCM
bytes were 503,040 and 357,120, entirely network audio, with zero startup or
stream underruns and zero buffered waits. First USB acceptance was reported
at 124 and 97 ms after priming began. The user confirmed physical K3 keying,
RX audio/waterfall returning, and good short-term RX with 36 FT8 decodes in
one busy 15-second period.

The FT8 warning at 22:59:30 UTC reporting a period 2.4 seconds short overlaps
the first monitored TX: CAT TX was sent at 22:59:27.863 and RX resumed at
22:59:30.702. RX was intentionally muted during that interval. This supports
half-duplex interruption, rather than proving an unrelated receive loss.
Earlier empty-period warnings lack radio identifiers and the application
also had multiple FT8 engines configured with `No radio`; those warnings
cannot be attributed to DigiBridge from the supplied logs alone. Speaker
catch-up messages describe a separate output backlog, not proof of missing
samples at the decoder.

A later third TX request in the same observation did fail at startup:
CAT TX at 23:01:45.982, TQ ON at 23:01:46.106, then the 500 ms missing-audio
watchdog requested RX at 23:01:46.147 before any accepted TX audio. The
capture shows a control burst at 23:01:45.559 and the next client data at
23:01:46.140. The tested firmware's watchdog counted from the network PTT request,
including CAT queue/polling time; confirmation left almost no time for the
first credited audio packet. This remaining startup timing issue must be
resolved without relaxing confirmed-TX or credit validation. Two clean
short runs therefore do not establish reliable startup for every attempt.

The bounded header-only capture completed with 83,051 packets and zero
capture drops. Analysis covering the TX attempts found zero observed TCP
sequence holes in either direction, six overlapping PC-to-ESP range
candidates, and no zero-window advertisements. Both monitors completed and
COM52 was closed; the radio returned to RX. Sustained TX, waveform-tail
delivery and analog/RF quality remain unverified; USB acceptance alone does
not prove playback of the queued tail flushed at unkey.

The startup watchdog correction now separates two bounded phases: up to
2,000 ms from network PTT to confirmed TX, then 500 ms from confirmation to
the first accepted audio packet. Each accepted, credited packet refreshes
the audio deadline; repeated TQ ON replies do not. The timing state uses the
existing TX credit lock and is cancelled at unkey; stale-epoch packets cannot
refresh a new request's timer. The existing 1,500 ms CAT confirmation deadline
from actual `TX;` submission, confirmed-TX gate, chrono credit, prebuffer and
queue sizes remain unchanged. Startup and audio expiry both explicitly log
the failure and request RX.

Focused host tests reproduce confirmation 546 ms after PTT and first audio
at 580 ms, verify the full 500 ms audio deadline, and cover absent confirmation,
repeated TQ replies, cancellation and an already-transmitting radio. TX and
control-only builds passed; the new TX image is 901,120 bytes / `0xdc000`,
with 14% factory partition free. The app-only image was flashed at `0x10000`
and its hash verified, leaving the bootloader and partition table unchanged.
After local Wi-Fi provisioning and SDRoxide reconnection, the user's
approximately ten-second TUNE stayed keyed until explicitly stopped and RX
returned. UART recorded CAT TX-to-RX of 9.523 seconds, TQ confirmation before
accepted audio, eight-block prebuffering, first USB acceptance at 98 ms after
priming, and 1,781,760 accepted PCM bytes, entirely network audio. Startup and
stream underruns and buffered waits were all zero. RX capture/sending resumed
with zero reported drops/timeouts. This is one successful real-client retest
plus the exact delayed-confirmation host regression, not a sustained TX or
analog waveform-tail qualification.

The post-fix scoped header capture completed with 85,470 packets and zero
capture drops. Both TCP directions had complete observed sequence coverage;
six PC-to-ESP overlapping range candidates and one ESP-to-PC zero-window
advertisement were observed without a reported TX underrun. Both monitors
completed and COM52 was closed. No additional TX runs were automated.

#### Independent TCI baseline before drain changes

The published [TCI 2.1 specification](https://github.com/ExpertSDR3/TCI)
describes TX_CHRONO as an audio request, sent without waiting for a reply,
not a playback-completion acknowledgement. It also defines
`TX_STREAM_AUDIO_BUFFERING` (50-500 ms, default 50 ms). Any inference from
DigiBridge's bounded, USB-consumption-driven credit must remain specific to
this bridge; it must not be assumed for other TCI servers.

A passive observation of deskHPSDR and WSJT-X 3.2.0 Improved on this PC's
port 40004 captured an independently working approximately ten-second TUNE.
The server advertised `protocol:ExpertSDR3,2.0`, `device:SunSDR2QRP`,
48 kHz float32 and 50 ms TX buffering. There were 976 header-only chrono
requests and 976 TX replies, each declaring 1,024 values. Client PTT ON was
at 23:41:42.100 UTC; the final TX reply preceded client
`trx:0,false,tci` by about 0.6 ms at 23:41:52.512. The server's first RX
status followed about 274 ms later. The user confirmed keying until manual
stop and RX returning. Status timing alone does not prove analog tail
playback.

The WSJT-X replies carried 2,048 float-sized payload values despite declaring
1,024, and the header channels word cycled through eight values, including
zero. These legacy forms differ from SDRoxide's exact-sized stereo packets
and do not satisfy DigiBridge's current strict TX decoder; the observed
unkey spelling also differs from its accepted forms. This is separate
interoperability work, not justification to relax finite-sample, confirmed-TX
or credit validation. The diagnostic's whole-payload level estimates included
the undeclared trailer and are not valid waveform measurements; subsequent
diagnostics must use only the declared prefix. Only headers, timing and
aggregate levels were saved, not raw audio.

The unchanged SDRoxide client/server baseline suites passed twenty tests
(audio-only, loopback, multi-receiver and TX pacing). Its own server drains
queued audio after client unkey; DigiBridge intentionally flushes on unkey.
A self-loopback success can therefore conceal this tail-handling difference.
No SDRoxide drain behavior was changed during this comparison.

The follow-up A/B used SDRoxide as the client of the same deskHPSDR server,
with WSJT-X disconnected and a separate SDRoxide radio tab, leaving the
DigiBridge tab unchanged. The user reported approximately nine seconds of
TUNE, normal keying until manual stop, RX returning and no observed errors.
Client PTT was at 23:53:54.041 UTC and manual unkey at 23:54:02.249.
The server's first RX status followed about 492 ms later.

The trace recorded 762 chrono requests for 1,024 values / 512 stereo frames.
SDRoxide sent 761 matching replies plus six 4,096-value / 2,048-frame startup
packets from its existing self-paced fallback. The first large packet arrived
158 ms after PTT, the first chrono at 196 ms; three large packets preceded
that first chrono on the wire, and three followed before the client switched
to answering chronos. All TX messages had exact declared payload lengths and
two channels, unlike the observed legacy WSJT-X forms. Eleven TX packets
were entirely zero-padded; this is permitted by the protocol and is not an
analog-quality measurement. Decoding only the declared prefix gave a maximum
TX peak of approximately 0.355.

This verifies current control/chrono interoperability with an independent
working server, not that every SDRoxide TCI behavior is correct. In particular,
the fallback starts before this server's first chrono and deserves separate
review rather than being generalized from DigiBridge's requirements. No
application code changed for the A/B. Manual TUNE stop does not exercise
`TciSource::tx_drain`; automatic burst drain and analog tail playback still
need focused validation before claiming complete FT8 waveform delivery.

#### DigiBridge-specific completed-burst drain

The local SDRoxide client now has a bounded drain for the tested DigiBridge
profile only. It pins the final packet's cumulative frame count when the
producer ring empties, then keeps answering chrono requests with zero padding.
For this bridge, requested frames equal USB-accepted frames plus pending
frames, with pending bounded to 7,680. Observing cumulative requested frames
at least 7,680 beyond the final packet therefore establishes that the entire
packet reached USB buffering, rather than merely leaving the client ring or
entering the WebSocket write queue. An additional 80 ms allows the tested
64 ms USB ring and nine in-flight one-millisecond USB packets to settle.
This is not a generic TCI playback acknowledgement; changing the bridge's
buffer profile requires reviewing the corresponding client bounds.

Automatic completed bursts and the explicit `tx_check` example use this
two-second-bounded path. Short final packets are zero-padded, not stranded
behind the initial whole-buffer priming threshold. Missing credit progress,
premature unkey, connection loss and write/flush errors are surfaced as
failures rather than successful drains. Manual PTT/TUNE stop remains immediate;
other servers retain their original client drain and fallback behavior.
Bridge firmware, credit checks, buffer sizes and watchdogs were unchanged.

Seven audio-only tests plus twelve loopback, two multi-receiver and one TX
pacing test passed (22 total), and the updated probe and normal desktop built
with the authoritative workspace GNU/MSYS/strip settings. Focused tests cover
a 960-sample tail with a distinct final marker, withholding later credit
despite an empty ring, the 80 ms settling interval, missing progress and remote
unkey. The desktop's normal executable passed its launch check.

One approved RF-inhibited three-second probe exercised the new API directly.
It wrote exactly 144,000 mono samples, completed drain with target 144,000
stereo frames, then requested RX; the client reported 3.44 seconds from
generation start to its RX request. UART recorded confirmed CAT TX before accepted audio, eight-block
prebuffering, 602,880 accepted PCM bytes entirely from the network (the
576,000-byte tone plus subsequent zero padding), zero startup/stream underruns,
zero buffered waits and RX resumption. The current VFO was 14,074,000 Hz and
was preserved; DATA A was selected as before.

The scoped header-only trace captured 2,468 packets with zero capture drops
and complete observed TCP sequence coverage in both directions. One overlapping
PC-to-ESP range was observed; the sole zero-window header was a connection-end
RST/ACK, not a flow-control pause. Both monitors completed and COM52 closed.
The user restarted the rebuilt desktop using the workspace Run task and
confirmed DigiBridge RX audio/waterfall with no reported issues. No further
tones were automated. Full FT8 automatic-burst and analog waveform-tail
measurement remain unverified despite the passing software/USB acceptance test.

#### Independent K3 receive check: short tone dropouts remain

The next check used one operator-controlled, approximately five-second
SDRoxide TUNE at an operator-set 0.1 W into a dummy load. A second K3,
receive-only in DATA A without an HF antenna, received the nearby signal.
Its separate PC DigiRig input, `K3-VHF USB Audio In (3- USB Audio Device)`,
was recorded at 48 kHz, mono, signed 16-bit using WASAPI. Only that named
input was opened; COM1 was not opened or used for control. The operator
heard gaps/distortion and confirmed normal unkey and DigiBridge RX return.

The recording corroborates brief deep amplitude dropouts: in a 4.5-second
steady-tone region, twelve groups of one-millisecond RMS bins fell below
half the median tone RMS. Groups were two to four milliseconds long,
totaling 35 bins / 35 ms. Median RMS was approximately 409 PCM counts,
with the lowest bin approximately 5.7, near the preceding noise floor.
The recording contained 8,640,000 samples / 180 seconds, no reported
PortAudio input overflows and no clipped samples (whole-recording peak
805 / 32,768). These are receiver-path measurements, not proof of where
the dropouts originated; the transmitting USB DAC was not captured directly.

Meanwhile the bridge reported 898,560 PCM bytes accepted entirely from
the network, zero startup/stream queue underruns and zero buffered waits.
CAT TX-to-RX command time was 4.979 seconds, and TQ OFF was observed.
Thus passing those counters is not sufficient evidence of uninterrupted
analog/RF audio. The scoped header-only capture contained 84,978 packets
with zero capture drops. During the TX window, both directions had complete
observed TCP sequence coverage and no zero-window headers; seven overlapping
PC-to-ESP range candidates were observed. This does not establish that the
audio payloads were nonzero or that every USB isochronous packet played.

The client can zero-pad a short producer ring while sending a valid credited
packet, and the USB driver's `TX_DONE` notification does not establish
playback completion. The next diagnostic must distinguish such client
padding from USB output/receive-path interruptions, rather than treating
either implementation as proven correct. All three observers completed,
COM52 closed, and the desktop was connected again after a post-TX reconnect.
No firmware or application code changed, and no extra transmissions were
started. Manual TUNE stop does not exercise the new completed-burst drain;
a full automatic FT8 burst and its analog tail still need qualification.

#### Input headroom and receive-monitor setup

The operator subsequently distinguished a clean K3-VHF speaker from crackling
on its SDRoxide receive tab. The original PC recording's maximum was
-32.2 dBFS with no full-scale samples: it did not show digital clipping.
Windows input properties were checked: level 2, AGC disabled, 48 kHz mono.
Low recorded levels alone cannot exclude analog overload before attenuation.

The operator reduced K3-VHF's analog LIN OUT setting from 6 to 3 while leaving
Windows level at 2. Another manual TUNE was requested for five seconds, but
UART measured 12.136 seconds between CAT TX and RX commands. The recording's
steady-tone RMS was approximately 3.3 dB lower, not an assumed 6 dB reduction.
It still contained short deep dips, plus approximately 39 ms and 20 ms
low-level intervals. Peak was 598 / 32,768 (-34.8 dBFS), with no clipping
or reported PortAudio overflow. Lowering the line output did not remove the
interruptions in this observation.

This longer run also reported three actual bridge stream underruns:
2,280,960 PCM bytes accepted, of which 2,269,440 were network audio.
The remaining 11,520 bytes were three 20 ms fallback-silence blocks.
The capture contained 85,789 packets with zero drops and complete observed
TX-window sequence coverage. Two live zero-window headers reopened within
2.6 ms; they must not be confused with the earlier connection-end RST/ACK,
nor assumed to explain the longer delivery gaps by themselves.

The subjective comparison was not controlled: Windows Listen was enabled,
its sound was too quiet, and the VHF K3 tab was not being monitored.
Further TX was paused until that tab's audio worked. Its configured input
was verified as K3-VHF USB Audio In in Demod audio mode, with Main Speakers
output, open squelch and receive mute off. The existing per-radio receive
audio gain was set to +20 dB and saved; the operator subsequently confirmed
audible receive audio. This gain is speaker-only, leaving input headroom,
decoder samples, recordings and TX audio unchanged. The application source
and bridge firmware were not changed. All test observers completed and
COM52 closed. A separately approved, automatically bounded tone probe is
described below; complete FT8/analog-tail qualification remains pending.

#### Automatic three-second RF probe: dropouts reproduced

After the receiver monitor worked, the operator approved exactly one
automatic three-second probe at 0.1 W into the dummy load. The HF K3 GUI
source was disconnected so `tx_check` was the sole DigiBridge TCI client.
The receive-only K3-VHF remained monitored through its speaker and SDRoxide,
with Windows input level 2, AGC off and Windows Listen off. The checklist
listed LIN OUT 3, but the operator later clarified that the physical
K3-VHF LIN OUT had been 20 for the recent tests; it must not be confused
with SDRoxide's separate +20 dB speaker trim. The probe preserved the reported 14,074,000 Hz VFO
and DATA A; it did not set frequency or power.

The example reported 144,000 mono samples / 3.00 seconds of half-scale
1 kHz tone, drain completion at target 144,000 stereo frames, and an RX
request 3.30 seconds after generation started. UART CAT TX-to-RX log time
was 3.318 seconds, not a measured physical keying interval. The operator
confirmed normal unkey, and UART later reported TQ OFF. The bridge accepted
602,880 PCM bytes, entirely from the network, with zero startup/stream
queue underruns and zero buffered waits.

Nevertheless, the operator heard crackles/gaps on both the physical K3-VHF
speaker and its SDRoxide tab. The independent 90-second recording contained
4,320,000 mono 16-bit samples at 48 kHz, no reported PortAudio overflows
and no clipped samples. Whole-recording peak was 2,849 / 32,768 (-21.2 dBFS).
In recording seconds 52.150 through 54.950, median one-millisecond RMS was
1,641.3 PCM counts. Four deep-dip groups lasted two, three, two and two
one-millisecond bins, totaling nine bins below half that median; minimum
RMS was 20.7. The stronger tone and shorter test limit comparison with
the preceding GUI TUNE measurements.

The scoped trace captured 2,431 header-only packets with zero capture drops,
complete observed TX-window sequence coverage in both directions and no
overlapping-range candidates. One live ESP ACK zero-window header during
startup reopened after 8.534 ms; a separate client closing RST/ACK also had
window zero. Neither complete byte coverage nor these queue counters proves
continuous USB playback or a nonzero audio payload.

Reproduction without the GUI TUNE producer, and on the physical receiver
speaker, means a defect confined to that producer or SDRoxide speaker
playback cannot alone explain the observations. Common client transport,
bridge USB output and RF/receiver effects remain unseparated. The next
diagnostic should measure padding across every TX packet and USB
isochronous packet/submission failures rather than change buffers
speculatively. All observers completed and COM52 closed. This one-time
authorization was consumed; no further probe or full FT8 burst was started.
No firmware or application source changed.

#### Targeted TX padding and USB diagnostics

The next diagnostic build leaves audio samples, packet sizes, buffering,
credit/drain rules and transfer recovery behavior unchanged. The local
SDRoxide client counts padding in every successfully written TX packet
and reports separate startup, streaming and completed-burst drain totals
at unkey. `RUST_LOG=sdroxide_tci=trace` additionally logs each packet's
source/padding frame counts and elapsed microseconds. Drain classification
continues through the interval between drain completion and the RX request,
so trailing requested silence is not mislabeled as a streaming shortage.
Source zeros are not counted as inserted padding.

The USB host implementation can mark an entire isochronous transfer
`COMPLETED` while individual packets are `SKIPPED` or `ERROR`. The TCI TX
build now inspects individual packet statuses and completed-packet byte
counts before resubmission. It also counts failed transfers/submissions,
USB-ring starvation and short ring pops. Active-stream anomalies are logged
for the first ten events and then every hundred; suspend reports cumulative
counts, reset at the next resume. Normal teardown cancellations are excluded.
These are observed host completions, not proof of analog DAC playback.

Because managed components are ignored and may be regenerated, the checked
instrumentation in `diagnostics/usb/uac_tx_diagnostics.cmake` generates a build-local
copy of the current UAC source. It does not edit the component-manager cache
or discard existing local driver changes. Missing or nonunique source anchors
fail configuration explicitly. Only TCI TX builds use the instrumented copy.
Per-packet client tracing remains opt-in to limit measurement-induced stalls.

The diagnostic TX firmware built successfully (901,936-byte application),
and its ELF contains the USB anomaly, submission-error and summary logs.
The rebuilt probe and all 22 targeted TCI tests passed. A loopback-only
mock check matched every one of 19 packet traces to received wire padding,
preserved 24,000 source frames, and separated 12,480 drain-padding frames
from zero streaming padding. No radio connection or RF transmission was
used for that check.

The operator then approved app-only installation with TX physically inhibited.
901,936 bytes were flashed at `0x10000` and the flash hash verified;
bootloader and partition table were unchanged. After local Wi-Fi provisioning,
a receive-only health check received 150 valid 48 kHz stereo float32 packets /
144,000 frames with nonzero audio and initial RX status. It sent no TX,
frequency, mode or power commands. Passive UART separately confirmed CAT
replies and continuing USB capture with zero reported capture timeouts, then
closed COM52. The desktop still runs its previous executable; the standalone
probe contains the new client diagnostics. RF correlation remains pending,
and no new RF transmission was authorized or run at that stage.

#### Instrumented RF probe: no padding or reported USB failures

The operator separately approved one three-second RF probe at 0.1 W into
the dummy load. It preserved the reported 14,074,000 Hz VFO / DATA A and
was the only DigiBridge TCI client. All 81 packet traces were checked:
75 packets contained all 144,000 source frames with no inserted padding;
the remaining six contained 11,520 frames of drain-only silence.
Startup and streaming padding were both zero. Drain completed at target
144,000 frames; the client requested RX after 3.36 seconds. UART CAT
TX-to-RX log time was 3.340 seconds, not physical PTT timing, and the
operator confirmed normal unkey. TQ OFF was subsequently observed.

The bridge accepted 602,880 PCM bytes entirely from the network, with zero
startup/stream queue underruns and buffered waits. The USB diagnostic
summary recorded 1,023 completed transfers and zero failed transfers,
skipped/bad/short packets, submission errors, ring starvation or short pops.
Those counters do not measure gaps between USB transfers or establish
continuous DAC output, but this run supplies no evidence of the specific
packet-status or padding failures being counted.

The independent recording still corroborated short dips. In recording
seconds 19.900 through 22.750, median one-millisecond RMS was 1,781.0 PCM
counts and minimum RMS 18.2. Eight deep-dip groups lasted three or four
one-millisecond bins, totaling 28 bins below half the median. The 90-second
recording had 4,320,000 mono 16-bit samples at 48 kHz, zero reported
PortAudio overflows and no clipped samples; whole-recording peak was
3,039 / 32,768 (-20.7 dBFS). It also includes later operator activity;
only the identified three-second probe region was used for dip analysis.
The scoped capture contained 2,417 headers with zero capture drops,
complete observed TX-window sequence coverage, one PC overlapping-range
candidate and no live TX-window zero-window headers.

The operator heard crackles on the physical K3-VHF speaker. The probe was
too short to adjust SDRoxide volume, so that listening result is unassessed,
not clean or failed. Separately, the operator used K3-HF front-panel TUNE
in DATA A at 14.075 MHz / 0.1 W, producing approximately 1 kHz at the
K3-VHF receiver without using DigiRig TX audio. Both the receiver speaker
and SDRoxide were clean in that comparison. This points the next
investigation toward the TX-audio-specific segment, including DigiRig DAC
output, USB scheduling continuity and K3 LINE IN/ALC, rather than proving
either firmware or radio at fault.

The operator clarified that physical K3-VHF LIN OUT had been 20 for the
last several tests; setting 3 did not provide usable SDRoxide audio.
Recent checklists specifying 3 therefore do not establish the actual
setting. Keep physical LIN OUT distinct from SDRoxide's +20 dB speaker trim;
the measured recordings showed no digital clipping. No levels were changed
by this probe. All three observers completed and COM52 closed. The single
automatic-probe approval was consumed; additional carrier tests above were
operator-performed, not initiated by the assistant. No additional automatic
probe or full FT8 burst was run, and no source/firmware changed during this
observation.

#### Longer listening checks and current line-output settings

The operator reports K3-HF LIN OUT = 10 and K3-VHF LIN OUT = 20.
These are receive-side analog line-output settings, not the K3-HF transmit
LINE IN gain or SDRoxide's separate +20 dB receive speaker trim.

The test transmitter and dummy load are each rated 100 W, with transmitter
power set locally to 0.1 W. The operator requests five-to-ten-second listening
runs to allow volume adjustment and subjective comparison. Three-second
probes were too short for that purpose; their duration was not a thermal
limit for this setup.

The standalone `tx_check` example now accepts 0.5 through 10 seconds.
Its default remains three seconds; specify `10` explicitly for a ten-second
run. Reported VFO/power preservation, `--yes`, band checks, completed-burst
drain and automatic RX request remain unchanged. Test duration remains
bounded for repeatable observations, not because 0.1 W requires cooling
between runs. Each run should start with the receiver monitor ready and the
operator's intended live dial/mode; no historical frequency is restored
automatically.

One requested ten-second run was then performed after the operator confirmed
readiness. It preserved 14,074,000 Hz / DATA A and the operator-set power.
All 256 packet traces were checked: 250 full source packets contained
480,000 frames / 10.00 seconds, followed by six drain-only silent packets
containing 11,520 frames. Startup and streaming padding were zero. Drain
completed at target 480,000 frames; the client requested RX after 10.76
seconds including startup/drain. UART CAT TX-to-RX log time was 10.408
seconds, not physical PTT timing, and the operator confirmed normal unkey.

The longer duration was enough for the operator to move between the prompt,
SDRoxide volume control and physical receiver volume. Both speakers had
the same crackle; "much better" referred to the listening opportunity,
not disappearance of the defect. The recording corroborated 18 deep-dip
groups of two to four one-millisecond bins in seconds 21.000 through
30.500, totaling 45 bins below half the median RMS of 1,581.1 PCM counts.
Minimum RMS was 17.3. The 90-second recording had 4,320,000 samples /
48 kHz mono PCM16, no reported PortAudio overflow or clipped samples,
and peak 2,877 / 32,768 (-21.1 dBFS).

The bridge accepted 1,954,560 PCM bytes entirely from the network, with
zero startup/stream queue underruns and buffered waits. USB diagnostics
reported 3,369 completed transfers and zero failed/skipped/bad/short
packets, submission errors, ring starvation or short pops. The header-only
capture contained 6,162 packets with zero capture drops, complete observed
TX-window sequence coverage, one PC overlapping-range candidate and no
live TX-window zero-window headers. These remain acceptance/status
observations, not proof of uninterrupted USB scheduling or DAC output.
All observers completed and COM52 closed. Only this one ten-second run
was started; no additional run or full FT8 burst followed.

#### Independent HL2 receiver comparison: capture preparation

The operator corrected the transmit-input settings: K3-HF LINE IN = 17;
K3-VHF LINE IN = 47. The latter is transmit-side gain on the receive-only
radio, not its receive audio level, and was not changed.

Hermes Lite 2 was selected in SDRoxide as an independent RF receiver,
at a displayed 14.074 MHz VFO in USB with 384 ksample/s input. The operator's
short I/Q test produced a finalized stereo IEEE float32 WAV with
9,107,280 data bytes at 384,000 frames/s. Its filename records a 14.000 MHz
raw RF center, distinct from the displayed VFO. A transmitted USB tone at
14.075 MHz is therefore near a 75 kHz offset in this raw capture, not the
1 kHz offset heard after demodulation. The inspected sample prefix was finite
and nonzero; that check is not a continuity qualification.

Use HL2's lossless I/Q WAV for the independent comparison and the existing
K3-VHF PCM WAV observer for receiver audio. Start both before the tone;
their manual start times need not coincide, since tone onset can align the
recordings afterward. Keep source rate, RF gain and tuning fixed. FFT size,
waterfall averaging, speed, palette limits and interpolation are display
choices, not changes to the raw I/Q samples. A 4,096-point FFT is adequate
for a spectrum overview; interpolated columns are not extra measured
resolution. Use no temporal averaging and enough waterfall history for a
whole ten-second burst when taking screenshots. Raw I/Q analysis, rather
than a screenshot, is needed to compare millisecond dips.

Both K3s have P3 panadapters in their CAT paths. The operator reports COM1
for K3-VHF and that the former HF COM2 connection is now represented by
the DigiBridge connection on COM52. Do not open competing serial clients.
P3 Utility is not required: the official P3 Programmer's Reference A7
documents `#BMP;` as returning 131,638 binary BMP bytes followed by a
little-endian modulo-65,536 checksum, with no command prefix or terminating
semicolon. P3 capture over any proposed path requires exclusive access and
verified raw byte forwarding; TCI control and bridge console logging alone
do not establish that forwarding. No P3 command or further RF tone was
issued during this preparation.

#### First HL2 comparison attempt: exclude wrong transmit-input mode

The Windows hotspot had timed out. The operator restored it, and a
receive-only check located DigiBridge at its new DHCP address,
192.168.137.80:50001, rather than the previous 192.168.137.213:50001.
HL2 RF gain was operator-adjusted to 25 dB. The operator manually started
I/Q recording after the automated REC popup could not reliably be operated.

One ten-second tone was sent. The client wrote 480,000 source frames,
reported zero startup/streaming padding and 11,520 drain-padding frames,
completed the drain and requested RX after 10.78 seconds. The operator
confirmed normal unkey and that I/Q recording was stopped and saved.
All passive observers completed and COM52 was released.

The client explicitly logged `Mode(Usb)` for this attempt. The operator
heard a suppressed howling/warbling sound and could not assess the intended
tone or adjust listening controls in time. They subsequently confirmed
K3-HF had been in USB and changed it to transmit data. A receive-only TCI
check then reported `modulation:0,digu` and `trx:0,false`. The wrong input
mode may explain the unexpected sound; this run is not a valid comparison
of the previously observed DATA A TX dropouts. It must not be counted as
either a clean or a failing DATA A test.

The preserved I/Q file contains 29,664,054 frames / 77.250141 seconds at
384 ksample/s, with a recorded raw center of 14,021,744 Hz. The independent
K3-VHF WAV contains 2,880,000 frames / 60 seconds at 48 kHz, zero reported
input overflows and peak 215 / 32,768. Header capture recorded 6,148 packets
with zero capture drops. These describe the excluded attempt, not evidence
that the TX fault has been resolved.

Before a repeat, verify DATA A and the intended LINE IN path, not merely
the VFO and band. Prepare listening controls before keying; preserved
recordings can also be replayed afterward without another transmission.

#### Corrected DATA A comparison: matching dips in independent raw RF

The operator verified DATA A / LINE IN and started a fresh HL2 I/Q recording.
A receive-only preflight required DigiBridge, DIGU, 14.074 MHz and RX before
the single approved ten-second tone. The client then logged `Mode(Digu)`,
wrote exactly 480,000 source frames, completed the drain and requested RX
after 10.50 seconds. Its 257 packet traces were checked independently:
250 full source packets, seven drain-only packets / 13,440 padding frames,
and zero startup/streaming padding. The operator reported significant crackle,
visible on the waterfall, and confirmed normal unkey and saved I/Q recording.

The independent HL2 WAV is finalized float32 I/Q at 384 ksample/s:
31,939,110 frames / 83.174766 seconds, raw center 14,021,744 Hz. The carrier
was found at exactly the expected +53,256 Hz offset, corresponding to
14.075 MHz RF. Every recorded component checked finite; component peak
was 0.110581 and there were no completely zero one-millisecond I/Q bins.
These checks do not certify the absence of individual lost HL2 samples.

The K3-VHF PCM recording contains 2,880,000 frames / 60 seconds, with zero
reported input overflows. Peak was 2,939 / 32,768 (-20.95 dBFS); central
tone median one-millisecond RMS was 1,742.2 and minimum 19.5.
Tone onsets were located independently, then aligned with a one-millisecond
adjustment. In the central nine-second comparison window, both raw RF
carrier amplitude and K3-VHF audio had **16 matching deep-dip groups**,
with every group boundary agreeing within one millisecond. The groups
occupied 54 low one-ms RF bins and 55 audio bins, each classified below
half its own steady median; these bin counts are not calibrated physical
dropout durations.

A separate phase-independent check of full-band I/Q RMS also found the
same 16 groups within one millisecond. Minimum wideband RF RMS was 0.003556
against a 0.077984 median (4.56% of median). Thus the coherent carrier
measurement is not merely cancelling across a phase jump while RF power
stays constant. Aligned carrier/audio correlation was 0.764; wideband
RF-power/audio correlation was 0.737.

Bridge output accepted 1,958,400 network PCM bytes with zero reported queue
underruns or buffered waits. USB reported 3,376 completed transfers and
zero failed/skipped/bad/short packets, submission errors, starvation or
short pops. Header capture recorded 6,049 packets with zero capture drops;
TX-window observed sequence coverage had no holes in either direction.
There were 13 PC overlapping-range candidates and no live TX zero-window
headers. Complete observed coverage is not proof of timely delivery.

The correlated dips are already present in independently received RF,
not just the SDRoxide speaker output or the K3-VHF-only audio path.
This localizes the issue to the transmitter chain but does not distinguish
USB scheduling, DigiRig DAC/analog output, K3 LINE IN/ALC or other TX effects.
Successful USB packet counters do not measure gaps between successful
transfers; USB OUT submission/completion cadence is the next useful
non-behavioral diagnostic. No speculative buffering or gain fix was applied.

An original-level 10.5-second K3-VHF excerpt was saved and verified for
replay without more RF. All observers completed, COM52 was released, and
no further tone was sent after this corrected run.

#### USB OUT cadence and clocking diagnostic

The next diagnostic application builds successfully at 905,216 bytes;
four focused host tests pass with C11 and `-Wall -Wextra -Werror`.
It retains the same audio data, packet sizing, queues, credit/drain rules
and transfer recovery. The checked build-local UAC instrumentation now
records successful-completion intervals, successful-submission intervals,
callback-to-resubmit delays and time spent inside the submission API.
Refill submissions are distinguished from immediate callback resubmissions.
Per-stream state resets at resume; observations crossing a resume are
excluded, and concurrent submit observations arriving out of timestamp
order are counted explicitly.

With this Full-Speed one-ms / three-packet profile, an interval strictly
greater than 4,000 us is recorded, as is a resubmit delay or submission
call strictly greater than 1,000 us. Maxima and all threshold counters
continue after the first 32 detailed events fill the fixed-capacity store;
the summary reports omitted events. Event kinds are 0 = completion gap,
1 = submission gap, 2 = callback-to-resubmit delay, 3 = submission API time.
Event `at_us` is relative to the logged resume `start_us`; submission
events include the calculated ring bytes remaining after the measured pop.
New timing events are printed only after endpoint halt/flush, not during
active audio, to avoid UART logging creating the gaps being investigated.

Clock drift or missing feedback remains a hypothesis. The current UAC
driver keeps the first endpoint and ignores additional endpoints, including
explicit feedback; it does not implement feedback consumption. The new
enumeration log reports every endpoint's synchronization and usage bits,
interval, and optional refresh/synchronization address, before that filter.
Synchronization values are 0 = none, 1 = asynchronous, 2 = adaptive,
3 = synchronous. Adaptive OUT need not declare an explicit feedback
endpoint; asynchronous OUT warrants checking its feedback mechanism.
At this build stage the actual DigiRig OUT mode had not yet been established
from these logs; the later TX TEST bench below establishes adaptive OUT.
The post-stream profile also reports selected sample rate, fractional packet
remainder, transfer geometry and whether the frequency request succeeded.

These are software observations, not USB bus-frame or DAC-clock measurements.
Callbacks may be delayed or batched while queued URBs keep the bus supplied.
A rate inferred from completions is not a direct measurement of the DAC
clock. Correlate retained timing events with the independent RF dips before
changing buffering, feedback handling or sample rate. At the build stage,
installation and hardware validation were pending; no RF was used.

The operator then approved app-only installation with TX physically inhibited.
905,216 bytes were flashed at `0x10000`, and esptool verified the written
hash; bootloader and partition table were unchanged. Application SHA-256:
`d7ecb6cdcc04abc24d78a6d2131133e29bfbe309d8c23df3842de746848325fd`.
After local Wi-Fi provisioning, the operator reported the new DHCP address
192.168.137.21:50001. A receive-only health check verified initial RX,
150 correctly framed stereo float32 packets / 144,000 frames at 48 kHz,
finite nonzero samples and peak 0.022491. It sent no TX, frequency, mode
or power commands. Passive UART separately confirmed CAT replies and
continuing USB capture with zero timeouts; heap was 90,148 bytes with a
45,056-byte largest block. COM52 was closed afterward.

The boot endpoint lines were not captured, so this receive-only check did not
establish the actual DigiRig OUT synchronization mode. An explicitly approved
TX run was still needed for the post-stream clock profile and cadence events.
No RF test or buffer/clock-rate/feedback policy change accompanied this
installation. Keep the physical TX inhibit until that test is coordinated.

#### Timing-run RF result and post-TX diagnostic stack repair

The next approved ten-second DATA A / LINE IN RF comparison used the same
0.1 W dummy-load setup. Its raw HL2 recording was
`SDRoxide_20261205_070809Z_14021744Hz_384000sps_IQ.wav`:
24,139,332 frames / 62.862844 seconds. The central nine seconds contained
29 matching deep-dip groups in RF carrier magnitude, full-band I/Q RMS and
independent K3-VHF audio, with group boundaries within one millisecond.
RF carrier/audio correlation was 0.7819; wideband RF/audio was 0.7656.
The RF capture contained no nonfinite components or completely zero
one-ms I/Q bins; the audio observer completed with zero overflows.
The client wrote 480,000 source frames, with zero startup/streaming padding
and 11,520 drain-padding frames, then requested RX after 10.81 seconds.

This is valid RF/audio evidence, but the USB timing portion failed. After
3,356 completed USB transfers with zero reported failures/starvation,
`audio_output` overflowed its stack while entering the new post-TX report.
The timing and clock-profile lines were not printed. Separately, the UART
observer's CP1252 stdout failed on panic bytes, obscuring subsequent boot
output. Neither failure establishes clock drift or missing feedback.

The added complete timing snapshot made the compiled suspend function's
stack frame 1,376 bytes. Its caller already has a 3,840-byte local silence
buffer on a 6,144-byte task stack. The repair reads the stable timing state
through a pointer after READY, while the state mutex remains held and timing
writers exclude inactive interfaces. All suspend call paths were checked for
that mutex. Disassembly confirms a 160-byte suspend frame after repair,
without increasing the task stack or changing audio buffering/recovery.
The UART observer now uses UTF-8 stdout and escapes invalid incoming bytes;
a focused CP1252/invalid-byte reproducer passed.

The operator re-inhibited TX and approved another app-only installation.
The corrected 904,800-byte image was flashed at `0x10000`, with written hash
verified and bootloader/partition table unchanged. Application SHA-256:
`33f46346b461de0fd9c3eef1aaff8c5273eae32bacb4a3c1dcd0a89278c73e58`.
After local provisioning, 192.168.137.21:50001 remained the confirmed address.

#### Stack-safe TX TEST bench: adaptive OUT and measurable cadence gaps

The operator explicitly approved one ten-second USB-tone bench and verified
K3-HF TX TEST mode, DATA A / LINE IN, with no RF emitted. A receive-only
preflight confirmed DigiBridge, DIGU, 14.074 MHz and RX before starting.
The client wrote 480,000 source frames; startup/streaming padding remained
zero, drain padding was 11,520 frames, and RX was requested after 10.46 seconds.
The full deferred report printed, USB output suspended, and CAT reported
TX/pseudo-TX OFF. The operator confirmed RX and no RF. Continued UART
capture/CAT replies showed no reboot; the bounded observer closed COM52.

The measured OUT profile was `attr=0x09 sync=2 interval=1 rate=48000`,
four-byte stereo frames, 192-byte packets, zero fractional remainder,
three URBs of three packets each, and `freq_set=1`. This establishes
**adaptive OUT**, not asynchronous OUT: absent explicit feedback is not
itself a demonstrated fault.

The stream completed 3,356 transfers, with all failure, skipped, bad, short,
submission-error, starvation and short-pop counters zero. Bridge queue
underruns/waits were also zero; final accepted network audio was 1,946,880 bytes.
Timing maxima were:

* Completion gap: 11,906 us; 353 gaps above 4,000 us.
* Submission gap: 11,815 us; 426 gaps above 4,000 us.
* Callback-to-resubmit delay: 7,296 us; 118 delays above 1,000 us.
* Submission API duration: 5,477 us; 55 calls above 1,000 us.

The first/last completion span was 10.222494 seconds for 3,355 intervals,
versus 10.065 seconds at the nominal three-ms transfer cadence. This is
software-timestamp evidence, not a direct USB-frame/DAC-clock measurement.
The 32 retained events filled within 269,150 us of resume; 920 further
events were omitted, while maxima/counters continued. Retention of only
startup events limits later central-RF correlation. This no-RF bench cannot
establish which timing events correspond to RF dips.

#### K3-HF input level and CAT ALC measurement

For the RF timing run, the operator reported roughly eight to nine ALC bars
on the **K3-HF transmitter**, not the receive-only K3-VHF. The subsequent
TX TEST bench again showed about nine ALC bars at K3-HF LINE IN 17; the
operator wants at most five and confirms that input drive needs reducing.
No gain setting was changed by the assistant. K3-HF LIN OUT remains 10;
K3-VHF transmit LINE IN 47 is unrelated and must not be changed for this test.
Excessive ALC is a separate measured lead, not yet a proven dropout cause.

The operator chose local LINE IN adjustment rather than changing the tone.
During one further approved ten-second no-RF TX TEST bench, the unchanged
half-scale tone allowed K3-HF LINE IN to be reduced from 17 to **4**,
with the operator confirming **five ALC bars** and return to RX/no RF.
This is the current calibrated input setting; the earlier 17/9-bar readings
remain historical. K3-HF LIN OUT 10 and K3-VHF LINE IN 47 were unchanged.
The client again wrote 480,000 source frames with zero startup/streaming
padding and 11,520 drain-padding frames, then requested RX after 10.42 seconds.
The report/suspend path completed again without overflow: 3,369 USB transfers,
all USB failure/starvation counters zero, queue underruns/waits zero.
Completion/submission gap maxima were 10,361/11,941 us. COM52 closed normally.
A separately approved RF/IQ comparison at this fixed lower input is still
required to determine whether reducing ALC changes the RF dropouts.

The official [Elecraft programmer's reference G5](https://ftp.elecraft.com/K3S/Manuals%20Downloads/K3S%26K3%26KX3%26KX2%20Pgmrs%20Ref,%20G5.pdf)
documents `BG;` -> `BGnnx;` (`R`/`T`) on page 8. During TX the bargraph
represents RF power or ALC depending on the meter mode. Page 27 documents
`TM;`, `TM0;` for SWR/RF and `TM1;` for CMP/ALC; under TM1, BG reads ALC.
G5 specifies ALC values 00-07, so this API scale must not be silently treated
as the operator's physical nine-bar observation. `SM;` is the S-meter and
returns zero in TX, not ALC. Any temporary meter-mode change must first read
the current mode and restore it afterward.

No BG/TM commands or ALC polling have been implemented or issued. COM52 is
the bridge console, not verified raw CAT passthrough; measurement commands
must use the actual USB-host CAT transport or an exclusive verified radio
port. There is no remaining RF authorization after these completed runs.

#### Five-bar-ALC RF comparison: crackle and matched RF dips persist

The operator approved one ten-second RF tone, verified TX TEST OFF,
DATA A / LINE IN 4, 0.1 W into the dummy load, and started fresh HL2 I/Q.
Receiver gain settings and the half-scale tone were unchanged. Live preflight
confirmed DIGU, 14.074 MHz, RX, a growing I/Q file and active independent
K3-VHF audio/UART observers. Afterward the operator confirmed RX, stopped/saved
I/Q, and reported five ALC bars, LINE IN 4 and the same crackling.

The saved raw RF file,
`SDRoxide_20261205_073214Z_14021744Hz_384000sps_IQ.wav`, contains
24,900,876 stereo float32 frames / 64.846031 seconds at 384 ksps, centered
on 14,021,744 Hz. The carrier is at the expected +53,256 Hz (14.075 MHz RF).
All I/Q components were finite, component peak was 0.111978, and no complete
one-ms I/Q bins were zero. Independent K3-VHF PCM completed 60 seconds /
2,880,000 frames at 48 kHz with zero input overflows.

After independently finding onsets and applying a -1 ms alignment adjustment,
the central nine seconds contained **34 matching deep-dip groups / 119 low
one-ms bins** in RF carrier magnitude, full-band I/Q RMS and K3-VHF audio.
All group boundaries agreed exactly at this one-ms analysis resolution.
Carrier/audio correlation was 0.7560; wideband RF/audio was 0.7305.
Wideband RF RMS fell to 0.002830 versus median 0.064351 (4.40%).
K3-VHF audio RMS fell to 9.31 versus median 1,804.37; PCM peak was 2,762.
These are real independently received RF power dips, not merely coherent
phase cancellation or speaker-output artifacts.

Client source/padding totals remained 480,000 / zero startup / zero streaming /
11,520 drain frames in 256 packets; normal RX was requested after 10.62 seconds.
The stack-safe post-TX report completed and USB output suspended without a
panic. USB completed 3,356 transfers, with all failure, skipped, bad, short,
submission-error, starvation and short-pop counters zero. Bridge queue
underruns were zero, with **four buffered waits**, not zero waits; final
accepted network audio was 1,946,880 bytes. Both bounded observers closed.

Adaptive OUT was again confirmed (`attr=0x09 sync=2`, 48 kHz, 192-byte
packets, three URBs of three packets, frequency request successful).
Completion/submission gaps reached 9,967/10,095 us (271/302 threshold events);
resubmit/API delays reached 6,995/6,721 us (106/81 threshold events).
The first/last completion span was 10.210221 seconds versus 10.065 seconds
at nominal three-ms cadence for 3,355 intervals. These remain software
observations, not direct bus-frame or DAC-clock measurements.

Reducing the displayed ALC to five bars **did not eliminate the crackle or
RF dips**. This does not rule out every K3 input/ALC effect, but excessive
displayed ALC is not a sufficient explanation. Keep LINE IN 4 as the
calibrated baseline. The first 32 USB event records saturated by 409,029 us
of resume and omitted 728 further events; they do not cover the central RF
comparison. The next diagnostic needs timing retention across the whole
stream before claiming a temporal USB/RF association or changing buffering,
clock rate or feedback policy. This run consumed its RF authorization;
no further RF was sent.

#### Bounded timing windows for the complete ten-second test

The next diagnostic retains the original first 32 detailed events and adds
32 fixed half-second windows spanning the first **16 seconds after resume**.
Each window counts every threshold event of each of the four existing kinds
and retains that kind's worst event, including its original microsecond
timestamp, sequence and ring-byte metadata. Equal maxima keep the first
observed event. Dense startup events therefore cannot consume the slots
needed for later parts of a ten-second tone and its bounded drain.
This is worst-event retention per window, **not a complete event trace**.
An unmatched retained event cannot exclude other USB timing effects.

Events at exactly a window boundary belong to the later window. Events at
16 seconds or later increment an explicit out-of-range counter, with a
deferred warning; cumulative maxima/counters and legacy detail-drop counts
still continue. Window counts and retained events reset at each resume.
Window metadata and populated kind records are printed only after endpoint
halt/flush and READY, using the stable pointer under the existing state mutex.
Audio samples, queues, clock/feedback policy and recovery remain unchanged.

Six focused C11 tests pass with `-Wall -Wextra -Werror`, covering the existing
cadence/threshold/concurrent-submit behavior plus dense startup saturation,
late events beyond ten seconds, all four kinds, maximum replacement/ties,
half-second/16-second boundaries and resume reset. The target ABI probe
measures 5,760 bytes of timing state, including a 4,608-byte window array
(4,616 additional bytes per interface including its counters).
The compiled suspend frame remains **160 bytes**, not a copy of this state.

The application builds successfully at **905,552 bytes** (`0xdd150`), with
14% of the app partition free. SHA-256:
`21b6b8b3a41e5375509f4b3188e485e3424270a930d1d8bda4d658fc27e048f1`.
At this build stage it has not been installed or hardware-validated.
Installation needs explicit app-only flash approval, TX inhibited and COM52
released. A no-RF TX TEST bench should first verify the longer deferred
report, late-window coverage, heap health and normal suspend/RX before
another separately coordinated RF/IQ comparison. Keep K3-HF LINE IN 4.

The operator subsequently approved app-only installation with TX inhibited
and COM52 released. The 905,552-byte image was written at `0x10000` and its
written hash verified; bootloader/partition table were unchanged. Local
Wi-Fi provisioning restored the confirmed 192.168.137.21:50001 endpoint.
A receive-only check validated 150 stereo float32 packets / 144,000 frames
at 48 kHz, finite nonzero audio with peak 0.019775, and initial DIGU,
14.074 MHz, RX.

An explicitly approved ten-second TX TEST bench then exercised the new
report with no RF; the operator confirmed LINE IN 4, five ALC bars and RX.
It printed **84 populated kind records across 21 half-second windows**,
retaining an event at 10,228,489 us after resume, with zero out-of-range
events. Programmatic validation checked every timestamp's window, unique
window/kind records, and exact agreement of all per-kind window-count sums
and retained maxima with the cumulative report. The 793 omitted legacy
detail events therefore did not prevent later-window coverage.

The client wrote 480,000 source frames with zero startup/streaming padding
and 13,440 drain-padding frames in 257 packets; RX was requested after
10.59 seconds. USB completed 3,363 transfers with all failure/skipped/bad/
short/submission-error/starvation/short-pop counters zero. Bridge queue
underruns/waits were zero, with 1,950,720 accepted network bytes. The adaptive
48 kHz OUT profile remained unchanged. Completion/submission gap maxima
were 12,015/12,398 us (279/323 threshold events); resubmit/API maxima were
7,620/7,199 us (140/83 events).

The longer deferred report completed, output suspended normally, and continued
capture/CAT replies showed no panic or allocation failure. Post-bench heap
was 80,788 bytes with a 36,864-byte largest block. COM52 closed normally.
This validates installation and full-test window retention, not a USB/RF
causal association; no RF was sent during this installation or bench.

#### Full-window RF comparison: USB cadence tracks the RF outages

The operator approved one ten-second RF tone with DATA A / LINE IN 4,
five ALC bars, 0.1 W into the dummy load, TX TEST OFF and receiver gains
unchanged. Live RX/DIGU/14.074 MHz preflight and fresh I/Q/audio/UART observers
passed. Afterward the operator confirmed unkey and saved I/Q.
`SDRoxide_20261205_075130Z_14021744Hz_384000sps_IQ.wav` contains
18,850,482 stereo float32 frames / 49.089797 seconds at 384 ksps.
The expected +53,256 Hz carrier was present, all I/Q components were finite,
component peak was 0.113955, and no complete one-ms I/Q bins were zero.
The independent K3-VHF recording completed 60 seconds with zero overflows.

The central nine seconds contained **40 matching RF carrier, full-band RF
power and K3-VHF audio dip groups**. RF carrier and wideband power each had
139 low one-ms bins; audio had 118. Group boundaries agreed within one ms
after independent onset detection and a +1 ms receiver-alignment adjustment.
Carrier/audio correlation was 0.8016; wideband RF/audio was 0.7817.

The full window report validated 84 populated kind records across 21 windows
with zero out-of-range events. All per-kind count sums and retained maxima
agreed with cumulative diagnostics. USB completed 3,356 transfers; failure,
skipped, bad, short, submission-error, starvation and short-pop counters
were all zero. Queue underruns/waits were zero, with 1,946,880 accepted
network bytes. The client wrote 480,000 source frames with zero startup/
streaming padding and 11,520 drain-padding frames in 256 packets, then
requested RX after 10.48 seconds. The report/suspend path completed without
panic; both observers closed and post-run heap was 80,784 / largest 36,864.

Completion/submission gaps reached 10,066/10,497 us (284/309 threshold events);
resubmit/API delays reached 5,990/6,981 us (113/65 events). Adaptive OUT,
48 kHz, three URBs of three packets and successful frequency request remained
unchanged. The original first-32 detail store omitted 739 later events,
but the windows retained evidence throughout the test.

Using RF detected-onset and USB resume as separate time origins, with no
additional fitted offset or time scale, **14 of 18 selected completion-gap
starts and 16 of 18 selected submission-gap starts** matched RF dip starts
within one ms. Maximum matched start differences were 0.534 / 0.481 ms.
The matched completion pattern spanned 7.569116 seconds in USB timestamps
versus 7.569 seconds in RF, below the RF analysis's one-ms resolution.
Fixed +/-50, +/-100 and +/-250 ms shift controls produced zero or one
completion match and zero submission matches. This is a relative-pattern
association, not absolute clock/pipeline calibration or a direct bus trace.
Not every delayed callback corresponds to an RF outage, and worst-event
window retention does not describe every one of the 40 RF groups.

An independent duration check is stronger than onset alignment alone:

| Run at LINE IN 4 / five ALC bars | RF tone duration | Audio tone duration | Excess USB completion span over nominal three-ms cadence |
| --- | --- | --- | --- |
| Earlier five-bar-ALC comparison | 10.146 s | 10.147 s | 145.221 ms |
| Full-window comparison | 10.168 s | 10.168 s | 167.120 ms |

Both sources contained exactly **10.000 seconds of samples**. In the latest
full RF tone, carrier low bins totalled 168 ms and wideband-power low bins
167 ms: the RF tone's time expansion closely matches both its missing-power
time and the USB cadence excess. Reanalysis of the earlier capture found
146 ms of low RF bins and the same duration/cadence relationship. The latest
run's additional 22 ms of RF duration matches the 21.899 ms increase in USB
cadence excess, within the one-ms RF resolution.

This strongly implicates interruptions in the **USB OUT delivery/scheduling
path**, rather than excessive displayed ALC or merely late diagnostic logging.
It does not yet identify the responsible HCD, task scheduling or DAC-input
mechanism. Source inspection confirms that the UAC event task and audio
output task both run at priority 5, with UAC unpinned; TX_DONE notification
is a nonblocking atomic increment, not a blocking event-queue send.
The next investigation should isolate USB servicing/scheduling latency
without changing packet buffers, source level or feedback policy. No firmware
behavior was changed for this comparison, and its RF authorization is consumed.

#### Priority-only UAC servicing experiment

Source tracing confirms that the USB client task dequeues completed URBs
and calls the UAC completion/resubmission callbacks. The HCD advances filled
buffers in its interrupt handler, but if no filled isochronous buffer remains,
new work starts at current frame + 1 + `XFER_LIST_ISOC_MARGIN` (three frames).
At Full Speed that rearm path provides a plausible explanation for three-
to-four-ms RF gaps with all submitted packets still reported completed.
The branch has not been directly instrumented; this is a testable mechanism,
not a proven invocation trace. Do not remove its safety margin.

The configured RTOS tick is 100 Hz (10 ms). UAC, audio capture and audio output
tasks run at priority 5; the USB host event task is already priority 10 and
TCP/IP is priority 18. An approved isolated experiment therefore raises only
the **UAC background event task from 5 to 10**, leaving affinity unpinned,
audio task priorities, packet geometry, buffers, clock/feedback policy and
HCD safety margin unchanged.

`DIGIBRIDGE_UAC_PRIORITY_TEST` is an optional default-off diagnostic flag;
`diagnostics/config/sdkconfig.uac-priority-test` enables it. The normal build retains priority 5.
The post-suspend accepted-audio summary now includes `uac_priority` so the
selected setting can be confirmed from the actual run.

```bash
idf.py -B build-tci-uac-priority -D SDKCONFIG=build-tci-uac-priority/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/sdkconfig.otg;config/sdkconfig.tci-rx;config/sdkconfig.tci-tx;diagnostics/config/sdkconfig.uac-priority-test" build
```

Use a separate configuration/build directory. For this experiment the initial
configuration was seeded from the validated baseline before the new flag
existed; an effective configuration comparison verified that this flag
(`n` -> `y`) is the **only changed setting**. Both priority branches compiled:
normal application 905,696 bytes, experiment **905,712 bytes** (`0xdd1f0`).
The experimental suspend frame remains 160 bytes and 14% of the app
partition is free. Experimental application SHA-256:
`26a99e3ca7cf7d144641dbdfad45d73fd32e57691a7dd022066c427af69acfd9`.

The operator approved this experiment and app-only flashing with TX inhibited
and COM52 released, followed by one ten-second no-RF TX TEST bench.
At the build stage, installation and hardware validation were pending.
Keep LINE IN 4 / five ALC bars and obtain separate readiness/RF approval
before any later independent RF comparison.

The approved 905,712-byte experimental app was subsequently flashed at
`0x10000`, with written hash verified and bootloader/partition table unchanged.
After local provisioning, the endpoint remained 192.168.137.21:50001.
Receive-only health validated 150 stereo float32 packets / 144,000 frames
at 48 kHz, finite nonzero audio and peak 0.022797.

The approved no-RF TX TEST bench confirmed LINE IN 4 / five ALC bars and
actual `uac_priority=10`. It retained 80 populated window records with exact
per-kind counts and zero out-of-range events. USB completed 3,356 transfers,
with all failure/starvation counters zero; queue underruns/waits were zero.
The excess first/last completion span fell to **22.099 ms**. Completion/
submission maxima remained 9,207/10,171 us; resubmit/API maxima were
5,236/4,834 us. The full report/suspend path and continued RX/CAT operation
passed; heap was 80,816 / largest 36,864 and COM52 closed normally.
This suggested improvement but did not establish clean RF.

A separately approved ten-second RF comparison then used the same DATA A,
LINE IN 4, five ALC bars, source tone, power/load and receiver gains, with
TX TEST OFF. The operator confirmed unkey, saved I/Q and reported **less
crackling than before**. The raw recording,
`SDRoxide_20261205_083141Z_14021744Hz_384000sps_IQ.wav`, contains
18,165,546 stereo float32 frames / 47.306109 seconds at 384 ksps.
The expected +53,256 Hz carrier was present; all components were finite,
component peak was 0.086940 and no complete one-ms I/Q bins were zero.
Independent K3-VHF audio completed 60 seconds with zero input overflows.

| Matched comparison | UAC priority 5 | UAC priority 10 |
| --- | --- | --- |
| Central nine-second RF/audio dip groups | 40 | **7** |
| RF carrier low bins | 139 ms | **25 ms** |
| Wideband RF power low bins | 139 ms | **15 ms** |
| RF tone duration for 10.000 s of source | 10.168 s | **10.026 s** |
| Excess USB completion span | 167.120 ms | **25.283 ms** |

The seven residual groups matched RF carrier, wideband RF power and audio
within one ms after independent onset detection and a -1 ms receiver-alignment
adjustment. Audio had 22 low bins in the central interval. Full-tone duration
was 10.026 seconds in RF and 10.027 in audio; full-tone carrier/wideband/audio
low-bin totals were 28/17/27 ms. Carrier/audio correlation was 0.4624 and
wideband RF/audio 0.4264; fewer severe dips make correlation alone unsuitable
as a quality score.

The priority-10 RF run again confirmed the actual setting, 3,356 USB
completions, all USB failure/starvation counters zero, queue underruns/waits
zero and 1,946,880 accepted network bytes. The client retained 480,000 source
frames, zero startup/streaming padding and 11,520 drain-padding frames in
256 packets, requesting RX after 10.56 seconds. Window validation passed
82 populated records across 21 windows, with zero range overflow.
Completion/submission maxima were 9,235/9,273 us (191/246 events);
resubmit/API maxima were 5,225/3,671 us (130/60 events).
Report/suspend completed without panic or allocation failure; both observers
closed, with post-run heap 80,836 / largest 36,864.

Raising only UAC priority therefore reduced USB cadence excess by about
**85%** and reduced independently measured RF dip groups from 40 to 7.
This is a real but **partial improvement, not a resolved dropout fault**.
The sparse worst-event records did not give the earlier direct residual
gap-start matching pattern (zero completion / one submission match of
18 selected records); they cannot identify every remaining outage.
Keep the normal default at priority 5 and label the deployed priority-10
profile experimental. Next measure actual HCD rearm/interrupt-to-client
latency for the residual stalls rather than altering the safety margin,
buffer size or feedback policy without evidence. No RF authorization remains.

#### HCD rearm and callback-dispatch diagnostics

The next default-off experiment, `DIGIBRIDGE_USB_HCD_TIMING`, instruments
checked build-local copies of USB 1.6.1's HCD and host sources. It retains
priority 10 and the existing affinity, three-URB / three-packet geometry,
ring/queue sizes, clock policy and three-frame safety margin. The managed
component cache is not edited.

The selected audio OUT endpoint is identified by device address and endpoint
address. Normal `HCD_PIPE_EVENT_URB_DONE` observations attach a timestamp
and sequence to the private URB; the host observes that same URB immediately
before dispatching its transfer callback. This measures **ISR completion
observation to host dispatch**, not hardware completion/interrupt-entry
latency or the exact subsequent UAC callback-entry instant.

* Retain all actual empty-filled-buffer rearm invocations until a **64-record
  cap**, including the initial startup rearm. Each contains its resume-relative
  timestamp, last ISR-done/dispatch observations, completed/pending/done counts,
  current frame, computed schedule index and executing CPU core. `-1` means
  no previous observation; the initial rearm is not itself a dropout.
* Count ISR-done gaps strictly above URB duration plus one frame (4,000 us
  here), and dispatch delays strictly above one frame (1,000 us).
  Retain counts and worst event of each kind in **32 half-second windows**,
  with exact timestamps, same-URB sequence and core. Kind 0 is ISR-done gap;
  kind 1 is dispatch delay.
* Report dropped rearms, events beyond the 16-second window range and stale
  previous-epoch dispatches explicitly. A truncated/abandoned capture is not
  a complete event trace and must not be treated as a successful correlation.
* Use the existing HCD critical section for recording, without logging or
  allocation in the active ISR path. Freeze writers before deferred reporting;
  reserve ownership until printing finishes. Disconnect/interface release
  abandons the affected capture with a warning, without leaving ownership
  stuck or failing normal audio cleanup.

The private URB layout is shared consistently by all nine USB compile entries:
build-local copies of the private headers precede the originals, including
headers that include `usb_private.h` locally. The public transfer layout is
unchanged. The retained state occupies **4,960 bytes in internal DRAM**, plus
the added per-URB metadata. Target inspection caught the enlarged
`_buffer_done` being outlined into flash; the diagnostic version explicitly
places it in IRAM. Its final ELF placement, the endpoint-match helper and
timer accessor were verified in IRAM; suspend remains a **160-byte frame**.

Nine focused C11 timing tests passed, including delayed callbacks without
an additional rearm, stale epochs, strict thresholds/ties, startup/frame-wrap
metadata, saturated rearm retention, exact window boundaries and reset.
The normal priority-5 / diagnostic-off app still builds at 905,696 bytes.
The isolated priority-10 diagnostic app builds at **914,096 bytes**, with
13% app-partition space free, SHA-256:
`9ccabe8d407cc9358c1ca3e96aa4c96b588d1efe371f6d1f5d1c2325b402c0d3`.
The normalized configuration differs from the validated priority-10 profile
only in `CONFIG_DIGIBRIDGE_USB_HCD_TIMING=n -> y`.
The enabling overlay is `diagnostics/config/sdkconfig.hcd-timing`; the isolated build/config are
`build-tci-hcd-timing` / `sdkconfig.tci-hcd-timing.generated`. This configuration
was seeded before the new flag existed; defaults do not override a previously
configured `n`. At this build stage the diagnostic app is **not yet flashed
or hardware-validated**; no new RF authorization is implied.

The operator subsequently approved app-only flashing with RF inhibited and
COM52 released, followed by one ten-second no-RF TX TEST bench. The written
914,096-byte application hash was verified at `0x10000`; bootloader and
partition table were unchanged. Local Wi-Fi provisioning restored
192.168.137.21:50001. RX health passed 150 packets / 144,000 frames with finite
nonzero 48 kHz stereo float32 audio, peak 0.020538.

The completed bench confirmed RX/no RF, LINE IN 4 / five ALC bars and
`uac_priority=10`. It directly recorded **five rearms: one initial startup
rearm and four subsequent empty-filled-buffer rearms**. All four subsequent
records had zero pending URBs and two done URBs waiting to be handled.
There were only **four ISR-done gaps above 4 ms**, versus 204 above-threshold
UAC callback gaps and 344 ISR-to-dispatch delays above 1 ms. Thus callback
gaps must not all be counted as exhausted-pipeline events.

The HCD observed/dispatched 3,357 normal done events, with no stale dispatches;
the UAC active-only summary counted 3,356 completions. HCD capture extends
through endpoint suspension and can include a completion excluded by the
UAC SUSPENDING-state filter. ISR-done/dispatch maxima were 6,897/5,736 us.
All five rearm records and 24 populated HCD window records passed retention,
count-sum, maximum, sequence, timestamp/window and frame-index checks,
including `(frame + 4) % 64`; dropped/range-overflow counters were zero.
The excess completion span was **13.278 ms at HCD / 13.462 ms at UAC**.

USB failures/starvation and queue underruns/waits were zero. The client wrote
480,000 source frames and requested RX after 10.30 seconds. Both deferred
reports and normal suspend completed without panic or abandonment; UART
closed normally. Post-bench heap was 74,868 / largest block 31,744.
This validates the diagnostic path and directly confirms actual rearming,
but the new HCD records have **not yet been correlated with independent RF**.
The one no-RF authorization was consumed.

A separately approved RF comparison then used fresh
`SDRoxide_20261205_090804Z_14021744Hz_384000sps_IQ.wav`, unchanged DATA A /
LINE IN 4 / source / power/load / receiver gains and TX TEST OFF.
The operator confirmed unkey and saved I/Q, reporting "same as before".
The recording contains 22,907,934 stereo float32 frames / 59.656078 seconds;
component peak was 0.103355, with finite data and no complete zero one-ms bins.
Independent K3-VHF audio again completed 60 seconds without overflow.

An early dropout exposed an analysis-onset limitation: RF carrier, wideband
RF power and audio independently showed an initial **19-ms tone burst**,
a three-ms dip, then the sustained tone. The previous 20-ms onset confirmation
therefore skipped the first burst and placed both onsets **22 ms late**.
The session analysis helper now retains its 20-ms confirmation but backtracks
at most 100 ms across gaps of at most ten ms to preceding bursts of at least
five ms. Focused fragmented-onset, short/isolated-click, gap-boundary and
missing-confirmation tests passed; the previous priority-10 and full-window
priority-5 RF onsets were verified unchanged. No timestamp fit was used to
choose the corrected onsets (RF 42.363 s / audio 14.625 s).

After that repair, the full source interval contained **12 matching RF
carrier, wideband RF power and audio dip groups**, with boundaries agreeing
within one ms and no additional receiver-alignment adjustment. Ten groups
were in the central nine seconds (carrier/wideband/audio low bins 33/29/26 ms).
Full-tone low-bin totals were 41/36/33 ms. The source was exactly 10.000 s;
both independently recorded RF and audio lasted **10.043 s**.
Excess first/last completion span was **42.294 ms at HCD / 42.572 ms at UAC**.

The trace retained 13 actual rearms: startup plus **12 post-startup empty
pipeline rearms**, each with zero pending URBs and two done URBs waiting.
HCD observed/dispatched 3,368 normal done events, with 12 long ISR-done gaps,
389 dispatch delays above one ms, and maxima 7,877/7,466 us.
All 13 rearm records and 29 HCD window records validated with zero drops,
range overflow or stale dispatches. UAC active-only completion count was 3,366.
USB failures/starvation and queue underruns/waits were zero, with priority 10
and 1,950,720 accepted network bytes. The client wrote 480,000 source frames,
257 packets and 13,440 drain-padding frames, requesting RX after 10.74 seconds.
Report/suspend and observer closure passed; heap was 74,888 / largest 31,744.

Raw resume-relative ISR timestamps are not source-packet timestamps and did
not directly match dip starts. Use an explicit nominal packet-timeline model:
the first packet is estimated as first ISR-done minus `(URB duration - frame)`;
the first missing packet is estimated as last ISR-done plus one frame.
For this recording that independently derives a **-7,650-us source-reference
adjustment** from the first ISR timestamp and three-packet geometry, not
from fitting RF dip times. With it, **all 12 post-startup rearms matched all
12 full-tone RF dip starts within one ms** (maximum 0.950 ms), including both
early dips. All ten central groups matched uniquely; six fixed +/-50, +/-100
and +/-250 ms controls produced zero matches. This remains an ISR-based
packet-timeline estimate, not a direct USB bus/DAC or interrupt-entry trace.

Actual pipeline exhaustion/rearming is now directly observed and associated
with the independently measured RF outages, not inferred solely from late
software callbacks. The immediate mechanism is identified, but the fault is
**not fixed**: next isolate why callback processing/resubmission misses the
queued-transfer deadline. Keep diagnostic instrumentation default-off and
the deployed priority-10 image experimental. Both RF/no-RF authorizations
for this diagnostic image have been consumed.

#### Same-URB submission-stage diagnostics

The active submit path is not wholly nonblocking: `usbh_ep_get_handle` takes
the global USBH `mux_lock` with `portMAX_DELAY`. UAC refill also takes its
ring mutex; ordinary producer writes use the thread-safe ring API without
that mutex. Neither fact alone identifies the source of a missed deadline.

The default-off `DIGIBRIDGE_USB_SUBMIT_TIMING` option depends on HCD timing.
It adds eleven absolute microsecond timestamps and the previous completion
sequence to each private URB: ISR-done observation, callback dispatch,
before/after the UAC ring-mutex take, host submit entry, before/after the
USBH mutex take and after its release, HCD enqueue entry, and before/after
HCD critical-section acquisition. An actual empty-pipeline rearm retains
the path from **that rearming URB**, not a global last-callback snapshot.
Deferred reports print one path per retained rearm and an explicit invalid
path count/warning. Initial or producer-recovery submissions clear previous
completion metadata and report sequence zero; distinguish them from normal
callback refill paths.

Stage intervals include preemption around the observation points: an elapsed
mutex/critical-section interval is not proof of pure lock contention.
Compare the previous completion sequence with the rearm's current completed
count and last-done observation to locate where the queued-work deadline
was crossed. After the first of three URBs completes, nominal remaining
queued work is two URBs, approximately six ms, not another full nine ms.
ISR observations still are not hardware completion/interrupt-entry times.

Use an isolated configuration:

```bash
idf.py -B build-tci-submit-timing -D SDKCONFIG=build-tci-submit-timing/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/sdkconfig.otg;config/sdkconfig.tci-rx;config/sdkconfig.tci-tx;diagnostics/config/sdkconfig.uac-priority-test;diagnostics/config/sdkconfig.hcd-timing;diagnostics/config/sdkconfig.submit-timing" build
```

Host validation passed nine tests without submission tracing and ten with
it, under C11 `-Wall -Wextra -Werror -O2`. The new saturation test uses an
explicitly bounded loop and checks full retention before the dropped event;
this resolved the optimized compiler bounds diagnostic without suppressing
warnings or changing production recording logic. The unoptimized enabled
test also passed.

The new image built at **921,808 bytes**, SHA256
`02615be3265a86bfd184adf0c43895d4f45435567f14f855e694df2fb35cc84a`.
Its effective configuration differs from the HCD-only profile solely in
enabling submission tracing; priority remains 10 and affinity, USB geometry,
clock and rearm margin are unchanged. All nine USB compilation units use
the same copied private headers before the managed originals, including
the generated USBH source. Managed HCD, host, USBH and private-header
fingerprints remained unchanged. The existing endpoint-lookup API retains
its validation and uses the same implementation as the timed wrapper.

Retained state is **11,112 bytes of internal DRAM**, versus 4,960 with
submission tracing disabled. `_buffer_done`, `_buffer_fill`, matching and
timer helpers remain in IRAM; the ISR's memory helpers resolve to ROM.
Compiler stack-usage checks measured 144 bytes for the deferred HCD report,
64/96 for HCD done/fill and 32 for HCD enqueue; target disassembly measured
112 for UAC refill and the unchanged 160 for suspend. No full timing-state
snapshot is placed on the audio task stack. HCD-only and normal default-off
builds also passed, at 914,096 and 905,696 bytes respectively.

After software/build validation, the operator approved an app-only flash
and one subsequent ten-second RF-inhibited bench. The submission-stage
image was written at `0x10000` and its written hash verified; bootloader
and partition table were untouched. It is now installed. The operator
locally provisioned Wi-Fi and separately confirmed `.21:50001`, RX,
DATA A / LINE IN 4, TX TEST ON, actual RF inhibition and COM52 released.
Live preflight received 150 packets / 144,000 frames of finite, nonzero
48 kHz stereo float32 audio (peak 0.021088) before the tone.

Exactly one approved ten-second no-RF bench then completed. The client
wrote 480,000 source frames, 256 packets and 11,520 drain-padding frames,
requesting RX after 10.34 seconds. The operator confirmed RX/no RF and
reported levels **"same as before"**. HCD observed/dispatched 3,357 normal
completions; UAC active-only count was 3,356. HCD/UAC cadence excess was
**32.291/32.276 ms**. USB failures/starvation/short pops, queue underruns
and buffered waits were zero; actual UAC priority was 10. Final accepted
network/output bytes were 1,946,880. Full report/suspend and UART closure
passed.

All eleven paths validated with invalid count zero: startup plus **ten
post-startup rearms**, each with zero pending/two done URBs. Every callback
path's previous sequence was exactly two completions behind the rearm
count. All eleven rearm and 30 HCD window records validated with zero
retention drops, range overflow or stale dispatches. The ten rearming
paths measured:

| Observed interval | Minimum / maximum |
| --- | --- |
| Previous ISR-done to callback dispatch | 3,467 / 6,359 us |
| Dispatch to before UAC ring take | 160 / 1,376 us |
| UAC ring-mutex take interval | 6 / 19 us |
| Refill after ring acquisition to host submit entry | 46 / 1,854 us |
| Host entry to USBH lookup | 3 / 552 us |
| Global USBH mutex take interval | 5 / 880 us |
| USBH lookup and release | 6 / 30 us |
| Post-lookup to HCD enqueue entry | 19 / 563 us |
| HCD prechecks/cache synchronization | 1 / 17 us |
| HCD critical acquisition | 1 / 4 us |
| HCD critical acquired to rearm observation | 2 / 22 us |

Locate the actual last queued completion observation within each path,
rather than assigning fault to its largest interval: two pipelines emptied
before dispatch, three during post-ring-acquisition refill, two between
host entry and lookup, two around the global USBH mutex take, and one
between lookup and HCD entry. Rearm followed that last-done observation
by 68-839 us. In every path, done-to-dispatch was the largest interval,
consuming much of the approximately six-ms remaining queued work.
The HCD enqueue/critical stages were short; these misses occurred upstream.

This narrows the next controlled hypothesis to callback service/scheduling
and refill latency, not a slow HCD enqueue. It does **not** distinguish CPU
preemption, earlier client callback work and actual lock contention.
Even the two USBH-take crossings do not prove a lock owner blocked for the
whole measured interval. Compare UAC event priority 10 against TCP/IP
priority 18 in a separately approved, priority-only experiment before
claiming a scheduling fix. Instrumentation can itself affect timing; no
independent RF capture or RF improvement was measured in this bench.
The approved flash and bench are consumed; **no RF test is authorized**.
The dropout fault remains unresolved.

#### Priority-20 scheduling comparison

With `DIGIBRIDGE_UAC_PRIORITY_TEST` enabled, the new
`DIGIBRIDGE_UAC_TEST_PRIORITY` setting defaults to **10**, preserving existing
test profiles. Normal firmware still uses priority **5** with the test
disabled. The `diagnostics/config/sdkconfig.uac-priority20-test` overlay selects **20**, above
the existing TCP/IP priority 18. The selected priority is checked against
FreeRTOS's priority limit at compile time and is passed directly to the
existing UAC background-task configuration; its existing final output
report prints the actual selected value.

Build a fresh isolated profile, retaining the same submission-stage tracing:

```bash
idf.py -B build-tci-submit-priority20 -D SDKCONFIG=build-tci-submit-priority20/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/sdkconfig.otg;config/sdkconfig.tci-rx;config/sdkconfig.tci-tx;diagnostics/config/sdkconfig.uac-priority-test;diagnostics/config/sdkconfig.hcd-timing;diagnostics/config/sdkconfig.submit-timing;diagnostics/config/sdkconfig.uac-priority20-test" build
```

Only UAC event priority should differ from the priority-10 submission-stage
profile. Leave USB host, producer/consumer and network priorities, core
affinity, buffers, transfer geometry, clocking and rearm margin unchanged.
Compare actual rearms, ISR cadence excess and same-URB stage paths; a clean
short bench alone would not establish RF quality or long-term stability.
This is a controlled scheduling hypothesis, not a verified fix. Obtain
separate operator approval/readiness for an app-only flash and no-RF bench;
no new hardware test is authorized by preparing this profile.

Software validation passed priority 20, the existing priority-10 profile
and normal priority-5 builds, plus nine disabled/ten enabled strict C11
timing tests. The cached priority-10 build initially lacked the newly
introduced setting; project Kconfig is now an explicit CMake regeneration
dependency. Rebuilding regenerated priority 10 correctly, without a
source-level fallback. The generated regeneration rule was checked.

The priority-20 image is **921,824 bytes**, SHA256
`fc932574b669f75ccd65f8864459404b001f2fc6f5abc18bd504e1e505fda825`.
Normalized configurations differ solely in
`DIGIBRIDGE_UAC_TEST_PRIORITY=10` versus `20`. All nine USB compilation units
retain copied-header ordering; managed source fingerprints are unchanged.
HCD ISR helper placement/sizes and 11,112-byte retained internal-DRAM state
are unchanged. The rebuilt priority-10 and normal images are 921,808 and
905,696 bytes. The previously installed priority-10 image was preserved
separately before rebuilding it.

The operator subsequently approved an app-only flash and one separately
coordinated ten-second no-RF bench. The priority-20 image was written at
`0x10000`, with written hash verified and bootloader/partition table
untouched. It is now installed. After local Wi-Fi provisioning, the
operator confirmed `.21:50001`, RX / DATA A / LINE IN 4, TX TEST ON,
actual RF inhibition and COM52 released. Preflight received 150 packets /
144,000 frames of finite nonzero 48 kHz stereo float32 audio, peak 0.023865.

Exactly one ten-second source then completed. The client wrote 480,000
source frames, 257 packets and 13,440 drain-padding frames, requesting RX
after 10.33 seconds. The operator confirmed RX/no RF and levels **"same
as before"**. The final output report confirmed actual UAC priority **20**.

| Ten-second no-RF measurement | Priority 10 | Priority 20 |
| --- | --- | --- |
| Post-startup empty-pipeline rearms | 10 | **0** |
| ISR-done gaps above 4 ms | 10 | **0** |
| HCD cadence excess | 32.291 ms | **0.313 ms** |
| UAC cadence excess | 32.276 ms | **0.296 ms** |
| Maximum ISR-done gap | 6,964 us | 3,109 us |
| Dispatch delays above 1 ms | 391 | 69 |
| Maximum done-to-dispatch delay | 6,359 us | 3,746 us |

The retained rearm/path was startup only, with previous sequence zero;
all timestamps validated and invalid count was zero. Its rearm and 20
HCD window records validated with zero drops, range overflow or stale
dispatches. HCD observed/dispatched 3,377 normal completions; UAC
active-only count was 3,376. USB failures/starvation/short pops, queue
underruns and buffered waits were zero. Final accepted network/output
bytes were 1,958,400. Full report/suspend and UART closure passed;
post-test heap was 66,920 / largest 31,744.

Raising only UAC event priority prevented the directly observed pipeline
exhaustion in this bench and reduced cadence excess to approximately
0.3 ms. This strongly supports a scheduling-priority contribution, but
does not identify the specific preempting task or mutex owner. One
ten-second no-RF run does not prove clean RF, eliminate every scheduling
stall, or establish long-term stability. Keep priority 20 experimental
and default-off; next obtain separately approved independent RF/I/Q
validation before calling the dropout fault fixed. The flash/no-RF
authorizations are consumed; **no RF test is authorized**.

#### Independent RF validation at priority 20

The operator separately approved one ten-second RF comparison at the
existing 0.1 W / 100 W dummy-load setup, DATA A / LINE IN 4, TX TEST OFF,
with receiver protection/coupling and gains unchanged. A fresh manual
HL2 recording, `SDRoxide_20261205_103515Z_14021744Hz_384000sps_IQ.wav`,
was verified growing before keying. Independent 60-second UART and
48 kHz K3-VHF audio observers were ready; live TCI preflight confirmed
DIGU, 14.074 MHz, RX and 150 packets / 144,000 frames of finite nonzero
audio, peak 0.021301. No firmware or scheduling change followed the
priority-20 bench.

Exactly one RF tone ran, with 480,000 source frames, 256 packets and
11,520 drain-padding frames. The client requested RX after 10.47 seconds.
The operator confirmed RX and I/Q stopped/saved, reporting **"now clean
tone on both radios"**.

Independent I/Q carrier amplitude, wideband RF power and K3-VHF audio
each measured **10.001 seconds** for the exact 10.000-second source.
All three had **zero interior dip groups** below half their steady-tone
median and zero low one-ms bins in the central nine seconds. The RF
carrier had one partially filled falling-edge bin at 10.000-10.001 s,
not an interior outage; wideband power/audio had no such below-half bin.
Central minimum/median ratios were 0.963/0.963/0.959 respectively.
These full-tone durations and outage counts used each recording's own
detected onset, **not** the analysis helper's correlation-derived lag.
No outage-derived time alignment was needed or possible with zero
interior outages.

| Independent RF comparison | HCD-only priority 10 | Submission tracing, priority 20 |
| --- | --- | --- |
| Full-tone interior RF/audio outage groups | 12 | **0** |
| RF/audio tone duration | 10.043 s | **10.001 s** |
| Post-startup HCD rearms | 12 | **0** |
| HCD cadence excess | 42.294 ms | **0.278 ms** |
| UAC cadence excess | 42.572 ms | **0.715 ms** |
| Maximum ISR-done gap | 7,877 us | 3,258 us |
| Maximum done-to-dispatch delay | 7,466 us | 4,811 us |

The priority-20 trace retained startup only; its path validated with
invalid count zero. One rearm and 21 HCD window records validated with
zero retention drops, range overflow or stale dispatches. HCD
observed/dispatched 3,364 normal completions; UAC active-only count was
3,363. There were zero long ISR-done gaps, 165 dispatch delays above one
ms, and zero USB failures/starvation/short pops, queue underruns or
buffered waits. Actual priority was 20; final accepted network/output
bytes were 1,950,720. Full report/suspend and both observer closures
passed. The audio capture contained 2,880,000 frames with zero overflows;
the I/Q contained finite samples and no wholly zero one-ms bins.
Post-test heap was 66,944 / largest 31,744.

An original-level 10.5-second audio clip and the saved I/Q are retained
with the session evidence. Priority 20 is now an independently validated
fix for the reproduced ten-second tone/pipeline-exhaustion fault, not
merely a clean software counter result. It does not identify the precise
preempting task/lock owner, prove RF spectral purity, or establish
long-running reliability. Keep the priority override experimental and
default-off pending longer application tests. Native-client drain
delivered the full measured tone; full FT8 GUI completion/tail and longer
RX/TX stability remain to qualify. This RF authorization is consumed;
observers are closed and **no further RF test is authorized**.

These are best-effort software protections. Power loss, a broken CAT path,
or a hung radio can prevent unkeying. Retain a physical transmit inhibit
unless conducting an explicitly approved, operator-supervised RF test with
appropriate load/coupling and receiver protection. Set the K3's appropriate rear LINE IN/audio input and conservative
levels locally; firmware does not change microphone gain, power, VOX, filters,
or split. USB write acceptance does not prove analog quality or clean RF.
This prototype does not yet report power/SWR telemetry or implement IQ.

Focused host-side protocol/conversion tests can be built without ESP-IDF:

```powershell
g++ -std=c++17 -Wall -Wextra -Werror -I main diagnostics\tests\tci_control_test.cpp -o tci-control-test.exe
.\tci-control-test.exe
```

Build for the tested board in a fresh configuration:

```bash
idf.py -B build-tci -D SDKCONFIG=build-tci/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/sdkconfig.otg;config/sdkconfig.tci-rx" build
```

The console on COM52 prompts for a Wi-Fi SSID and WPA2 password. Enter each
locally over serial; the firmware does not echo the input, log it, or save it
to flash. CR, CRLF and LF line endings are supported. Credentials must be
entered again on reboot. The password must be 8–63 ASCII characters and the
SSID at most 32 ASCII characters. A serial
terminal's own local echo or logging could still expose the input; turn those
off. If the credentials are incorrect, reset the board to retry. After Wi-Fi
connects, the console prints the TCI endpoint. Configure
SDRoxide's TCI radio using that IP address and port 50001. The K3 must respond
to CAT before a client can connect.

The local SDRoxide TCI client identified DigiBridge as audio-only and received
nonzero 48 kHz samples. A 30-second WebSocket test received approximately
47,552 stereo frames per second, with variable delivery timing. In SDRoxide's
radio interface, the user confirmed that the K3 frequency follows, audio sounds
good with occasional brief glitches, and FT8 decoding appears to work. This
does not prove loss-free streaming or long-running stability. SDRoxide has
logged speaker backlog catch-up, a ring underrun, and an FT8 period short of
audio. The ESP32 has also reported TCI queue drops while USB capture continued
without timeouts. Measurements showed WebSocket sends occasionally blocking
for 0.4–0.75 seconds despite strong Wi-Fi signal. The experimental queue holds
up to 1.28 seconds of audio to absorb such stalls, at the cost of possible
additional latency. In a subsequent approximately 100-second test, the ESP32
reported 4,809,600 captured and sent frames, with no queue drops. SDRoxide
still reported speaker catch-up; sustained FT8 decoding needs further testing.
During subsequent WWV listening, one interval lost 51,840 frames (1.08 seconds),
with a 1.2-second send stall and up to 2.34 seconds of queueing. A separate
75-second minimal WebSocket receiver test received exactly 3,600,000 frames
(48,000 frames/second), with no reported queue drops but a maximum delivery gap
of 344 ms. These tests do not yet distinguish intermittent network stalls from
client-side backpressure; both receive jitter and sample continuity need work.
An isolated 90-second test of SDRoxide's TCI receiver source, without the GUI,
speaker output or decoder, reported no ESP32 queue drops but receive gaps up
to 355 ms and server queue delays up to 692 ms. Bursty delivery therefore
persists without those application components; this does not rule out
additional stalls during full application operation.
A narrowly filtered TCP-header capture during a minimal receive test showed
server-to-PC delivery gaps up to 401 ms, no TCP retransmission or zero-window
indications, and an open PC receive window of about 64 KiB. This points the
next investigation toward ESP32 scheduling and the Wi-Fi link; the wired-side
capture cannot reveal Wi-Fi retries between the board and access point.

Use SDRoxide's **Settings → Radio → TCI (network)** interface for audio.
Its separate **Settings → Servers → TCI Client** is VFO-only and would occupy
the prototype's single client connection.

### Synthetic receive diagnostic

Append `diagnostics/config/sdkconfig.tci-synthetic` after `config/sdkconfig.tci-rx` in the build defaults
to replace radio receive audio with a low-level 1 kHz tone, paced in 20 ms
blocks at 48 kHz through the same TCI sender. USB host and CAT remain active,
but USB audio capture is not started. The tone is sent only to the TCI client,
never to the radio. The console reports the producer's maximum scheduling
period as well as the existing send and queue timing counters.

Additionally append `diagnostics/config/sdkconfig.tci-synthetic-usb` in a fresh configuration to
capture and discard USB audio while streaming the same synthetic tone. These
two configurations isolate the USB audio workload; neither is normal radio
receive firmware. Use the regular `config/sdkconfig.tci-rx` configuration afterwards.

The no-USB synthetic test reproduced a 1.25-second send stall and lost audio,
while its producer's maximum period stayed below 21 ms. USB audio processing
is therefore not required to trigger the fault. The optional
`diagnostics/config/sdkconfig.tci-no-ampdu-test` overlay disables Wi-Fi transmit aggregation for a
controlled comparison; it is not a verified fix or the normal default.
With transmit aggregation disabled, a 90-second synthetic test received all
4,320,000 frames but still had a 984 ms receive gap. Disabling aggregation
therefore did not remove the stalls and is not selected for normal operation.

After the user rebooted the mesh router, pinned the board to the nearby main
2.4 GHz node, disabled mesh steering for it, and enabled high priority, a
90-second synthetic test reported no queue drops and a maximum receive gap
of 125 ms. Normal live USB receive firmware was then restored with Wi-Fi TX
aggregation enabled. Its 90-second test also reported no queue drops or USB
read timeouts, a maximum send duration of 72 ms, and a maximum receive gap of
125 ms. These short tests show improvement, not which router change caused it
or proof of long-term stability; SDRoxide playback and FT8 need retesting.
After moving the board onto a clear desk, a subsequent 90-second observation
during client streaming caught a 2.137-second send stall and 44,160 dropped
frames (0.92 seconds), while USB capture continued without read timeouts.
Relocation did not eliminate the intermittent fault; the earlier short
drop-free tests should not be treated as a fix.
With unchanged live receive firmware connected directly to a Windows 2.4 GHz
mobile hotspot, a 90-second test reported no queue drops or USB read timeouts,
a maximum send duration of 47 ms, and a maximum receive gap of 109 ms. Longer
SDRoxide playback tests are needed to compare this path with the mesh network.
The user subsequently reported no audible issues during SDRoxide playback
through the PC hotspot. This supports a network-path contribution to the
earlier glitches but does not establish long-term stability or FT8 continuity.
After roughly eleven additional minutes on that connection, the user reported
no drops reported or heard. The PC hotspot is the current receive-test baseline;
the mesh-network stalls remain unresolved.
In a later supplied hotspot log excerpt, the interval from TCI source selection
to the last message was approximately 36 minutes, including 31 minutes after
FT8 startup. Five speaker catch-up cuts were 2,496-4,320 frames (52-90 ms at
48 kHz), followed by one speaker-ring underrun that increased the retained
reserve to 4,800 frames (100 ms). No FT8 short-period warnings appeared in
that excerpt. These are speaker-path events, not proof of lost USB/TCI samples;
matching ESP32 drop and timing counters are needed to assess transport loss.
A subsequent 70-second UART-only observation, without resetting the board or
opening another TCI client, recorded seven intervals with zero dropped frames.
Maximum send time was 54 ms and maximum queue delay was 39 ms; USB capture's
cumulative timeout counter remained zero after approximately an hour of
capture. The final interval had one 960-frame packet more captured than sent,
which alone does not indicate loss because sends can cross interval boundaries.
This observation does not cover the earlier speaker events, but supports
investigating receiver buffering and clock-rate differences on the hotspot
path before changing the ESP32 queue again.

## Reusable diagnostic suite

Project-created USB timing instrumentation, host tests and capture/analysis
tools are now collected under [diagnostics](../diagnostics/README.md).
The original session evidence remains separate. Upstream managed component
sources are not modified, and diagnostic flags remain default-off.

### Wi-Fi transmit-power control

The ESP32-S3-USB-OTG supports software Wi-Fi TX-power limiting through
`esp_wifi_set_max_tx_power()` / `esp_wifi_get_max_tx_power()`.
The installed priority-20 profile has
`CONFIG_ESP_PHY_MAX_WIFI_TX_POWER=20` and PHY TX-power reduction disabled:
its configured PHY ceiling is **20 dBm (100 mW)**, not a low-power selection.
This is not a measurement of instantaneous transmitted power or the runtime
driver cap.

The setter accepts 8 through 84 in quarter-dBm API units, quantized to
effective steps approximately **2 through 20 dBm**; inputs 80 through 84 map
to 80 (20 dBm), not 21 dBm. PHY initialization, country/regulatory limits and
modulation/rate constrain actual transmission. Wi-Fi power saving is already
disabled with `WIFI_PS_NONE`.

A read-only driver-cap log now runs after IP acquisition and explicitly logs
getter failure. It does not set power or change Wi-Fi policy. It is not yet
deployed, so the installed application's runtime value remains unmeasured.
Recent AP RSSI around -42 to -43 dBm is a strong received signal, not a
measurement of the bridge's outgoing power or proof that retries never occur.

Reference: [Espressif Wi-Fi API](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/network/esp_wifi.html#functions).

### Actual FT8 receive qualification and client caveats

At the operator-selected 7.074 MHz, a UART-only observation ran from
10:50:15Z to 10:53:15Z for 180.196 seconds, without a second TCI client or TX.
Eighteen reports summed 8,657,280 captured and sent frames with zero
dropped/muted frames or USB read timeouts; maximum send/queue times were
35/19 ms. The operator reported normal FT8 decodes and good sound.

The earlier power-cycle was intentional during troubleshooting of a stale
hotspot address; `.213` failed before the successful `.21:50001` connection.
Empty FT8 periods before that connection are not evidence of USB loss.
SDRoxide's speaker catch-ups of 2,469/2,455 frames, about 51 ms, trim playback
after the digital-mode input tap and do not by themselves prove FT8 sample
loss. The first occurred within the clean UART observation.

Windows read error 997 at 10:56:39Z terminated the TCI client loop and caused
a reconnect/FT8 restart approximately one second later, outside UART coverage.
Its cause is unresolved; it is not established as a Wi-Fi-power, USB-clock or
bridge fault. HL2/HPSDR ADC-overload messages describe the other receiver, not
the DigiRig codec. Longer client reliability and full FT8 GUI TX/tail
qualification remain pending; the independent clean ten-second priority-20
RF/audio test is not a substitute for those.

### First reported 40 m FT8 contact (2026-12-05)

The operator reported a successful 40 m FT8 contact and monitored it on
K3-VHF: "all clean looking and sounding." This advances actual application
validation beyond receive-only decoding and synthetic/native-client tones.

The operator additionally reports 44 FT8 decodes per cycle, including many
weak and overlapping signals. Successful decoding under those conditions
adds functional RX evidence beyond the clean listening impression. The count
is operator-reported, not an instrumented comparison or a measurement of
distortion, sample loss or clock accuracy.

This is an operator-observed successful contact, with independent radio
monitoring, not an instrumented duration/tail measurement. No new UART,
audio or IQ capture accompanied this report. Measured FT8 GUI TX-tail delivery,
longer RX/TX reliability, Linux and other-board qualification remain pending.
No firmware, gain, Wi-Fi-power or scheduling change was made for this report,
and it does not authorize another assistant-initiated RF test.

The operator subsequently reports running successfully on the normal network.
This is a qualitative observation, not a new paired transport capture. Confirm
the current endpoint before another test rather than assuming the former
hotspot address.

### USB codec level controls: verification first

The operator reports a high SDRoxide S-meter indication even with the K3
levels already low, and requests independent serial-terminal RX/TX controls
from 0-100%. They chose **DigiRig USB codec volume**, with automatic persistence
on each change, rather than software attenuation.

SDRoxide can meter demodulated audio from its audio level and calibration
when no radio-meter reading is supplied; DigiBridge currently sends no
calibrated radio S-meter telemetry. A high indication does not by itself
establish ADC clipping. Keep audio gain adjustment separate from meter
calibration and preserve the currently successful FT8 levels until verified.

The SDK exposes hardware volume/mute controls, but actual DigiRig RX/TX
support and valid ranges still need verification. Its percentage getter may
return a cached requested value, so use real dB readback rather than treating
that cache as measured hardware state. The normalized setter assumes valid
minimum/maximum/resolution values; do not use it with an unverified range.

An opt-in, default-off `DIGIBRIDGE_USB_CODEC_VOLUME_CHECK` profile now reports
the driver's successful USB volume-range queries, actual current dB values
and mute state at interface startup. It performs no volume/mute writes or
sample scaling and saves nothing. Hardware 100% is the device's maximum;
0% is its minimum, not necessarily mute. Persisted serial controls remain
pending hardware verification, with no silent software fallback or new
forced maximum-gain default.

After approved SDK prerequisite restoration, fresh Windows normal-priority-5
and priority-20/readback builds passed, with only the new diagnostic flag
differing from their reference configurations. The read-only app is 924,336
bytes, SHA256
`19e582328cc2e012d5f26185db048089cc8ca912520843b26daf4144742a404e`.
The IDE first required a bootloader build artifact even for app-only flash;
building that artifact did not authorize writing it. A subsequent attempt
failed opening busy COM52, before any write. After the operator closed the
serial monitor and reconfirmed readiness, the approved app-only flash wrote
924,336 bytes at `0x10000` and passed hash verification. Bootloader and
partition table were preserved.

Two SDK-monitored startups read RX interface 2: minimum 0 dB, maximum
+23.8125 dB, resolution 0.1875 dB (raw 0/6096/48), current 0 dB (raw 0),
mute false. This is boost-only, already at minimum; hardware volume cannot
lower the current RX level. Software attenuation requires a separate design
decision and would not repair clipping before digitization. No volume/mute
write, sample scaling, persistence or RF test was performed.

Both startups failed stereo TX open with `ESP_ERR_INVALID_STATE`, leaving
TX codec capabilities unverified. The SDK checks its physical-device list
before opening USB; concurrent RX/TX owner tasks can both see it absent
before registration completes. USB host rejects a second open by that same
client. A shared lifecycle mutex now serializes open/start/readback and close,
without changing streaming priorities, buffers or gains. The revised app
build passed: 930,704 bytes, SHA256
`56f54c952b5879aa8195db976afacbc52f735169db0763ebf5f157d481bba451`.
After fresh operator approval/readiness, this revised image was flashed only
at `0x10000`, with write/hash verification passing. Its monitored startup
opened both interfaces and reported TCI TX output ready. TX interface 1
reported minimum -28.375 dB, maximum -0.0625 dB, resolution 0.1875 dB (raw
-7264/-16/48), actual current -0.25 dB (raw -64), mute false. RX remained
at 0 dB and unmuted. This verifies startup once, not endurance or RF quality.
The installed image is now the 930,704-byte serialized readback image.
Requested persisted serial controls still require a decision about RX
software attenuation because its hardware range cannot reduce current gain.

The operator then approved RX software attenuation (0% silence, 100%
unchanged) and TX mute at 0% with 1-100% hardware volume. The TX-enabled
serial task now stays alive after private Wi-Fi setup and accepts `audio`,
`audio help`, `audio rx N` and `audio tx N`. Successful changes are committed
to the separate `audio_levels` NVS namespace, and saved levels are restored
before TX readiness. Missing settings do not impose a new hardware level.

The TX-enabled console also accepts `tci` at any time after Wi-Fi provisioning.
It prints the current `ws://<IPv4>:50001/` endpoint, server state, client-slot
occupancy, RX streaming state and K3 VFO availability. It reports when no active
IPv4 address is available rather than showing a stale endpoint. The port is fixed
at 50001; the address comes from Wi-Fi DHCP and can change after reconnecting.
This read-only command does not open a test connection, change settings or
interrupt the existing client. It is also listed by `audio help`.

TX controls query a fresh valid range through a build-local UAC adapter,
apply dB/mute, verify real readbacks, and only then persist the requested
level. Failures attempt verified hardware rollback; failed rollback disables
TCI-source TX. Console work is serialized with network PTT requests on the
HTTP server task and rejects active/pending TX or unsuspended USB output.
RX gain is sampled once per outbound frame and applied to duplicated
float32 samples. Sample rate, buffer sizing and streaming priorities remain
unchanged. NVS commits may interrupt RX timing, so changes belong between
radio activity cycles. Credentials remain unsaved.

Focused strict optimized host parser/scaling/quantization tests and the
Windows firmware build passed. At this initial build stage, new serial
commands and NVS restoration were not yet live-tested. Both normal-priority-5 (919,728 bytes) and
priority-20/readback (936,496 bytes) builds passed. After separate operator
approval, the latter was flashed app-only at `0x10000`, with write/hash
verification passing. Installed SHA256:
`3804eb8f6dd5538bdd601b388c97c65e1b78ddb1903e494756c1aa0f082f4c56`.
Original managed USB source/header fingerprints are unchanged.

After private normal-network provisioning, runtime Wi-Fi readback reported
driver ceiling 20 dBm (raw 80 quarter-dBm), PHY ceiling 20 dBm. This does
not measure actual radiated power. The operator approved RF-inhibited
RX 50% / TX 0% muted command and reboot-persistence checks, leaving those
levels until explicitly changed. The operator subsequently entered the
commands manually, as recorded below.

Operator-entered commands then applied/saved RX 50% and TX 0%. Status
confirmed real TX mute true, volume still -0.25 dB. TX 50% testing returned
-13.75 dB for an ideal -14.125 dB request; the initial strict comparison
rejected the request and verified rollback to the previous muted state.
The device's actual quantization does not match the assumed ideal steps.

The revised implementation validates actual dB against the reported range
and mute against the requested zero/nonzero state, then re-applies that
actual state and requires an exact stable round-trip before persistence.
It saves requested percentage plus actual dB/mute in one versioned NVS blob,
restores the actual state at startup, and retains compatibility with the
first prototype's percentage-only setting. It does not guess an arbitrary
readback tolerance. Focused readback/blob tests and firmware build passed:
937,248 bytes, SHA256
`0d1bb5b8211e53ae37fb66fdfecabf3ab9a0941a68102ff68d6c35b46ae4d99e`.
After separate approval, this revision was flashed app-only at `0x10000`,
with write/hash verification passing. RF-inhibited operator checks accepted
and saved TX 100% with actual -0.25 dB and TX 50% with actual -13.75 dB.
Both passed the stable actual-state round-trip. TX 0% then saved mute=true,
preserving the underlying -13.75 dB volume.

Reboot logs confirmed `Restored RX software level: 50%` and
`Restored TX codec level: 0%, -13.7500 dB, mute=true`. RX hardware remained
at 0 dB, unmuted, as intended for separate software attenuation. Both audio
interfaces became ready and CP210x opened. The reboot bench checks ended
at RX 50%, TX 0% muted.
At 05:17:06 the operator subsequently applied/saved TX 90%, with verified
actual -2.5000 dB and mute=false; RX remained 50%. This unmuted state is
now saved for startup restoration, replacing the bench-test mute setting.
The latest normal-priority-5 revision also built successfully, 920,464 bytes,
SHA256 `6fb0461b171d63f6f51e2dcd8f5e196b10abe43c77fed1d6039153ad6edc8e70`.
It was not flashed. All four managed USB fingerprints and the dependency
lock remain unchanged. The serial monitor was handed back to the operator.
No assistant-initiated RF transmission or TCI client test was performed;
RF operation and long-run streaming were not requalified by these checks.

The operator's startup warning about USB address 3 not being UAC corresponds
to CP210x CAT serial in the surrounding logs, not the C-Media audio device.
The UAC driver correctly ignores it and the serial driver opens it normally.
USB addresses are transient; the VID/PID logs identify the function.

### Normal-priority-5 startup comparison (2026-12-05)

After explicit operator approval with RF inhibited, SDRoxide disconnected
and the monitor closed, the 920,464-byte normal-priority-5 app
(`6fb0461b171d63f6f51e2dcd8f5e196b10abe43c77fed1d6039153ad6edc8e70`)
was flashed only at `0x10000`; written-data hash verification passed.
The IDE required a local bootloader artifact for preflight, so that artifact
was built, but neither bootloader nor partition table was flashed.
Startup at 05:22:10 opened both 48 kHz audio interfaces and CP210x.
RX software restored 90%; the operator confirmed intentionally changing
RX to 90% before flashing. TX restored 90%, -2.5 dB, unmuted.
The first approximately 20 seconds of RX capture reported zero timeouts.
This verifies startup and saved-state restoration, not network audio,
RF TX quality, endurance or equivalence to priority 20.
Temporary IDE settings were restored and the monitor handed to the operator.

### TX-to-RX stutter: controlled logging-only comparison

The operator reports noise/quiet/uneven noise on SDRoxide during TX-to-RX.
In the supplied priority-5 log, RX forwarding resumed at 603268 ms,
520 ms before K3 TQ confirmed RX at 603788 ms. The synchronous UAC suspend
timing dump ran from approximately 603278 to 604758 ms (1.49 seconds).
The following RX interval reported an 803 ms queue maximum and 20,160
dropped samples (420 ms); TX underruns and reported USB failures were zero.
These observations implicate handoff latency but do not prove a single cause.
The operator attributes the separate random chirp heard directly on the
K3 to a strong FT8 station starting early; it is not evidence of relay chatter.

The first controlled change adds default-off `DIGIBRIDGE_UAC_TX_VERBOSE_DUMP`
for bulk UAC per-event/per-window output. Compact summaries/errors and timing
collection remain enabled. Priorities, buffering and RX mute timing are
unchanged. The isolated normal-priority-5 build passed, 919,888 bytes,
SHA256 `2d60f39489c4c34fbd58d2eaa5a87f24621e801c041c894f062f54f2691e687d`.
Image checks confirmed bulk event/window log strings absent and compact
summary strings present; the previous normal image contained both bulk log
formats. After separate operator approval with RF inhibited, SDRoxide
disconnected and monitor closed, this image was flashed app-only at
`0x10000`, with written-data hash verification passing. Startup at 05:40:49
restored RX 90% and TX 90%, -2.5 dB, unmuted; both 48 kHz audio interfaces
and CP210x opened. Bootloader and partition table were preserved.
Managed USB fingerprints and dependency lock remain unchanged; temporary
IDE settings were restored and the monitor handed to the operator.
The operator subsequently reported clean TX-to-RX audio. Two shared handoffs
at 05:43:59 and 05:44:28 completed from RX forwarding resume to output
suspended in 90 ms and 70 ms, respectively, versus approximately 1.49 seconds
before. Following RX intervals reported zero dropped samples with queue
maxima 80 ms and 21 ms, versus 803 ms and 20,160 dropped samples previously.
Both TX summaries reported zero underruns and zero USB failures, skips,
bad/short packets, submission errors, starvation and short ring pops.
RX capture timeouts stayed zero; subsequent unmuted intervals delivered all
captured samples. Bulk timing records were absent and summaries remained.
This controlled logging-only comparison strongly supports the synchronous
dump as the cause of the observed stutter; priority stayed 5.
RX forwarding still resumed approximately 520 ms before K3 TQ confirmed RX,
but no audible stutter was reported in these comparisons. No mute-timing
change is justified by these results. This is not endurance or independent
RF waveform validation. Timing-summary `dropped` values count unretained
diagnostic events, not dropped audio samples.

### TODO: SDRoxide S-meter comparison and calibration

Investigate why SDRoxide reads above S9+40 dB with DigiBridge/K3. Compare
against another TCI server such as deskHPSDR, identify the client's meter
input and supported calibration controls, and determine calibration for the
DigiBridge/K3 combination. Account for RX software attenuation and radio/
codec levels; audio amplitude alone is not calibrated RF signal strength.

### TODO: SDRoxide connection test while a link is active

The operator reports that **Test connection** fails for an already active
link. The supplied screenshot shows endpoint `192.168.2.28:50001` and:

```text
Failed: read error: WebSocket protocol error: Connection reset without closing handshake
```

Confirmed by source inspection and the operator's 2026-12-05 18:44:48 PST
bridge log: SDRoxide's test opens a separate, short-lived WebSocket. DigiBridge
rejects it while its one client slot is occupied. The warning combines this
case with unavailable K3 VFO state; it does not by itself establish a CAT fault.
Closing the rejected socket does not clear the established client's slot.
This operator-triggered probe rejection is separate from spontaneous error-997
disconnects and should not count as a failed v2 receive-readiness endurance test.

With no active client and a known K3 VFO, the current test should return a
connected summary such as `DigiBridge  [ExpertSDR3,1.9]`. No IQ rate is expected
for this audio-only server. This checks the handshake/status burst, not audio,
CAT operation or RF, and does not apply the interface settings.

Next planned item after the current v2 endurance check: make **Test connection**
recognize an existing live connection to the same endpoint and report its
actual connection/negotiated status without opening a competing client.
The current UI leaves the test available while connected and reports a generic
red protocol failure, with no explanation that its extra probe was rejected.
That makes a healthy active link look faulty and must be corrected in the
test behavior/result, not by relaxing DigiBridge's client limit.
Distinguish an occupied server from unavailable radio state or genuine link
failure; do not return a fabricated success. Keep fresh probes for different
endpoints and preserve the one-client bridge limit. The test must not disrupt
the active receiver or FT8 stream. No automated probe, client restart or
runtime change was made for this report.

### TODO: Icom CI-V radio support

Focus radio-specific CI-V backends on radios without suitable native
network control/audio:

* IC-7300, original model only.
* IC-9100 and IC-7100.

Exclude IC-705 (native Wi-Fi remote operation), IC-9700 and IC-7300 Mk2
(native LAN remote operation). These radios already have network control/
audio paths and do not need this project's serial/analog-to-TCI bridge.
IC-905 is also excluded by the operator's scope decision in favor of
existing solutions; its controller/RF-unit cable is not being treated as
proof of a general-purpose PC network control/audio interface.

Network-equipped radios could benefit from GPIO, but a GPIO-only use would
place the TCI/control path alongside existing network control. Do not add
that parallel integration to this project's TODOs: existing band decoders
and USB HID relays can provide external control instead. Native networking
does not imply native TCI; use the available client/software solutions.
These include wfview, RS-BA1 and SDRoxide's network-radio sources, according
to each solution's actual radio/protocol support.

References for native networking:
[IC-705](https://www.icomjapan.com/lineup/products/IC-705/),
[IC-9700](https://www.icomjapan.com/lineup/products/IC-9700/) and
[IC-7300 Mk2](https://www.icomjapan.com/lineup/products/IC-7300MK2/).

Use [wfview source](https://github.com/wf-group/wfview/), SDRoxide and Hamlib
as references. Review the operator's local band-decoder projects first:
these already contain CI-V work, including
IC-705 and IC-905 support. Those remain implementation references, not
target radios. Reuse verified framing, addressing, BCD frequency encoding
and state handling where applicable; verify each target radio's command
set rather than assuming interchangeability.

The operator also has working Bluetooth CI-V access for the IC-705 in the
serial CI-V project. Review that transport/framing implementation as prior
art; verify its Bluetooth profile and radio-specific coverage before reuse.
This is a source reference, not a reinstatement of IC-705 as a target.

Map supported frequency, mode/data, PTT, RF power, VFO/split and telemetry
to TCI with acknowledgements/readback and radio-specific limits. This is a
planned feature, not an implemented or hardware-tested backend.

### Radio audio routing requirements

CAT operating mode and the physical RX/TX audio connections are separate
configuration concerns. A dedicated DATA mode or data connector must not be
a prerequisite for bridge audio: the K3 can use LINE IN/LINE OUT in voice
modes, and other radios may use microphone/speaker jacks or have no DATA
mode at all.

Radio profiles should describe the available audio paths independently of
mode support. Retain the requested mode where supported and make unsupported
mode handling explicit; do not silently force DATA mode to enable audio.
Account for microphone bias/DC isolation, speaker-level attenuation,
impedance and gain requirements. Audio gain and radio RF-power settings
remain distinct controls.

The current K3 CAT PTT path does not require DATA A for voice modes. Its
data-submode guard rejects FSK-D/PSK-D; an explicit TCI DIG_U/DIG_L mode
selection still selects DATA A or reversed DATA A. Physical voice-mode
routing and levels require separate configuration and bench verification.

### TODO: SDRoxide CI-V support for RF Gain, Preamp, and Attenuator

SDRoxide (`sdroxide-cat/src/civ.rs`) does not currently emit CI-V commands for
RF Gain (`0x14 02`), Preamp (`0x16 02`), or Attenuator (`0x11`) on Icom LAN
rigs. DigiBridge already translates all three to Elecraft K3 CAT (`RG`, `PA`,
`RA`) in `main/icom_lan.cpp` and polls `RG;PA;RA;` at 1 Hz in `main/main.cpp`;
add or track upstream SDRoxide UI/CI-V support and test end-to-end once
available.

### TODO: Icom LAN TX meters (`0x15 11/12/13`) and wfview / RS-BA1 verification

1. Map Icom CI-V TX meter queries `0x15 11` (PO), `0x15 12` (SWR), and
   `0x15 13` (ALC) in `main/icom_lan.cpp` to live Elecraft K3 TX meter readback
   (currently returning placeholder `0`).
2. Bench-verify pure-network Icom LAN connectivity and audio with **wfview**
   and **Icom RS-BA1** against DigiBridge (UDP `50001`/`50002`/`50003`, IC-705
   `0xA4`).

## USB host diagnostic

The initial ESP32-S3 ESP-IDF diagnostic enumerates devices behind a USB hub,
prints USB audio class-specific descriptors and UAC1 sample rates, and opens a
CP210x serial interface without sending CAT commands or audio. It does not
implement TCI. Optional diagnostics can send one read-only K3 `FA;` VFO A query
per connection at 38400 8N1, capture ten seconds of 48 kHz mono audio input,
and optionally send silent 48 kHz stereo audio simultaneously. They do not
set DTR/RTS. Enable them only with transmit safely inhibited.

Use the USB-UART port for the console and the native USB port as host. Supply
appropriate 5 V power to the host port. Keep the radio switched off or otherwise
safely inhibit transmit: opening a serial adapter can affect control lines.
Confirm the board's flash configuration and preserve any existing firmware and
settings before flashing.

The default configuration matches the original prototype's 16 MB flash and
OTA partition layout. The `config/sdkconfig.otg` overlay and `partitions-otg.csv`
match the tested ESP32-S3-USB-OTG board's 8 MB flash and existing factory
partition layout. They must not be assumed to match another board.

On the ESP32-S3-USB-OTG, the overlay selects the USB host port and enables
current-limited host power from the USB_DEV connector, with the battery boost
disabled. The USB-UART port alone does not supply host-port power. Follow
Espressif's board documentation; do not connect competing host power sources.

### Initial enumeration result

On the ESP32-S3-USB-OTG with a DigiRig connected directly, USB_DEV supplying
host power, and the radio off, the diagnostic found:

* CP210x `10c4:ea60`; the interface opened without sending CAT.
* Audio device `0d8c:013c`; its UAC1 descriptors advertise 44.1 and 48 kHz,
  16-bit samples, with one two-channel and one one-channel stream.

The host logged an endpoint-zero STALL before the devices enumerated; its cause
is not yet known. Enumeration does not establish that serial data or audio
streaming works. The second DigiRig has not yet been tested with this board.

With the radio in test mode and PTT disabled, the optional K3 diagnostic sent
`FA;` at 38400 8N1 and received `FA00050124970;` (50,124,970 Hz). This verifies
one CAT request and response. With the optional audio diagnostic, a subsequent
run captured 960,000 bytes in 10,002 ms at 48 kHz, mono, 16-bit, with no read
timeouts and a nonzero sample peak, while a CAT query also succeeded. This
does not establish audio quality, absence of dropped samples, sustained
operation, transmit-direction audio, half-duplex switching, full-duplex audio,
or TCI interoperability.

With periodic-OUT FIFO bias enabled, a simultaneous test captured 960,000 input
bytes in 10,004 ms with no read timeouts, accepted 1,943,040 silent output bytes
in 10,014 ms, and received a K3 CAT reply. Output bytes are accepted into the
driver's buffer, not proof of analog output or glitch-free delivery. The
default balanced FIFO rejected this DigiRig's 200-byte output endpoint; the
duplex-test overlay selects periodic-OUT bias.

With an ESP-IDF 6.1 environment:

```bash
idf.py set-target esp32s3
idf.py build
idf.py -p COM39 monitor
```

For the ESP32-S3-USB-OTG board, use a separate build/configuration:

```bash
idf.py -B build-otg -D SDKCONFIG=build-otg/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/sdkconfig.otg" build
```

For the optional K3 CAT test, use a separate build:

```bash
idf.py -B build-k3 -D SDKCONFIG=build-k3/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;config/sdkconfig.otg;diagnostics/config/sdkconfig.k3-test" build
```

For the K3 and receive-audio test together, add `diagnostics/config/sdkconfig.audio-test` to the
semicolon-separated `SDKCONFIG_DEFAULTS` list. Use a fresh build directory and
configuration when changing overlays. The diagnostic reports captured bytes,
peak sample magnitude and read timeouts; it does not save or play back the
captured audio.

Add `diagnostics/config/sdkconfig.audio-duplex-test` after `diagnostics/config/sdkconfig.audio-test` to additionally
enable silent USB audio output. Silence is sent on every connection; keep radio
transmission safely inhibited.

Before flashing, check the board's partition table, active application slot,
and bootloader compatibility. `idf.py flash` writes the bootloader and
partition table as well as the application; it is not an app-only update.

References: the local IC-905 band decoder's CP210x host implementation and
Espressif's USB host examples.
