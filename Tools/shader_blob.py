#!/usr/bin/env python3
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
"""Inspect and validate PSHB engine shader blobs."""

import argparse
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


MAGIC = 0x42485350
VERSION = 2
SPIRV_MAGIC = 0x07230203
HEADER = struct.Struct("<IIII")
RECORD_HEADER = struct.Struct("<Q16s")


def shader_type(byte_code):
    if len(byte_code) >= 4 and struct.unpack_from("<I", byte_code)[0] == SPIRV_MAGIC:
        return "SPIR-V"
    if byte_code.startswith(b"DXBC"):
        return "DXIL"
    return "unknown"


def parse_blob(data):
    if len(data) < HEADER.size:
        raise ValueError("blob is too small for a PSHB header")
    magic, version, shader_count, _reserved = HEADER.unpack_from(data)
    if magic != MAGIC:
        raise ValueError("invalid PSHB magic")
    if version != VERSION:
        raise ValueError(f"unsupported PSHB version: {version}")

    records = []
    offset = HEADER.size
    for index in range(shader_count):
        if len(data) - offset < RECORD_HEADER.size:
            raise ValueError(f"record {index} has a truncated header")
        byte_code_size, digest = RECORD_HEADER.unpack_from(data, offset)
        if byte_code_size == 0:
            raise ValueError(f"record {index} has an empty byte code")
        byte_code_start = offset + RECORD_HEADER.size
        byte_code_end = byte_code_start + byte_code_size
        if byte_code_end > len(data):
            raise ValueError(f"record {index} extends past the end of the blob")
        next_offset = (byte_code_end + 7) & ~7
        if next_offset > len(data):
            raise ValueError(f"record {index} has truncated alignment padding")
        if any(data[byte_code_end:next_offset]):
            raise ValueError(f"record {index} has non-zero alignment padding")
        code = data[byte_code_start:byte_code_end]
        records.append((index, byte_code_size, digest.hex(), shader_type(code), code))
        offset = next_offset

    if offset != len(data):
        raise ValueError("blob has trailing data")
    return records


def validate_spirv(records):
    with tempfile.TemporaryDirectory(prefix="primal-shaders-") as temporary_directory:
        temporary_path = Path(temporary_directory)
        for index, _size, _digest, kind, byte_code in records:
            if kind != "SPIR-V":
                continue
            shader_path = temporary_path / f"shader-{index}.spv"
            shader_path.write_bytes(byte_code)
            try:
                result = subprocess.run(
                    ["spirv-val", "--target-env", "vulkan1.3", "--scalar-block-layout", str(shader_path)],
                    check=False,
                    capture_output=True,
                    text=True,
                )
            except FileNotFoundError:
                print("shader_blob.py: error: spirv-val was not found", file=sys.stderr)
                return False
            if result.returncode != 0:
                print(result.stderr.strip(), file=sys.stderr)
                return False
    return True


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    parser.add_argument("--validate", action="store_true", help="validate each SPIR-V record with spirv-val")
    arguments = parser.parse_args(argv)

    try:
        records = parse_blob(arguments.file.read_bytes())
    except (OSError, ValueError) as error:
        print(f"shader_blob.py: error: {error}", file=sys.stderr)
        return 1

    for index, byte_code_size, digest, kind, _byte_code in records:
        print(f"{index}: {byte_code_size} bytes {digest} {kind}")
    if arguments.validate and not validate_spirv(records):
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())