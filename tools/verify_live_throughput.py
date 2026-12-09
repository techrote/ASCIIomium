#!/usr/bin/env python3
"""Matched, bounded real-CEF throughput observations; no physical-terminal claim.

The reference is the preserved PR #46 source. Frozen final full-VT snapshots
are compared exactly. Motion processes have independent clocks, so their
frames and percentiles are not claimed to be paired or pixel-identical.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import sys
import time

REFERENCE_REVISION = "935d90461b8c9a2f2edc04391d54a0656690f593"
REFERENCE_TREE = "82d9cbfd80d4bb4e20f87d35f43bf13437abcd02"
CEF_COMPILE = "151.3.17+gf059e67+chromium-151.0.7922.138"
CEF_RUNTIME = "151.3.17"
CHROMIUM_RUNTIME = "151.0.7922.138"
FIXTURE_BLOBS = {
    "common.css": "d8923162c972714ed872d97477728b3fd1c12253",
    "common.js": "6f39bde5b63c61e21a140e752be734f0c72e4e72",
    "flat-ui.html": "58f175fc4ab3095c3778f74745502d8802fb0e4d",
    "motion-scroll.html": "a8bf92eb1617c8d87d5400931878de6c848fedfc",
}
ENCODERS = {"halfblock": "halfblock-u2580", "quadrant": "quadrant-2x2",
            "braille": "braille-2x4"}
VARIANTS = {
    "reference-completion-full": {
        "build": "reference", "pacing": "completion", "emitter": "full",
        "incremental": False, "comparison": "same-policy reference"},
    "candidate-completion-full": {
        "build": "candidate", "pacing": "completion", "emitter": "full",
        "incremental": False, "comparison": "same-policy candidate"},
    "candidate-deadline-full": {
        "build": "candidate", "pacing": "deadline", "emitter": "full",
        "incremental": False, "comparison": "changed scheduling policy"},
    "candidate-deadline-compact-incremental": {
        "build": "candidate", "pacing": "deadline", "emitter": "compact",
        "incremental": True, "comparison": "changed scheduling/emission/cache policy"},
}
STAGES = ("source_acquisition", "composition", "sampling_and_fitting",
          "conversion", "diff_planning", "selected_serialization",
          "complete_frame", "frame_start_interval", "terminal_write")
NEW_STAGES = ("source_acquisition", "composition", "sampling_and_fitting",
              "complete_frame", "frame_start_interval")
DURATION_MS = 2000
DURATION_CHOICES = (DURATION_MS, 10000)
WORKLOAD_CHOICES = ("all", "motion-120x40")
REPEATS = 2


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    result = hashlib.sha256()
    with Path(path).open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def git_blob(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode("ascii") + b"\0" + data).hexdigest()


def strict_object(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, "duplicate JSON member: " + key)
        result[key] = value
    return result


def read_json(path):
    def invalid_number(value):
        raise ValueError("non-finite JSON number: " + value)
    with Path(path).open(encoding="utf-8-sig") as handle:
        return json.load(handle, object_pairs_hook=strict_object,
                         parse_constant=invalid_number)


def write_json(path, value):
    temporary = path.with_suffix(path.suffix + ".tmp")
    with temporary.open("w", encoding="utf-8", newline="\n") as handle:
        json.dump(value, handle, indent=2, allow_nan=False)
        handle.write("\n")
    temporary.replace(path)


def finite(value, label, minimum=0.0):
    require(type(value) in (int, float) and math.isfinite(value) and value >= minimum,
            label + " must be a finite number >= " + str(minimum))
    return value


def count(value, label, minimum=0):
    require(type(value) is int and value >= minimum, label + " must be an integer >= " + str(minimum))
    return value


def near(actual, expected, label):
    finite(actual, label)
    require(math.isclose(actual, expected, rel_tol=1e-6, abs_tol=2e-6),
            label + " differs from raw counters and denominator")


def workload_cases(workload="all"):
    require(workload in WORKLOAD_CHOICES, "unknown workload selector")
    cases = []
    for fixture in ("flat-ui", "motion-scroll"):
        for glyph in ENCODERS:
            cases.append({"fixture": fixture, "glyph": glyph, "columns": 120, "rows": 40})
    for columns, rows in ((80, 25), (160, 50)):
        cases.append({"fixture": "motion-scroll", "glyph": "halfblock",
                      "columns": columns, "rows": rows})
    for case in cases:
        case["id"] = "{fixture}-{glyph}-{columns}x{rows}".format(**case)
        case["frozen"] = case["fixture"] == "flat-ui"
    if workload == "motion-120x40":
        cases = [case for case in cases if case["fixture"] == "motion-scroll" and
                 (case["columns"], case["rows"]) == (120, 40)]
    return cases


def run_plan(workload="all"):
    plan = []
    for case in workload_cases(workload):
        for repeat in range(REPEATS):
            order = list(VARIANTS)
            if repeat % 2:
                order.reverse()
            for variant in order:
                plan.append({"sequence": len(plan), "id": case["id"] + "-r" +
                             str(repeat + 1) + "-" + variant, "case": case,
                             "repeat": repeat + 1, "variant": variant})
    return plan


def command_for(directory, run, report, vt, duration_ms=DURATION_MS):
    require(type(duration_ms) is int and duration_ms in DURATION_CHOICES,
            "duration must be one of the declared 2000/10000 ms intervals")
    case, variant = run["case"], VARIANTS[run["variant"]]
    command = [str(directory / "asciiomium_live.exe"), "--private",
               "--fixture", case["fixture"], "--glyph", case["glyph"],
               "--width", "640", "--height", "360",
               "--columns", str(case["columns"]), "--rows", str(case["rows"]),
               "--fps", "60", "--cef-fps", "60", "--colors", "1024",
               "--filter", "box", "--fit", "contain", "--cell-aspect", "0.5",
               "--quantizer", "baseline", "--dither", "0",
               "--full-repaint-ms", "0", "--benchmark", str(duration_ms) + "ms",
               "--emitter", variant["emitter"], "--telemetry", "on",
               "--no-terminal", "--quiet", "--report", str(report),
               "--vt-output", str(vt)]
    # #46 has only completion pacing; do not pass a new option to old source.
    if variant["build"] == "candidate":
        command += ["--pacing", variant["pacing"]]
    if variant["incremental"]:
        command.append("--incremental")
    if case["frozen"]:
        command.append("--freeze")
    return command


def inspect_build(directory):
    require(directory.is_dir(), "binary directory missing: " + str(directory))
    result = {"directory": str(directory), "files": {}}
    for name in ("asciiomium_live.exe", "libcef.dll", "fixtures/web/MANIFEST.json"):
        path = directory / name
        require(path.is_file(), "staged runtime file missing: " + str(path))
        result["files"][name] = {"bytes": path.stat().st_size, "sha256": digest(path)}
    manifest = read_json(directory / "fixtures/web/MANIFEST.json")
    require(manifest["schema"] == "asciiomium-web-fixture-manifest-v1" and
            manifest["bundle_version"] == "web-fixtures-v1" and
            manifest["hash_kind"] == "git-blob-sha1", "fixture manifest contract mismatch")
    for name, expected in FIXTURE_BLOBS.items():
        path = directory / "fixtures/web" / name
        data = path.read_bytes()
        require(manifest["files"].get(name) == expected and git_blob(data) == expected,
                "matched fixture differs from preserved reference: " + name)
        result["files"]["fixtures/web/" + name] = {
            "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(),
            "git_blob_sha1": expected}
    result["fixture_manifest_sha256"] = result["files"]["fixtures/web/MANIFEST.json"]["sha256"]
    return result


def validate_timing(stage, label, expected_count=None, require_p99=False):
    require(isinstance(stage, dict), "missing timing stage: " + label)
    samples = count(stage["sample_count"], label + ".sample_count")
    if expected_count is not None:
        require(samples == expected_count, label + " does not cover expected samples")
    capacity = count(stage["percentile_capacity"], label + ".capacity", 1)
    require(capacity == 2048, label + " changed bounded history capacity")
    require(stage["percentile_sample_count"] == min(samples, capacity),
            label + " retained sample count is inconsistent")
    for metric in ("mean_ms", "p50_ms", "p95_ms"):
        if samples:
            finite(stage[metric], label + "." + metric)
        else:
            require(stage[metric] is None, label + " invents timing with no samples")
    if require_p99:
        require("p99_ms" in stage, label + " lacks candidate p99")
    if "p99_ms" in stage:
        if samples:
            finite(stage["p99_ms"], label + ".p99_ms")
        else:
            require(stage["p99_ms"] is None, label + " invents p99 with no samples")
    if samples:
        require(stage["p50_ms"] <= stage["p95_ms"], label + " quantiles are out of order")
        if "p99_ms" in stage:
            require(stage["p95_ms"] <= stage["p99_ms"], label + " p99 is out of order")
    return dict(stage, p99_ms=stage.get("p99_ms"))


def validate_loop_diagnostics(raw, seconds, frames, stages):
    """Optional newer wall-time probes; absent historical data remains null."""
    if "loop_diagnostics" not in raw:
        return None
    diagnostics = raw["loop_diagnostics"]
    require(isinstance(diagnostics, dict) and diagnostics.get("enabled") is True,
            "loop diagnostics missing or disabled despite requested telemetry")
    require(diagnostics.get("scope") ==
            "main render loop wall time; includes page loading and OS scheduling during pump; excludes CefInitialize and shutdown",
            "loop diagnostics use an unknown clock scope")
    require(diagnostics.get("mean_and_max_scope") == "all accepted samples" and
            diagnostics.get("percentile_scope") == "most recent 2048 samples; ceil(p*(N-1))",
            "loop diagnostics changed sample scope")
    loops = count(raw["runtime"].get("loop_iterations"), "loop_iterations", frames)
    pump = diagnostics.get("cef_message_pump")
    require(isinstance(pump, dict), "missing CEF pump timings")
    require(count(pump.get("sample_count"), "pump.sample_count", 1) == loops,
            "CEF pump timing does not cover every loop iteration")
    require(count(pump.get("percentile_retained_samples"), "pump.retained_samples", 1) == min(loops, 2048),
            "CEF pump percentile history is inconsistent")
    mean = finite(pump.get("average_ms"), "pump.average_ms")
    p50, p95, p99 = [finite(pump.get(key), "pump." + key)
                    for key in ("p50_ms", "p95_ms", "p99_ms")]
    require(p50 <= p95 <= p99, "CEF pump quantiles are out of order")
    maximum = finite(diagnostics.get("cef_message_pump_max_ms"), "pump.max_ms")
    # Native JSON rounds milliseconds to six decimal places. Account only for
    # that representation error when reconciling all-sample time totals.
    tolerance = max(0.001, loops * 0.000001)
    require(maximum >= max(mean, p99) and maximum <= mean * loops + tolerance and
            mean * loops <= seconds * 1000 + tolerance,
            "CEF pump maximum/total exceeds its measured interval")
    first = finite(diagnostics.get("first_completed_frame_ms"), "first_completed_frame_ms")
    require(first <= seconds * 1000 + 0.001, "first completed frame is outside the render loop")
    interval_max = diagnostics.get("frame_start_interval_max_ms")
    if frames > 1:
        interval_max = finite(interval_max, "frame_start_interval_max_ms")
        interval = stages.get("frame_start_interval")
        require(isinstance(interval, dict) and interval["sample_count"] == frames - 1,
                "frame-interval maximum has no complete timing series")
        require(interval_max >= max(interval["mean_ms"], interval["p99_ms"]) and
                interval_max <= interval["mean_ms"] * (frames - 1) + tolerance and
                interval["mean_ms"] * (frames - 1) <= seconds * 1000 + tolerance,
                "frame-interval maximum/total exceeds its measured interval")
    else:
        require(interval_max is None, "frame-interval maximum invented for one frame")
    return diagnostics


def validate_report(raw, run, build, revision, expected_tree=None, duration_ms=DURATION_MS):
    """Validate successful real-run contracts; never infer unavailable old metrics."""
    require(type(duration_ms) is int and duration_ms in DURATION_CHOICES,
            "duration must be one of the declared 2000/10000 ms intervals")
    case, variant = run["case"], VARIANTS[run["variant"]]
    candidate = variant["build"] == "candidate"
    require(raw["schema"] == "asciiomium-live-v1", "wrong live report schema")
    telemetry = raw["telemetry"]
    require(telemetry["schema"] == "asciiomium-runtime-telemetry-v1", "wrong telemetry schema")
    identity = telemetry["identity"]
    expected = revision if candidate else REFERENCE_REVISION
    require(identity["source_revision"] == expected and identity["source_dirty"] is False,
            "build source revision is not clean and exact")
    require(re.fullmatch(r"[0-9a-f]{40}", identity["source_tree"]) is not None, "missing source tree")
    tree = expected_tree if candidate else REFERENCE_TREE
    if tree is not None:
        require(identity["source_tree"] == tree, "build source tree mismatch")
    require(identity["build_configuration"].lower() == "release", "throughput requires Release build")
    require(identity["architecture"].lower() in ("x64", "amd64", "x86_64"), "not a Windows x64 build")
    require(identity["asciiomium_version"] == "0.1.0" and bool(identity["compiler"]),
            "build identity is incomplete")
    require(identity["cef_headers_match_runtime"] is True and
            identity["cef_compile"] == CEF_COMPILE and
            identity["cef_runtime"] == CEF_RUNTIME and
            identity["chromium_runtime"] == CHROMIUM_RUNTIME, "pinned CEF/Chromium identity mismatch")
    require(raw["fixture_resolution"] == "executable-relative", "fixture path was overridden")
    require(raw["load"]["complete"] is True and raw["load"]["error_code"] == 0,
            "fixture did not load successfully")
    require(raw["runtime"]["closed_cleanly"] is True and raw["runtime"]["terminal_output"] is False,
            "headless browser did not close cleanly")
    require(raw["sandbox"] == "disabled-temporary-direct-executable-bootstrap",
            "development security boundary changed")
    callback = raw["callbacks"]
    require(callback["failed"] is False and callback["first_failure"] == "none" and
            all(callback[x] == 0 for x in ("paint_failures", "suppressed_paints", "diagnostic_failures")),
            "callback failure recorded")
    browser, supervisor = raw["browser"], raw["private_supervisor"]
    require(browser["profile_mode"] == "private" and browser["profile_cleanup"] is True and
            browser["profile_cleanup_error"] == 0 and supervisor["profile_removed"] is True and
            supervisor["process_tree_reaped"] is True and supervisor["worker_exit"] == 0,
            "private worker/profile was not fully cleaned")
    config = telemetry["configuration"]
    expected_config = {
        "source_kind": "bundled-fixture", "fixture_id": case["fixture"],
        "fixture_bundle_version": "web-fixtures-v1",
        "fixture_manifest_sha256": build["fixture_manifest_sha256"],
        "fixture_frozen": case["frozen"], "source_width": 640, "source_height": 360,
        "terminal_columns": case["columns"], "terminal_rows": case["rows"],
        "glyph_encoder": ENCODERS[case["glyph"]], "color_mode": "1024",
        "quantizer": "baseline", "dither_strength": 0, "sampling_filter": "box",
        "fit_mode": "contain", "cell_aspect": 0.5, "emitter": variant["emitter"],
        "frame_cap_fps": 60, "cef_frame_cap_fps": 60, "full_repaint_interval_ms": 0,
        "terminal_output": False, "comparison_enabled": False,
    }
    for key, expected_value in expected_config.items():
        require(key in config and config[key] == expected_value, "configuration mismatch: " + key)
    pacing = "start-deadline-v1" if variant["pacing"] == "deadline" else "completion-delay"
    if candidate:
        require(config["pacing"] == pacing and config["settings_changes"] == 0,
                "pacing/configuration changed during run")
        require(raw["runtime"]["final_frame_matches_configuration"] is True,
                "final snapshot belongs to stale configuration")
        require(raw["runtime"].get("diagnostic_transcript_overhead", False) is False and
                raw["runtime"].get("vt_transcript_frames", 0) == 0, "diagnostic transcript work contaminated timing")
    renderer = raw["renderer"]
    require(renderer["glyph_encoder"] == ENCODERS[case["glyph"]] and
            renderer["incremental"] is variant["incremental"] and
            renderer["incremental_verify"] is False and renderer["incremental_verified_frames"] == 0,
            "renderer policy or verification overhead mismatch")
    measurement = telemetry["measurement"]
    require(measurement["benchmark_mode"] is True and measurement["completed_normally"] is True and
            measurement["exit_reason"] == "duration" and raw["exit_reason"] == "duration" and
            measurement["requested_duration_ms"] == duration_ms, "benchmark interval did not complete normally")
    seconds = finite(measurement["wall_seconds"], "wall_seconds", duration_ms / 1000)
    output = telemetry["output"]
    frames = count(output["rendered_frames"], "rendered_frames", 1 if case["frozen"] else 2)
    emitted = count(output["emitted_frames"], "emitted_frames", 1)
    empty = count(output["empty_payload_frames"], "empty_payload_frames")
    require(output["frame_accounting_consistent"] is True and emitted <= frames and
            emitted + empty == frames, "frame accounting mismatch")
    count(output["full_reconstructions"], "full_reconstructions", 1)
    byte_count = count(output["bytes_serialized"], "bytes_serialized", 1)
    require(output["bytes_written_to_terminal"] is None, "fabricated physical terminal writes")
    require(output["same_frame_full_bytes"] is None and output["same_frame_differential_bytes"] is None and
            output["same_frame_differential_to_full_ratio"] is None, "paired serializer overhead was enabled")
    require(raw["emission"]["bytes_serialized"] == byte_count and
            raw["emission"]["comparison_enabled"] is False, "legacy/new emission counters disagree")
    near(output["rendered_fps"], frames / seconds, "rendered_fps")
    near(output["emitted_fps"], emitted / seconds, "emitted_fps")
    near(output["bytes_per_second"], byte_count / seconds, "bytes_per_second")
    near(output["bytes_per_rendered_frame"], byte_count / frames, "bytes_per_rendered_frame")
    if variant["emitter"] == "full":
        require(emitted == frames and empty == 0 and
                output["written_cells"] == frames * case["columns"] * case["rows"],
                "full emitter skipped cells or frames")
    source = telemetry["source"]
    for key in ("view_paints_start", "view_paints_end", "popup_paints_start", "popup_paints_end",
                "presentation_generation_start", "presentation_generation_end",
                "last_rendered_generation", "distinct_generations_rendered", "coalesced_generations",
                "unrendered_tail_generations"):
        count(source[key], "source." + key)
    require(source["view_paints_end"] >= source["view_paints_start"] and
            source["popup_paints_end"] >= source["popup_paints_start"] and
            source["presentation_generation_end"] >= source["presentation_generation_start"] and
            source["presentation_generation_end"] >= source["last_rendered_generation"],
            "source counters regressed")
    require(source["unrendered_tail_generations"] ==
            source["presentation_generation_end"] - source["last_rendered_generation"],
            "unrendered source tail mismatch")
    require(1 <= source["distinct_generations_rendered"] <= frames, "source/frame identity accounting invalid")
    if not case["frozen"]:
        require(source["distinct_generations_rendered"] >= 2, "motion source did not progress")
    if variant["incremental"]:
        require(renderer["incremental_sampled_cells"] + renderer["incremental_reused_cells"] ==
                frames * case["columns"] * case["rows"], "incremental cell accounting mismatch")
    instrumentation = telemetry["instrumentation"]
    require(instrumentation["timings_and_process_enabled"] is True and
            instrumentation["process_samples"] == 2, "requested timing/process measurements missing")
    timing = telemetry["timing"]
    require(timing["terminal_write"] is None and timing["compared_full_serialization"] is None and
            timing["compared_differential_serialization"] is None, "unexpected terminal/reference timing")
    stages = {}
    for name in STAGES:
        value = timing.get(name)
        required = name in ("conversion", "selected_serialization") or (
            candidate and name in NEW_STAGES) or (name == "diff_planning" and variant["emitter"] == "compact")
        if required:
            expected_samples = frames - 1 if name == "frame_start_interval" else frames
            if name == "source_acquisition":
                expected_samples = None  # Acquisition attempts can end before a frame is available.
            stages[name] = validate_timing(value, name, expected_samples, candidate)
            if name == "source_acquisition":
                require(value["sample_count"] >= frames, "source acquisition samples omit rendered frames")
        else:
            require(value is None, "unexpected stage work: " + name)
            stages[name] = None
    process = telemetry["process"]
    require(isinstance(process, dict), "Windows process measurements unavailable")
    finite(process["cpu_time_ms"], "process.cpu_time_ms")
    finite(process["cpu_interval_seconds"], "process.cpu_interval_seconds", 0.000001)
    finite(process["cpu_percent_one_core"], "process.cpu_percent_one_core")
    finite(process["cpu_percent_machine"], "process.cpu_percent_machine")
    require(process["cpu_interval_source"] == "steady-clock midpoints around GetProcessTimes",
            "CPU interval not tied to process samples")
    for boundary in ("start", "end"):
        for metric in ("working_set_bytes", "private_bytes", "logical_processors"):
            count(process[boundary][metric], "process." + boundary + "." + metric, 1)
    return {
        "identity": identity, "configuration": config, "measurement": measurement,
        "pacing_policy": pacing, "output": output, "source": source, "stages": stages,
        "process": process, "renderer_cache": {
            key: value for key, value in renderer.items() if key.startswith("incremental_")},
        "composition_copies_avoided": raw["runtime"].get("composition_copies_avoided"),
        "reference_unavailable_stages": [] if candidate else list(NEW_STAGES),
        "reference_p99_available": candidate,
        "loop_diagnostics": validate_loop_diagnostics(raw, seconds, frames, stages),
    }


def validate_snapshot(path):
    data = path.read_bytes()
    text = data.decode("utf-8", errors="strict")
    require(text.startswith("\x1b[H") and text.endswith("\x1b[0m"), "final VT is not a standalone full frame")
    return {"file": path.name, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def summarize(records):
    """Pool counts/means only; never average percentiles into a fake percentile."""
    summaries = []
    for case in workload_cases():
        for name in VARIANTS:
            selected = [record for record in records if record["case"]["id"] == case["id"] and
                        record["variant"] == name and record.get("status") == "pass"]
            if not selected:
                continue
            observations = [record["observation"] for record in selected]
            seconds = sum(item["measurement"]["wall_seconds"] for item in observations)
            frames = sum(item["output"]["rendered_frames"] for item in observations)
            bytes_ = sum(item["output"]["bytes_serialized"] for item in observations)
            cpu_ms = sum(item["process"]["cpu_time_ms"] for item in observations)
            cpu_seconds = sum(item["process"]["cpu_interval_seconds"] for item in observations)
            stage_means, quantiles = {}, {}
            for stage in STAGES:
                series = [item["stages"][stage] for item in observations if item["stages"][stage] is not None]
                n = sum(item["sample_count"] for item in series)
                stage_means[stage] = (sum(item["mean_ms"] * item["sample_count"] for item in series
                                          if item["sample_count"]) / n) if n else None
                quantiles[stage] = [{key: item.get(key) for key in (
                    "sample_count", "percentile_sample_count", "p50_ms", "p95_ms", "p99_ms")} for item in series]
            summaries.append({
                "case": case["id"], "variant": name, "runs": len(selected),
                "complete_repeats": len(selected) == REPEATS,
                "wall_seconds": seconds, "rendered_frames": frames,
                "rendered_fps": frames / seconds,
                "per_run_rendered_fps": [item["output"]["rendered_fps"] for item in observations],
                "emitted_fps": sum(item["output"]["emitted_frames"] for item in observations) / seconds,
                "bytes_serialized": bytes_, "bytes_per_second": bytes_ / seconds,
                "bytes_per_rendered_frame": bytes_ / frames,
                "browser_cpu_time_ms": cpu_ms,
                "browser_cpu_percent_one_core": cpu_ms / (cpu_seconds * 10),
                "end_working_set_bytes": [item["process"]["end"]["working_set_bytes"] for item in observations],
                "end_private_bytes": [item["process"]["end"]["private_bytes"] for item in observations],
                "stage_sample_weighted_mean_ms": stage_means,
                "per_run_stage_quantiles": quantiles,
                "per_run_loop_diagnostics": [item.get("loop_diagnostics") for item in observations],
            })
    return summaries


def comparison_rows(summaries):
    by_key = {(item["case"], item["variant"]): item for item in summaries if item["complete_repeats"]}
    rows = []
    comparisons = (
        ("same-policy source comparison", "reference-completion-full", "candidate-completion-full"),
        ("candidate pacing policy change", "candidate-completion-full", "candidate-deadline-full"),
        ("candidate compact/cache policy change", "candidate-deadline-full", "candidate-deadline-compact-incremental"),
    )
    for case in workload_cases():
        for scope, left, right in comparisons:
            a, b = by_key.get((case["id"], left)), by_key.get((case["id"], right))
            if a is None or b is None:
                continue
            rows.append({
                "case": case["id"], "comparison_scope": scope, "reference": left, "candidate": right,
                "motion_frames_are_not_paired": not case["frozen"],
                "frozen_idle_fps_is_not_sustained_capacity": case["frozen"],
                "rendered_fps_ratio": b["rendered_fps"] / a["rendered_fps"],
                "rendered_fps_difference": b["rendered_fps"] - a["rendered_fps"],
                "bytes_per_rendered_frame_ratio": b["bytes_per_rendered_frame"] / a["bytes_per_rendered_frame"],
                "bytes_per_second_ratio": b["bytes_per_second"] / a["bytes_per_second"],
                "negative_fps_observation": b["rendered_fps"] < a["rendered_fps"],
                "stage_sample_weighted_mean_ratios": {
                    key: (b["stage_sample_weighted_mean_ms"][key] / value
                          if value and b["stage_sample_weighted_mean_ms"].get(key) is not None else None)
                    for key, value in a["stage_sample_weighted_mean_ms"].items()},
            })
    return rows


def frozen_equalities(records, workload="all"):
    results = []
    for case in workload_cases(workload):
        if not case["frozen"]:
            continue
        group = [r for r in records if r["case"]["id"] == case["id"] and r.get("status") == "pass"]
        anchor = next((r for r in group if r["variant"] == "reference-completion-full"), None)
        if anchor is None:
            results.append({"case": case["id"], "status": "unavailable", "reason": "reference run unavailable"})
            continue
        expected = anchor["final_full_vt"]["sha256"]
        comparisons = [{"run": r["id"], "sha256": r["final_full_vt"]["sha256"],
                        "equal": r["final_full_vt"]["sha256"] == expected} for r in group if r is not anchor]
        results.append({"case": case["id"], "reference_run": anchor["id"], "reference_sha256": expected,
                        "expected_comparisons": REPEATS * len(VARIANTS) - 1,
                        "comparisons": comparisons,
                        "status": "pass" if len(comparisons) == REPEATS * len(VARIANTS) - 1 and
                        all(r["equal"] for r in comparisons) else "fail"})
    return results


def execute(args):
    from importlib.util import module_from_spec, spec_from_file_location
    helper = Path(__file__).resolve().parents[1] / "tests/runtime_process.py"
    spec = spec_from_file_location("asciiomium_throughput_process", helper)
    module = module_from_spec(spec)
    spec.loader.exec_module(module)
    duration_ms = getattr(args, "duration_ms", DURATION_MS)
    workload = getattr(args, "workload", "all")
    require(type(duration_ms) is int and duration_ms in DURATION_CHOICES,
            "duration must be one of the declared 2000/10000 ms intervals")
    plan = run_plan(workload)
    require(args.timeout_seconds > duration_ms / 1000,
            "process deadline must exceed the requested render interval")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    summary_path = output / "summary.json"
    require(not summary_path.exists(), "output already contains a campaign; choose a fresh output directory")
    started = time.monotonic()
    summary = {
        "schema": "asciiomium-live-throughput-v1", "status": "incomplete",
        "expected_revision": args.expected_revision, "expected_tree": args.expected_tree,
        "reference_revision": REFERENCE_REVISION, "reference_tree": REFERENCE_TREE,
        "harness_sha256": digest(Path(__file__)), "python": platform.python_version(),
        "host_platform": platform.platform(), "expected_runs": len(plan),
        "duration_ms_per_run": duration_ms, "repeats": REPEATS,
        "requested_fps_cap": 60, "source_dimensions": [640, 360],
        "qualification": "Automated Windows headless real CEF; no physical terminal writes or owner hardware acceptance",
        "scope": [
            "Unchanged legacy glyph/color/sample/fit policies; baseline versus candidate completion full is the same-policy comparison.",
            "Deadline full and deadline compact+incremental are separately labelled policy changes.",
            "AB then BA ordering; four variants run forward then reverse for each workload/grid.",
            "Motion processes have independent animation clocks; no cross-process frame equality or causal paired-frame speedup claim.",
            ("Frozen static final full-VT equality includes both repeats and every policy variant."
             if workload == "all" else
             "This motion-only control excludes frozen cases; retain the original campaign's frozen full-VT equalities separately."),
            "Frozen idle FPS is demand-limited and is not a sustained capacity measurement.",
            "Stage means use all samples; p50/p95/p99 remain per-run values and are never pooled from quantiles.",
            "Reference source lacks p99 and acquisition/composition/fitting/complete-frame timing; unavailable values remain null.",
            "Both builds enable telemetry; candidate has additional stage clocks, so instrumentation cost differs.",
            "No compare-emitter, verify-incremental, forced periodic repaint, or per-frame transcript work.",
            "Final full-VT export occurs after the measurement interval. Process metrics exclude CEF child processes.",
            "Two short repeats preserve observations and negative cases; they are not a statistical confidence interval.",
        ],
        "variants": VARIANTS, "plan": plan, "builds": {}, "records": [], "failures": [],
    }
    if duration_ms != DURATION_MS or workload != "all":
        summary["additional_control"] = {
            "protocol": ("motion-120x40-10s-v1" if duration_ms == 10000 and
                         workload == "motion-120x40" else "selected-duration-workload-v1"),
            "workload_selector": workload,
            "purpose": "Investigate initial-paint, CEF-pump or host-scheduling gaps observed in the original two-second Windows campaign.",
            "original_64_run_protocol_is_separate": True,
            "warmup_trimmed": False, "samples_discarded": False,
            "interpretation": "Additional observations; does not replace, pool with, or remove negative observations from the original campaign.",
        }
    write_json(summary_path, summary)
    try:
        for kind in ("reference", "candidate"):
            summary["builds"][kind] = inspect_build(getattr(args, kind).resolve())
        require(summary["builds"]["reference"]["files"]["libcef.dll"]["sha256"] ==
                summary["builds"]["candidate"]["files"]["libcef.dll"]["sha256"],
                "reference/candidate staged libcef.dll differ")
        write_json(summary_path, summary)
        identity_seen = {}
        for run in plan:
            directory = getattr(args, VARIANTS[run["variant"]]["build"]).resolve()
            folder = output / run["id"]
            folder.mkdir()
            report, vt = folder / "report.json", folder / "final.vt"
            stdout, stderr = folder / "stdout.log", folder / "stderr.log"
            command = command_for(directory, run, report, vt, duration_ms)
            record = dict(run, command=command, status="incomplete")
            summary["records"].append(record)
            write_json(summary_path, summary)
            record["process_result"] = module.run_recorded(command, stdout, stderr, timeout=args.timeout_seconds)
            result = record["process_result"]
            record["files"] = {}
            for path in (stdout, stderr, report, vt):
                if path.is_file():
                    record["files"][path.name] = {"bytes": path.stat().st_size, "sha256": digest(path)}
            fatal = result["timed_out"] or result["state"] != "exited"
            try:
                require(result["state"] == "exited" and result["exit_code"] == 0 and not result["timed_out"],
                        "live process failed or timed out")
                raw = read_json(report)
                kind = VARIANTS[run["variant"]]["build"]
                observation = validate_report(raw, run, summary["builds"][kind],
                                              args.expected_revision, args.expected_tree, duration_ms)
                if kind in identity_seen:
                    require(observation["identity"] == identity_seen[kind], "build identity changed between runs")
                else:
                    identity_seen[kind] = observation["identity"]
                record["observation"] = observation
                record["final_full_vt"] = validate_snapshot(vt)
                record["status"] = "pass"
            except (ValueError, KeyError, TypeError, OSError, json.JSONDecodeError) as error:
                record["status"] = "fail"
                record["failure"] = str(error)
                summary["failures"].append({"run": run["id"], "error": str(error)})
                if report.is_file():
                    try:
                        raw = read_json(report)
                        fatal = fatal or not raw.get("runtime", {}).get("closed_cleanly", False) or not (
                            raw.get("private_supervisor", {}).get("process_tree_reaped", False) and
                            raw.get("private_supervisor", {}).get("profile_removed", False))
                    except (ValueError, OSError):
                        fatal = True
                elif result["exit_code"] != 0:
                    fatal = True
            summary["attempted_runs"] = len(summary["records"])
            summary["passed_runs"] = sum(r["status"] == "pass" for r in summary["records"])
            summary["elapsed_seconds"] = time.monotonic() - started
            write_json(summary_path, summary)
            print(str(run["sequence"] + 1) + "/" + str(len(plan)) + " " + run["id"] + ": " + record["status"], flush=True)
            if fatal:
                summary["failures"].append({"error": "Stopped launching after process/cleanup failure; remaining planned runs are unexecuted."})
                break
        summary["aggregates"] = summarize(summary["records"])
        summary["comparisons"] = comparison_rows(summary["aggregates"])
        summary["negative_fps_observations"] = [
            r for r in summary["comparisons"] if r["negative_fps_observation"]]
        summary["frozen_full_vt_equalities"] = frozen_equalities(summary["records"], workload)
        if any(r["status"] != "pass" for r in summary["frozen_full_vt_equalities"]):
            summary["failures"].append({"error": "Frozen final full-VT equality incomplete or failed"})
        summary["status"] = "pass" if not summary["failures"] and len(summary["records"]) == len(plan) else "fail"
    except (ValueError, KeyError, TypeError, OSError, json.JSONDecodeError) as error:
        summary["status"] = "fail"
        summary["failures"].append({"error": str(error), "phase": "preflight-or-campaign"})
    finally:
        summary["elapsed_seconds"] = time.monotonic() - started
        summary["attempted_runs"] = len(summary["records"])
        summary["passed_runs"] = sum(r["status"] == "pass" for r in summary["records"])
        write_json(summary_path, summary)
    print("Live throughput campaign " + summary["status"] + ": " + str(summary_path), flush=True)
    return 0 if summary["status"] == "pass" else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--candidate", type=Path, required=True, help="candidate Release bin directory")
    parser.add_argument("--reference", type=Path, required=True, help="exact PR #46 Release bin directory")
    parser.add_argument("--output", type=Path, required=True, help="fresh evidence directory")
    parser.add_argument("--expected-revision", required=True, help="exact clean candidate 40-character source SHA")
    parser.add_argument("--expected-tree", help="optional independent candidate tree SHA")
    parser.add_argument("--timeout-seconds", type=float, default=35, help="per-process deadline, including startup/cleanup")
    parser.add_argument("--duration-ms", type=int, choices=DURATION_CHOICES, default=DURATION_MS,
                        help="render-loop duration; default preserves the original 2000 ms protocol")
    parser.add_argument("--workload", choices=WORKLOAD_CHOICES, default="all",
                        help="all keeps the original 64 runs; motion-120x40 selects 24 runs")
    args = parser.parse_args()
    for field in ("expected_revision", "expected_tree"):
        value = getattr(args, field)
        if value is not None and re.fullmatch(r"[0-9a-f]{40}", value) is None:
            parser.error("--" + field.replace("_", "-") + " must be a lowercase 40-character SHA")
    if not math.isfinite(args.timeout_seconds) or not 10 <= args.timeout_seconds <= 60:
        parser.error("--timeout-seconds must be in 10..60")
    try:
        return execute(args)
    except (ValueError, OSError, ImportError) as error:
        print("Live throughput campaign failed: " + str(error), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
