#!/usr/bin/env python3
"""Compare CTFrame screen bitmap gray output against pdftoppm-rendered PDF at 72 dpi.

Checks page count/size, ink band count (expected 2 lines), band vertical center and
cross-correlation row shift (<=2 px), and ink pixel coverage ratio. Pure stdlib.
"""
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path


def run_checked(args):
    proc = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          timeout=10, check=False)
    if proc.returncode != 0:
        raise RuntimeError(f"command failed rc={proc.returncode}: {' '.join(args)}\n{proc.stderr.decode(errors='replace')}")
    return proc.stdout


def read_pgm(path):
    data = Path(path).read_bytes()
    tokens = []
    pos = 0
    # Tokenize header (P5, width, height, maxval), skipping whitespace and # comments.
    while len(tokens) < 4:
        while pos < len(data) and chr(data[pos]).isspace():
            pos += 1
        if pos < len(data) and data[pos] == ord('#'):
            while pos < len(data) and data[pos] != ord('\n'):
                pos += 1
            continue
        start = pos
        while pos < len(data) and not chr(data[pos]).isspace():
            pos += 1
        tokens.append(data[start:pos])
    pos += 1  # single whitespace byte after maxval
    if tokens[0] != b'P5':
        raise ValueError(f"unexpected PGM magic {tokens[0]!r}")
    w, h, maxval = int(tokens[1]), int(tokens[2]), int(tokens[3])
    if maxval != 255 or len(data) - pos != w * h:
        raise ValueError(f"unexpected PGM payload size {len(data) - pos} for {w}x{h} maxval={maxval}")
    return w, h, data[pos:]


def row_profile(pixels, w, h, threshold=200):
    prof = []
    for y in range(h):
        row = pixels[y * w:(y + 1) * w]
        prof.append(sum(1 for v in row if v < threshold))
    return prof


def find_bands(prof, min_row_ink=2, max_bridge=2):
    rows = [y for y, c in enumerate(prof) if c >= min_row_ink]
    if not rows:
        return []
    bands = []
    start = prev = rows[0]
    for y in rows[1:]:
        if y - prev - 1 <= max_bridge:
            prev = y
        else:
            bands.append((start, prev))
            start = prev = y
    bands.append((start, prev))
    return bands


def band_center_y(prof, band):
    y0, y1 = band
    total = sum(prof[y] for y in range(y0, y1 + 1))
    if total == 0:
        return (y0 + y1) / 2.0
    return sum(y * prof[y] for y in range(y0, y1 + 1)) / total


def best_shift(prof_s, band_s, prof_p, band_p):
    y0 = max(band_s[0], band_p[0]) - 3
    y1 = min(band_s[1], band_p[1]) + 3
    best_s = 0
    best_score = -1.0
    for shift in range(-4, 5):
        score = 0.0
        for y in range(y0, y1 + 1):
            ps = prof_s[y] if 0 <= y < len(prof_s) else 0
            pp = prof_p[y + shift] if 0 <= (y + shift) < len(prof_p) else 0
            score += min(ps, pp)
        if score > best_score:
            best_score = score
            best_s = shift
    return best_s


def main():
    if len(sys.argv) != 4:
        print("usage: check_render.py screen.gray ct.pdf summary.json", file=sys.stderr)
        return 2
    gray_path, pdf_path, out_json = sys.argv[1], sys.argv[2], sys.argv[3]

    raw = Path(gray_path).read_bytes()
    nl = raw.find(b"\n")
    m = re.match(rb"GRAY (\d+) (\d+)$", raw[:nl])
    if not m:
        raise ValueError("bad GRAY header")
    sw, sh = int(m.group(1)), int(m.group(2))
    screen_pixels = raw[nl + 1:]
    if len(screen_pixels) != sw * sh:
        raise ValueError(f"screen pixel size {len(screen_pixels)} != {sw * sh}")

    info = run_checked(["pdfinfo", pdf_path]).decode(errors="replace")
    pm = re.search(r"^Pages:\s+(\d+)\s*$", info, re.M)
    if not pm or int(pm.group(1)) != 1:
        raise ValueError("PDF expected 1 page")

    with tempfile.TemporaryDirectory(prefix="ct-pgm-") as td:
        prefix = str(Path(td) / "page")
        run_checked(["pdftoppm", "-r", "72", "-gray", "-f", "1", "-l", "1", "-singlefile", pdf_path, prefix])
        pw, ph, pdf_pixels = read_pgm(prefix + ".pgm")

    if (pw, ph) != (sw, sh):
        raise ValueError(f"PDF raster size {(pw, ph)} != screen {(sw, sh)}")

    prof_s = row_profile(screen_pixels, sw, sh)
    prof_p = row_profile(pdf_pixels, pw, ph)
    bands_s = find_bands(prof_s)
    bands_p = find_bands(prof_p)
    ink_s = sum(prof_s)
    ink_p = sum(prof_p)

    result = {
        "size": [sw, sh],
        "bands_screen": bands_s,
        "bands_pdf": bands_p,
        "band_count_screen": len(bands_s),
        "band_count_pdf": len(bands_p),
        "ink_pixels_screen": ink_s,
        "ink_pixels_pdf": ink_p,
        "coverage_ratio": round(ink_p / ink_s, 4) if ink_s else 0,
    }
    errors = []
    if len(bands_s) != 2 or len(bands_p) != 2:
        errors.append(f"expected 2 ink bands, got screen={len(bands_s)} pdf={len(bands_p)}")
    centers_s = [round(band_center_y(prof_s, b), 3) for b in bands_s]
    centers_p = [round(band_center_y(prof_p, b), 3) for b in bands_p]
    result["band_centers_screen"] = centers_s
    result["band_centers_pdf"] = centers_p
    center_diffs = [round(abs(a - b), 3) for a, b in zip(centers_s, centers_p)]
    result["band_center_diffs_px"] = center_diffs

    shifts = []
    if len(bands_s) == len(bands_p):
        shifts = [best_shift(prof_s, bs, prof_p, bp) for bs, bp in zip(bands_s, bands_p)]
    result["band_profile_shifts_px"] = shifts
    if len(shifts) == 2 and any(abs(s) > 2 for s in shifts):
        errors.append(f"band profile shift exceeds 2px: {shifts}")
    if center_diffs and max(center_diffs) > 2.0:
        errors.append(f"band center diff exceeds 2px: {center_diffs}")
    if ink_s <= 500 or ink_p <= 500:
        errors.append(f"too little ink: screen={ink_s} pdf={ink_p}")
    ratio = result["coverage_ratio"]
    if ratio < 0.5 or ratio > 2.0:
        errors.append(f"coverage ratio out of range: {ratio}")

    Path(out_json).write_text(json.dumps(result, indent=2, sort_keys=True) + "\n")
    print("RENDER_METRICS " + json.dumps(result, sort_keys=True))
    if errors:
        for e in errors:
            print("FAIL_RENDER " + e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
