# Physical Windows Terminal acceptance — Renaissance 003

**Disposition: Experimental / Draft / HOLD.** This is an owner procedure, not a record of observations already made. Hosted native tests and headless CEF runs do not establish installed-font appearance, physical input latency, clipboard delivery, terminal restoration or a 30-minute interactive soak. Keep the candidate on HOLD until the checks below have actual evidence.

## Prepare one reproducible session

Use Windows x64 and Windows Terminal, the exact portable ZIP named in the candidate receipt, its custody manifest and its published SHA-256. Extract the entire inner ZIP. Record the Windows build, Windows Terminal version, display scale, terminal font/fallback settings, font size and line spacing, grid dimensions, machine/CPU and package source/tree. Keep reports, screenshots, settings and profiles outside the extracted directory.

Run both `asciiomium.exe --version` and `asciiomium_live.exe --version` and compare the source revision/tree and CEF version with `PROVENANCE.json`. The expected pinned runtime is `151.3.17+gf059e67+chromium-151.0.7922.138`; inspect the exact candidate receipt if that authority has subsequently changed. With Python 3.10 or newer:

```powershell
python .\verify_package.py --directory .
python .\verify_package.py --directory . --smoke --report ..\owner-package-smoke.json
```

The second command launches the actual extracted executable from an unrelated working directory, checks flat UI, motion and creative content, then checks measured-font adaptive rendering and interaction-fixture startup. It verifies complete package inventory again after browser shutdown. It does not substitute for the physical checks below. A failed verifier or missing runtime file is a stop condition; preserve the complete report and use a newly verified extraction.

Evaluate only bundled local fixtures and established controlled loopback qualification sites. This is an unsigned, sandbox-disabled development browser. Do not open untrusted sites, store sensitive data or enable downloads for this procedure. Popup, protocol, media, permission, certificate and download policies stay in effect.

## Inspect readability and controls at useful sizes

Start with the legacy policy as a visible reference:

```powershell
.\browse.cmd --private --fixture render-lab --render-profile reference --report ..\owner-reference.json
```

Repeat at approximately 80×25, 120×40 and 160×50 cells. Record the actual grid, font and source viewport instead of assuming the terminal size. In `render-lab`, compare the 8/10/12/16/22 px text, light and dark text, thin diagonal lines, circle, table edges, checkerboard and moving bar. An 8 px source label can be below the available terminal resolution; record unreadable cases explicitly. Do not call lower error a readability improvement unless the output is easier to read.

Open the command row with **Ctrl+Alt+O**. Submit `render profile ui`, `render profile detail`, then `render profile smooth`; use `render defaults` to return to the reference. `smooth` uses the cheaper half-block renderer with incremental updates, compact VT and deadline pacing. `render glyph adaptive-motion` explicitly selects the adaptive motion algorithm. Keep a screenshot of a case in which the cheaper mode is clearer or more responsive.

Adaptive modes default to structural masks when no font identity was supplied. For a measured-font comparison, set the terminal to the intended font, apply the desired profile, then submit `render font Consolas`. The process measures that installed font through GDI and rejects substitution; it does not identify or reproduce Windows Terminal's rasterizer. Inspect ASCII, block, quadrant and Braille widths, gaps, baseline placement and adjacent cells. Return with `render font auto` if actual terminal output is poorer. Record font fallback and apparent double-width/missing glyphs.

Try `render quality 0`, `render quality 1`, `render quality 2`; `render filter box`, `render filter linear-box`; `render emitter full`, `render emitter differential`, `render emitter compact`; and `render pacing completion` / `render pacing deadline`. Each command is one action. `render show` displays the current choices; `perf` displays observed throughput. `render fps 30` and `render fps 60` are requested caps, not achieved rates. Frozen/static pages should avoid unnecessary output and are unsuitable for estimating animation FPS.

To retain rendering preferences, launch with an explicit `--render-settings ..\owner-render-settings.txt`, make changes, and submit `render save`. Restart with the same option and confirm the saved values; then test `render defaults`. This file stores rendering settings only. Command recall is bounded to 16 entries and is session-only.

## Exercise real document interaction

```powershell
.\browse.cmd --private --fixture interaction --width 640 --height 360 --report ..\owner-interaction.json
```

Use ordinary physical mouse and keyboard input. Check these observable results and retain failure notes:

| Action | Required observation |
| --- | --- |
| Click the capture button, drag into letterbox or outside content, release, return and click | The outside release does not activate the button; later movement has no stuck button; the next click works. |
| Press the button, enter the command row while holding the mouse, release, dismiss with Esc | Capture ends outside the page; command entry does not leave a drag or synthesize a hidden-row click. |
| Double-click `terminal` in the large text line | Chromium selects the whole word; repeated clicks use the physical double-click interval. |
| Focus the child-frame field, then command `select-all`, type a test value, command `undo`, command `redo` | The child frame remains the edit target; original and replacement values alternate correctly. |
| Select known test text, command `copy`; focus the field, command `paste`; also try physical Ctrl+C/Ctrl+V | Record which terminal key bindings reach Chromium. Compare only controlled test text and clear the test clipboard afterwards. |
| Type UTF-8 into a page field, use arrows/Home/End, selection and Delete | Editing occurs in the actual page; note any terminal encoding/shortcut limitation. |
| Enter a command with UTF-8, move its cursor, delete a character and use Up/Down recall | The submitted UTF-8 remains intact. The host command row uses `?` for non-ASCII display and a visible cursor; no persistent command history appears. |
| Resize repeatedly with the field focused, with a drag active and with the command row open | Clicks follow the current viewport; no stale previous-frame input, stuck capture, clipped restore or corrupted terminal output appears. |

Use the bundled `input-focus`, `flat-ui`, `motion-scroll` and `creative-lab` fixtures for longer forms, scroll, Canvas and supported media/WebGL observations. For navigation, use controlled local pages or absolute file URLs from this extraction. Exercise `open`, `back`, `forward`, `reload`, `hard-reload`, `stop`, `find TEXT`, `find-next`, `find-prev`, `find-clear`, `zoom-in`, `zoom-out` and `zoom-reset`. Verify page content changes after each real CEF action. Tabs are not implemented; do not interpret an overlay or an extra terminal as a browser tab.

WebGPU and audio remain unsupported or unqualified. A visual placeholder, unavailable device or swallowed event is not success. Do not weaken permission or download controls to make a test pass.

## Complete the visible restoration and soak gates

Perform **ten separate launches and visible exits**. Include at least three Ctrl+Alt+Q exits, two command `quit` exits, two bounded `--duration-ms 10000` exits, one command-row cancel followed by quit, one quit after rapid resizing and one immediate quit while the first page is loading. Number the receipts 1–10. After every exit, type a short shell command and verify normal echo, visible cursor, original screen buffer, normal colors, mouse selection and terminal size. Record the actual outcome; headless clean-shutdown records do not count toward these ten.

Then run one **continuous 30-minute physical session**, using `--private` and a report path outside the package. Spend roughly ten minutes typing/selecting/finding/zooming and navigating local documents, ten minutes scrolling and resizing with reference/UI/smooth policies, and ten minutes inspecting motion/creative content while switching quality and font-mask choices. Use Ctrl+Alt+Q for the final exit. Record start/end wall time, pauses, the final report and any bad interactions. CPU time, working set, frame p50/p95/p99 and achieved FPS belong to the exact machine, mode, font, dimensions and workload; do not mix conditions into a single improvement claim.

Use a small result table with columns **check**, **condition**, **pass/fail/unqualified**, **evidence path** and **notes**. The acceptance receipt must contain the package/source/tree/CEF identity, all ten restoration results, the uninterrupted soak duration, physical clipboard and resize results, readable and unreadable examples, achieved timing and any regressions. A pass requires actual observations. Retain negative cases and the lower-cost mode that was better.

## Preserve automated failures and provenance

The first Renaissance integration at source `2878d0e112feaf70cd2b8d32ef8bd186eeb1afc7`, tree `352960fbd185a49c56b7c90cad320dcd909602d2`, failed the existing real CEF navigation recovery gate. Its recovered page had matching title/address, complete idle loading and cleared error fields, but reported HTTP status **0** after a previous **-324** network error. It completed 7 of the required 8 navigation transitions. This remains a failed receipt, independent of later candidates.

Original [workflow run 48184246922](https://github.com/techrote/ASCIIomium/actions/runs/48184246922), job `147894971435`; [runtime artifact 16229915683](https://github.com/techrote/ASCIIomium/actions/runs/48184246922/artifacts/16229915683). The downloaded artifact was 13,558 bytes with SHA-256 `061fb834695728dadf8a93a36beb283cf68ecc19ab8bd96093a5e49316c1512c`. The exact raw JSON is retained in [the initial suite receipt](evidence/renaissance003/2878d0e-runtime-suite.json) (SHA-256 `c43a39a681a5bfddbdf605d5dfe9439f3cc02dc11df34922c05eef4da02af5df`) and [the navigation failure receipt](evidence/renaissance003/2878d0e-navigation-recovery.json) (SHA-256 `4a087f0425ac0125d6c9c10bbfeafb5791aacd615df36cef29b442e3bb5dba82`). These are unmodified failed reports, preserved alongside later candidate results.

The targeted correction retains the raw `OnLoadEnd` status and may use the actual matching visible navigation entry's response only after the completed main load becomes idle and has no active error. It still requires HTTP 200 for the fixture recovery gate and records raw/entry status and provenance. The pinned CEF implementation obtains `OnLoadEnd` status from an optional response head and explicitly emits 0 on a back/forward-cache restore: [load delegate](https://github.com/chromiumembedded/cef/blob/f059e67fa6aad5e8cce8bebea5df706ffddfb174/libcef/browser/browser_contents_delegate.cc). The independent visible-entry API exposes Chromium's last known navigation response: [API contract](https://github.com/chromiumembedded/cef/blob/f059e67fa6aad5e8cce8bebea5df706ffddfb174/include/cef_navigation_entry.h), [implementation](https://github.com/chromiumembedded/cef/blob/f059e67fa6aad5e8cce8bebea5df706ffddfb174/libcef/browser/navigation_entry_impl.cc). Only a later source-matched native run can establish that the candidate passes.
