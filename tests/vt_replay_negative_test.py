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
