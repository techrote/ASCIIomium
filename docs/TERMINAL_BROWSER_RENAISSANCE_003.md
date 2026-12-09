# Terminal rendering renaissance 003 — implementation authority

Disposition: experimental, Draft/HOLD. No merge, tag, production release or
physical Windows Terminal acceptance is implied by this work.

## Intake and preserved reference

The live repository was inspected on 8 December 2026 UTC. Main remains
`4a274de57f21a5b7985aabd27814f14b1b4706a9`. The only open PR is the Draft
predecessor #46, whose head is still
`935d90461b8c9a2f2edc04391d54a0656690f593`, tree
`82d9cbfd80d4bb4e20f87d35f43bf13437abcd02`. Both `build-and-test` and
`package-clean-extraction` in run 47475268418 are completed/success. Its
historical qualification receipt is reference evidence, not new measurements
of this successor. The predecessor branch is not modified.

## Shared contracts agreed before parallel implementation

The supervising parent owns integration, ordinary rendering controls, frozen
comparison rules, telemetry, CI and independent validation. Exactly three
specialists own adaptive pixel rendering, native terminal throughput, and
browser interaction/lifecycle respectively. Isolated Git worktrees share this
exact reference base; no additional agents, scheduled tasks or permanent
workers are created.

`TerminalCell` remains one admitted single-column Unicode glyph plus canonical
foreground/background colours. `TerminalFrame` remains a complete hard-bounded
grid. The immutable `ViewportTransform` remains the single source/render/input
coordinate authority. CEF callback pixels are copied before their lifetime ends;
rendering consumes a coherent view/popup snapshot. No historical frame queue,
OCR, DOM extraction or page-semantic substitution is introduced.

Legacy half-block, quadrant, Braille and ASCII-atlas modes retain their pixel
semantics. Adaptive modes are explicitly versioned and opt-in. Their decisions
are cell-local and deterministic: no neighbourhood or historical dependency is
hidden in incremental reuse. Exact full/incremental equality therefore remains
the contract. Calibration is explicitly named GDI coverage, never an assertion
of Windows Terminal font identity. Unknown font identity uses a disclosed
structural-mask fallback.

The reference full VT stream and original differential encoding remain
available. Compact encoding is separate and requires independent replay parity.
The previous display is committed only after successful complete output.
Resize, mode/quality changes and invalidation reconstruct the display. Partial
write failure cannot advance trusted frame authority.

The reference scheduler measures a delay after completion. Start-to-start
deadline pacing is a separately selected policy, with bounded newest-frame
coalescing and no accumulated catch-up debt. Neither a requested cap nor a
headless result is a physical terminal throughput claim.

## Frozen comparison rules

Before candidate selection, compare existing frozen flat UI, colour ramps and
raster imagery; motion/scroll; creative Canvas; and the new self-contained
render-lab small-text/diagram/contrast fixture. Preserve all predecessor fixture
bytes. Use source viewports 640x360 and 960x540, terminal grids 80x25, 120x40 and
160x50, including odd/fractional geometry and cell aspects 0.4, 0.5 and 0.65.

For performance claims, keep source bytes, viewport, mode, palette, sampling,
fit, scheduling policy and instrumentation equal unless the changed variable
is expressly the subject of the comparison. Paired rendering/VT passes consume
the same immutable pixels/cells. Report their added work separately. Preserve
negative cases and raw observations. No lower-quality substitution or silent
discard of changed terminal regions may be counted as an equivalent speedup.

Inspect both actual cell grids and independently reconstructed coverage at
realistic sizes. Numerical error does not establish text readability or
installed-font appearance. Native Debug/Release, real CEF policy/input and ten
shutdown variants, renderer/VT negative controls, exact package inventory and
fresh extracted startup remain mandatory automated gates.

## Delivery and acceptance boundary

CEF remains pinned to `151.3.17+gf059e67+chromium-151.0.7922.138`.
Sandbox-disabled, unsigned development restrictions, navigation admission,
popup/media/permission/download rules and runtime licence custody are retained.
Qualification uses controlled local fixtures only.

Final receipts must identify source/tree, raw report hashes, CEF identity,
achieved FPS and stage percentiles, package inner ZIP hash/inventory and
independent extraction results. Physical Windows Terminal installed-font
appearance, scrolling/typing/clipboard, ten restorations, resize and the
30-minute interactive soak remain separate owner gates.

## Live configuration authority qualification

The controlled command campaign uses the application's existing raw VT input
decoder and ordinary Ctrl+Alt+O editor, followed by Ctrl+Alt+Q. It selects all
three adaptive modes, an explicitly measured font, quality and cell-aspect
changes, full/compact output, a rejected invalid quality, reference defaults,
current diagnostics, and explicit settings save/reload. Host command bytes must
be consumed before reaching browser content. Persistence contains rendering
preferences only.

The optional headless transcript is versioned asciiomium-live-vt-v2. Every
complete immutable cell frame carries source, geometry and committed settings
generations, encoder, quality, aspect, actual mask fingerprint and cache policy.
Independent terminal decoding requires full reconstruction on initial output or
any geometry/settings generation change. A configuration tuple cannot change
within one settings generation; source generation may remain unchanged during
an explicit refresh. The verifier retains support for the previous v1 transcript
and native VT corpus.

Every incremental frame in this command campaign is compared with a fresh full
render; adaptive frames use the unpruned fitter. Frame/cell/byte accounting and
the saved settings are checked independently. These correctness sessions include
intentional oracle/transcript overhead and are excluded from browser throughput
claims. The frozen same-policy and scheduling comparisons remain separate.
