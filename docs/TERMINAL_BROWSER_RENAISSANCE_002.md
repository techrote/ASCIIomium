# Terminal browser renaissance 002 — increment 1 (Draft/HOLD)

Base: 4a274de57f21a5b7985aabd27814f14b1b4706a9. The P0 integration #45 merged the five historical donors.
#42, #43 and the final #44 are ancestors of main. Historical P0 source
a5b8eb9b7b1e7a3e32069393b1d75cd4cfd929de passed Windows run 43601392879,
28/28 Debug and Release and ten shutdown variants; accepted merge source
54ae4c52c3d9055c73e20621a265d71c79e8327b passed push run 45124800724.
Do not confuse the older before-created 0xC0000005 in run 41607422994
with a current-source reproduction. Preserve that run and all negative evidence.
This increment does not modify CEF lifecycle, input, sandbox, or permissions.

Implementation: optional quadrant and Braille masks with exact complementary
partition search over ideal samples, common geometry and quantisation,
unchanged half-block reference, CLI selection, encoder-labelled legacy and
canonical reports, idealized SVG mask coverage, and exhaustive synthetic
two-colour mask reconstruction tests in the existing render golden target.
A uniform cell is emitted as a space in the new modes only.
Bounded per-cell work: up to 7 or 127 nontrivial partitions, no queued frames,
no per-cell persistent storage, and no font-dependent assumptions.
The quantiser is applied after mask fitting, so indexed/quantised fitting is
not globally optimal in the final palette.

## Reproduction matrix (not run at authoring)

The additive `tools/verify_spatial_glyphs.ps1` protocol is invoked by the
existing telemetry qualification after its original assertions. It runs
15 source-matched private CEF cases (3 glyph modes; two static fixtures
at 20 FPS, motion at 20/30/60 FPS), retains partial failure checkpoints,
validates actual SVG/VT evidence, and records paired emitter and conversion
observations without conflating requested cap with physical refresh.
These are short 3–5 s qualification windows; the longer owner matrix below
remains required.

For each glyph mode (halfblock, quadrant, braille), run private local
flat-ui, raster-imagery and motion-scroll with identical 640x360 source,
160x50 cells, box/contain, 1024 colours, CEF 60, 20/30/60 output caps,
and 30-second bounded measurements. Compare full vs differential using
--compare-emitter; record source identities and final SVG/VT payload.
Example (from extracted portable package):

    .\browse.cmd --private --fixture motion-scroll --glyph quadrant --no-terminal --width 640 --height 360 --columns 160 --rows 50 --fps 30 --cef-fps 60 --colors 1024 --emitter differential --compare-emitter --benchmark 30s --report quadrant-motion.json --evidence-svg quadrant-motion.svg --vt-output quadrant-motion.vt

Repeat in physical Windows Terminal with --no-terminal/--columns/--rows
removed, record actual terminal geometry and display observations separately.
Headless bytes are serialized bytes, not console write throughput or display FPS.
Existing Windows workflow must pass the native golden tests, CEF lifecycle,
and clean extraction at exact new source before an owner candidate is admitted.

Increment 2 introduces opt-in exact source-difference reuse. A 32x32 tile
comparison of successive composited BGRA snapshots conservatively projects
changed tiles into terminal cells; neither hashes nor a latest-paint-only
dirty rectangle can create false cache hits. The cache is invalidated by
geometry, glyph, filter, colour mode, background or pixel format changes;
custom quantisers and oversized caches fall back to the complete renderer.
Limits: 32 MiB source copy and 250,000 cached cells; dense damage triggers
full conversion. Command overlays stay outside the cache.
--verify-incremental compares every resulting logical frame against the
full reference before serialization. CI includes three real CEF checks and
randomized padded-stride, coalesced-update and geometry/colour regressions.
This path still snapshots and composites the entire source; it is not
complete upstream dirty-region propagation or a proven speedup.

Increment 3 adds explicit Chromium find/next/previous/clear, zoom and
focused-frame editing commands, an accessible command reminder, and four
startup render profiles. Search terms and clipboard content are not serialized;
find callback observations and actual CEF zoom level are retained as scalar
evidence. Four local flat-ui qualification cases check actual CEF find/clear,
zoom-in/reset, all profiles and later CLI overrides. Physical clipboard,
selection, IME and usability remain unqualified.

Increment 4 uses an exact sufficient-statistics expansion for the original
spatial mask objective and preserves numerical mask order, tie behaviour,
rounded centroids and palette quantisation. Independent randomized
enumeration tests compare against the former per-sample objective.

The optional GDI-derived installed-font atlas uses measured 4x8 masks,
variance-based shortlist and quantized endpoint reconstruction. It draws
on PNG2ANSI src/core.js (tree 67ae97295ab9a9ab32fdee5410c2371e4b21ce87)
and PNGGPU overlay/src/gpu/reference_photo.js (tree
8b61018b27b890503b968d5937b08e858eea707a) as read-only mathematical
references. It is a native implementation, not copied donor code. The
detached GlyphAtlas API consumes immutable grayscale coverage and RGB
samples, with no browser or console dependency. Optional linear-light
sampling, 5-bit representative Oklab palette lookup and spatially fixed
Bayer dithering are separately selectable. Actual font coverage is recorded
as a fingerprint; terminal font matching/readability still needs physical
observation. Two additional CEF visual cases check actual atlas capture
and the combined colour/linear/dither path with exact incremental oracles.

Open work: calibrated terminal-font matching, quantified visual quality and
temporal stability, upstream damage propagation, multimedia fixtures and a
broader detached integration interface. Actual terminal
captures, physical startup/restoration, repeated lifecycle, and owner soak
are not established by this source change. Existing CEF sandbox-disabled
development posture remains; no public-release claim.
### Retained adverse runtime evidence

- [47435617581](https://github.com/techrote/ASCIIomium/actions/runs/47435617581) (`acaec103`): Debug and Release 28/28, failed download-default-denial; server recorded no /download request. Archive SHA-256 `45316180ab732346ddd59e90069ccdc680aaaf9239064d62d30344ce984087f9`.
- [47436219755](https://github.com/techrote/ASCIIomium/actions/runs/47436219755) (`2b68c43`): Debug and Release 28/28, denial passed, controlled destination failed with no download-policy result. Archive SHA-256 `c0ce48ca7c9d6b63ab27a96285f0fd8b8274c6f8080ae4a600d26c6a940b1c78`.
- Both failures reported clean CEF shutdown, complete private-profile removal and no callback failure. The missing click/dispatch acknowledgement is an evidence gap, not proof of a broken policy or proof of an input race. Added bounded pre-click pointer-move readiness, trusted DOM pointer-down/click acknowledgement, a single actual click, and per-scenario HTTP request deltas; retained the policy, exact bytes, controlled destination and denial/no-write assertions. Fresh exact-head Windows qualification required.

### Local creative fixture

`--fixture creative-lab` is an offline, packaged Canvas/SVG/VP8/interactive-note application. Its original generated video is 32×24, six frames at 6 FPS, SHA-256 `343404e9cdfa37a15d3a2daa5d8731d989d5cee17c78bd954ec61cc092642288`; generated using FFmpeg `testsrc2=size=32x24:rate=6:duration=1`, libvpx VP8, no audio or external media. The real CEF loopback probe requires changing Canvas samples, distinct decoded video frames, bounded OfflineAudioContext oscillator samples, and actual WebGL/WebGPU clear/readback if the context/device is available. Unavailable capability is explicitly distinguished from failed readback or timeout. Interactive note buttons activate an AudioContext only after trusted input; offline synthesis is not physical audio output qualification. The live headless fixture checks source identity, advancing presentation and clean private exit; package extraction adds a bundled executable-relative creative smoke. No GPU switches, device permissions, terminal font settings or upstream files changed.

### Qualification recovery, 5 December 2026

- Run 47438012809 at 7476229 passed both 28/28 native suites and the complete inherited real-CEF runtime suite (including both trusted download gestures, exact controlled bytes, default denial/no-write, and all ten shutdown variants). Verified runtime archive SHA-256 0f7dc930290964b03dd336c66bb3b5d05f1a289152ce919a5a69e1740dfd22c4.
- The same run passed 15/15 spatial cases and 331/331 exact incremental frames (117 half-block, 115 quadrant, 99 Braille); telemetry archive SHA-256 be9b787d38216e80f29ae6cf640c40d515a2367bf8ef5706fc9b85df18a11033. The subsequent find gate failed despite a final callback with one match and ordinal 0. Pinned CEF source [find_handler_unittest.cc](https://github.com/chromiumembedded/cef/blob/f059e67/tests/ceftests/find_handler_unittest.cc) explicitly expects that exact zero-based ordinal. Repair the test to require exactly one result, zero ordinal, final callback and one request; display a one-based position only when raw ordinal is in range. Preserve the raw ordinal in JSON.
- Run 47438598358 at 58cafbf failed Debug compilation, C2001 at browser_runtime_probe.cpp:415 (unterminated creative report literal). Correct the literal and preserve allowlisted capability failure outcomes, without accepting failed or timed-out GPU work as unsupported.
- Add paired renderer-only elapsed measurements on identical composed source buffers: incremental cache operation (including cache housekeeping), and full renderer reference operation, timed separately in verification mode. Order is fixed and includes cache warming effects; these are not complete pipeline throughput measurements. Four forced frozen-page repeat cases require identical-source reuse and full-oracle agreement including the measured atlas. Static stability is not proof of perceptual motion stability.

### Second recovery checkpoint, 5 December

- Run [47454814327](https://github.com/techrote/ASCIIomium/actions/runs/47454814327) at 1e0f5db: both native suites passed; 27/27 runtime records, including all 10 shutdown variants and the creative probe (Canvas, VP8, offline audio and WebGL passed; WebGPU unavailable). Runtime archive SHA-256 41593cabc19d090123e4c2335a5a7bb6052a1e54ea3ae9a1cbf6a5c110cd7c76 verified, exact revision/tree and unchanged runtime-probe executable hash. All 15 spatial case reports, SVGs and VT snapshots verified (45 digests) in archive acfe5cadb9ed8eed413251a7d3af49499616ddfc7ae7c76022d400a0df3eaf75. Half-block paired renderer report has 114/114 equality frames, 568960/912000 cells reused, 2.159046 ms incremental mean vs 4.666872 ms full reference mean. The gate failed because it read mean_ms rather than average_ms, corrected in 533805f. The run is not a cumulative pass.
- Run [47454851238](https://github.com/techrote/ASCIIomium/actions/runs/47454851238) at 533805f: both native suites passed, but the navigation recovery probe failed after eight title-based transitions. Verified runtime archive f5e88bf7a402bf61cd33072ec4a9082dabaa403a8d5950f9dcc1e73b24b8f426. Loopback server observed exactly one /recovered request; CEF closure/profile cleanup succeeded without callback failure. The old report did not identify which final URL/status check failed. Do not infer a definitive production callback defect or merely dismiss it as flaky.
- Recovery witness now waits for the same distinct title, exact address, HTTP 200, load complete/idle and cleared error state together, within the existing 12-second pump deadline. One recovery navigation only, all eight transitions still required; bounded scalar observations retained on failure, including previous error and current HTTP status. The independent Python harness validates the entire witness and exact single server request. No runtime production code or security policy changes. After all native/live-input prerequisites pass, differential and telemetry campaigns may execute even if the browser-runtime probe fails, retaining separate evidence; any failed step still fails the workflow and blocks package publication/extraction.

### Full renderer campaign and policy-probe recovery

- Exact b4047d6 run [47465023813](https://github.com/techrote/ASCIIomium/actions/runs/47465023813) passed Debug/Release 28/28 each, inherited differential qualification and all 29 expanded rendering/telemetry cases: 15 spatial, three incremental, four static-repeat, four browser-control, two visual and one creative. Runtime archive SHA-256 f9f94f371e31dacd12705e548653488e4bf6016e52da7cc45e0b80450ba17e23 and telemetry archive SHA-256 63798ec3c046305f5d3f6ff2ecb754e4be2d2ccdbdc96caef9f2e562e247ec0d verified. Navigation recovery observed every required predicate after 17 samples (prior network error -324, HTTP 200, error code 0).
- 321/321 animated incremental equality comparisons: half-block 2.019383 ms vs 4.486203 ms full; quadrant 2.674060 vs 6.129012 ms; Braille 5.344645 vs 12.019578 ms. Another 86/86 static-repeat and 6/6 visual experiment equality comparisons passed. Installed Consolas atlas measured 95 masks, 13x28 pixels, fingerprint 0770b4d689f3305d. These are hosted headless renderer-only measurements, not physical terminal refresh or a new default selection.
- The run failed at popup-permission-denial: 12-second wait for JS promises expired; denied_popups, denied_permissions and denied_media were all zero, no /popup request, clean closure/profile removal and no callback failure. No proven causal input diagnosis from that older report. Package and extraction remained skipped. Introduce the already-qualified download-style trusted readiness/press/click handshake for the policy fixture, and share its probe-only implementation without changing the download acceptance conditions. A cumulative, strictly allowlisted title ledger retains each popup/notification/geolocation/media outcome (pending/denied/not-denied/error/timeout); all four must explicitly be denied, plus the original three host counters and no server popup request. Only non-activating readiness moves may repeat; one press/release, no permission or popup retries. Existing permission and download implementations, fake-device policy fixture isolation and security defaults unchanged. Fresh exact-head qualification required.
