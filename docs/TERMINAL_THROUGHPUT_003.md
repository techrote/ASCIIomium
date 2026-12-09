# Terminal throughput work for Renaissance 003

Status: experimental, Draft / HOLD. The live CEF pixel pipeline and inherited
development security restrictions remain in force. Physical Windows Terminal
performance and appearance require the separate owner acceptance.

## Preserved authority and optional policies

The reference is PR #46 source
935d90461b8c9a2f2edc04391d54a0656690f593, tree
82d9cbfd80d4bb4e20f87d35f43bf13437abcd02.

| Change | Default/reference behavior | Optional behavior | Correctness authority |
| --- | --- | --- | --- |
| VT sequence construction | Direct decimal/UTF-8 append replaces stream temporaries without changing legacy full or differential bytes | None required | Historical full serializer byte oracle and complete terminal replay |
| Frame pacing | --pacing completion preserves completion plus one frame interval | --pacing deadline schedules against the frame start and clamps overruns to completion | Scheduler virtual-clock tests; source generation counters remain authoritative |
| Differential transport | --emitter differential preserves reference encoding | --emitter compact combines changed foreground/background SGR and selects shorter explicit cursor movement | Independent delayed-wrap VT replay against full frames |
| Renderer reuse | Full rendering remains available | Existing --incremental remains opt-in | Existing incremental/full oracles; unchanged cell representation |
| Output failure | Full payload drains through short writes under the output lock | No asynchronous queue or dropped-region policy was added | Failed, zero or over-reported progress invalidates normal output; restoration is still attempted |

The previous terminal frame is committed only after the selected payload has
been written successfully. Output failure never advances that authority.
Resize, explicit settings changes and terminal invalidation require a full
reconstruction. A failed transport ends the current run; resuming from a
partially written VT stream is not claimed as a recovery mechanism.

Compact output begins with an explicit cursor position and establishes colors
independently. It terminates at home with reset SGR. Cursor selection uses
standard CSI H, C, D, E, F and G and accounts for pending right-margin wrap.
No implicit newline or wrap traverses a row boundary. Indexed colors retain
explicit 38;5/48;5 semantics, including indices 0–15.

The compact width allowlist is printable ASCII, Latin-1 U+00A0–U+00FF except
soft hyphen U+00AD, block elements U+2580–U+259F and Braille U+2800–U+28FF.
Every current cell is checked, including unchanged cells. This is an encoder
assumption, not verification of an installed terminal font. Combining marks,
wide CJK, emoji and arbitrary Unicode are not admitted to this path. Adaptive
renderer candidates are a subset of these allowed families.

## Why completion pacing reduces achieved rate

With completion pacing, frame work is followed by a complete idle interval.
For work cost w seconds and requested cap f, the limiting regular period is
approximately w + 1/f. Start-deadline pacing changes that to approximately
max(w, 1/f), provided a changed source is available. CEF callbacks,
message-loop cadence, serialization, terminal writes and machine load can
lower the observed rate further.

This is a structural contributor to the historical full-render ceiling, not
attribution of the entire ceiling to one component. Scheduler tests use virtual
time; their counts are behavioral proofs, not measured browser or terminal
FPS. Deadline pacing accumulates no catch-up debt, manufactures no unchanged
frames and suppresses no changed regions.

## Matched real-CEF campaign

Build the candidate and preserved reference as separate Release x64 builds
using the same pinned CEF distribution. The baseline CMake configure accepts
-DASCIIOMIUM_CEF_ROOT=...; its source need not change. Stage complete
executable-relative runtime and fixture directories, then run:

    python tools/verify_live_throughput.py --candidate build/bin/RELEASE --reference reference-build/bin/RELEASE --output build/live-throughput --expected-revision CANDIDATE_SHA --expected-tree CANDIDATE_TREE

The harness freezes these comparison rules before examining measurements:

- Eight workloads: frozen flat-ui and live motion-scroll, each at 120×40 with
  half-block, quadrant and Braille; motion half-block also uses 80×25 and 160×50.
- Every run uses source 640×360, requested terminal and CEF caps of 60, palette
  1024, box sampling, contain fit, cell aspect 0.5, baseline quantization and
  no dither.
- Four variants run forward then reverse: reference completion/full, candidate
  completion/full, candidate deadline/full, candidate deadline/compact/
  incremental. Each lasts 2000 ms; 64 real processes are planned. Initialization
  and cleanup add time outside the measured loop.
- Only the completion/full pair is a same-policy source comparison. Deadline
  and compact/cache changes are labelled separately.
- Both builds enable telemetry. Per-frame independent replay, paired
  serialization, incremental verification and forced periodic repaint are
  absent from performance runs. Final full-VT export occurs after measurement.
- Exact final full-VT equality is required across all eight runs of each frozen
  case. Motion processes have independent clocks; their frames are not paired.
- The two HTML fixtures, shared CSS and JavaScript must match the preserved
  donor's Git blobs. Each complete manifest SHA-256 must match its own report.
  Staged libcef.dll hashes, pinned CEF/Chromium identity and clean source
  identities are verified.
- Successful load, callbacks, private-process cleanup, source/frame accounting
  and headless-output contracts remain gates. Failures and raw stdout/stderr
  are retained. Process/cleanup failure stops further launches.
- Slower observations remain in the summary. No machine-speed threshold
  converts a noisy measurement into a passing performance assertion.

The summary records raw report/VT hashes, achieved rendered and emitted FPS,
serialized bytes, source/coalescing/tail counters, CPU time, working set,
private bytes and stage timing. Counts and means use actual denominators.
Per-run p50/p95/p99 values stay separate; quantiles are not averaged into a
claimed pooled percentile.

The reference reports p50/p95 conversion and serialization timing. It lacks
p99 and source-acquisition, composition, fitting, complete-frame and
frame-start-interval series. Those remain unavailable. Additional candidate
clocks mean instrumentation cost differs. Windows process measurements cover
the browser process and exclude CEF children. Headless runs serialize bytes
but perform no terminal writes or flushes. Static demand-limited FPS is not
sustained rendering capacity. Two short repeats are diagnostic observations,
not confidence intervals.

## Additional ten-second motion control

The original two-second campaign remains the primary, unchanged 64-run
protocol above. It retains every negative observation. A separate control was
declared after inspecting its short-run timing uncertainty: on corrected source
`1d35f9fb61c9d949e5b184e1b31c907989ff993a`, one half-block 120×40
candidate completion/full run recorded a 647.5269 ms frame-start p99 while its
complete-frame p99 was 5.8890 ms. The mean FPS of that two-repeat same-policy
comparison regressed from 37.720 to 33.233. These observations do not identify
whether the gap came from the CEF pump, initial page loading or host scheduling.
The raw original campaign is retained as Actions artifact
`16235487303`, archive SHA-256
`43c576b21263eaf0ee78dc91989c1f85f6a6c65fbf30fa934623bf782e3d7604`;
its summary SHA-256 is
`d1ec1d78d2ed420125e99ca8ad0a11c3e2ea718c9c2f630b57ad1f50600d1c4d`.

Run the additional control into a fresh, separate output directory:

    python tools/verify_live_throughput.py --candidate build/bin/RELEASE --reference reference-build/bin/RELEASE --output build/live-throughput-10s --expected-revision CANDIDATE_SHA --expected-tree CANDIDATE_TREE --duration-ms 10000 --workload motion-120x40

This selects the existing motion-scroll fixture at 120×40 for half-block,
quadrant and Braille: four existing policy variants, two forward/reverse
repeats, 10,000 ms per measured render-loop interval, and 24 real processes.
Source dimensions, glyph/color/sampling policy, CEF cap, diagnostic exclusions,
runtime custody and failure criteria remain the same. The original 35-second
per-process deadline includes startup and cleanup outside that interval.

There is **no trimmed warm-up and no discarded sample**. The longer interval
helps assess how strongly early gaps influence a two-second average; it does
not by itself assign the cause of a stall. The summary explicitly labels the
additional control. Never pool these observations with the original campaign
to hide a slower case, and never replace its raw reports. This motion-only
control contains no frozen full-VT comparisons; those remain required in the
original 64-run campaign. Dynamic cross-process frames still have independent
animation clocks.

Only the declared 2000 and 10000 ms durations and the `all` and
`motion-120x40` workload selectors are accepted. Defaults preserve the
original plan and exact command arguments. Unit tests retain checksums of both,
test all 24 longer commands and reject short-duration reports or incorrect
rate denominators presented as the longer control.

When the source reports the additional loop diagnostics, the campaign preserves
each run's CEF message-pump mean, retained p50/p95/p99, all-loop maximum,
first completed-frame latency and maximum frame-start interval. Pump sample
counts must equal main-loop iterations; maxima and totals must fit their
measured render-loop interval. Historical reports without these fields keep
null values. No percentile is pooled or substituted for an all-loop maximum.
Pump duration is wall time and includes host scheduling pauses during the call;
it is not exclusive CEF CPU time. First-frame latency begins with the render
loop and includes the wait for the first presentable paint, but excludes CEF
initialization. The probes add two clock reads per main-loop iteration when
telemetry is enabled; that additional candidate instrumentation is declared.

## Serializer and independent replay tools

    build/bin/RELEASE/asciiomium_vt_throughput_benchmark.exe --json build/vt-throughput.json --samples 120 --colors 1024
    python tools/verify_vt_throughput.py --input build/vt-throughput.json --output build/vt-throughput-validation.json --require-windows-metrics
    build/bin/RELEASE/asciiomium_vt_corpus.exe --output build/vt-corpus.jsonl --frames 1000
    python tools/verify_vt_replay.py --corpus build/vt-corpus.jsonl --report build/vt-corpus-independent.json

The serializer tool embeds the historical serializer implementation in a
benchmark-only namespace. It compares that algorithm with the current
implementation in one binary on the same immutable cells, alternates call
order and asserts every full byte equality. Twelve cases cover 80×25,
160×50 and 240×70 with static UI, scrolling text, dense motion and small UI
patches. Raw timings, bytes and negative cases are retained. It measures
neither CEF nor terminal IO and makes no achieved-FPS claim.

The corpus exports immutable cells, full output, reference differential output
and compact output for an independent Python terminal model. Cases include
palettes, resize/shrink/grow, Unicode family transitions, pending right-margin
wrap, repeated frames and corruption before full repaint. The decoder tracks
default color separately from indexed colors, requires complete ordered
records, and checks end cursor, SGR and wrap state. Negative tests reject lost
damage, missing clear/reset, invalid controls and bounds, and truncated or
reordered evidence.

## Retained hosted observations

A hosted Linux GCC C++20 -O2 serializer run retained 120 observations in each
of 12 cases, with **1440 exact historical/current full-payload equalities**.
Raw report SHA-256:
7209c3ff1946ed392ca03696f7b23fd042de89cc0a7720a229dafb962ad4ccfb.
This serializer-only run used specialist checkpoint
1b018d312b15c3128ae1cf613660655d566baffc. The executable did not embed the
optimized source identity, so source-matched Windows CI remains stronger
product evidence.

Dense-motion full-serializer means were 11.564→2.399 ms at 80×25,
45.443→9.969 ms at 160×50 and 47.371→10.155 ms at 240×70. Variable machine
load was evident; these numbers do not establish browser speedup. The 80×25
mixed-UI case was slower, 0.161→0.189 ms. Compact planning was slower in
several cases. All observations remain in the raw report and validator summary.

A 1000-frame generated corpus passed **2000 independent full-reference
equalities**, one reference-delta and one compact replay per frame. It
contained 19,172,303 full bytes, 3,341,098 reference differential bytes and
3,088,544 compact bytes: approximately 7.56% fewer compact bytes than
reference differential bytes. Corpus SHA-256:
893857318702a4039fe8f65302ac47b7dcf4d60ad467427fcf3ac7211159afc6.
The independent receipt also preserves decoder negative controls.

These are specific retained observations. Earlier measurements lost during
host reconnection are not evidence for this candidate. Installed-font
appearance, terminal transport latency, real scrolling/typing, clipboard,
restoration cycles and the physical 30-minute interaction soak remain separate
Windows Terminal acceptance work.

## Current interactive diagnostics

The ordinary perf command reports completed-frame FPS, selected encoded KiB/s,
cell reuse and complete-frame p95 over a trailing two-second window. The window
uses a fixed 512-entry ring and no per-frame allocation. It resets after a
committed rendering-settings change or terminal geometry invalidation, so a
previous mode does not contaminate the displayed current rate. Warm-up and idle
states are explicit. Clock regression, counter overflow or capacity loss make
derived metrics unavailable until a complete valid window is available again.
Encoded bytes do not establish terminal transport or flush throughput.

## Retained hosted corpus files

These raw files retain the noisy hosted Linux serializer experiment described
above. They are separate from the source-matched Windows browser campaign:

- [Raw 1024-colour VT measurements](evidence/renaissance003/linux-vt-throughput-1024.json).
- [Measurement contract validation](evidence/renaissance003/linux-vt-throughput-1024-validation.json).
- [Independent terminal replay receipt](evidence/renaissance003/linux-vt-corpus-replay.json).
