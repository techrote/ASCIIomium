"""Independent portable probe I/O, reconstruction and malformed-input gates."""
from __future__ import annotations
import argparse
from contextlib import contextmanager
import hashlib
import json
from pathlib import Path
import struct
import shutil
import sys
import subprocess
import tempfile
import xml.etree.ElementTree as ET

@contextmanager
def preserved_temporary_directory():
    temporary = Path(tempfile.mkdtemp(prefix="asciiomium-adaptive-probe-"))
    try:
        yield str(temporary)
    except BaseException:
        target = Path.cwd() / "Testing" / "Temporary" / temporary.name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copytree(temporary, target)
        print("Adaptive probe failure evidence retained: " + str(target), file=sys.stderr)
        raise
    finally:
        shutil.rmtree(temporary, ignore_errors=True)

def rgba_fingerprint(pixels):
    value = 14695981039346656037
    for pixel in pixels:
        for channel in pixel:
            value = ((value ^ channel) * 1099511628211) & ((1 << 64) - 1)
    return format(value, "016x")

def check(value, message):
    if not value:
        raise AssertionError(message)

def bmp(pixels, width, height, top_down=True):
    rows = [pixels[y * width:(y + 1) * width] for y in range(height)]
    if not top_down:
        rows.reverse()
    data = bytes(channel for row in rows for r, g, b, a in row for channel in (b, g, r, a))
    return (struct.pack("<2sIHHI", b"BM", 54 + len(data), 0, 0, 54) +
            struct.pack("<IiiHHIIiiII", 40, width, -height if top_down else height,
                        1, 32, 0, len(data), 0, 0, 0, 0) + data)

def invoke(probe, *args, succeed=True):
    completed = subprocess.run([str(probe), *map(str, args)], capture_output=True,
                               text=True, timeout=30, check=False)
    if succeed:
        check(completed.returncode == 0, completed.stderr or completed.stdout)
        result = json.loads(completed.stdout)
        check(result["final_full_reference_equal"] is True, "full-reference gate")
        reference_kind = ("unpruned-adaptive-fit-v1" if result["encoder"].startswith("adaptive-")
                          else "legacy-full-render")
        check(result["full_reference_kind"] == reference_kind, "declared independent full-reference path")
        check(result["samples"] == len(result["renderer_samples_ms"]), "retained raw sample count")
        for key in ("source_load_ms", "wall_ms", "average_ms", "p50_ms", "p95_ms", "p99_ms"):
            check(isinstance(result[key], (int, float)) and result[key] >= 0, "nonnegative " + key)
        check(result["p50_ms"] <= result["p95_ms"] <= result["p99_ms"], "ordered quantiles")
        return result
    check(completed.returncode != 0, "malformed input unexpectedly accepted")
    return None

def reconstruction(cells):
    check(cells["schema"] == "asciiomium-cells-v1", "portable/live cell schema agreement")
    columns, rows = cells["columns"], cells["rows"]
    check(len(cells["cells"]) == columns * rows, "exact frame extent")
    masks = {row[0]: row[1:] for row in cells["masks"]}
    check(len(masks) == len(cells["masks"]), "unique exported masks")
    check(all(len(mask) == 32 and all(0 <= c <= 255 for c in mask)
              for mask in masks.values()), "complete coverage lattice")
    image = [None] * (columns * 4 * rows * 8)
    for index, cell in enumerate(cells["cells"]):
        check(len(cell) == 9 and cell[0] in masks, "known logical cell")
        column, row = index % columns, index // columns
        for y in range(8):
            for x in range(4):
                coverage = masks[cell[0]][y * 4 + x]
                value = tuple((cell[1 + c] * coverage + cell[4 + c] * (255 - coverage) + 127) // 255
                              for c in range(3))
                image[(row * 8 + y) * columns * 4 + column * 4 + x] = value
    check(all(value is not None for value in image), "independent reconstruction fully covered")
    return image

def svg_pixels(path, columns, rows):
    root = ET.parse(path).getroot()
    check(root.attrib["viewBox"] == f"0 0 {columns * 4} {rows * 8}", "SVG viewport")
    image = [None] * (columns * 4 * rows * 8)
    for rect in root.findall("{http://www.w3.org/2000/svg}rect"):
        x, y = int(rect.attrib["x"]), int(rect.attrib["y"])
        check(rect.attrib["width"] == "1" and rect.attrib["height"] == "1", "SVG sample dimensions")
        check(0 <= x < columns * 4 and 0 <= y < rows * 8, "SVG bounds")
        fill = rect.attrib["fill"]
        check(fill.startswith("rgb(") and fill.endswith(")"), "SVG RGB colour")
        value = tuple(int(channel) for channel in fill[4:-1].split(","))
        index = y * columns * 4 + x
        check(image[index] is None, "SVG no duplicate subregion")
        image[index] = value
    check(all(value is not None for value in image), "SVG complete subregion coverage")
    return image

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--probe", type=Path, required=True)
    args = parser.parse_args()
    probe = args.probe.resolve(strict=True)
    cases = 0
    with preserved_temporary_directory() as temporary:
        root = Path(temporary)
        pixels = [((245, 210, 165, 255) if x >= y // 2 else (12, 35, 68, 255))
                  for y in range(8) for x in range(4)]
        top = root / "top.bmp"; top.write_bytes(bmp(pixels, 4, 8))
        bottom = root / "bottom.bmp"; bottom.write_bytes(bmp(pixels, 4, 8, False))
        ppm = root / "source.ppm"
        ppm.write_text("P3\n# exact same source pixels\n4 8\n255\n" +
                       "\n".join(f"{r} {g} {b}" for r, g, b, _ in pixels) + "\n", encoding="ascii")
        common = ["--columns", "1", "--rows", "1", "--filter", "nearest",
                  "--fit", "stretch", "--colors", "true", "--samples", "4", "--warmup", "1"]
        identities = []
        expected_fingerprint = rgba_fingerprint(pixels)
        for source in (top, bottom, ppm):
            name = source.stem + source.suffix.replace(".", "-")
            cells_path, svg_path = root / (name + ".json"), root / (name + ".svg")
            report = invoke(probe, "--input", source, *common, "--glyph", "adaptive-detail",
                            "--cells", cells_path, "--evidence-svg", svg_path)
            cells = json.loads(cells_path.read_text())
            (root / (name + "-report.json")).write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
            check(report["rgba_fnv1a64"] == expected_fingerprint,
                  f"{name}: RGBA fingerprint {report['rgba_fnv1a64']} != independent expected {expected_fingerprint}; "
                  f"cells={json.dumps(cells['cells'])}")
            check(reconstruction(cells) == svg_pixels(svg_path, 1, 1), "independent cells/SVG equality")
            check(report["coverage"] == "geometric-block-fallback-v1", "explicit unknown-font fallback")
            check(report["final_glyph_families"]["printable"] == 0 and
                  report["final_glyph_families"]["braille"] == 0, "fallback never invents masks")
            identities.append((report["rgba_fnv1a64"], cells["cells"]))
            cases += 1
        check(identities[0] == identities[1] == identities[2],
              "BMP orientation and PPM source parity: actual=" + json.dumps(identities))
        # Exercise the orientation contract with odd, one-row and one-column
        # shapes. Every source byte has an independent Python fingerprint, so
        # a row inversion cannot hide behind a visually similar fitted cell.
        for width, height in ((3, 5), (7, 3), (5, 1), (1, 7)):
            varied_pixels = [((19 + 37*x + 11*y) % 256,
                              (43 + 13*x + 29*y) % 256,
                              (71 + 17*x + 31*y) % 256, 255)
                             for y in range(height) for x in range(width)]
            expected = rgba_fingerprint(varied_pixels)
            pair = []
            for kind in ("top", "bottom", "ppm"):
                name = f"orientation-{width}x{height}-{kind}"
                source = root / (name + (".ppm" if kind == "ppm" else ".bmp"))
                if kind == "ppm":
                    source.write_text(f"P3\n{width} {height}\n255\n" +
                                      "\n".join(f"{r} {g} {b}" for r, g, b, _ in varied_pixels) +
                                      "\n", encoding="ascii")
                else:
                    source.write_bytes(bmp(varied_pixels, width, height, kind == "top"))
                cell_path, svg_path = root / (name + ".json"), root / (name + ".svg")
                report = invoke(probe, "--input", source, "--glyph", "adaptive-detail",
                                "--columns", "2", "--rows", "2", "--filter", "nearest",
                                "--fit", "stretch", "--colors", "true", "--samples", "1",
                                "--warmup", "0", "--cells", cell_path, "--evidence-svg", svg_path)
                cells = json.loads(cell_path.read_text())
                (root / (name + "-report.json")).write_text(json.dumps(report, indent=2) + "\n",
                                                            encoding="utf-8")
                check((report["source_width"], report["source_height"]) == (width, height),
                      name + ": decoded source dimensions")
                check(report["rgba_fnv1a64"] == expected,
                      f"{name}: RGBA {report['rgba_fnv1a64']} != independent expected {expected}")
                check(reconstruction(cells) == svg_pixels(svg_path, 2, 2),
                      name + ": independently reconstructed full cell lattice")
                pair.append((report["rgba_fnv1a64"], cells["cells"]))
                cases += 1
            check(pair[0] == pair[1] == pair[2],
                  f"{width}x{height}: orientation/source parity actual=" + json.dumps(pair))
        for mode in ("halfblock", "quadrant", "braille", "adaptive-ui", "adaptive-motion"):
            report = invoke(probe, "--input", top, *common, "--glyph", mode, "--incremental")
            check(report["reused_cells"] == 4 and report["sampled_cells"] == 0, "warmed frozen-source full reuse")
            check(sum(report["final_glyph_families"].values()) == 1, "family inventory exact")
            cases += 1

        # Synthetic calibration fixtures are deliberately labelled as such. They
        # exercise supplied-mask custody and reconstruction, not font quality.
        slash = [220 if x == 3 - y // 2 else 0 for y in range(8) for x in range(4)]
        atlas = root / "synthetic-masks.tsv"
        atlas.write_text("# synthetic unit calibration, not installed font data\n" +
                         "32 " + " ".join(["0"] * 32) + "\n" +
                         "47 " + " ".join(map(str, slash)) + "\n", encoding="ascii")
        calibrated_pixels = [tuple((f * a + b * (255 - a) + 127) // 255 for f, b in
                                   zip((241, 209, 173), (11, 31, 57))) + (255,) for a in slash]
        calibrated = root / "calibrated.bmp"
        calibrated.write_bytes(bmp(calibrated_pixels, 4, 8))
        cells_path, svg_path = root / "calibrated.json", root / "calibrated.svg"
        report = invoke(probe, "--input", calibrated, *common, "--glyph", "adaptive-detail", "--quality", "2",
                        "--atlas-tsv", atlas, "--cells", cells_path, "--evidence-svg", svg_path)
        cells = json.loads(cells_path.read_text())
        check(cells["cells"][0][0] == 47 and report["final_glyph_families"]["printable"] == 1,
              "source-derived calibrated printable selected")
        check(reconstruction(cells) == svg_pixels(svg_path, 1, 1), "measured coverage independent equality")
        cases += 1
        full_atlas = atlas.read_text()
        invalid_masks = [
            full_atlas + "47 " + " ".join(map(str, slash)) + "\n",
            "27 " + " ".join(["0"] * 32) + "\n",
            "32 0 0 0\n",
            full_atlas + "47 " + " ".join(map(str, slash)) + " trailing\n",
            full_atlas.replace("220", "256", 1),
        ]
        for index, content in enumerate(invalid_masks):
            bad = root / f"bad-mask-{index}.tsv"; bad.write_text(content, encoding="ascii")
            invoke(probe, "--input", top, *common, "--glyph", "adaptive-ui", "--atlas-tsv", bad, succeed=False)
            cases += 1

        original = bytearray(top.read_bytes())
        invalid_bmps = [bytes(original[:20]), bytes(original) + b"extra"]
        for offset, fmt, value in ((2, "<I", 0), (10, "<I", 0), (14, "<I", 124),
                                   (18, "<i", -4), (18, "<i", 0), (22, "<i", -2147483648),
                                   (22, "<i", 0), (22, "<i", -16385), (22, "<i", 16385), (26, "<H", 2),
                                   (28, "<H", 24), (30, "<I", 3), (34, "<I", 1)):
            changed = bytearray(original); struct.pack_into(fmt, changed, offset, value)
            invalid_bmps.append(bytes(changed))
        for index, data in enumerate(invalid_bmps):
            bad = root / f"bad-{index}.bmp"; bad.write_bytes(data)
            invoke(probe, "--input", bad, *common, succeed=False)
            cases += 1
        giant = root / "giant.ppm"; giant.write_text("P3 16384 16384 255\n", encoding="ascii")
        invoke(probe, "--input", giant, *common, succeed=False); cases += 1
        for option, value in (("--quality", "3"), ("--samples", "0"), ("--rows", "0"),
                              ("--columns", "4097"), ("--filter", "unknown")):
            invoke(probe, "--input", top, *common, option, value, succeed=False)
            cases += 1
        print(json.dumps({"schema": "asciiomium-adaptive-native-probe-test-v1", "passed": True,
                          "cases": cases, "independent_reconstructions": 16,
                          "source_fixture_sha256": hashlib.sha256(top.read_bytes()).hexdigest(),
                          "synthetic_mask_sha256": hashlib.sha256(atlas.read_bytes()).hexdigest()}))

if __name__ == "__main__":
    main()
