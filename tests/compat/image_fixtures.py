"""Generate small, deterministic file inputs inside the test directory."""
from pathlib import Path
from struct import pack
import os
import sys
import zlib


def chunk(kind, payload):
    return pack(">I", len(payload)) + kind + payload + pack(">I", zlib.crc32(kind + payload))


def png(depth, color, rows, *, extra=b"", interlaced=False, width=2, height=2):
    header = pack(">IIBBBBB", width, height, depth, color, 0, 0, interlaced)
    data = zlib.compress(b"".join(b"\0" + row for row in rows))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + extra
            + chunk(b"IDAT", data) + chunk(b"IEND", b""))


def generate(work):
    (work / "图像 #1.rgba").write_bytes(bytes(range(256)) * 256 + bytes(range(3)))
    (work / "empty").touch()
    os.mkfifo(work / "fifo")
    top = bytes([255, 0, 0, 255, 30, 51, 200, 128])
    bottom = bytes([9, 10, 11, 0, 0, 0, 255, 255])
    rgba = png(8, 6, [top, bottom])
    (work / "图像 #2.png").write_bytes(rgba)
    (work / "图像 #2%20?.png").write_bytes(rgba)
    # Only passes 1, 6 and 7 contain pixels in a 2 x 2 Adam7 image.
    (work / "adam7.png").write_bytes(png(8, 6, [top[:4], top[4:], bottom], interlaced=True))
    (work / "rgb.png").write_bytes(png(8, 2, [bytes(range(6)), bytes(range(6, 12))]))
    (work / "gray.png").write_bytes(png(1, 0, [b"\x40", b"\x80"]))
    (work / "gray16.png").write_bytes(png(16, 0, [pack(">HH", 255, 256), pack(">HH", 32768, 65535)]))
    (work / "gray-alpha.png").write_bytes(png(8, 4, [bytes([255, 127, 0, 255]), bytes([57, 0, 81, 64])]))
    palette = chunk(b"PLTE", bytes([255, 0, 0, 0, 255, 0])) + chunk(b"tRNS", bytes([0, 127]))
    (work / "palette.png").write_bytes(png(1, 3, [b"\x40", b"\x80"], extra=palette))
    (work / "bad-crc.png").write_bytes(rgba[:-13] + bytes([rgba[-13] ^ 1]) + rgba[-12:])
    (work / "wide.png").write_bytes(png(1, 0, [bytes(4096)], width=32768, height=1))


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
