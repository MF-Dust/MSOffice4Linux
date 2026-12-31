"""Check the Mach-O guest's PDF output against independently specified pixels."""
import io
import os
from pathlib import Path
import re
import subprocess
import sys

from PIL import Image


def read(*args):
    result = subprocess.run(args, stdout=subprocess.PIPE, check=True, timeout=10,
                            env={**os.environ, "LC_ALL": "C"})
    return result.stdout


def render_page(path, number, width, height, use_cairo):
    if use_cairo:
        # Splash can bleed into the next pixel at embedded image edges
        # and at integer boundaries of compound fills (f and f*).
        png = read("pdftocairo", "-png", "-r", "72", "-f", str(number), "-singlefile", path, "-")
        with Image.open(io.BytesIO(png)) as image:
            if image.size != (width, height):
                raise ValueError(f"{path.name} page {number} has unexpected raster dimensions")
            return image.convert("RGB").tobytes()
    ppm = read("pdftoppm", "-r", "72", "-f", str(number), "-singlefile", path)
    header = f"P6\n{width} {height}\n255\n".encode()
    if not ppm.startswith(header) or len(ppm) != len(header) + width * height * 3:
        raise ValueError(f"{path.name} page {number} has unexpected raster dimensions")
    return memoryview(ppm)[len(header):]


def check_page(path, number, width, height, rectangles, use_cairo):
    pixels = render_page(path, number, width, height, use_cairo)
    expected = bytearray(b"\xff" * len(pixels))

    for left, bottom, right, top, rgb in rectangles:
        row = bytes(rgb) * (right - left)
        for y in range(bottom, top):
            pos = ((height - 1 - y) * width + left) * 3
            expected[pos:pos + len(row)] = row

    if pixels != expected:
        for i, (actual, target) in enumerate(zip(pixels, expected)):
            # Allow either rounding at half opacity.
            if actual != target and {actual, target} != {127, 128}:
                row, x = divmod(i // 3, width)
                raise ValueError(f"{path.name} page {number} pixel ({x},{height-1-row}) "
                                 f"channel {i % 3} got {actual}, expected {target}")


def check_document(path, pages, *, use_cairo=False):
    info = read("pdfinfo", "-f", "1", "-l", str(len(pages)), "-box", path).decode()
    if not re.search(rf"^Pages:\s+{len(pages)}\s*$", info, re.M):
        raise ValueError(f"{path.name} expected {len(pages)} pages")
    for page, (size, rectangles) in enumerate(pages, 1):
        box = re.search(rf"^Page\s+{page} MediaBox:\s+(.+)$", info, re.M)
        if not box or tuple(map(float, box[1].split())) != (0, 0, *size):
            raise ValueError(f"{path.name} page {page} expected media box (0, 0, {size})")
        check_page(path, page, *size, rectangles, use_cairo)
    print(f"PASS cgpdf_{path.stem}")


# Visible bounds in Quartz coordinates, after clipping to the media box.
def basic_pages(default):
    return [
        (default, [(39, 5, 42, 11, (0, 0, 0)),
                   (0, 3, 20, 18, (255, 0, 0)),
                   (10, 9, 30, 21, (127, 127, 255)),
                   (10, 9, 20, 18, (127, 0, 128))]),
        ((35, 52), [(28, 40, 35, 52, (0, 255, 0))]),
        (default, [(4, 8, 11, 17, (255, 127, 255))]),
        (default, []),
    ]


STATE_PAGES = [
    ((96, 68), [(10, 12, 24, 24, (255, 191, 191)),
                (44, 21, 54, 30, (0, 0, 0)),
                (60, 21, 68, 36, (127, 127, 255)),
                (36, 36, 42, 42, (0, 0, 0)),
                (10, 30, 24, 39, (255, 191, 191)),
                (10, 45, 24, 54, (255, 127, 127)),
                (80, 5, 89, 10, (0, 0, 0))]),
    ((45, 79), [(9, 12, 27, 28, (128, 128, 128)), (21, 46, 45, 56, (127, 255, 255))]),
    ((96, 68), [(21, 46, 51, 56, (127, 255, 255)), (9, 12, 27, 28, (128, 128, 128))]),
]


BLACK = (0, 0, 0)
WHITE = (255, 255, 255)
GREEN = (0, 255, 0)
PATH_PAGES = [
    ((40, 32), [(2, 2, 5, 4, (255, 0, 0)), (7, 2, 11, 4, (255, 0, 0)),
                (13, 2, 17, 4, (255, 0, 0)), (19, 2, 23, 4, (255, 0, 0)),
                (1, 6, 13, 14, BLACK), (3, 8, 11, 12, GREEN),
                (16, 6, 26, 14, GREEN), (28, 6, 38, 14, GREEN), (30, 8, 36, 12, WHITE),
                (1, 16, 13, 22, (191, 191, 255)), (16, 16, 30, 30, (127, 127, 255)),
                (20, 20, 26, 26, WHITE), (32, 16, 40, 26, BLACK), (34, 18, 38, 24, WHITE),
                (0, 25, 6, 27, BLACK), (8, 29, 15, 31, BLACK)]),
    ((21, 8), [(x, y, x+3, y+2, BLACK) for x in (1, 6, 11, 16) for y in (0, 3, 6)]),
]

RED = (255, 0, 0)
CLIP_PAGES = [
    ((32, 20), [(2, 2, 14, 18, RED), (18, 2, 30, 18, RED),
                (2, 4, 14, 16, GREEN), (18, 4, 30, 16, GREEN),
                (5, 7, 11, 13, (0, 0, 255)), (21, 7, 27, 13, RED),
                (2, 2, 14, 4, BLACK), (18, 2, 30, 4, BLACK), (15, 0, 17, 20, BLACK)]),
    ((20, 28), [(2, 20, 12, 24, BLACK), (1, 3, 13, 19, RED),
                (4, 8, 10, 17, WHITE), (15, 0, 18, 28, BLACK)]),
    ((14, 7), [(0, 1, 6, 6, BLACK), (11, 0, 14, 7, BLACK)]),
    ((20, 12), [(1, 2, 6, 6, GREEN), (11, 2, 17, 8, GREEN),
                (13, 4, 16, 6, WHITE), (17, 2, 19, 8, BLACK)]),
]


if __name__ == "__main__":
    check_document(Path(sys.argv[1]), basic_pages((64, 48)))
    check_document(Path(sys.argv[2]), basic_pages((612, 792)))
    check_document(Path(sys.argv[3]), STATE_PAGES)
    check_document(Path(sys.argv[4]), [((96, 68), [(7, 9, 17, 17, (0, 255, 0))])])
    check_document(Path(sys.argv[5]), [((32, 24), [
        (4, 7, 12, 10, (255, 0, 0)), (4, 4, 8, 7, (0, 0, 255)),
        (20, 13, 28, 16, (255, 127, 127)), (20, 10, 24, 13, (127, 127, 255)),
        (13, 3, 17, 8, (0, 0, 0)),
    ])], use_cairo=True)
    check_document(Path(sys.argv[6]), PATH_PAGES, use_cairo=True)
    check_document(Path(sys.argv[7]), CLIP_PAGES, use_cairo=True)
