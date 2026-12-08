ASCIIomium -- unsigned Windows x64 development / qualification package

Experimental / Draft / HOLD. Extract the entire ZIP into a writable folder.
Run inside Windows Terminal on Windows x64. Use only the bundled local fixtures
and established controlled loopback qualification sites for this evaluation.

Start a disposable session:
  browse.cmd --private --fixture interaction
  browse.cmd --private --fixture render-lab --render-profile ui
  browse.cmd --private --fixture motion-scroll --render-profile smooth

The real browser is asciiomium_live.exe; asciiomium.exe supplies version and
terminal diagnostics. All visible page content comes from live Chromium pixels.
The default launch still displays the bundled motion-scroll fixture.

Browser controls
----------------
Ctrl+Alt+O opens the command row. Enter submits; Esc cancels; Ctrl+Alt+Q quits.
Navigation: open URL, back, forward, reload, hard-reload, stop, status, repaint.
Document: find TEXT, find-next, find-prev, find-clear; zoom-in, zoom-out, zoom-reset.
Focused frame: copy, cut, paste, select-all, undo, redo. Use only test text when
checking clipboard behavior. Terminal key bindings may intercept a shortcut;
the command row supplies explicit CEF actions without granting page permissions.
Up/Down recalls at most 16 commands for this process only. Left/Right/Home/End,
Backspace/Delete and Ctrl+A/E/U/K/W edit the command. Typed UTF-8 is preserved;
the bounded command row displays a non-ASCII scalar as '?'.
Mouse presses map through the displayed geometry. Drag releases outside the
content and command entry cancel captured buttons. Double-click selects words
through Chromium. Check actual terminal/font behavior using the owner procedure.

Rendering controls (enter each through Ctrl+Alt+O)
------------------------------------------------
  render show                 inspect current choices
  render profile reference    restore the legacy half-block reference policy
  render profile ui           opt-in adaptive UI policy
  render profile detail       opt-in adaptive still-detail policy
  render profile smooth       low-cost half-block, incremental/compact/deadline
  render glyph halfblock      legacy half-block; quadrant and braille also work
  render glyph adaptive-motion  opt-in adaptive motion glyph policy
  render quality 0            bounded adaptive search 0, 1 or 2
  render filter linear-box    sampling: box, nearest or linear-box
  render fps 30               requested cap; perf reports observed throughput
  render emitter compact      full, differential or compact VT
  render pacing deadline      completion or deadline
  render incremental on       on or off
  render font Consolas        explicit font-mask capture; render font auto resets
  render defaults             restore all reference defaults
  perf                        inspect current throughput

Profile commands reset their policy, so set an explicit font after the profile.
Adaptive modes without an explicit font use structural fallback masks. Explicit
GDI masks do not prove Windows Terminal uses the same rasterization, font size
or fallback font. Inspect installed-font output before judging readability.
Settings persist only when an explicit --render-settings FILE outside this
package was supplied and 'render save' is used. No URLs or command history are
saved by that settings file. See --help for colors, fit, aspect and other options.

Development security boundary
-----------------------------
This direct-executable prototype runs CEF without its process sandbox. It is
unsigned and is not a safe general-purpose browser or a production release.
Do not launch untrusted sites or store passwords/sensitive browsing data.
Profiles otherwise default to %LOCALAPPDATA%\ASCIIomium\Profiles\Default.
Use --private, or --profile with a separate directory outside this package.
Private cleanup runs after CEF shutdown; a cleanup failure is an error.

Downloads are disabled unless --downloads DIR is supplied. Enabled downloads
use a unique child directory and download.bin; inspect files before opening.
Popups, external protocols, camera/microphone/geolocation/notification requests,
certificate errors and unsupported browser dialogs remain denied explicitly.
WebGPU and audio are unsupported or unqualified; no success is inferred.

Identity, custody and extracted startup
--------------------------------------
  asciiomium.exe --version
  asciiomium_live.exe --version
With Python 3.10+ available:
  python verify_package.py --directory .
Optional actual headless CEF smoke on Windows (report outside the package):
  python verify_package.py --directory . --smoke --report ..\package-smoke.json

The smoke retains flat UI, animation and creative fixtures, then runs render-lab
with measured Consolas masks, compact VT, deadline pacing and per-frame full
renderer equality, plus interaction-fixture startup. It launches from an
unrelated working directory and verifies exact source/tree/CEF, callbacks and
cleanup. It does not prove physical typing, clipboard or terminal appearance.

PROVENANCE.json binds source, build and dependency identities. SHA256SUMS.json
contains every payload file's size and SHA-256 except its own recursive entry.
The distribution's separate CUSTODY.json and ZIP .sha256 file bind the archive.
These establish consistency with trusted custody data, not a signature.
Keep all reports, settings, profiles and captures outside the package inventory.

CEF-LICENSE.txt and Chromium/third-party CEF-CREDITS.html are under licenses/.
No ASCIIomium-owned license grant is asserted by this development package.
Physical Windows Terminal acceptance, ten visible restorations and a 30-minute
interactive soak remain separate owner gates. The complete offline procedure is
OWNER_ACCEPTANCE_003.md. Its evidence/renaissance003/ directory preserves the
original failed navigation-recovery receipts; these remain failures and do not
stand in for successful candidate qualification. Source procedure:
https://github.com/techrote/ASCIIomium/blob/renaissance/terminal-browser-003/docs/OWNER_TERMINAL_ACCEPTANCE_003.md

Repository and tracked limitations: https://github.com/techrote/ASCIIomium
