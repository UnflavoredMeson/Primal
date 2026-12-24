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

    def test_directxmath_calling_convention_types_are_rejected(self) -> None:
        self.assertEqual(find_math_usages("Editor/Model/FileError.h", "// XML of the old editor"), [])
        self.assertEqual(find_math_usages("Editor/Model/Scene.cpp", "XMLoadFloat3(&v);"), [(1, "XMLoadFloat3")])
        self.assertEqual(find_math_usages("Engine/EngineAPI/Camera.h", "FXMVECTOR vector;"), [(1, "FXMVECTOR")])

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

    def test_game_facing_sources_cannot_include_internal_math(self) -> None:
        self.assertEqual(
            find_math_usages("EngineTest/Scripts.cpp", '#include "Utilities/MathSimd.h"'),
            [(1, "MathSimd.h include in game-facing source")],
        )


if __name__ == "__main__":
    unittest.main()