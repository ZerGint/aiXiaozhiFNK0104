#!/usr/bin/env python3
"""Build the Thai LVGL fonts and the runtime Thai cluster table.

The FNK0104B UI uses font_noto_sans_radio_12_4 for almost all screen text and
font_noto_sans_basic_16_4 / the CBin theme text font (16 px) elsewhere.  LVGL
does not shape Thai, so this script:

1. Collects every Thai base+mark cluster used by main/assets/locales/th-TH/language.json.
2. Shapes each cluster with HarfBuzz against Noto Sans Thai (mark/mkmk/ccmp) and
   stores the shaped result as one composite glyph at a Private Use Area code point.
3. Adds those glyphs to a merged Noto Sans (Latin/Cyrillic/symbols) + Noto Sans
   Thai (full Thai block) font.
4. Runs lv_font_conv to write main/fonts/font_noto_sans_radio_12_4.c and
   main/fonts/font_thai_fallback_16_4.c.
5. Writes main/display/thai_text_table.inc, the cluster -> PUA table used at run time.

Requirements: fontTools, uharfbuzz, node/npx (lv_font_conv 1.5.3).
Example:
    python scripts/gen_thai_fonts.py \
        --noto-sans /tmp/NotoSans-Regular.ttf \
        --noto-thai /tmp/NotoSansThai-Regular.ttf
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from fontTools import subset
from fontTools.merge import Merger
from fontTools.misc.transform import Transform
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont
from fontTools.ttLib.scaleUpem import scale_upem
import uharfbuzz as hb

ROOT = Path(__file__).resolve().parents[1]
LOCALE = ROOT / "main/assets/locales/th-TH/language.json"
RADIO_OUT = ROOT / "main/fonts/font_noto_sans_radio_12_4.c"
FALLBACK_OUT = ROOT / "main/fonts/font_thai_fallback_16_4.c"
TABLE_OUT = ROOT / "main/display/thai_text_table.inc"
PUA_START = 0xE000

LATIN_RANGES = [(0x20, 0x7E), (0xA0, 0x17F), (0x400, 0x4FF)]
# Thai block without the four unassigned code points U+0E3B..U+0E3E.
THAI_RANGES = [(0x0E01, 0x0E3A), (0x0E3F, 0x0E5B)]
MARKS = {0x0E31, 0x0E33} | set(range(0x0E34, 0x0E3B)) | set(range(0x0E47, 0x0E4F))


def collect_clusters() -> list[str]:
    strings = json.loads(LOCALE.read_text(encoding="utf-8"))["strings"]
    found: set[str] = set()
    for text in strings.values():
        cps = [ord(c) for c in text]
        i = 0
        while i < len(cps):
            cp = cps[i]
            if 0x0E01 <= cp <= 0x0E2E and i + 1 < len(cps) and cps[i + 1] in MARKS:
                j = i + 1
                while j < len(cps) and cps[j] in MARKS:
                    j += 1
                found.add("".join(chr(c) for c in cps[i:j]))
                i = j
            else:
                i += 1
    # Deterministic order: first code point sequence.
    return sorted(found, key=lambda s: [ord(c) for c in s])


def codepoints_in_ranges(ranges: list[tuple[int, int]]) -> list[int]:
    return [cp for start, end in ranges for cp in range(start, end + 1)]


def subset_font(source: Path, destination: Path, codepoints: list[int]) -> None:
    options = subset.Options()
    options.layout_features = ["*"]
    options.name_IDs = [0, 1, 2, 3, 4, 5, 6]
    options.name_legacy = True
    options.name_languages = [0x409]
    font = subset.load_font(str(source), options)
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=codepoints)
    subsetter.subset(font)
    if font["head"].unitsPerEm != 1000:
        scale_upem(font, 1000)
    for tag in ("vhea", "vmtx"):
        if tag in font:
            del font[tag]
    font.recalcTimestamp = False
    if "head" in font:
        font["head"].modified = 2082844800
    destination.parent.mkdir(parents=True, exist_ok=True)
    font.save(str(destination))


def add_cluster_glyphs(font_path: Path, clusters: list[str]) -> dict[str, int]:
    font = TTFont(str(font_path))
    glyph_order = font.getGlyphOrder()
    glyph_names = list(glyph_order)
    cmap = font.getBestCmap()
    rev_cmap = {name: cp for cp, name in cmap.items()}

    # Read into memory: on Windows a file-mapped blob keeps the file locked.
    blob = hb.Blob(font_path.read_bytes())
    face = hb.Face(blob)
    hb_font = hb.Font(face)
    hb_font.scale = (face.upem, face.upem)

    mapping: dict[str, int] = {}
    for index, cluster in enumerate(clusters):
        buf = hb.Buffer()
        buf.add_str(cluster)
        buf.guess_segment_properties()
        hb.shape(hb_font, buf, {"kern": True, "mark": True, "mkmk": True})

        pen = TTGlyphPen(font.getGlyphSet())
        pen_x = 0
        total_advance = 0
        for info, pos in zip(buf.glyph_infos, buf.glyph_positions):
            component = glyph_order[info.codepoint]
            if component not in glyph_order:
                raise RuntimeError(f"Missing glyph for {cluster!r}: {component}")
            transform = (1, 0, 0, 1, pen_x + pos.x_offset, pos.y_offset)
            pen.addComponent(component, transform)
            pen_x += pos.x_advance
            total_advance += pos.x_advance

        glyph = pen.glyph()
        glyph_name = f"thai_cluster_{index:04d}"
        font["glyf"][glyph_name] = glyph
        if glyph.isComposite():
            glyph.recalcBounds(font["glyf"])
        elif glyph.numberOfContours > 0:
            glyph.recalcBounds(font["glyf"])
        lsb = getattr(glyph, "xMin", 0)
        font["hmtx"].metrics[glyph_name] = (total_advance, lsb)
        glyph_names.append(glyph_name)

        pua = PUA_START + index
        mapping[cluster] = pua
        for table in font["cmap"].tables:
            if table.isUnicode():
                table.cmap[pua] = glyph_name

    font.setGlyphOrder(glyph_names)
    font["maxp"].numGlyphs = len(glyph_names)
    font.save(str(font_path))
    font.close()
    return mapping


def compact_values(values: list[int]) -> str:
    values = sorted(set(values))
    result: list[str] = []
    start = prev = values[0]
    for value in values[1:]:
        if value == prev + 1:
            prev = value
            continue
        result.append(f"0x{start:x}" if start == prev else f"0x{start:x}-0x{prev:x}")
        start = prev = value
    result.append(f"0x{start:x}" if start == prev else f"0x{start:x}-0x{prev:x}")
    return ",".join(result)


def run_lv_font_conv(font: Path, output: Path, symbol: str, size: int, range_arg: str) -> None:
    npx = shutil.which("npx.cmd") or shutil.which("npx") or "npx"
    cmd = [
        npx, "--yes", "lv_font_conv@1.5.3",
        "--no-compress",
        "--font", str(font),
        "--range", range_arg,
        "--size", str(size),
        "--bpp", "4",
        "--format", "lvgl",
        "--lv-include", "lvgl.h",
        "--lv-font-name", symbol,
        "--output", str(output),
    ]
    print("+", " ".join(cmd), flush=True)
    subprocess.run(cmd, check=True)


def write_table(clusters: list[str], mapping: dict[str, int]) -> None:
    lines = [
        "// Auto-generated by scripts/gen_thai_fonts.py. Do not edit by hand.",
        "// Each entry maps a Thai base+combining-mark cluster to its shaped PUA glyph.",
        "struct ThaiClusterEntry {",
        "    const char* text;",
        "    uint32_t codepoint;",
        "};",
        "",
        "static const ThaiClusterEntry kThaiClusters[] = {",
    ]
    for cluster in clusters:
        escaped = "".join(
            f"\\x{b:02x}" if b >= 0x80 or b < 0x20 or b in (0x22, 0x5C) else chr(b)
            for b in cluster.encode("utf-8")
        )
        lines.append(f'    {{"{escaped}", 0x{mapping[cluster]:04X}u}},')
    lines.append("};")
    lines.append("")
    TABLE_OUT.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--noto-sans", required=True, help="NotoSans-Regular.ttf")
    parser.add_argument("--noto-thai", required=True, help="NotoSansThai-Regular.ttf")
    args = parser.parse_args()

    clusters = collect_clusters()
    if len(clusters) > 0xF8FF - PUA_START + 1:
        raise RuntimeError("too many Thai clusters for one PUA block")
    print(f"Thai clusters: {len(clusters)}")

    with tempfile.TemporaryDirectory(prefix="fnk_thai_fonts_") as temp_dir:
        temp = Path(temp_dir)
        latin_cps = codepoints_in_ranges(LATIN_RANGES)
        thai_cps = codepoints_in_ranges(THAI_RANGES)
        subset_font(Path(args.noto_sans), temp / "latin.ttf", latin_cps)
        subset_font(Path(args.noto_thai), temp / "thai.ttf", thai_cps)
        merged = temp / "merged.ttf"
        font = Merger().merge([str(temp / "latin.ttf"), str(temp / "thai.ttf")])
        font.save(str(merged))
        font.close()

        mapping = add_cluster_glyphs(merged, clusters)
        pua_cps = list(mapping.values())

        check_font = TTFont(str(merged))
        available = set(check_font.getBestCmap() or {})
        check_font.close()
        desired_radio = set(codepoints_in_ranges(LATIN_RANGES + THAI_RANGES)) | set(pua_cps)
        radio_cps = sorted(cp for cp in desired_radio if cp in available)
        run_lv_font_conv(merged, RADIO_OUT, "font_noto_sans_radio_12_4", 12, compact_values(radio_cps))

        desired_fallback = set(codepoints_in_ranges(THAI_RANGES)) | set(pua_cps)
        fallback_cps = sorted(cp for cp in desired_fallback if cp in available)
        fallback_range = compact_values(fallback_cps)
        run_lv_font_conv(merged, FALLBACK_OUT, "font_thai_fallback_16_4", 16, fallback_range)

        write_table(clusters, mapping)
    print("Generated:", RADIO_OUT, FALLBACK_OUT, TABLE_OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
