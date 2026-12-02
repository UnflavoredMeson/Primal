#!/usr/bin/env python3
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

from __future__ import annotations

import unittest

from check_math_usage import find_math_usages


class MathUsageTests(unittest.TestCase):
    def test_math_library_headers_are_allowed(self) -> None:
        self.assertEqual(find_math_usages("Engine/Utilities/MathSimd.h", "DirectX::XMVECTOR value;"), [])

    def test_directxmath_identifiers_are_rejected(self) -> None:
        self.assertEqual(
            find_math_usages("EngineTest/Scripts.cpp", "DirectX::XMVECTOR value;"),
            [(1, "XMVECTOR")],
        )

    def test_directxtex_namespace_is_allowed(self) -> None:
        source = '#include <DirectXTex.h>\nusing namespace DirectX;\nTexMetadata metadata;'
        self.assertEqual(find_math_usages("ContentTools/Texture.cpp", source), [])

    def test_directx_namespace_without_directxtex_is_rejected(self) -> None:
        self.assertEqual(
            find_math_usages("Engine/Graphics.cpp", "using namespace DirectX;"),
            [(1, "using namespace DirectX")],
        )

    def test_directxmath_stays_rejected_with_directxtex(self) -> None:
        source = '#include <DirectXTex.h>\nDirectX::XMVECTOR value;'
        self.assertEqual(find_math_usages("ContentTools/Texture.cpp", source), [(2, "XMVECTOR")])


if __name__ == "__main__":
    unittest.main()