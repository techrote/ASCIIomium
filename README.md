# ASCIIomium

**A real Chromium browser, rendered through terminal cells.**

ASCIIomium is an experimental Windows terminal browser: Chromium Embedded Framework (CEF) renders a normal webpage off-screen; ASCIIomium converts the resulting pixels into quantised colour plus Unicode glyphs; Windows Terminal displays the result using VT/ANSI escape sequences; keyboard and mouse input are mapped back into CEF.

The project intentionally begins with the simplest end-to-end path that can become genuinely interactive:

```text
CEF / Chromium
    |
    | off-screen paint callbacks
    v
BGRA framebuffer
    |
    | resample + quantise + cell encode
    v
terminal cell grid
(glyph + foreground + background)
    |
    | VT/ANSI output
    v
Windows Terminal
    |
    | keyboard + VT mouse reports
    v
input mapper
    |
    v
CEF browser events
```

The initial visual baseline is **half-block rendering** (`▀`/`▄`): each terminal cell represents two vertically stacked colour samples, one in the foreground colour and one in the background colour. This provides useful apparent resolution while remaining deterministic, simple, and fast enough to optimise.

## Project intent

ASCIIomium is not a text-mode HTML renderer and does not reinterpret page semantics. Chromium remains authoritative for HTML, CSS, JavaScript, layout, fonts, canvas, SVG, media, networking, cookies, storage, and browser behaviour. ASCIIomium is a strange display-and-input adapter attached to a real browser engine.

That distinction is deliberate. Rendering experiments consume actual CEF pixels; browser interaction remains native Chromium behavior. Qualification uses controlled local fixtures while the development security boundary remains in effect.

## Current bootstrap

The implementation now has a reproducible Windows x64 C++20/CMake foundation, an RAII terminal-runtime layer, a deterministic offline framebuffer-to-cell renderer, explicit true/16/256/512/1024 colour modes, a reference full-frame VT serializer, a versioned local Chromium fixture corpus, a machine-readable benchmark harness, real CEF CPU off-screen rendering, and the first **live Chromium → terminal** pipeline.

It pins CEF `151.3.17+gf059e67+chromium-151.0.7922.138`, captures newest-frame BGRA pixels from Chromium `OnPaint` callbacks, composites CEF popup widgets, converts them through the existing half-block renderer, quantises to the selected colour mode, and continuously serialises the resulting `TerminalFrame` to Windows Terminal. The live scheduler deliberately keeps only newest-frame semantics: source paints may run faster than terminal output, but superseded generations are coalesced instead of queued.

The practical live default is **U+2580 half-blocks, box-average sampling, 1024 colours, a 20 FPS terminal cap, a 60 FPS CEF OSR cap, aspect-preserving contain fit, and a 0.5 cell width/height ratio**. Static pages stop producing terminal frames once the source stops changing; terminal resize republishes the shared viewport transform and forces a resample without inventing a browser frame or resizing the fixed CEF viewport.

The live input stack now decodes keyboard/UTF-8 plus SGR terminal pointer reports and forwards them into CEF. Pointer precision is intentionally terminal-cell granular and uses the same authoritative viewport transform as rendering.

## Renaissance 003 — experimental / Draft / HOLD

This candidate extends the independently qualified [PR #46](https://github.com/techrote/ASCIIomium/pull/46) reference at source
`935d90461b8c9a2f2edc04391d54a0656690f593`, tree
`82d9cbfd80d4bb4e20f87d35f43bf13437abcd02`. The [retained predecessor work and qualification receipts](https://github.com/techrote/ASCIIomium/blob/935d90461b8c9a2f2edc04391d54a0656690f593/docs/TERMINAL_BROWSER_RENAISSANCE_002.md)
describe that predecessor; its December 5 results are not measurements of this candidate.
Legacy half-block, quadrant, Braille and ASCII-atlas rendering remain available.
New adaptive algorithms and transport/scheduling choices are opt-in.

Use the bundled local fixtures for evaluation. This remains an unsigned,
sandbox-disabled development browser with the existing navigation, popup,
permission, media, download and runtime-custody boundaries. No physical Windows
Terminal performance or readability acceptance is implied by the mode names.

```powershell
.\build\bin\RELEASE\asciiomium_live.exe --private --fixture render-lab `
  --render-profile ui --render-settings .\build\owner-render-settings.txt `
  --report .\build\owner-render-lab.json
```

Press **Ctrl+Alt+O**, enter one command, then press Enter:

| Command | Rendering policy |
| --- | --- |
| `render profile reference` | Original half-block defaults, 1024 colours, full VT, completion pacing and a 20 FPS cap. |
| `render profile ui` | Adaptive UI quality 1, 1024 colours and a 30 FPS cap. |
| `render profile detail` | Adaptive detail quality 2, true colour and a 30 FPS cap. |
| `render profile smooth` | Legacy half-block pixels, 1024 colours and a 60 FPS cap. |

The three new profiles select incremental rendering, compact VT and deadline
pacing. Caps are requests, not achieved rates. `smooth` keeps the cheaper
half-block renderer; select `render glyph adaptive-motion` to try the separate
adaptive motion algorithm. The historical `text`, `photo`, `motion` and `art`
profiles are still available. Startup profiles precede explicit overrides;
later flags win.

Use `render quality 0`, `render quality 1` or `render quality 2` to adjust adaptive
sampling/candidate budgets. Other controls include `render filter linear-box`,
`render emitter compact`, `render pacing deadline` and `render fps 30`.
`render show` displays settings. `perf` reports completed-frame rate, encoded
KiB/s, cell reuse and frame p95 over the most recent two seconds, with warm-up
and idle states identified. Settings and geometry changes reset that window.
Encoded bytes describe VT payloads, not measured terminal flush throughput.
`render defaults` restores the original policy.

Adaptive modes use disclosed structural masks when font identity is unknown.
After selecting a profile, `render font Consolas` measures that installed font
through GDI; `render font auto` returns to the structural fallback. The process
checks glyph availability and cell advance, but GDI coverage does not establish
Windows Terminal's font rasterization or single-cell appearance. Compare actual
readability, including cases where half-block is clearer.

`render save` writes rendering preferences only when an explicit
`--render-settings PATH` was supplied; restart with that same path to reload
them. Command editing supports UTF-8, cursor movement and bounded session-only
Up/Down recall. `undo` and `redo` join the existing focused-frame editing
commands. Native pointer handling tracks admitted capture, outside release,
double/triple clicks and viewport changes; the local `interaction` fixture
exercises a real child-frame editor.

See the [adaptive renderer contract](docs/ADAPTIVE_GLYPHS.md),
[terminal throughput contract and evidence](docs/TERMINAL_THROUGHPUT_003.md),
[integration and comparison rules](docs/TERMINAL_BROWSER_RENAISSANCE_003.md),
and [physical owner acceptance procedure](docs/OWNER_TERMINAL_ACCEPTANCE_003.md).
Exact-source automated receipts and retained failures govern qualification.
Installed-font appearance, real clipboard/typing/scrolling, ten visible
restorations, resize and a continuous 30-minute physical session remain separate
owner gates. The portable evaluator also carries the owner procedure and original
failure receipts for offline use.

## Run the live browser

Build Release, open Windows Terminal in the repository, and run:

```powershell
.\build\bin\RELEASE\asciiomium_live.exe
```

The default target is the bundled animated `motion-scroll` fixture. An explicit equivalent is:

```powershell
.\build\bin\RELEASE\asciiomium_live.exe `
  --fixture motion-scroll `
  --width 960 --height 540 `
  --fps 20 --colors 1024 --filter box `
  --fit contain --cell-aspect 0.5
```

Press **Ctrl+Alt+Q** to exit interactive browser mode. Ctrl+C is forwarded to Chromium. The terminal session restores SGR state, mouse-tracking modes, cursor visibility, alternate-screen state, console modes and code pages during normal teardown.

**Ctrl+Alt+O** opens the temporary command row. Commands include `open URL`,
`back`, `forward`, `reload`, `hard-reload`, `stop`, `status`, `repaint`, and
`quit`. Enter submits; Escape cancels. Persistent profiles default to
`%LOCALAPPDATA%\ASCIIomium\Profiles\Default`; choose `--profile DIR` for an
isolated profile or `--private` for disposable browsing state. Downloads are
disabled unless you explicitly select `--downloads DIR`.

See [Browser runtime](docs/BROWSER_RUNTIME.md) for the exact navigation,
profile, popup, download, permission and TLS policies and qualification gates.

A second controlled local page uses the same live browser path:

```powershell
.\build\bin\RELEASE\asciiomium_live.exe `
  --private --fixture render-lab `
  --fps 15 --colors 1024
```

Keyboard and pointer forwarding are available in the live browser. Windows Terminal SGR mouse tracking uses all-motion mode for hover plus cell-granular click/wheel mapping; full IME and richer selection/clipboard coexistence remain later work.

For deterministic CI/benchmark runs, `--no-terminal` executes the same CEF → popup composition → half-block → colour quantisation → VT serialization path while skipping only the final console `WriteFile`. It can emit JSON metrics, a logical-frame SVG, and the exact final VT payload:

```powershell
.\build\bin\RELEASE\asciiomium_live.exe `
  --fixture motion-scroll `
  --width 640 --height 360 `
  --columns 120 --rows 40 `
  --fps 20 --cef-fps 60 --duration-ms 2000 `
  --no-terminal `
  --report .\build\live.json `
  --evidence-svg .\build\live.svg `
  --vt-output .\build\live.vt
```

See [`docs/LIVE_PIPELINE.md`](docs/LIVE_PIPELINE.md) for scheduling, popup composition, diagnostics and shutdown contracts.

### Experimental spatial glyph modes

The default `--glyph halfblock` delegates to the unchanged deterministic
half-block renderer. Opt into `--glyph quadrant` (2×2) or `--glyph braille`
(2×4) for pixel-derived binary masks and two colours per terminal cell.
Both share the browser/input viewport, sampling, colour quantiser, popup
composition, and full/differential emitters. No DOM or browser policy changes.

Suggested local-fixture comparisons (not validated performance presets):

```powershell
.\browse.cmd --private --fixture flat-ui --glyph quadrant --colors true --emitter differential
.\browse.cmd --private --fixture motion-scroll --glyph braille --colors 1024 --emitter differential
.\browse.cmd --private --fixture raster-imagery --glyph halfblock --colors true
```

Spatial masks minimize a contrast-weighted encoded-RGB two-centroid error
before colour quantisation, with deterministic ties and a preference for a
smaller foreground mask. This is not calibrated perceptual colour or
font-atlas fitting. Braille has font-dependent dot coverage; SVG evidence
is an idealized logical reconstruction, not a physical terminal capture.
Reports identify the actual encoder. Real terminal readability, throughput
and font coverage require qualification on the target Windows Terminal.

### Measured font atlas and optional colour experiments

`--glyph atlas --atlas-font Consolas` measures installed fixed-width ASCII
glyph coverage using a read-only GDI memory surface and fits actual 4×8
coverage masks to source pixels. Missing or proportional fonts fail rather
than silently substitute. Select a matching font in your existing terminal
profile if desired; the program does not change machine/terminal settings.
The derived coverage is a GDI grayscale approximation, not a capture of
Windows Terminal's renderer or a redistributed font file. Reports identify
font, dimensions, coverage fingerprint and glyph count.

`--filter linear-box` averages in linear-light sRGB, while `--quantizer oklab`
uses an approximate 5-bit/channel nearest-Oklab lookup into the existing
palette. `--dither 0..32` applies a fixed Bayer encoded-RGB offset to
quantized content samples; it does not add temporal randomness.
Baseline box/colour/half-block behaviour remains unchanged unless opted in.
Atlas matching is experimental and may be slower; qualify actual
readability and appearance before treating it as a default.

### Browser commands and session rendering profiles

Open the command row with Ctrl+Alt+O. Besides existing navigation commands,
`find TEXT`, `find-next`, `find-prev`, `find-clear` use Chromium's
native find-in-page support; `zoom-in`, `zoom-out`, `zoom-reset` use its
native zoom APIs. `copy`, `cut`, `paste`, `select-all`, `undo` and `redo` are explicit
focused-frame editing requests, not direct OS clipboard access. Type
`help` for a concise command reminder. No search or clipboard content is
written to reports. Physical selection, clipboard and IME validation remains
an owner-terminal gate.

Optional startup profiles (place before explicit overrides; later flags win):

| Profile | Glyph | Colour | Requested cap |
| --- | --- | --- | --- |
| text | quadrant | true | 20 |
| photo | half-block | true | 20 |
| motion | half-block | 1024 | 30 |
| art | Braille | 1024 | 20 |

Profiles use box filtering and differential output, and do not automatically
enable incremental conversion. These are exploratory presets, not measured
optimal configurations. The default reference remains unchanged.

### Exact incremental glyph rendering (opt-in)

`--incremental` compares successive composed source snapshots in 32x32
pixel tiles and recomputes only conservatively affected terminal cells.
The original full renderer remains the reference and default. Add
`--verify-incremental` for a per-frame full-reference equality check
(includes extra conversion work). The cache excludes command overlays,
invalidates on geometry/encoder/filter/colour changes, and falls back to
complete conversion when dense damage or storage limits apply. Because
comparison uses the actual newest composed image, it does not assume
CEF's most recent dirty rectangle includes intermediate coalesced paints.
Reports include sampled/reused cell and verification counts.
Performance improvements must be measured; this does not avoid full
source copying or popup composition.

### Differential output (opt-in)

`--emitter differential` emits changed terminal-cell runs using cursor/SGR/glyph
byte costs; `--emitter full` remains the default reference path. Use
`--full-repaint-ms 10000` for periodic reconstruction after possible output
corruption. Resize always reconstructs. `--vt-output` remains a standalone
full-frame snapshot even when the live output is differential.

For measured comparisons, add `--compare-emitter --duration-ms 4000 --report
build/differential.json`; both serializers then consume the identical logical
frames, with their additional comparison work reported separately. Headless
differential sessions require a positive duration because unchanged frames
produce no nonempty output to advance `--max-frames`.

See [`docs/DIFFERENTIAL_OUTPUT.md`](docs/DIFFERENTIAL_OUTPUT.md) for the replay
tests, 160x50 byte benchmarks, CEF qualification command, metric definitions and
outstanding physical Windows Terminal gate.


### Bounded runtime benchmarks

`--benchmark 30s --report build/benchmark.json` runs for a bounded interval and
adds versioned telemetry to the existing live report. Use `--no-terminal` for
CEF/serialization benchmarks; real terminal-write measurements then remain
null. `--telemetry off` disables stage timers and process probes while retaining
normal frame scheduling and byte accounting.

Reports include build/source/CEF/Chromium identity, reproducible render settings,
whole-run means, explicitly bounded p50/p95 windows, source/render/output
counters, differential bandwidth and Windows browser-process resource samples.
See [`docs/RUNTIME_TELEMETRY.md`](docs/RUNTIME_TELEMETRY.md) for exact measurement
scopes, the overhead benchmark and qualification commands.

## Earlier diagnostics

Exercise the terminal layer from Windows Terminal:

```powershell
.\build\bin\DEBUG\asciiomium.exe --terminal-diagnostics
```

Render the synthetic colour ramp directly into Windows Terminal:

```powershell
.\build\bin\DEBUG\asciiomium_vt_preview.exe --ramp --colors 1024
```

Or render the bundled image fixture:

```powershell
.\build\bin\DEBUG\asciiomium_vt_preview.exe `
  --input .\fixtures\render\quad_2x4.ppm `
  --colors 1024 --filter nearest
```

`Ctrl+C` exits and restores the original screen. Resize the window while the preview is active to exercise full-frame geometry changes.

Inspect the logical cells structurally:

```powershell
.\build\bin\DEBUG\asciiomium_frame_dump.exe `
  --input .\fixtures\render\quad_2x4.ppm `
  --columns 2 --rows 2 --filter nearest --colors 1024
```

Or inspect the exact escaped VT payload without executing it:

```powershell
.\build\bin\DEBUG\asciiomium_frame_dump.exe `
  --input .\fixtures\render\quad_2x4.ppm `
  --columns 2 --rows 2 --filter nearest --colors 256 `
  --vt-annotated
```

Generate an SVG comparison of all colour modes with:

```powershell
.\build\bin\DEBUG\asciiomium_color_ramp.exe --output .\build\color-modes.svg
```

Browse the deterministic local webpage corpus from `fixtures/web/index.html`, or validate every fixture in a normal Chromium-family browser with:

```powershell
pwsh .\tools\verify_web_fixtures.ps1
```

Capture a real CEF off-screen source frame, including a resize proof, with:

```powershell
.\build\bin\DEBUG\asciiomium_cef_capture.exe `
  --fixture colour-ramps --freeze `
  --width 640 --height 360 `
  --resize-width 800 --resize-height 450 `
  --min-paints 2 `
  --output .\build\cef-colour.bmp `
  --report .\build\cef-colour.json
```

The capture diagnostic preserves CEF's CPU source representation as tightly packed, upper-left-origin **BGRA8**, records paint generations/dirty rectangles/alpha range, tracks popup paint separately, and uses newest-frame storage rather than an unbounded frame queue.

Run the reproducible offline benchmark and emit JSON with:

```powershell
.\build\bin\RELEASE\asciiomium_benchmark.exe `
  --samples 120 --source-width 1280 --source-height 720 `
  --columns 160 --rows 50 --filter box --colors 1024 `
  --json .\build\benchmark.json
```

## Keyboard input

Interactive `asciiomium_live` sessions enable immediate VT keyboard input and forward decoded keyboard/text events into the focused CEF browser. Ordinary UTF-8 text, editing/navigation keys, common Ctrl/Alt chords and F1-F12 are supported by the milestone parser. Full IME/composition fidelity is deferred.

Because browser mode must forward `Ctrl+C` for copy/shortcut semantics, its application quit chord is **Ctrl+Alt+Q**. Terminal diagnostics outside the live browser retain their existing `Ctrl+C` exit behaviour.

To inspect the transport boundary:

```powershell
.\build\bin\RELEASE\asciiomium_live.exe --fixture input-focus --input-debug
```

`--input-debug` prints escaped input bytes, the canonical decoded keyboard/pointer event, the active geometry generation and the outgoing CEF event to stderr. Do not use it while entering sensitive text.

Interactive live mode enables SGR mouse reporting (1006) with all-motion tracking (1003) so hover, button press/release and wheel reports arrive through the same bounded VT byte parser as keyboard input. Wheel notches default to CEF deltas of 120 and can be changed with `--wheel-delta`. Cells in contain-mode letterbox space are rejected rather than mapped to fake browser coordinates.

## Colour model

"ANSI" does **not** mean a 16-colour restriction here. ASCIIomium implements:

- 16-colour indexed compatibility / deliberate extreme-retro mode;
- xterm 256-colour indexed mode;
- deterministic 512-colour 3/3/3 RGB quantisation;
- deterministic **1024-colour 3/4/3 RGB quantisation**;
- unrestricted 24-bit RGB as a fidelity/reference mode.

The 512/1024 modes remain RGB colours and use true-colour SGR after quantisation; terminals do not expose standardized 512/1024-entry indexed palettes. Indexed metadata is retained only for the real 16/256 modes so the reference emitter can choose `38;5`/`48;5` where appropriate.

**1024 colour is the practical default/reference aesthetic.** Direct Windows Terminal comparison showed 256-colour output to be too visibly chunky for gradients and image content. True colour remains the fidelity oracle; 256 remains useful as compatibility and deliberate extra-crunchy coverage.

## Deterministic web fixtures

`fixtures/web/` contains local, network-isolated pages covering flat UI, colour ramps, embedded raster imagery, motion/scroll, input/focus, creative media, small-text/diagram rendering and child-frame interaction. Stable `id`/`data-*` targets support later input diagnostics, including targets near all four viewport corners and centre. `MANIFEST.json` records exact Git blob hashes so the corpus is reproducible across benchmark runs.

## CEF source-frame model

The baseline CEF integration uses CPU windowless rendering and copies callback-owned pixels into one bounded newest-view buffer plus one separately tracked newest-popup buffer. Historical paint generations are not queued. View resize is accepted only after a fresh post-resize `OnPaint` arrives with the requested dimensions.

The live layer polls only lightweight generation metadata until a render slot is due. It then takes one coherent view/popup snapshot, composites the popup using CEF's premultiplied-alpha semantics, renders the newest presentation, and counts skipped intermediate generations as coalesced. The full-frame VT emitter remains the correctness reference for differential and compact output.

For this milestone the direct executable is built with the CEF sandbox disabled. That is an explicit temporary bootstrap exception caused by the conventional direct-`libcef` architecture established in issue #2; it is documented in [`docs/CEF_OSR.md`](docs/CEF_OSR.md) and is not the intended distribution security posture.

## Non-goals for the first proof of concept

The first milestone does **not** need:

- a Windows Terminal fork;
- HTML/CSS-to-glyph semantic rendering;
- DOM injection or page modification;
- perfect text recovery;
- perfect IME/accessibility support;
- video-grade frame rates;
- arbitrary terminal-emulator compatibility;
- GPU shader conversion;
- custom Chromium patches.

Those are later research or productisation paths after an interactive vertical slice exists.

## Reference pack

Start here before implementation:

- [`docs/AGENT_CONTEXT.md`](docs/AGENT_CONTEXT.md) — compact project authority and execution rules.
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — component boundaries and data flow.
- [`docs/RENDERING_MODEL.md`](docs/RENDERING_MODEL.md) — framebuffer-to-cell algorithms and colour/glyph strategy.
- [`docs/OFFLINE_RENDERER.md`](docs/OFFLINE_RENDERER.md) — implemented image/frame contracts, filters, aspect handling, fixtures, and hard viewport bounds.
- [`docs/COLOR_MODES.md`](docs/COLOR_MODES.md) — implemented palettes, indexed/RGB representation and quantisation definitions.
- [`docs/VT_EMITTER.md`](docs/VT_EMITTER.md) — reference full-frame serialization, SGR compression, UTF-8 and right-margin policy.
- [`docs/BENCHMARKS_AND_FIXTURES.md`](docs/BENCHMARKS_AND_FIXTURES.md) — deterministic browser fixtures, manifest verification and JSON benchmark schema.
- [`docs/CEF_OSR.md`](docs/CEF_OSR.md) — implemented CPU off-screen capture, frame ownership, popup, resize, diagnostics and sandbox exception.
- [`docs/LIVE_PIPELINE.md`](docs/LIVE_PIPELINE.md) — live CEF-to-terminal scheduling, popup composition, metrics and teardown.
- [`docs/INPUT_MODEL.md`](docs/INPUT_MODEL.md) — terminal input to browser-event mapping.
- [`docs/CEF_AND_TERMINAL_REFERENCE.md`](docs/CEF_AND_TERMINAL_REFERENCE.md) — primary technical references and compatibility facts.
- [`docs/QUALITY_AND_BENCHMARKS.md`](docs/QUALITY_AND_BENCHMARKS.md) — measurable quality/performance criteria.
- [`docs/VERIFY.md`](docs/VERIFY.md) — verification ladder.
- [`docs/DECISIONS.md`](docs/DECISIONS.md) — architectural decisions and rationale.
- [`docs/ROADMAP.md`](docs/ROADMAP.md) — staged implementation order and issue map.
- [`docs/BUILDING.md`](docs/BUILDING.md) — pinned toolchain and build/test instructions.
- [`docs/WINDOWS_PACKAGE.md`](docs/WINDOWS_PACKAGE.md) — portable development ZIP, exact inventory, source/dependency custody and clean extraction qualification.
- [`docs/TERMINAL_RUNTIME.md`](docs/TERMINAL_RUNTIME.md) — console ownership, resize detection, diagnostics, and teardown.

## Engineering posture

Prefer evidence over cleverness. Get a CPU implementation working first, retain deterministic fixtures, measure every optimisation, and keep CEF/browser behaviour isolated from the terminal renderer so alternative glyph/quantisation engines can be compared without destabilising navigation or input.

The programme is organised as GitHub issues. Each implementation issue contains enough context and acceptance criteria to be handed to a fresh development agent without requiring this conversation.
