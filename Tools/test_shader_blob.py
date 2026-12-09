# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
import importlib.util
import struct
import unittest
from pathlib import Path


MODULE_SPEC = importlib.util.spec_from_file_location("shader_blob", Path(__file__).with_name("shader_blob.py"))
shader_blob = importlib.util.module_from_spec(MODULE_SPEC)
MODULE_SPEC.loader.exec_module(shader_blob)


def make_blob(records):
    data = bytearray(shader_blob.HEADER.pack(shader_blob.MAGIC, shader_blob.VERSION, len(records), 0))
    for byte_code, digest in records:
        data.extend(shader_blob.RECORD_HEADER.pack(len(byte_code), digest))
        data.extend(byte_code)
        data.extend(b"\0" * (-len(data) % 8))
    return bytes(data)


class ShaderBlobTests(unittest.TestCase):
    def test_reads_spirv_and_dxil_records(self):
        spirv = struct.pack("<I", shader_blob.SPIRV_MAGIC) + b"spirv"
        dxil = b"DXBC" + b"dxil"
        records = shader_blob.parse_blob(
            make_blob([(spirv, bytes(range(16))), (dxil, bytes(reversed(range(16))))])
        )

        self.assertEqual(
            [(record[0], record[1], record[3]) for record in records],
            [(0, 9, "SPIR-V"), (1, 8, "DXIL")],
        )
        self.assertEqual(records[0][2], bytes(range(16)).hex())

    def test_rejects_bad_magic_version_and_truncation(self):
        valid = make_blob([(b"code", bytes(16))])
        damaged_magic = bytearray(valid)
        struct.pack_into("<I", damaged_magic, 0, 0)
        damaged_version = bytearray(valid)
        struct.pack_into("<I", damaged_version, 4, 1)

        for data in (b"", bytes(damaged_magic), bytes(damaged_version), valid[:-1]):
            with self.subTest(data=data[:8]), self.assertRaises(ValueError):
                shader_blob.parse_blob(data)

    def test_rejects_nonzero_padding_and_trailing_data(self):
        valid = make_blob([(b"x", bytes(16))])
        damaged_padding = bytearray(valid)
        damaged_padding[-1] = 1

        for data in (bytes(damaged_padding), valid + b"\0"):
            with self.subTest(data=data[-8:]), self.assertRaises(ValueError):
                shader_blob.parse_blob(data)


if __name__ == "__main__":
    unittest.main()