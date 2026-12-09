#!/usr/bin/env python3
"""Validate native paired VT raw observations; retain slow/negative cases."""
import argparse
import hashlib
import json
import math
from pathlib import Path

SCENARIOS = {"static-ui", "scroll-text", "dense-motion", "mixed-ui-patch"}
DIMENSIONS = {(80, 25), (160, 50), (240, 70)}
TIMINGS = ("qualified_full", "optimized_full", "reference_plan",
           "reference_serialize", "compact_plan", "compact_serialize")
RAW_FIELDS = [name + "_ms" for name in TIMINGS] + [
    "full_bytes", "reference_delta_bytes", "compact_delta_bytes"]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def finite_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def integer(value):
    return isinstance(value, int) and not isinstance(value, bool)


def validate(document, require_windows=False):
    require(document["schema"] == "asciiomium-vt-throughput-v1", "unknown benchmark schema")
    require(document["qualified_reference_source"] == "935d90461b8c9a2f2edc04391d54a0656690f593",
            "qualified reference source changed")
    require(document["qualified_reference_tree"] == "82d9cbfd80d4bb4e20f87d35f43bf13437abcd02",
            "qualified reference tree changed")
    require(document["raw_fields"] == RAW_FIELDS, "raw column contract changed")
    require(document["color_mode"] in {"true", "16", "256", "512", "1024"},
            "invalid palette identity")
    require(len(document["cases"]) == 12, "expected all twelve frozen cases")
    seen = set()
    summary = []
    equalities = 0
    for case in document["cases"]:
        key = (case["columns"], case["rows"], case["scenario"])
        require(key[:2] in DIMENSIONS and key[2] in SCENARIOS and key not in seen,
                "missing, duplicated, or unexpected case")
        seen.add(key)
        count = case["frames"]
        require(integer(count) and 10 <= count <= 1000, "invalid sample count")
        require(case["full_payload_equalities"] == count, "not every complete payload compared")
        raw = case["raw"]
        require(len(raw) == count, "missing raw observations")
        for record in raw:
            require(isinstance(record, list) and len(record) == 9, "invalid observation shape")
            require(all(finite_number(x) and x >= 0 for x in record[:6]), "invalid raw time")
            require(all(integer(x) and x >= 0 for x in record[6:]), "invalid raw byte count")
            require(record[8] <= record[7], "compact output exceeded paired reference")
        for index, name in enumerate(TIMINGS):
            metrics = case["timing"][name]
            require(metrics["count"] == count, "timing count mismatch")
            values = sorted(record[index] for record in raw)
            expected = {"mean_ms": math.fsum(values) / count}
            for label, percentile in (("p50_ms", 0.50), ("p95_ms", 0.95), ("p99_ms", 0.99)):
                expected[label] = values[math.ceil(percentile * (count - 1))]
            for label, value in expected.items():
                measured = metrics[label]
                require(finite_number(measured) and measured >= 0, "nonfinite/negative summary")
                # Both raw and summary are rounded to six decimal places in ms.
                require(abs(value - measured) <= 0.000002,
                        f"{key} {name} {label} differs from raw observations")
        for index, field in enumerate(("full_bytes", "reference_delta_bytes", "compact_delta_bytes"), 6):
            require(integer(case[field]) and case[field] == sum(record[index] for record in raw),
                    "raw byte sum does not match reported total")
        require(finite_number(case["harness_wall_seconds"]) and case["harness_wall_seconds"] > 0,
                "invalid measured harness duration")
        require(integer(case["harness_peak_owned_capacity_bytes"]) and
                case["harness_peak_owned_capacity_bytes"] > 0, "invalid buffer bound")
        checksum = case["full_stream_fnv1a64"]
        require(isinstance(checksum, str) and 1 <= len(checksum) <= 16 and
                all(c in "0123456789abcdef" for c in checksum), "invalid complete-stream checksum")
        process = case["process"]
        process_fields = ("cpu_ms", "cpu_interval_seconds", "start_working_set_bytes",
                          "end_working_set_bytes", "start_private_bytes", "end_private_bytes",
                          "lifetime_peak_working_set_bytes")
        for field in process_fields:
            value = process[field]
            require(value is None or (finite_number(value) and value >= 0), "invalid process metric")
            if require_windows:
                require(value is not None, f"Windows process metric unavailable: {field}")
        baseline = case["timing"]["qualified_full"]["mean_ms"]
        candidate = case["timing"]["optimized_full"]["mean_ms"]
        reference_bytes, compact_bytes = case["reference_delta_bytes"], case["compact_delta_bytes"]
        summary.append({
            "columns": key[0], "rows": key[1], "scenario": key[2], "frames": count,
            "qualified_full_mean_ms": baseline, "optimized_full_mean_ms": candidate,
            "qualified_to_optimized_mean_ratio": baseline / candidate if candidate > 0 else None,
            "optimized_full_slower_observed": candidate > baseline,
            "reference_delta_bytes": reference_bytes, "compact_delta_bytes": compact_bytes,
            "compact_byte_reduction_fraction": 1.0 - compact_bytes / reference_bytes
                if reference_bytes > 0 else None,
            "reference_plan_mean_ms": case["timing"]["reference_plan"]["mean_ms"],
            "compact_plan_mean_ms": case["timing"]["compact_plan"]["mean_ms"],
        })
        equalities += count
    return {"cases": summary, "complete_payload_equalities": equalities}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--require-windows-metrics", action="store_true")
    args = parser.parse_args()
    raw = args.input.read_bytes()
    document = json.loads(raw, parse_constant=lambda value: (_ for _ in ()).throw(
        ValueError("invalid JSON numeric constant: " + value)))
    result = validate(document, args.require_windows_metrics)
    receipt = {
        "schema": "asciiomium-vt-throughput-validation-v1",
        "status": "pass",
        "scope": "raw synthetic serializer observations; no terminal IO or browser FPS claim",
        "input_name": args.input.name,
        "input_sha256": hashlib.sha256(raw).hexdigest(),
        "color_mode": document["color_mode"],
        **result,
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(receipt, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    print(f"Validated {len(result['cases'])} cases / {result['complete_payload_equalities']} byte equalities")


if __name__ == "__main__":
    main()
