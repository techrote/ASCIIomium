param(
  [string]$BinaryDirectory = 'build/bin/RELEASE',
  [string]$OutputDirectory = 'build/telemetry-evidence/spatial-glyphs'
)
$ErrorActionPreference = 'Stop'
$binary = (Resolve-Path $BinaryDirectory).Path
$exe = Join-Path $binary 'asciiomium_live.exe'
New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
$output = (Resolve-Path $OutputDirectory).Path
$revision = (git rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0) { throw 'Cannot determine glyph benchmark source' }
$tree = (git rev-parse 'HEAD^{tree}').Trim()
if ($LASTEXITCODE -ne 0) { throw 'Cannot determine glyph benchmark tree' }
$fixtureHash = (Get-FileHash -Algorithm SHA256 'fixtures/web/MANIFEST.json').Hash.ToLowerInvariant()
$strictUtf8 = [System.Text.UTF8Encoding]::new($false, $true)
$cases = @(
  @{ Fixture='flat-ui'; Fps=20; Seconds=3 },
  @{ Fixture='raster-imagery'; Fps=20; Seconds=3 },
  @{ Fixture='motion-scroll'; Fps=20; Seconds=5 },
  @{ Fixture='motion-scroll'; Fps=30; Seconds=5 },
  @{ Fixture='motion-scroll'; Fps=60; Seconds=5 }
)
$encoders = @{ halfblock='halfblock-u2580'; quadrant='quadrant-2x2'; braille='braille-2x4' }
$results = [System.Collections.Generic.List[object]]::new()
$incrementalResults = [System.Collections.Generic.List[object]]::new()
$staticResults = [System.Collections.Generic.List[object]]::new()
$controlResults = [System.Collections.Generic.List[object]]::new()
$visualResults = [System.Collections.Generic.List[object]]::new()
$creativeResults = [System.Collections.Generic.List[object]]::new()
$summaryPath = Join-Path $output 'summary.json'
# Write an incomplete checkpoint before the first run and after each success.
# A failed run retains previous observations, native logs and any partial files.
function Write-Summary([string]$status, [string]$failure = '') {
  [ordered]@{
    schema = 'asciiomium-spatial-glyph-qualification-v1'
    source_revision = $revision
    source_tree = $tree
    configuration = Split-Path $binary -Leaf
    status = $status
    failure = $failure
    expected_cases = 15
    completed_cases = $results.Count
    observation_scope = 'Separate real CEF headless runs; full and differential byte comparisons are paired within each run, not across glyph modes. Caps are requested caps, not displayed FPS.'
    svg_scope = 'Ideal binary mask coverage; not measured font coverage or physical terminal capture.'
    cases = $results.ToArray()
    incremental_cases = $incrementalResults.ToArray()
    static_repeat_cases = $staticResults.ToArray()
    browser_control_cases = $controlResults.ToArray()
    visual_experiment_cases = $visualResults.ToArray()
    creative_cases = $creativeResults.ToArray()
  } | ConvertTo-Json -Depth 16 | Set-Content -Encoding utf8 $summaryPath
}
Write-Summary 'incomplete'
try {
  foreach ($case in $cases) {
    foreach ($mode in @('halfblock','quadrant','braille')) {
      $name = "$($case.Fixture)-$($case.Fps)-$mode"
      $report = Join-Path $output "$name.json"
      $svg = Join-Path $output "$name.svg"
      $vt = Join-Path $output "$name.vt"
      $log = Join-Path $output "$name.log"
      $arguments = @('--private','--fixture',$case.Fixture,'--glyph',$mode,
        '--width','640','--height','360','--columns','160','--rows','50',
        '--fps',"$($case.Fps)",'--cef-fps','60','--colors','1024',
        '--filter','box','--fit','contain','--benchmark',"$($case.Seconds)s",
        '--emitter','differential','--compare-emitter','--telemetry','on',
        '--no-terminal','--quiet','--report',$report,'--evidence-svg',$svg,'--vt-output',$vt)
      if ($case.Fixture -ne 'motion-scroll') { $arguments += '--freeze' }
      & $exe @arguments > $log 2>&1
      if ($LASTEXITCODE -ne 0) { throw "CEF glyph case failed: $name; exit=$LASTEXITCODE" }
      $legacy = Get-Content -Raw $report | ConvertFrom-Json
      $data = $legacy.telemetry
      if ($legacy.schema -ne 'asciiomium-live-v1' -or $data.schema -ne 'asciiomium-runtime-telemetry-v1') { throw "Wrong schema: $name" }
      if (-not $legacy.load.complete -or $legacy.load.error_code -ne 0 -or -not $legacy.runtime.closed_cleanly -or -not $data.measurement.completed_normally) { throw "Load/close failed: $name" }
      if ($legacy.browser.profile_mode -ne 'private' -or -not $legacy.browser.profile_cleanup -or -not $legacy.private_supervisor.profile_removed) { throw "Private profile not cleaned: $name" }
      if ($data.identity.source_revision -ne $revision -or $data.identity.source_tree -ne $tree -or $data.identity.source_dirty -or -not $data.identity.cef_headers_match_runtime) { throw "Source/CEF identity mismatch: $name" }
      if ($data.configuration.fixture_manifest_sha256 -ne $fixtureHash -or $data.configuration.fixture_id -ne $case.Fixture) { throw "Fixture identity mismatch: $name" }
      if ($legacy.renderer.glyph_encoder -ne $encoders[$mode] -or $data.configuration.glyph_encoder -ne $encoders[$mode]) { throw "Encoder identity mismatch: $name" }
      if ($data.configuration.terminal_columns -ne 160 -or $data.configuration.terminal_rows -ne 50 -or $data.configuration.frame_cap_fps -ne $case.Fps -or $data.configuration.color_mode -ne '1024' -or $data.configuration.emitter -ne 'differential' -or $data.configuration.sampling_filter -ne 'box' -or $data.configuration.fit_mode -ne 'contain') { throw "Configuration mismatch: $name" }
      if ($data.measurement.exit_reason -ne 'duration' -or $data.measurement.requested_duration_ms -ne ($case.Seconds * 1000) -or $data.measurement.wall_seconds -lt $case.Seconds) { throw "Duration mismatch: $name" }
      if ($data.output.rendered_frames -lt 1 -or -not $data.output.frame_accounting_consistent -or $data.output.full_reconstructions -lt 1 -or $data.timing.conversion.sample_count -ne $data.output.rendered_frames) { throw "Frame accounting invalid: $name" }
      if ($case.Fixture -eq 'motion-scroll' -and $data.output.rendered_frames -lt 2) { throw "No animated presentation progression: $name" }
      if ($null -ne $data.output.bytes_written_to_terminal -or $null -ne $data.timing.terminal_write) { throw "Invented physical terminal activity: $name" }
      if ($data.output.same_frame_full_bytes -le 0 -or $data.output.same_frame_differential_bytes -ne $data.output.bytes_serialized -or $null -eq $data.output.same_frame_differential_to_full_ratio) { throw "Paired output accounting failed: $name" }
      # Parse the actual evidence, not just a file extension. Headless mode
      # contains no command overlay. Each ideal SVG lattice must cover every cell.
      [xml]$image = Get-Content -Raw $svg
      $subregions = @{ halfblock=2; quadrant=4; braille=8 }
      if ($image.DocumentElement.LocalName -ne 'svg' -or $image.DocumentElement.GetAttribute('viewBox') -ne '0 0 640 400') { throw "SVG geometry invalid: $name" }
      $rects = $image.DocumentElement.GetElementsByTagName('rect')
      if ($rects.Count -ne (1 + 160 * 50 * $subregions[$mode])) { throw "SVG coverage count invalid: $name" }
      $vtText = $strictUtf8.GetString([System.IO.File]::ReadAllBytes($vt))
      if (-not $vtText.StartsWith([string][char]27 + '[H')) { throw "VT snapshot is not a standalone frame: $name" }
      # Distinct non-baseline glyph observations are retained, not used as
      # a font-coverage assertion. A static page can legitimately be flat.
      $nonBaseline = switch ($mode) {
        'quadrant' { [regex]::Matches($vtText,'[\u2584\u2588\u258C\u2590\u2596-\u259F]').Count }
        'braille' { [regex]::Matches($vtText,'[\u2801-\u28FF]').Count }
        default { 0 }
      }
      $results.Add([ordered]@{
        case=$name
        fixture=$case.Fixture
        glyph=$mode
        requested_fps=$case.Fps
        wall_seconds=$data.measurement.wall_seconds
        rendered_frames=$data.output.rendered_frames
        rendered_fps=$data.output.rendered_fps
        emitted_fps=$data.output.emitted_fps
        coalesced_generations=$data.source.coalesced_generations
        conversion=$data.timing.conversion
        planning=$data.timing.diff_planning
        serialization=$data.timing.selected_serialization
        process=$data.process
        paired_full_bytes=$data.output.same_frame_full_bytes
        paired_differential_bytes=$data.output.same_frame_differential_bytes
        differential_to_full_ratio=$data.output.same_frame_differential_to_full_ratio
        final_nonbaseline_glyph_count=$nonBaseline
        report_sha256=(Get-FileHash -Algorithm SHA256 $report).Hash.ToLowerInvariant()
        svg_sha256=(Get-FileHash -Algorithm SHA256 $svg).Hash.ToLowerInvariant()
        vt_sha256=(Get-FileHash -Algorithm SHA256 $vt).Hash.ToLowerInvariant()
      })
      Write-Summary 'incomplete'
    }
  }
  foreach ($mode in @('quadrant','braille')) {
    if (-not ($results | Where-Object { $_.glyph -eq $mode -and $_.final_nonbaseline_glyph_count -gt 0 })) {
      throw "No nonbaseline glyph observed across corpus: $mode"
    }
  }
  # Same-frame exact oracle for the incremental path. Separate timing samples
  # include verification overhead and are not a production throughput claim.
  foreach ($mode in @('halfblock','quadrant','braille')) {
    $report = Join-Path $output "incremental-$mode.json"
    $log = Join-Path $output "incremental-$mode.log"
    & $exe --private --fixture motion-scroll --glyph $mode --verify-incremental --width 640 --height 360 --columns 160 --rows 50 --fps 30 --cef-fps 60 --emitter differential --benchmark 5s --no-terminal --quiet --report $report > $log 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Incremental reference check failed: $mode" }
    $r = Get-Content -Raw $report | ConvertFrom-Json
    $n = $r.telemetry.output.rendered_frames
    if (-not $r.runtime.closed_cleanly -or -not $r.browser.profile_cleanup -or $n -lt 2 -or $r.telemetry.identity.source_revision -ne $revision -or $r.telemetry.identity.source_tree -ne $tree -or $r.telemetry.identity.source_dirty) { throw "Incremental CEF identity/lifecycle failed: $mode" }
    if (-not $r.renderer.incremental -or -not $r.renderer.incremental_verify -or $r.renderer.incremental_verified_frames -ne $n -or ($r.renderer.incremental_sampled_cells + $r.renderer.incremental_reused_cells) -ne ($n * 160 * 50)) { throw "Incremental accounting failed: $mode" }
    if ($r.renderer.incremental_renderer_timing_ms.sample_count -ne $n -or $r.renderer.incremental_reference_timing_ms.sample_count -ne $n -or $r.renderer.incremental_renderer_timing_ms.average_ms -le 0 -or $r.renderer.incremental_reference_timing_ms.average_ms -le 0) { throw "Missing paired renderer timing: $mode" }
    $incrementalResults.Add([ordered]@{ glyph=$mode; frames=$n; renderer=$r.renderer; report_sha256=(Get-FileHash -Algorithm SHA256 $report).Hash.ToLowerInvariant() })
    Write-Summary 'incomplete'
  }
  # Forced repeated rendering of a frozen local fixture: a complete identical
  # source snapshot must reuse all cells and remain equal to the full oracle.
  # This witnesses exact static stability, not motion-perception stability.
  foreach ($mode in @('halfblock','quadrant','braille','atlas')) {
    $report = Join-Path $output "static-repeat-$mode.json"
    $log = Join-Path $output "static-repeat-$mode.log"
    & $exe --private --fixture flat-ui --freeze --glyph $mode --verify-incremental --width 640 --height 360 --columns 120 --rows 40 --fps 20 --cef-fps 60 --emitter differential --full-repaint-ms 250 --benchmark 5s --no-terminal --quiet --report $report > $log 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Static repeat failed: $mode" }
    $r = Get-Content -Raw $report | ConvertFrom-Json
    $n = $r.telemetry.output.rendered_frames
    if (-not $r.load.complete -or -not $r.runtime.closed_cleanly -or -not $r.browser.profile_cleanup -or $r.telemetry.identity.source_revision -ne $revision -or $r.telemetry.identity.source_tree -ne $tree -or $r.telemetry.identity.source_dirty -or $r.renderer.incremental_verified_frames -ne $n -or $r.renderer.incremental_identical_source_frames -lt 3) { throw "Static repeat identity/stability failed: $mode" }
    if ($r.renderer.incremental_renderer_timing_ms.sample_count -ne $n -or $r.renderer.incremental_reference_timing_ms.sample_count -ne $n) { throw "Static repeat timing incomplete: $mode" }
    $staticResults.Add([ordered]@{glyph=$mode;frames=$n;renderer=$r.renderer;report_sha256=(Get-FileHash -Algorithm SHA256 $report).Hash.ToLowerInvariant()})
    Write-Summary 'incomplete'
  }
  # Explicit commands on a bundled local fixture, through the actual VT parser
  # and Chromium APIs. No clipboard inspection or external navigation.
  $commandCases = @(
    @{ Name='find'; Commands=@('find Solid surfaces'); Profile='text'; Encoder='quadrant-2x2' },
    @{ Name='find-clear'; Commands=@('find Solid surfaces','find-clear'); Profile='photo'; Encoder='halfblock-u2580' },
    @{ Name='zoom-in'; Commands=@('zoom-in'); Profile='motion'; Encoder='halfblock-u2580' },
    @{ Name='zoom-reset'; Commands=@('zoom-in','zoom-reset'); Profile='art'; Encoder='braille-2x4' }
  )
  foreach ($case in $commandCases) {
    $report = Join-Path $output "browser-$($case.Name).json"
    $log = Join-Path $output "browser-$($case.Name).log"
    $bytes = ''
    foreach ($command in $case.Commands) { $bytes += [char]27 + [string][char]15 + $command + [char]13 }
    $hex = [Convert]::ToHexString([System.Text.Encoding]::UTF8.GetBytes($bytes))
    & $exe --private --fixture flat-ui --freeze --render-profile $case.Profile --fps 20 --width 640 --height 360 --columns 120 --rows 40 --benchmark 10s --no-terminal --quiet --input-hex $hex --report $report > $log 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Browser command case failed: $($case.Name)" }
    $raw = Get-Content -Raw $report
    $r = $raw | ConvertFrom-Json
    if (-not $r.runtime.closed_cleanly -or -not $r.browser.profile_cleanup -or -not $r.load.complete -or $r.telemetry.identity.source_revision -ne $revision -or $r.telemetry.identity.source_tree -ne $tree -or $r.telemetry.identity.source_dirty) { throw "Browser command identity/lifecycle: $($case.Name)" }
    if ($r.renderer.render_profile -ne $case.Profile -or $r.renderer.glyph_encoder -ne $case.Encoder -or $r.renderer.max_fps -ne 20) { throw "Render profile or explicit override not applied: $($case.Name)" }
    # Pinned CEF f059e67 tests/ceftests/find_handler_unittest.cc explicitly
    # expects ordinal 0 for a unique match. Require the actual exact count,
    # final callback and zero-based ordinal rather than a one-based assumption.
    if ($case.Name -eq 'find' -and (-not $r.browser.find_active -or -not $r.browser.find_final -or $r.browser.find_count -ne 1 -or $null -eq $r.browser.find_ordinal -or $r.browser.find_ordinal -ne 0 -or $r.browser.find_requests -ne 1 -or $r.browser.find_notifications -lt 1)) { throw 'Native Chromium find result not established' }
    if ($case.Name -eq 'find-clear' -and ($r.browser.find_active -or $null -ne $r.browser.find_count -or $r.browser.find_requests -ne 1)) { throw 'Find clear not established' }
    if ($case.Name -eq 'zoom-in' -and ($r.browser.zoom_requests -ne 1 -or $r.browser.zoom_level -le 0)) { throw 'CEF zoom-in not established' }
    if ($case.Name -eq 'zoom-reset' -and ($r.browser.zoom_requests -ne 2 -or $null -eq $r.browser.zoom_level -or [Math]::Abs($r.browser.zoom_level) -gt 0.00001)) { throw 'CEF zoom reset not established' }
    if ($raw.Contains('Solid surfaces')) { throw 'Search query leaked into report' }
    $controlResults.Add([ordered]@{ case=$case.Name; profile=$case.Profile; find_notifications=$r.browser.find_notifications; find_count=$r.browser.find_count; zoom_requests=$r.browser.zoom_requests; zoom_level=$r.browser.zoom_level; report_sha256=(Get-FileHash -Algorithm SHA256 $report).Hash.ToLowerInvariant() })
    Write-Summary 'incomplete'
  }
  foreach ($case in @(
    @{ Name='atlas'; Fixture='raster-imagery'; Glyph='atlas'; Encoder='font-atlas-4x8'; Filter='box'; Quantizer='baseline'; Dither=0; Color='true' },
    @{ Name='oklab-dither'; Fixture='colour-ramps'; Glyph='quadrant'; Encoder='quadrant-2x2'; Filter='linear-box'; Quantizer='oklab'; Dither=12; Color='256' }
  )) {
    $report = Join-Path $output "visual-$($case.Name).json"
    $svg = Join-Path $output "visual-$($case.Name).svg"
    $vt = Join-Path $output "visual-$($case.Name).vt"
    $log = Join-Path $output "visual-$($case.Name).log"
    & $exe --private --fixture $case.Fixture --freeze --glyph $case.Glyph --filter $case.Filter --quantizer $case.Quantizer --dither $case.Dither --colors $case.Color --width 640 --height 360 --columns 120 --rows 40 --fps 20 --verify-incremental --emitter differential --benchmark 5s --no-terminal --quiet --report $report --evidence-svg $svg --vt-output $vt > $log 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Visual experiment failed: $($case.Name)" }
    $r = Get-Content -Raw $report | ConvertFrom-Json
    if (-not $r.runtime.closed_cleanly -or -not $r.browser.profile_cleanup -or -not $r.load.complete -or $r.telemetry.identity.source_revision -ne $revision -or $r.telemetry.identity.source_tree -ne $tree -or $r.telemetry.identity.source_dirty) { throw "Visual identity/lifecycle: $($case.Name)" }
    if ($r.renderer.glyph_encoder -ne $case.Encoder -or $r.renderer.sampling_filter -ne $case.Filter -or $r.renderer.dither_strength -ne $case.Dither -or $r.renderer.incremental_verified_frames -ne $r.telemetry.output.rendered_frames) { throw "Visual options/oracle mismatch: $($case.Name)" }
    if ($case.Name -eq 'atlas') {
      if ($r.renderer.atlas_font -ne 'Consolas' -or $r.renderer.atlas_glyph_count -lt 64 -or $r.renderer.atlas_fingerprint -notmatch '^[0-9a-f]{16}$') { throw 'Measured installed-font atlas not established' }
      [xml]$image = Get-Content -Raw $svg
      if ($image.DocumentElement.GetElementsByTagName('rect').Count -ne (1+120*40*32)) { throw 'Atlas SVG does not reconstruct the measured coverage lattice' }
    } elseif ($r.telemetry.configuration.quantizer -ne 'oklab-lut5' -or $r.telemetry.configuration.dither_strength -ne 12) { throw 'Oklab/dither provenance missing' }
    $visualResults.Add([ordered]@{case=$case.Name; renderer=$r.renderer; conversion=$r.telemetry.timing.conversion; report_sha256=(Get-FileHash -Algorithm SHA256 $report).Hash.ToLowerInvariant(); svg_sha256=(Get-FileHash -Algorithm SHA256 $svg).Hash.ToLowerInvariant(); vt_sha256=(Get-FileHash -Algorithm SHA256 $vt).Hash.ToLowerInvariant()})
    Write-Summary 'incomplete'
  }
  # Actual animated creative application through live OSR and VT conversion.
  $report = Join-Path $output 'creative-lab.json'
  $svg = Join-Path $output 'creative-lab.svg'
  $vt = Join-Path $output 'creative-lab.vt'
  & $exe --private --fixture creative-lab --render-profile motion --width 640 --height 360 --columns 160 --rows 50 --fps 30 --cef-fps 60 --emitter differential --compare-emitter --benchmark 6s --no-terminal --quiet --report $report --evidence-svg $svg --vt-output $vt > (Join-Path $output 'creative-lab.log') 2>&1
  if ($LASTEXITCODE -ne 0) { throw 'Creative live presentation failed' }
  $r = Get-Content -Raw $report | ConvertFrom-Json
  if (-not $r.load.complete -or -not $r.runtime.closed_cleanly -or -not $r.browser.profile_cleanup -or $r.telemetry.identity.source_revision -ne $revision -or $r.telemetry.identity.source_tree -ne $tree -or $r.telemetry.identity.source_dirty -or $r.telemetry.configuration.fixture_manifest_sha256 -ne $fixtureHash -or $r.telemetry.configuration.fixture_id -ne 'creative-lab' -or $r.telemetry.output.rendered_frames -lt 3) { throw 'Creative live identity, progression or lifecycle failed' }
  $creativeResults.Add([ordered]@{fixture='creative-lab'; telemetry=$r.telemetry; report_sha256=(Get-FileHash -Algorithm SHA256 $report).Hash.ToLowerInvariant(); svg_sha256=(Get-FileHash -Algorithm SHA256 $svg).Hash.ToLowerInvariant(); vt_sha256=(Get-FileHash -Algorithm SHA256 $vt).Hash.ToLowerInvariant()})
  Write-Summary 'incomplete'
  & $exe --glyph invalid --no-terminal --benchmark 3s > (Join-Path $output 'invalid-glyph.log') 2>&1
  if ($LASTEXITCODE -ne 2) { throw 'Invalid glyph CLI option was accepted' }
  Write-Summary 'pass'
} catch {
  Write-Summary 'fail' $_.Exception.Message
  throw
}
exit 0
