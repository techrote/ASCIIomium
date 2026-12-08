"""Harness contract tests only: synthetic reports do not qualify CEF or FPS."""
from __future__ import annotations

import copy
import importlib.util
import json
import os
from pathlib import Path
import tempfile
import unittest

SOURCE = Path(os.environ.get("ASCIIOMIUM_LIVE_THROUGHPUT_HARNESS",
    Path(__file__).resolve().parents[1] / "tools/verify_live_throughput.py"))
SPEC = importlib.util.spec_from_file_location("verify_live_throughput", SOURCE)
harness = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(harness)

REVISION = "1" * 40
TREE = "2" * 40
MANIFEST = "3" * 64


def timing(samples=100, candidate=True):
    value = {"sample_count": samples, "percentile_capacity": 2048,
             "percentile_sample_count": min(samples, 2048),
             "mean_ms": 2.0 if samples else None,
             "p50_ms": 1.5 if samples else None, "p95_ms": 3.0 if samples else None}
    if candidate:
        value["p99_ms"] = 4.0 if samples else None
    return value


def report_for(run):
    variant, case = harness.VARIANTS[run["variant"]], run["case"]
    candidate = variant["build"] == "candidate"
    frames, seconds = 100, 2.0
    cells = frames * case["columns"] * case["rows"]
    process_snapshot = {"working_set_bytes": 1024, "private_bytes": 2048,
                        "logical_processors": 2, "lifetime_peak_working_set_bytes": 4096}
    identity = {"source_revision": REVISION if candidate else harness.REFERENCE_REVISION,
                "source_tree": TREE if candidate else harness.REFERENCE_TREE,
                "source_dirty": False, "build_configuration": "Release", "architecture": "x64",
                "asciiomium_version": "0.1.0", "compiler": "synthetic-unit-test",
                "cef_headers_match_runtime": True, "cef_compile": harness.CEF_COMPILE,
                "cef_runtime": harness.CEF_RUNTIME, "chromium_runtime": harness.CHROMIUM_RUNTIME}
    configuration = {
        "source_kind": "bundled-fixture", "fixture_id": case["fixture"],
        "fixture_bundle_version": "web-fixtures-v1", "fixture_manifest_sha256": MANIFEST,
        "fixture_frozen": case["frozen"], "source_width": 640, "source_height": 360,
        "terminal_columns": case["columns"], "terminal_rows": case["rows"],
        "glyph_encoder": harness.ENCODERS[case["glyph"]], "color_mode": "1024",
        "quantizer": "baseline", "dither_strength": 0, "sampling_filter": "box",
        "fit_mode": "contain", "cell_aspect": 0.5, "emitter": variant["emitter"],
        "frame_cap_fps": 60, "cef_frame_cap_fps": 60, "full_repaint_interval_ms": 0,
        "terminal_output": False, "comparison_enabled": False,
    }
    if candidate:
        configuration.update(pacing="start-deadline-v1" if variant["pacing"] == "deadline"
                             else "completion-delay", settings_changes=0)
    stages = {name: None for name in harness.STAGES}
    stages.update(conversion=timing(frames, candidate),
                  selected_serialization=timing(frames, candidate),
                  compared_full_serialization=None, compared_differential_serialization=None)
    if candidate:
        stages.update({name: timing(frames - 1 if name == "frame_start_interval" else frames)
                       for name in harness.NEW_STAGES})
    if variant["emitter"] == "compact":
        stages["diff_planning"] = timing(frames)
    raw = {
        "schema": "asciiomium-live-v1", "fixture_resolution": "executable-relative",
        "sandbox": "disabled-temporary-direct-executable-bootstrap", "exit_reason": "duration",
        "load": {"complete": True, "error_code": 0},
        "runtime": {"closed_cleanly": True, "terminal_output": False,
                    "final_frame_matches_configuration": True,
                    "diagnostic_transcript_overhead": False, "vt_transcript_frames": 0},
        "callbacks": {"failed": False, "first_failure": "none", "paint_failures": 0,
                      "suppressed_paints": 0, "diagnostic_failures": 0},
        "browser": {"profile_mode": "private", "profile_cleanup": True, "profile_cleanup_error": 0},
        "private_supervisor": {"profile_removed": True, "process_tree_reaped": True, "worker_exit": 0},
        "renderer": {"glyph_encoder": harness.ENCODERS[case["glyph"]],
                     "incremental": variant["incremental"], "incremental_verify": False,
                     "incremental_verified_frames": 0, "incremental_sampled_cells": cells,
                     "incremental_reused_cells": 0},
        "emission": {"bytes_serialized": 10000, "comparison_enabled": False},
        "telemetry": {
            "schema": "asciiomium-runtime-telemetry-v1", "identity": identity,
            "configuration": configuration,
            "measurement": {"benchmark_mode": True, "completed_normally": True,
                            "exit_reason": "duration", "requested_duration_ms": 2000, "wall_seconds": seconds},
            "output": {"rendered_frames": frames, "emitted_frames": frames, "empty_payload_frames": 0,
                       "frame_accounting_consistent": True, "full_reconstructions": 1,
                       "bytes_serialized": 10000, "bytes_written_to_terminal": None,
                       "same_frame_full_bytes": None, "same_frame_differential_bytes": None,
                       "same_frame_differential_to_full_ratio": None, "rendered_fps": frames / seconds,
                       "emitted_fps": frames / seconds, "bytes_per_second": 5000.0,
                       "bytes_per_rendered_frame": 100.0, "written_cells": cells},
            "source": {"view_paints_start": 0, "view_paints_end": 101, "popup_paints_start": 0,
                       "popup_paints_end": 0, "presentation_generation_start": 0,
                       "presentation_generation_end": 101, "last_rendered_generation": 100,
                       "distinct_generations_rendered": 100, "coalesced_generations": 0,
                       "unrendered_tail_generations": 1},
            "instrumentation": {"timings_and_process_enabled": True, "process_samples": 2},
            "timing": stages,
            "process": {"start": dict(process_snapshot), "end": dict(process_snapshot),
                        "cpu_time_ms": 100.0, "cpu_interval_seconds": 2.0,
                        "cpu_percent_one_core": 5.0, "cpu_percent_machine": 2.5,
                        "cpu_interval_source": "steady-clock midpoints around GetProcessTimes"},
        },
    }
    return raw


def first_run(variant="candidate-completion-full", frozen=False):
    return next(run for run in harness.run_plan() if run["variant"] == variant and
                run["case"]["frozen"] == frozen)


def validate(raw, run):
    return harness.validate_report(raw, run, {"fixture_manifest_sha256": MANIFEST}, REVISION, TREE)


class LiveThroughputContracts(unittest.TestCase):
    def test_exact_plan_and_alternating_order(self):
        plan = harness.run_plan()
        self.assertEqual(64, len(plan))
        self.assertEqual(64, len({run["id"] for run in plan}))
        self.assertEqual(list(range(64)), [run["sequence"] for run in plan])
        self.assertEqual(8, len(harness.workload_cases()))
        self.assertEqual([(120, 40), (80, 25), (160, 50)], list(dict.fromkeys(
            (run["case"]["columns"], run["case"]["rows"]) for run in plan)))
        for offset in range(0, 64, 8):
            self.assertEqual(list(harness.VARIANTS), [r["variant"] for r in plan[offset:offset + 4]])
            self.assertEqual(list(reversed(harness.VARIANTS)), [r["variant"] for r in plan[offset + 4:offset + 8]])

    def test_commands_preserve_policy_and_exclude_diagnostic_work(self):
        for run in harness.run_plan():
            variant = harness.VARIANTS[run["variant"]]
            command = harness.command_for(Path("bin"), run, Path("report.json"), Path("last.vt"))
            self.assertEqual("2000ms", command[command.index("--benchmark") + 1])
            for forbidden in ("--compare-emitter", "--verify-incremental", "--vt-transcript",
                              "--input-hex", "--url", "--render-profile", "--render-settings"):
                self.assertNotIn(forbidden, command)
            self.assertEqual(variant["build"] == "candidate", "--pacing" in command)
            self.assertEqual(variant["incremental"], "--incremental" in command)
            self.assertEqual(run["case"]["frozen"], "--freeze" in command)
            self.assertIn("--private", command)
            self.assertEqual("0", command[command.index("--full-repaint-ms") + 1])

    def test_all_report_variants_and_legacy_unavailability(self):
        for name in harness.VARIANTS:
            run = first_run(name)
            result = validate(report_for(run), run)
            if name.startswith("reference"):
                self.assertIsNone(result["stages"]["complete_frame"])
                self.assertIsNone(result["stages"]["conversion"]["p99_ms"])
                self.assertFalse(result["reference_p99_available"])
            else:
                self.assertEqual(4.0, result["stages"]["complete_frame"]["p99_ms"])

    def test_reject_source_tree_dirty_cef_and_debug_mismatch(self):
        run = first_run()
        for key, value in (("source_revision", "4" * 40), ("source_tree", "5" * 40),
                           ("source_dirty", True), ("cef_runtime", "wrong"),
                           ("build_configuration", "Debug"), ("architecture", "arm64")):
            raw = report_for(run)
            raw["telemetry"]["identity"][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(raw, run)

    def test_reject_configuration_and_renderer_policy_mismatch(self):
        run = first_run()
        for key, value in (("terminal_columns", 80), ("fixture_manifest_sha256", "bad"),
                           ("pacing", "start-deadline-v1"), ("comparison_enabled", True),
                           ("quantizer", "oklab"), ("frame_cap_fps", 30)):
            raw = report_for(run)
            raw["telemetry"]["configuration"][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(raw, run)
        for key in ("incremental", "incremental_verify"):
            raw = report_for(run)
            raw["renderer"][key] = True
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(raw, run)

    def test_reject_frame_damage_accounting_and_fake_terminal(self):
        run = first_run()
        for key, value in (("rendered_fps", 60.0), ("written_cells", 1),
                           ("empty_payload_frames", 1), ("bytes_serialized", 9999),
                           ("bytes_written_to_terminal", 10000),
                           ("same_frame_full_bytes", 10000)):
            raw = report_for(run)
            raw["telemetry"]["output"][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(raw, run)
        run = first_run("candidate-deadline-compact-incremental")
        raw = report_for(run)
        raw["renderer"]["incremental_reused_cells"] = 1
        with self.assertRaises(ValueError):
            validate(raw, run)

    def test_reject_failed_cleanup_callback_and_transcript(self):
        run = first_run()
        for section, key, value in (("callbacks", "failed", True),
                                    ("browser", "profile_cleanup", False),
                                    ("private_supervisor", "process_tree_reaped", False),
                                    ("runtime", "closed_cleanly", False),
                                    ("runtime", "final_frame_matches_configuration", False),
                                    ("runtime", "diagnostic_transcript_overhead", True)):
            raw = report_for(run)
            raw[section][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(raw, run)

    def test_reject_missing_bad_or_unbounded_timing(self):
        run = first_run()
        for key, value in (("sample_count", 99), ("p50_ms", float("nan")),
                           ("p99_ms", 0.0), ("percentile_sample_count", 2049)):
            raw = report_for(run)
            raw["telemetry"]["timing"]["conversion"][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(raw, run)
        raw = report_for(run)
        del raw["telemetry"]["timing"]["conversion"]["p99_ms"]
        with self.assertRaises(ValueError):
            validate(raw, run)
        zero = timing(0)
        self.assertIsNone(harness.validate_timing(zero, "zero", 0, True)["p99_ms"])

    def test_reject_generation_regression_and_motion_no_progress(self):
        run = first_run()
        for key, value in (("presentation_generation_end", 99), ("unrendered_tail_generations", 2),
                           ("distinct_generations_rendered", 1)):
            raw = report_for(run)
            raw["telemetry"]["source"][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(raw, run)

    def test_full_snapshot_and_strict_json_negative_controls(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "last.vt"
            path.write_bytes(b"\x1b[H\x1b[38;5;7mX\x1b[H\x1b[0m")
            self.assertEqual(path.stat().st_size, harness.validate_snapshot(path)["bytes"])
            for data in (b"", b"plain", b"\x1b[H\xff\x1b[0m", b"\x1b[HX"):
                path.write_bytes(data)
                with self.subTest(data=data), self.assertRaises((ValueError, UnicodeError)):
                    harness.validate_snapshot(path)
            for text in ('{"key":1,"key":2}', '{"key":NaN}', '{"key":Infinity}'):
                path.write_text(text, encoding="utf-8")
                with self.subTest(text=text), self.assertRaises(ValueError):
                    harness.read_json(path)

    def test_static_equality_includes_both_repeats_and_every_policy(self):
        records = [dict(run, status="pass", final_full_vt={"sha256": "same"})
                   for run in harness.run_plan() if run["case"]["frozen"]]
        rows = harness.frozen_equalities(records)
        self.assertEqual(3, len(rows))
        self.assertTrue(all(row["status"] == "pass" and len(row["comparisons"]) == 7 for row in rows))
        bad = copy.deepcopy(records)
        bad[7]["final_full_vt"]["sha256"] = "changed"
        self.assertEqual("fail", harness.frozen_equalities(bad)[0]["status"])
        self.assertEqual("fail", harness.frozen_equalities(records[1:])[0]["status"])

    def test_weighted_rates_quantiles_and_negative_observations(self):
        run = first_run()
        record = dict(run, status="pass", observation=validate(report_for(run), run))
        repeated = copy.deepcopy(record)
        repeated["repeat"] = 2
        repeated["observation"]["measurement"]["wall_seconds"] = 4.0
        repeated["observation"]["output"]["rendered_frames"] = 200
        repeated["observation"]["stages"]["conversion"]["p95_ms"] = 9.0
        aggregates = harness.summarize([record, repeated])
        self.assertEqual(1, len(aggregates))
        self.assertEqual(50.0, aggregates[0]["rendered_fps"])
        self.assertEqual([3.0, 9.0], [item["p95_ms"] for item in
                                    aggregates[0]["per_run_stage_quantiles"]["conversion"]])
        baseline = copy.deepcopy(aggregates[0])
        baseline["variant"] = "reference-completion-full"
        baseline["rendered_fps"] = 60.0
        rows = harness.comparison_rows([baseline, aggregates[0]])
        self.assertEqual(1, len(rows))
        self.assertTrue(rows[0]["negative_fps_observation"])
        self.assertAlmostEqual(5 / 6, rows[0]["rendered_fps_ratio"])


if __name__ == "__main__":
    unittest.main()
