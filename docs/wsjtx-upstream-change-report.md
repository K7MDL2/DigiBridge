# WSJT-X / Hamlib changes for DigiBridge

Prepared December 11, 2026 for discussion with the WSJT-X maintainers.
This is a change summary, not a publication or redistribution of beta source.
No branch has been pushed and no pull request has been opened.

## Summary and recommended disposition

The custom WSJT-X beta13 already supported native Hamlib network audio.
Our desktop changes fix CAT/audio control concurrency and Hamlib NET stream
reply/teardown bugs; they do not add a new audio feature or redesign the
waterfall. These fixes are plausible upstream contributions, subject to
maintainer review and checking whether their current development trees
already contain equivalent corrections.

| Change | Likely destination | Recommendation |
| --- | --- | --- |
| Complete CAT/audio control serialization using the existing per-RIG lock | WSJT-X | Strong PR candidate, including transaction-exclusion tests |
| Release polling locks between complete API calls | WSJT-X | Include with the concurrency fix; retain the bounded-admission regression |
| Ignore extended `stream_caps:` command echo during capability parsing | Hamlib | Separate NET-backend fix; check current upstream and add a focused regression before submission |
| Consume final `RPRT` for simple stream commands, including TX drain | Hamlib | Strong PR candidate with the real NET loopback regression |
| Send remote stream close before joining the UDP receiver | Hamlib | Strong PR candidate with the close-order regression |
| Existing Windows clock/FUNcube workarounds and patch-context adjustment | Build integration | Not a new DigiBridge feature; keep separate from functional fixes |
| Independent firmware RX UDP task | DigiBridge | Firmware-only correction, not a WSJT-X PR |
| Waterfall black fill/catch-up or history retention on resize | No new local desktop change | Discuss observations; no corresponding patch to submit |

The WSJT-X team may prefer carrying approved Hamlib patches or updating its
pinned dependency rather than waiting for a Hamlib release. That decision
belongs to the maintainers; a WSJT-X-only PR would not include the actual
Hamlib NET source fixes automatically.

## WSJT-X source changes

Base: `4f5ace673a93a90f91bd1cafe03e2eca001e1cb0` (3.3.0-beta13).

Local checkout: `D:\WSJT\wsjtx-audio-build\src`.
Local branch: `test/digibridge-native-audio`.
Saved commit: `9a0c704854b43e214865980429357eb447e1fd39`.

Production changes are confined to:

- `Transceiver/HamlibRigLock.hpp`: a shared RAII wrapper and invocation helper
  for Hamlib's existing recursive per-RIG API mutex; no new global mutex.
- `Transceiver/HamlibTransceiver.cpp`: guard frequency, split/TX-frequency,
  mode, PTT and Tune operations. Guard individual polling API transactions,
  including VFO, split, frequency, mode, PTT and meters, instead of holding
  the lock across the entire polling cycle.
- `Transceiver/HamlibStreamSession.cpp`: replace its private lock wrapper
  with the shared helper and explicitly guard native TX drain. Existing
  stream open/close and configuration guards remain.

This prevents CAT and audio-control readers from consuming each other's TCP
replies. Some relevant Hamlib split operations do not acquire the API lock
internally. Holding it across a whole polling cycle, however, delays stream
close/drain unnecessarily. Locks must not surround audio-worker joins or
session attach/detach. UDP PCM delivery does not require this CAT lock.

Tests added in the existing transceiver and stream-session test files cover:

- CAT polling/split transactions excluding competing audio control.
- Native backend TX drain excluding competing CAT control.
- Stream-control admission between polling transactions, with an under-500 ms
  bound. The whole-poll-lock baseline took 810 ms and failed.

The existing FUNcube Windows patch also received a context adjustment for
the pinned Hamlib headers. Another Windows patch has only residual working-tree
line-ending noise and was not included in the saved WSJT-X commit.

## Hamlib dependency changes

Actual compiled checkout: `D:\WSJT\wsjtx-audio-build\hamlib-lf-src`, not the
similarly named sibling checkout.

Base: `f8a546b94ba5f8735b29aea7551a635a7925b0ed`.
Local branch: `test/digibridge-native-audio`.

- `e4be7f4c`: preserves the already-applied WSJT-X Windows monotonic-clock and
  FUNcube HID compatibility patches. These were already supplied by the beta
  build and are not newly invented DigiBridge fixes.
- `dfaef2269b364087def1e70f71858ff9bd38abf2`: saves the three NET fixes in
  `rigs/dummy/netrigctl.c` and regressions in `test/test_rigctld_stream.c`.

The NET drain helper previously accepted an extended reply header as success
without consuming its final status. A retryable `RPRT -5` therefore became
false success and left unread data on the shared CAT connection. The fix
consumes the complete reply and propagates timeout, other errors, and malformed
status correctly.

NET close previously joined its UDP receiver before sending remote
`stream_close`. That receiver can wait one second, consuming DigiBridge's
fixed drain grace. The fix signals receiver stop, sends/parses remote close,
then joins before freeing session memory.

Actual NET callback tests fail before and pass after the drain-status and
close-order fixes. The capability-parser correction skips the extended
command echo rather than treating it as a capability.

Unrelated CRLF working-tree differences and local build logs were not committed.
The saved branch's diff against its base contains four substantive files,
not the hundreds reported by the unnormalized working-tree status.

## What was already present or was not changed

- Native Hamlib RX/TX controls and `WSJT_HAMLIB_STREAMING` support were already
  in beta13. We enabled the build option and linked matching streaming Hamlib.
- The detector's timing quarantine and period-start silence padding were not
  changed. Neither was the resize-preserving waterfall implementation.
- No stereo/IQ RX feature, resampler change, decoder change, or new network
  login feature was added.
- No firmware TX guard was relaxed to accommodate desktop timing.
- The temporary desktop logging INI is a diagnostic aid outside the source
  repositories, not a proposed upstream change.

## Validation and remaining qualification

The final installed custom executable has SHA256
`1e0fa9337d26eae4a58e4c08d17cca3e25b35a6ccc5daf17715c91bd0d01c979`.
The three targeted WSJT-X groups pass: transceiver, stream session, and audio
output. The actual Hamlib NET drain/close regressions also pass. Rollback
executables remain available in the isolated custom installation.

The P4 firmware separately moved RX UDP servicing off the blocking CAT owner.
Its CAT/PTT tests and three native audio groups pass; an independent fixture
delivers continuous PCM during a simulated 600 ms CAT block. The ESP-IDF
extension built the P4 RX/TX image successfully.

After operator flashing, repeated Tune and FT8 cycles returned promptly to RX
without stutter. The operator confirmed prompt K3 unkey, several calls and a
few completed QSOs, and clean TX tone on a monitor receiver. The previous
post-TX timing quarantine did not reproduce in these tests. Long-idle CAT
stability, endurance and deliberate hardware fault-path qualification remain
pending. These observations qualify the combined system, not each desktop
patch in isolation.

## Publication and maintainer discussion

The team's beta-publication rules have not been independently verified here.
Keep these branches and binaries local until the team confirms its approved
sharing/submission route. Do not publish a beta source tree, executable, patch
bundle or public PR merely because the fixes appear appropriate upstream.

Suggested discussion:

1. Describe the reproduced CAT/audio reply race and the two NET drain/close
   bugs, with failing-before/passing-after test results.
2. Confirm whether the current WSJT-X and Hamlib development trees still need
   the fixes and which branch/version the team wants targeted.
3. Confirm the approved way to share the minimal patches and test evidence.
4. Propose a focused WSJT-X concurrency PR and separate Hamlib NET fixes,
   excluding firmware changes, Windows workarounds and waterfall redesign.

See [development notes](development.md#native-hamlib-transmit-streaming) and
[bench evidence](../diagnostics/README.md#wsjt-x-beta13-direct-receive-audio).
