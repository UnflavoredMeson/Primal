#!/usr/bin/env python3
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
"""Generate the small deterministic texture fixtures used by TextureImportTests.cpp."""

from __future__ import annotations

import struct
import zlib
from io import BytesIO
from pathlib import Path

from PIL import Image


OUTPUT = Path(__file__).parent
WIDTH = 64
HEIGHT = 64


def pattern_pixel(x: int, y: int) -> tuple[int, int, int, int]:
    return (x * 4 % 256, y * 4 % 256, (x + y) * 2 % 256, 255 - x)


def png_chunk(kind: bytes, data: bytes) -> bytes:
    payload = kind + data
    return struct.pack(">I", len(data)) + payload + struct.pack(">I", zlib.crc32(payload) & 0xFFFFFFFF)


def write_png(path: Path, bit_depth: int, color_chunks: tuple[bytes, ...] = ()) -> None:
    rows = bytearray()
    for y in range(HEIGHT):
        rows.append(0)
        for x in range(WIDTH):
            for value in pattern_pixel(x, y):
                sample = value * 257 if bit_depth == 16 else value
                rows.extend(struct.pack(">H", sample) if bit_depth == 16 else bytes((sample,)))

    image_header = struct.pack(">IIBBBBB", WIDTH, HEIGHT, bit_depth, 6, 0, 0, 0)
    png = bytearray(b"\x89PNG\r\n\x1a\n")
    png.extend(png_chunk(b"IHDR", image_header))
    for chunk in color_chunks:
        png.extend(chunk)
    png.extend(png_chunk(b"IDAT", zlib.compress(rows, level=9)))
    png.extend(png_chunk(b"IEND", b""))
    path.write_bytes(png)


def exif_srgb_segment() -> bytes:
    # TIFF IFD0 points to an Exif IFD whose ColorSpace tag is 1 (sRGB).
    tiff = bytearray(b"II" + struct.pack("<HI", 42, 8))
    tiff.extend(struct.pack("<H", 1))
    tiff.extend(struct.pack("<HHII", 0x8769, 4, 1, 26))
    tiff.extend(struct.pack("<I", 0))
    tiff.extend(struct.pack("<H", 1))
    tiff.extend(struct.pack("<HHI", 0xA001, 3, 1))
    tiff.extend(struct.pack("<H", 1) + b"\0\0")
    tiff.extend(struct.pack("<I", 0))
    payload = b"Exif\0\0" + tiff
    return b"\xff\xe1" + struct.pack(">H", len(payload) + 2) + payload


def write_jpeg(path: Path, with_srgb_exif: bool) -> None:
    image = Image.new("RGB", (WIDTH, HEIGHT))
    image.putdata([pattern_pixel(x, y)[:3] for y in range(HEIGHT) for x in range(WIDTH)])
    stream = BytesIO()
    image.save(stream, format="JPEG", quality=95, subsampling=0, optimize=False)
    encoded = stream.getvalue()
    if with_srgb_exif:
        encoded = encoded[:2] + exif_srgb_segment() + encoded[2:]
    path.write_bytes(encoded)


def main() -> None:
    OUTPUT.mkdir(parents=True, exist_ok=True)
    write_png(OUTPUT / "pattern_srgb.png", 8, (png_chunk(b"sRGB", b"\0"),))
    write_png(OUTPUT / "pattern_gamma.png", 8, (png_chunk(b"gAMA", struct.pack(">I", 45455)),))
    write_png(OUTPUT / "pattern_linear.png", 8)
    write_png(OUTPUT / "pattern_16bit.png", 16)
    write_jpeg(OUTPUT / "gradient_exif_srgb.jpg", True)
    write_jpeg(OUTPUT / "gradient.jpg", False)

    bitmap = Image.new("RGB", (WIDTH, HEIGHT))
    bitmap.putdata([pattern_pixel(x, y)[:3] for y in range(HEIGHT) for x in range(WIDTH)])
    bitmap.save(OUTPUT / "pattern.bmp", format="BMP")


if __name__ == "__main__":
    main()