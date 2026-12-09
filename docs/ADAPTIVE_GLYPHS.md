# Adaptive glyph synthesis v1

The three adaptive encoders are opt-in pixel renderers. They consume the same
immutable composed source image and shared viewport transform as the legacy
half-block, quadrant, Braille and ASCII-atlas modes. They do not read DOM text,
OCR results, accessibility trees or privileged page state. Existing legacy
glyph masks, half-block output, palettes and rendering identities are unchanged.

## Mode and quality contracts

| CLI mode | Report identity | Source samples at quality 0/1 | Source samples at quality 2 | Selection priority |
| --- | --- | --- | --- | --- |
| adaptive-ui | adaptive-ui-v1 | 4 x 8 | 4 x 8 | Stronger cell-internal luminance-edge fidelity |
| adaptive-detail | adaptive-detail-v1 | 4 x 8 | 4 x 8 | Wider candidate search, smaller structural confidence penalty |
| adaptive-motion | adaptive-motion-v1 | 2 x 4 | 4 x 8 | Fewer source samples/candidates and stronger low-contrast noise rejection |

Motion quality 0/1 expands its eight area samples to the common 4 x 8 fitting
lattice. This is an explicit quality tradeoff, not an equivalent optimization of
the UI/detail encoders. Quality 2 removes that sampling reduction. The selected
nearest, box or linear-box filter still controls how each area is sampled.

Candidate budgets exclude the flat candidate, which is always available:

| Mode | Quality | Structural blocks | Measured Braille candidates | Measured printable shortlist | Maximum structured candidates |
| --- | --- | ---: | ---: | ---: | ---: |
| UI | 0 | 20 | 4 | 6 | 30 |
| UI | 1 | 29 | 8 | 12 | 49 |
| UI | 2 | 29 | 16 | 20 | 65 |
| Detail | 0 | 29 | 12 | 12 | 53 |
| Detail | 1 | 29 | 24 | 24 | 77 |
| Detail | 2 | 29 | 48 | 48 | 125 |
| Motion | 0 | 6 | 0 | 0 | 6 |
| Motion | 1 | 12 | 2 | 2 | 16 |
| Motion | 2 | 16 | 4 | 4 | 24 |

These are upper bounds, not assertions that every font supplies every family.
Uniform masks and missing glyphs do not consume a fitted-candidate slot. A
wholly uniform source cell exits with a flat color. The per-cell matcher does
not allocate and does not create a queue or retain previous source samples.

The historical half-block default remains available. On many photographic,
low-detail or motion workloads it may still provide the best speed/readability
tradeoff. Adaptive mode names are hypotheses about useful policies, not a claim
that the named mode is always superior on its corresponding content.

## Calibration and the font-unknown fallback

A null adaptive atlas selects a fixed geometric fallback with space plus 29
fractional/quadrant block masks. It can represent horizontal eighth-cell borders,
vertical fractional blocks and quadrant geometry. It contains no assumed ASCII
letter shapes and no dense rectangles pretending to be measured Braille dots.

Explicit font calibration uses a read-only GDI memory surface. It verifies the
requested font face, asks for each glyph's index in that face, verifies the
advance against the selected cell width, rasterizes grayscale ink and reduces
the measured surface to 32 area-averaged coverage values. Missing glyphs and
unequal advances are omitted and counted. Neither fallback-font glyphs nor
geometric substitutes are inserted into a measured atlas. The space mask must
be blank; an atlas must also contain structured coverage.

Allowed output codepoints are deliberately bounded to ASCII U+0020..U+007E,
block characters U+2580..U+2590 and U+2594..U+259F, and Braille
U+2801..U+28FF. Controls, combining marks, wide CJK, emoji, variation selectors
and arbitrary Unicode are not admitted. The compact VT emitter supports this
same alphabet. Installed-terminal width behavior remains an owner check.

A selected font name does **not** establish Windows Terminal rasterization
identity. GDI's grayscale surface, font size, hinting, DPI and antialiasing may
differ from the terminal. Reports retain the face, actual measured pixel width
and height, requested/missing/rejected-width counts, coverage model and an
FNV-1a fingerprint. FNV is an identity aid, not a cryptographic custody digest.
Full coverage tables are exported with cell evidence so another implementation
can reconstruct the exact model used by fitting. Physical font/readability
acceptance is separate.

The legacy ASCII-only GDI atlas retains its original glyph ordering, coverage
sampling and fingerprint algorithm. Adaptive calibration has a distinct
fingerprint that includes all four bytes of each Unicode codepoint and the
canonical sorted coverage table.

## Source-derived selection

Each adaptive cell has independent 4 x 8 sampled RGB values. The candidate
families share that lattice and are evaluated against their actual available
coverage:

- Structural candidates begin with useful horizontal and vertical boundaries,
  then corners and finer fractional blocks.
- Braille occupancy candidates come from the strongest contrast-weighted RGB
  variation in a 2 x 4 coarse view. Both foreground orientations are tried.
  Wider budgets try single- and double-dot changes nearest the source threshold.
  The resulting codepoints are looked up in the measured atlas; their actual
  4 x 8 ink, not ideal filled subregions, is scored.
- Printable candidates are shortlisted by a sufficient-statistics projection.
  A measured glyph whose thin periodic ink disappears in the coarse lattice
  uses full-resolution covariance instead. Final fitting always uses all 32
  coverage samples.

Color endpoints use box-constrained least squares independently in each RGB
channel. The unconstrained solution is considered along with the exact optimum
on each of the four foreground/background box edges. This matters when a soft
font mask would otherwise require an endpoint outside 0..255: independently
clipping both endpoints leaves avoidable reconstruction error.

The requested color quantizer then produces the actual terminal colors.
Selection scores those quantized endpoints after integer coverage blending,
rather than selecting a glyph before accounting for its emitted palette colors.

The v1 objective combines contrast-weighted encoded RGB error (weights 2,4,1),
cell-internal luminance-gradient error and a fixed structural confidence margin.
The gradient uses rounded 54R+183G+19B luminance divided by 256. This is an
efficient perceptual proxy, **not calibrated Delta E or a globally optimal
perceptual color fit**. Linear-light sampling and the existing optional OKLab
palette quantizer remain separate explicit choices.

There is no neighbor coupling. The renderer cannot infer a line outside the
current cell or promise connected typography across arbitrary terminal-cell
boundaries. Retaining that boundary makes exact incremental correctness and
tile-independent reference comparison practical.

## Exact candidate pruning and the unpruned oracle

The optional implementation optimization preserves the adaptive-v1 candidate
order, budgets, endpoint quantization and scoring objective. Both paths keep
the original interior and four-boundary endpoint enumeration in the original
order: floating-point ties near half-code rounding boundaries make an
apparently equivalent early return unsafe for exact cell identity.
For a candidate's quantized endpoints, sufficient statistics compute the
continuous weighted RGB residual E before the coverage blend rounds to bytes.

There are 32 samples with channel weights 2, 4 and 1. Rounding changes each
channel by at most one half code value, so the weighted rounding perturbation
has squared norm at most 32 * (2 + 4 + 1) / 4 = 56. Cauchy-Schwarz therefore
gives a conservative rounded-color residual bound of max(0, E - sqrt(224 * E)).
The renderer multiplies it by the color-score weight 4, adds the fixed glyph
structure penalty, subtracts a further 64 score units for floating-point
roundoff, and rejects only when this bound cannot beat the current score.
The nonnegative gradient term is omitted from the lower bound. A bound that
ignores coverage rounding would be invalid; explicit negative controls cover
that mistake.

FitReference enumerates the same selected candidates, retains the original
four-boundary endpoint fit and scores every pixel and gradient without
lower-bound pruning or score-prefix exits. It does not search every possible
glyph outside the declared budget. RenderConfig::adaptive_reference is an
internal qualification seam with a separate incremental-cache identity; it is
not a production CLI or profile setting.

The native probe's timed path uses ordinary rendering. After both wall and
CPU intervals end, its final complete-frame comparison uses this unpruned
adaptive oracle on the same actual source, geometry, calibration, quality and
quantizer. Reports identify that path as unpruned-adaptive-fit-v1. Legacy modes
retain their established full renderer and legacy-full-render reference label.
The mathematical bound and tests do not by themselves establish a speed gain;
that requires matched actual-source timing receipts.

## Temporal semantics and damage authority

The structural confidence margin discourages a busy glyph when a nearly flat
cell offers too little improvement. The motion policy uses the strongest margin.
Stable candidate order and integer reconstruction scoring make exact repeated
source samples deterministic.

There is no history-dependent hysteresis, temporal averaging, optical flow,
cross-frame smear or color hold. Slight source changes near a decision boundary
can still change glyphs or colors. The one-LSB flat-noise regression is a
specific tested case, not a proof that every nearly identical page is stable.
Color quantization can also cross a palette boundary. These limitations should
remain visible in motion/font evaluation.

Full and incremental rendering consume the same cell-local encoder. Dirty
source-tile projection retains its existing conservative sample-support
expansion. Geometry, source format, sampling, quantizer identity, background,
dither, adaptive mode, adaptive quality and measured mask content all participate
in cache compatibility. Unknown-font and calibrated atlases cannot silently
share stale cells. Command/status overlays remain outside the image cache.

## Reproducible native qualification

The adaptive native unit target tests independent Unicode quadrant geometry,
coverage reconstruction, synthetic measured ASCII/Braille sources, constrained
endpoint saturation, candidate budgets, single-cell glyph restrictions,
fractional/odd/padded BGRA mapping, source alpha, palette changes, calibration
changes, and exact incremental/full equality. Its machine-readable stdout
retains assertion/equality counts and the specific flat-noise switch comparison.
Four additional fixed controls cover a thin stroke, a low-contrast weave, a
balanced diagonal and a vertically scrolling stroke, each with independent
one-code-value RGB perturbations. All three adaptive policies receive the same
4x8 nearest-sampled source at quality 2. The receipt retains each source-sequence
fingerprint, actual candidate and selected-family counts, glyph/color/cell
switches, source change and reconstruction error. Every frame is checked against
full rendering, the incremental result and exact repeated-source reuse.
Switching cases remain in the receipt; no universal jitter improvement is
asserted. Synthetic test masks are not installed-font observations.

The portable renderer probe can consume the exact uncompressed 32-bit BMP
written by asciiomium_cef_capture. BMP dimension/extent/orientation validation is
bounded; P3 PPM and mask inputs are bounded too. A TSV calibration row is the
decimal Unicode codepoint followed by exactly 32 decimal coverage bytes.
Exported cells contain:

    [glyph, fgR, fgG, fgB, bgR, bgG, bgB, foregroundIndexOrMinus1, backgroundIndexOrMinus1]

Exported masks contain:

    [glyph, coverage0, coverage1, ..., coverage31]

Examples using the same frozen source and selected calibration:

    asciiomium_adaptive_probe.exe --input captured.bmp --glyph halfblock --columns 160 --rows 50 --filter box --colors true --samples 60 --report halfblock.json --cells halfblock-cells.json
    asciiomium_adaptive_probe.exe --input captured.bmp --glyph adaptive-detail --quality 1 --atlas-tsv captured-masks.tsv --columns 160 --rows 50 --filter box --colors true --samples 60 --report detail.json --cells detail-cells.json --evidence-svg detail.svg

The probe reports every renderer timing sample, p50/p95/p99, wall time,
process CPU time where available, family distributions, search budgets,
source/coverage identity aids and exact final full-reference equality.
On Windows, CPU time uses GetProcessTimes kernel-plus-user counters;
MSVC clock() reports elapsed wall time and is not used as a CPU counter.
Working-set measurement is explicitly null in this detached probe.

A frozen repeated-source incremental run measures cache reuse. It does not
establish live scrolling speed or a browser performance gain. Probe numbers
exclude CEF acquisition, source composition, scheduling, VT generation, output
writes and terminal rendering. Use the live paired campaign for those claims.

The Python probe regression independently replays exported coverage into RGB,
compares every SVG subregion, verifies top-down/bottom-up BMP and PPM parity,
checks source/cell inventories and rejects malformed BMP, mask and option
inputs. Independent expected RGBA fingerprints cover odd, single-row and
single-column image dimensions, so a row inversion cannot hide behind a
similar-looking fitted cell. Failed runs retain their controlled inputs,
reports, cells and SVG under the test working directory's Testing/Temporary
folder. Fixtures and SHA-256 values are deterministic.

Coverage SVG and cell reconstructions use a normalized 4x8 lattice. For visual
comparisons at a cell aspect other than 0.5, stretch the displayed cell width to
the declared cell aspect while retaining the unscaled lattice for exact
coverage verification. A lattice reconstruction is not an installed terminal
font capture.

Actual CEF fixture captures, full-frame VT decoding, Windows Debug/Release
tests, extracted-package startup, installed-font appearance, real
scrolling/typing and the 30-minute Windows Terminal soak remain their respective
admission gates. Passing numerical fitting or reconstruction tests alone does
not establish readability or owner acceptance.
