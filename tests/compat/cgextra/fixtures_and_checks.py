#!/usr/bin/env python3
"""Host helpers for cgextra: Pillow test inputs, Poppler PDF pixel checks, PPM/PNG diffs."""
from pathlib import Path
import os
import re
import subprocess
import sys

from PIL import Image, ImageChops


def fixtures(out_dir: str) -> None:
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)

    blocks = Image.new("RGB", (64, 64))
    px = blocks.load()
    quads = [(220, 30, 40), (20, 200, 60), (30, 50, 220), (230, 210, 20)]
    for y in range(64):
        for x in range(64):
            idx = (0 if y < 32 else 2) + (0 if x < 32 else 1)
            px[x, y] = quads[idx]
    blocks.save(out / "blocks.jpg", quality=95, subsampling=0)

    gray = Image.new("L", (32, 32))
    gp = gray.load()
    for y in range(32):
        for x in range(32):
            gp[x, y] = 40 if x < 16 else 200
    gray.save(out / "gray.jpg", quality=95, subsampling=0)

    cmyk = Image.new("CMYK", (32, 32))
    cp = cmyk.load()
    for y in range(32):
        for x in range(32):
            # Naive CMYK inks: (C,M,Y,K); (255,0,255,0) -> green, (0,255,255,0) -> red.
            cp[x, y] = (255, 0, 255, 0) if x < 16 else (0, 255, 255, 0)
    cmyk.save(out / "cmyk.jpg", quality=95, subsampling=0)

    small = Image.new("RGB", (16, 16))
    sp = small.load()
    for y in range(16):
        for x in range(16):
            sp[x, y] = (180, 30, 50) if x < 8 else (40, 90, 200)
    small.save(out / "small.jpg", quality=90, subsampling=0)
    small_len = (out / "small.jpg").stat().st_size
    (out / "small.len").write_text(str(small_len))

    (out / "garbage.bin").write_bytes(bytes((i * 37 + 11) % 256 for i in range(4096)))
    (out / "empty.jpg").write_bytes(b"")
    Image.new("RGB", (4, 4), (12, 34, 56)).save(out / "fixture.png")
    print(f"fixtures generated small.jpg bytes={small_len}")


def run_tool(*args: str) -> bytes:
    return subprocess.run(
        args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True,
        timeout=10, env={**os.environ, "LC_ALL": "C"},
    ).stdout


def render_ppm(path: Path, page: int, w: int, h: int) -> bytes:
    data = run_tool("pdftoppm", "-r", "72", "-f", str(page), "-l", str(page), "-singlefile", str(path))
    m = re.match(rb"^P6\s+(\d+)\s+(\d+)\s+(\d+)\s", data)
    if not m or (int(m.group(1)), int(m.group(2)), int(m.group(3))) != (w, h, 255):
        raise AssertionError(f"page {page}: unexpected PPM header {data[:30]!r} (want {w}x{h})")
    body = data[m.end():]
    if len(body) != w * h * 3:
        raise AssertionError(f"page {page}: PPM body {len(body)} != {w*h*3}")
    return body


def pdf_checks(pdf_path: str, log_dir: str) -> None:
    pdf = Path(pdf_path)
    logs = Path(log_dir)
    logs.mkdir(parents=True, exist_ok=True)
    info = run_tool("pdfinfo", "-f", "1", "-l", "3", "-box", str(pdf)).decode("utf-8", "replace")
    if not re.search(r"^Pages:\s+2\s*$", info, re.M):
        raise AssertionError("pdfinfo Pages != 2:\n" + info)
    boxes = re.findall(r"^Page\s+(\d+)\s+MediaBox:\s+(.+)$", info, re.M)
    parsed_boxes = {int(n): tuple(float(v) for v in b.split()) for n, b in boxes}
    if parsed_boxes.get(1) != (0.0, 0.0, 100.0, 80.0):
        raise AssertionError(f"page 1 MediaBox wrong: {parsed_boxes.get(1)}")
    if parsed_boxes.get(2) != (0.0, 0.0, 120.0, 90.0):
        raise AssertionError(f"page 2 MediaBox wrong: {parsed_boxes.get(2)}")

    # (x, row_from_top, rgb, label)
    checks = [
        (1, 100, 80, [
            (25, 80 - 1 - 40, (255, 0, 0), "p1 left red block"),
            (5, 80 - 1 - 10, (255, 0, 0), "p1 lower-left red"),
            (75, 80 - 1 - 40, (0, 0, 255), "p1 right blue block"),
            (95, 80 - 1 - 70, (0, 0, 255), "p1 upper-right blue"),
        ]),
        (2, 120, 90, [
            (25, 90 - 1 - 20, (0, 255, 0), "p2 green rect center"),
            (15, 90 - 1 - 15, (0, 255, 0), "p2 green rect inner"),
            (70, 90 - 1 - 60, (255, 255, 0), "p2 yellow rect center"),
            (95, 90 - 1 - 10, (0, 0, 0), "p2 stroked-path band center"),
            (85, 90 - 1 - 10, (0, 0, 0), "p2 stroked-path band inner left"),
            (95, 90 - 1 - 25, (255, 255, 255), "p2 above band white"),
            (5, 90 - 1 - 5, (255, 255, 255), "p2 white margin"),
            (85, 90 - 1 - 3, (255, 255, 255), "p2 below band white"),
        ]),
    ]
    max_err = 0
    for page, w, h, points in checks:
        body = render_ppm(pdf, page, w, h)
        im = Image.frombytes("RGB", (w, h), body)
        im.save(logs / f"d19_pdf_page{page}.png")
        bad = []
        for x, y, rgb, label in points:
            actual = im.getpixel((x, y))
            err = max(abs(actual[i] - rgb[i]) for i in range(3))
            max_err = max(max_err, err)
            if err > 2:
                bad.append(f"{label} at ({x},{y}) got {actual} expected {rgb} err={err}")
        if bad:
            # Build an expected image and save a PNG diff for inspection.
            expected = Image.new("RGB", (w, h), (255, 255, 255))
            ep = expected.load()
            if page == 1:
                for yy in range(h):
                    for xx in range(w):
                        ep[xx, yy] = (255, 0, 0) if xx < 50 else (0, 0, 255)
            else:
                for yy in range(h):
                    for xx in range(w):
                        y_pdf = h - 1 - yy
                        c = (255, 255, 255)
                        if 10 <= xx < 40 and 10 <= y_pdf < 30:
                            c = (0, 255, 0)
                        if 60 <= xx < 80 and 50 <= y_pdf < 70:
                            c = (255, 255, 0)
                        if 80 <= xx < 110 and 7 <= y_pdf < 13:
                            c = (0, 0, 0)
                        ep[xx, yy] = c
            expected.save(logs / f"d19_pdf_page{page}_expected.png")
            diff = ImageChops.difference(im, expected).point(lambda v: min(255, v * 8))
            diff.save(logs / f"d19_pdf_page{page}_diff.png")
            raise AssertionError(f"PDF page {page} pixel mismatches: {bad}")
    print(f"PASS cgextra_pdf_pages_pixels (pages=2 boxes=100x80,120x90 pixels_checked=17 max_err={max_err})")


def parse_ppm_at(data: bytes, pos: int):
    m = re.match(rb"^P6\s+(\d+)\s+(\d+)\s+255\s", data[pos:pos + 64])
    if not m:
        raise AssertionError("missing P6 header in PPM_DUMP block")
    w, h = int(m.group(1)), int(m.group(2))
    start = pos + m.end()
    end = start + w * h * 3
    if end > len(data):
        raise AssertionError("truncated PPM_DUMP body")
    return w, h, data[start:end], end


def diff_artifacts(guest_log: str, log_dir: str) -> None:
    data = Path(guest_log).read_bytes()
    logs = Path(log_dir)
    logs.mkdir(parents=True, exist_ok=True)
    pos = 0
    pairs = 0
    marker_re = re.compile(rb"PPM_DUMP_BEGIN (ACTUAL|EXPECTED) (\S+) (\d+) (\d+)\n")
    while True:
        m = marker_re.search(data, pos)
        if not m:
            break
        tag, name, w, h = m.group(1).decode(), m.group(2).decode(), int(m.group(3)), int(m.group(4))
        pw, ph, ppm_body, end = parse_ppm_at(data, m.end())
        if (pw, ph) != (w, h):
            raise AssertionError("PPM dimensions mismatch in dump header")
        raw_end_marker = b"\nPPM_DUMP_END\n"
        if data[end:end + len(raw_end_marker)] != raw_end_marker:
            raise AssertionError("PPM_DUMP end marker missing after exact byte count")
        pos = end + len(raw_end_marker)

        img = Image.frombytes("RGB", (w, h), ppm_body)
        suffix = "actual" if tag == "ACTUAL" else "expected"
        ppm_path = logs / f"{name}_{suffix}.ppm"
        ppm_path.write_bytes(f"P6\n{w} {h}\n255\n".encode() + ppm_body)
        img.save(logs / f"{name}_{suffix}.png")

        if tag == "ACTUAL":
            current = (name, img)
        else:
            if current[0] != name:
                raise AssertionError("unmatched EXPECTED dump")
            diff = ImageChops.difference(current[1], img)
            amplified = diff.point(lambda v: min(255, v * 8))
            amplified.save(logs / f"{name}_diff.png")
            # Count pixels differing by more than 6 on any channel.
            count = 0
            ab, bb = current[1].tobytes(), img.tobytes()
            for i in range(0, len(ab), 3):
                if max(abs(ab[i] - bb[i]), abs(ab[i+1] - bb[i+1]), abs(ab[i+2] - bb[i+2])) > 6:
                    count += 1
            print(f"diff artifact {name}: pixels differing >6 LSB = {count}/{w*h}, "
                  f"saved {name}_actual.ppm, {name}_expected.ppm, {name}_diff.png in {logs}")
            pairs += 1
    if pairs < 1:
        raise AssertionError("no PPM_DUMP pairs found in guest output")
    print(f"PASS cgextra_diff_images (pairs={pairs})")


def clean_log(src: str, dst: str) -> None:
    """Strip binary PPM_DUMP payloads so text logs stay readable and greppable."""
    data = Path(src).read_bytes()
    out = bytearray()
    pos = 0
    begin_re = re.compile(rb"PPM_DUMP_BEGIN \S+ \S+ \d+ \d+\n")
    while True:
        m = begin_re.search(data, pos)
        if not m:
            out.extend(data[pos:])
            break
        out.extend(data[pos:m.start()])
        out.extend(b"[binary PPM dump omitted from console log]\n")
        w, h, ppm_body, end = parse_ppm_at(data, m.end())
        marker = b"\nPPM_DUMP_END\n"
        if data[end:end + len(marker)] != marker:
            raise AssertionError("corrupt PPM_DUMP block while cleaning log")
        pos = end + len(marker)
    Path(dst).write_bytes(out)


def main() -> None:
    if len(sys.argv) < 3:
        sys.exit("usage: fixtures_and_checks.py fixtures <dir> | pdf <pdf> <logdir> | diffs <log> <logdir>")
    cmd = sys.argv[1]
    if cmd == "fixtures" and len(sys.argv) == 3:
        fixtures(sys.argv[2])
    elif cmd == "pdf" and len(sys.argv) == 4:
        pdf_checks(sys.argv[2], sys.argv[3])
    elif cmd == "diffs" and len(sys.argv) == 4:
        diff_artifacts(sys.argv[2], sys.argv[3])
    elif cmd == "clean" and len(sys.argv) == 4:
        clean_log(sys.argv[2], sys.argv[3])
    else:
        sys.exit(f"bad arguments for {cmd}")


if __name__ == "__main__":
    main()
