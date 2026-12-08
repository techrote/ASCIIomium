#!/usr/bin/env python3
"""Adversarial checks for the independent VT qualification decoder."""
import copy
import importlib.util
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock

DECODER = Path(os.environ.get("ASCIIOMIUM_VT_DECODER",
    str(Path(__file__).resolve().parents[1] / "tools" / "verify_vt_replay.py")))
spec = importlib.util.spec_from_file_location("independent_vt_replay", DECODER)
replay = importlib.util.module_from_spec(spec)
spec.loader.exec_module(replay)

RESET = b"\x1b[H\x1b[0m"
COLORS = b"\x1b[38;2;10;20;30;48;2;40;50;60m"
FG, BG = [2, 10, 20, 30], [2, 40, 50, 60]


def full(text):
    return b"\x1b[0m\x1b[2J\x1b[H" + COLORS + text.encode("ascii") + RESET


def record(sequence, text, delta):
    return {
        "sequence": sequence, "columns": len(text), "rows": 1,
        "physical_columns": 2, "physical_rows": 1,
        "full_vt_hex": full(text).hex(), "delta_vt_hex": delta.hex(),
        "reference_delta_vt_hex": delta.hex(),
        "cells": [[ord(ch), FG, BG] for ch in text],
    }


def valid_records(live=False):
    header = {"schema": "asciiomium-live-vt-v1" if live else "asciiomium-vt-corpus-v1"}
    if not live:
        header["frames"] = 2
    records = [header, record(0, "AB", full("AB")),
               record(1, "CB", b"\x1b[H" + COLORS + b"C" + RESET)]
    if live:
        records[1].update(source_generation=3, geometry_generation=1, force_full=True)
        records[2].update(source_generation=5, geometry_generation=1, force_full=False)
        records.append({"complete_frames": 2})
    return records


class ReplayQualificationTests(unittest.TestCase):
    def verify(self, records):
        with tempfile.TemporaryDirectory(prefix="asciiomium-vt-negative-") as directory:
            path = Path(directory) / "corpus.jsonl"
            path.write_text("".join(json.dumps(row) + "\n" for row in records), encoding="utf-8")
            return replay.verify_corpus(path)

    def reject(self, records):
        with self.assertRaises((ValueError, UnicodeError)):
            self.verify(records)

    def test_valid_corpus_and_live_footer(self):
        for live in (False, True):
            result = self.verify(valid_records(live))
            self.assertEqual(result["frames"], 2)
            self.assertEqual(result["full_reference_equalities"], 4)

    def test_truncation_gap_duplicate_and_reordering(self):
        records = valid_records()
        self.reject(records[:-1])
        for sequence in (0, 2, -1):
            changed = copy.deepcopy(records)
            changed[2]["sequence"] = sequence
            self.reject(changed)
        self.reject([records[0], records[2], records[1]])
        self.reject([records[0], records[0], *records[1:]])

    def test_live_footer_completeness(self):
        records = valid_records(True)
        self.reject(records[:-1])
        wrong = copy.deepcopy(records)
        wrong[-1]["complete_frames"] = 1
        self.reject(wrong)
        self.reject([*records, records[-1]])
        self.reject([*records, records[1]])

    def test_live_final_generations_and_selected_byte_total(self):
        records = valid_records(True)
        for row in records[1:-1]:
            row["selected_vt_hex"] = row.pop("delta_vt_hex")
        result = self.verify(records)
        self.assertEqual(result["last_source_generation"], 5)
        self.assertEqual(result["last_geometry_generation"], 1)
        self.assertEqual(result["selected_bytes"], sum(
            len(bytes.fromhex(row["selected_vt_hex"])) for row in records[1:-1]))
        # Repeated source identities are allowed; a frozen source can be refreshed.
        records[2]["source_generation"] = records[1]["source_generation"]
        self.assertEqual(self.verify(records)["last_source_generation"], 3)
        synthetic = self.verify(valid_records())
        self.assertNotIn("last_source_generation", synthetic)
        self.assertNotIn("last_geometry_generation", synthetic)

    def test_live_generation_regressions_rejected(self):
        for key in ("source_generation", "geometry_generation"):
            records = valid_records(True)
            records[1][key] = 6
            records[2][key] = 5
            with self.subTest(key=key):
                self.reject(records)

    def test_live_generations_require_positive_uint64(self):
        for key in ("source_generation", "geometry_generation"):
            for value in (None, 0, -1, True, False, 1.0, "1", 1 << 64):
                for index in (1, 2):
                    records = valid_records(True)
                    records[index][key] = value
                    with self.subTest(key=key, value=value, index=index):
                        self.reject(records)
            records = valid_records(True)
            del records[1][key]
            self.reject(records)

    def test_live_initial_reconstruction_is_required(self):
        records = valid_records(True)
        records[1]["force_full"] = False
        self.reject(records)
        del records[1]["force_full"]
        self.reject(records)
        for value in (None, 0, 1, "true"):
            records = valid_records(True)
            records[1]["force_full"] = value
            self.reject(records)

    def test_live_geometry_generation_requires_reconstruction(self):
        records = valid_records(True)
        records[2]["geometry_generation"] = 2
        self.reject(records)
        # Same dimensions can acquire a new transform/font/mode authority.
        records[2]["force_full"] = True
        records[2]["delta_vt_hex"] = full("CB").hex()
        records[2]["reference_delta_vt_hex"] = full("CB").hex()
        result = self.verify(records)
        self.assertEqual(result["last_geometry_generation"], 2)

    def test_live_dimension_changes_require_reconstruction(self):
        variants = []
        # Logical shrink, physical column growth, and physical row growth all
        # need reconstruction independently of the geometry generation value.
        shrink = record(1, "C", full("C"))
        variants.append(shrink)
        for key in ("physical_columns", "physical_rows"):
            row = record(1, "CB", full("CB"))
            row[key] += 1
            variants.append(row)
        # Isolate a logical row change while physical dimensions stay fixed.
        row = record(1, "C", full("C"))
        row.update(rows=2, physical_rows=2,
                   cells=[[ord("C"), FG, BG], [ord("D"), FG, BG]])
        vertical = (b"\x1b[0m\x1b[2J\x1b[H" + COLORS + b"C\x1b[2;1HD" + RESET).hex()
        row.update(full_vt_hex=vertical, delta_vt_hex=vertical, reference_delta_vt_hex=vertical)
        variants.append(row)
        for index, changed in enumerate(variants):
            records = valid_records(True)
            changed.update(source_generation=5, geometry_generation=1, force_full=False)
            records[2] = changed
            if index == 3:
                records[1] = record(0, "A", full("A"))
                records[1].update(physical_rows=2, source_generation=3,
                                  geometry_generation=1, force_full=True)
            with self.subTest(index=index):
                self.reject(records)
                records[2]["force_full"] = True
                self.assertEqual(self.verify(records)["frames"], 2)

    def test_live_invalid_dimensions_and_force_flag_rejected(self):
        for key in ("columns", "rows", "physical_columns", "physical_rows"):
            for value in (0, -1, True, 1.0):
                records = valid_records(True)
                records[2][key] = value
                with self.subTest(key=key, value=value):
                    self.reject(records)
        records = valid_records(True)
        del records[2]["force_full"]
        self.reject(records)

    def test_omitted_damage_cannot_pass(self):
        for field in ("delta_vt_hex", "reference_delta_vt_hex"):
            records = valid_records()
            records[2][field] = ""
            self.reject(records)

    def test_missing_shrink_clear_detects_stale_outside_cells(self):
        records = valid_records()
        # Current logical frame has one cell; the physical screen still has two.
        # The full oracle erases B. A plausible delta that merely repaints A must fail.
        records[2] = record(1, "A", b"\x1b[H" + COLORS + b"A" + RESET)
        self.reject(records)

    def test_missing_sgr_reset_is_not_a_logical_success(self):
        records = valid_records()
        for field in ("full_vt_hex", "delta_vt_hex", "reference_delta_vt_hex"):
            changed = copy.deepcopy(records)
            data = bytes.fromhex(changed[1][field])
            self.assertTrue(data.endswith(b"\x1b[0m"))
            changed[1][field] = data[:-4].hex()
            self.reject(changed)

    def test_default_style_is_distinct_from_explicit_palette(self):
        terminal = replay.Terminal(1, 1)
        terminal.replay(b"X\x1b[H\x1b[0m")
        with self.assertRaises(ValueError):
            replay.assert_cells(terminal, [[88, [1, 7, 0, 0], [1, 0, 0, 0]]], 1, 1)

    def test_cursor_parameter_arity_and_range(self):
        for command in b"ABCDEFG":
            for parameters in (b"1;2", b"32768"):
                data = b"\x1b[" + parameters + bytes([command])
                with self.subTest(data=data), self.assertRaises(ValueError):
                    replay.Terminal(2, 1).replay(data)
        for data in (b"\x1b[1;2;3H", b"\x1b[32768;1H", b"\x1b[1;32768H"):
            with self.assertRaises(ValueError):
                replay.Terminal(2, 1).replay(data)

    def test_invalid_unicode_and_unfinished_control(self):
        for data in (b"\xff", b"\x1b[", "\u093e".encode(), "\u200d".encode(),
                     "\U0001f600".encode(), "\u4e00".encode(), "x\u0301".encode()):
            with self.subTest(data=data), self.assertRaises((ValueError, UnicodeError)):
                replay.Terminal(2, 1).replay(data)

    def test_logical_grid_cannot_cross_physical_rows(self):
        terminal = replay.Terminal(2, 2)
        with self.assertRaises(ValueError):
            replay.assert_cells(terminal, [[32, [0, 0, 0, 0], [0, 0, 0, 0]]] * 3, 3, 1)

    def test_decoder_and_digest_stream_the_file(self):
        records = valid_records()
        with tempfile.TemporaryDirectory(prefix="asciiomium-vt-stream-") as directory:
            path = Path(directory) / "corpus.jsonl"
            path.write_text("".join(json.dumps(row) + "\n" for row in records), encoding="utf-8")
            with mock.patch.object(Path, "read_text", side_effect=AssertionError("whole-file text read")), \
                 mock.patch.object(Path, "read_bytes", side_effect=AssertionError("whole-file byte read")):
                self.assertEqual(replay.verify_corpus(path)["frames"], 2)
                self.assertEqual(len(replay.digest_file(path)), 64)

    def test_negative_svg_geometry(self):
        with tempfile.TemporaryDirectory(prefix="asciiomium-svg-negative-") as directory:
            path = Path(directory) / "invalid.svg"
            for width in (-1, 0):
                path.write_text(
                    f'<svg viewBox="0 0 1 1"><rect x="0" y="0" width="{width}" height="1" fill="black"/></svg>',
                    encoding="utf-8")
                with self.assertRaises(ValueError):
                    replay.verify_svg(path, b"\0\0\0", 1, 1)


if __name__ == "__main__":
    unittest.main()
