import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import check_layers


class LayerCheckTests(unittest.TestCase):
    def setUp(self):
        self.temporary_directory = tempfile.TemporaryDirectory()
        self.repo_root = Path(self.temporary_directory.name)

    def tearDown(self):
        self.temporary_directory.cleanup()

    def write(self, relative_path, contents=""):
        path = self.repo_root / relative_path
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents, encoding="utf-8")
        return path

    def test_application_glue_including_engine_win32_is_the_top_layer(self):
        self.write("Engine/Core/EngineWin32.cpp", '#include "Graphics/Renderer.h"\n')
        self.write("Engine/Core/MainLinux.cpp", '#include "Graphics/Renderer.h"\n')
        self.write("Engine/Graphics/Renderer.h")

        graph = check_layers.build_graph(self.repo_root)

        self.assertEqual(check_layers.layer_for("Engine/Core/EngineWin32.cpp"), "App")
        self.assertEqual(check_layers.layer_for("Engine/Core/MainLinux.cpp"), "App")
        self.assertEqual(check_layers.find_layer_violations(graph), [])

    def test_imgui_is_only_included_in_the_ui_layer_and_the_tests(self):
        self.write("Editor/UI/Backend.cpp", "#include <imgui.h>\n")
        self.write("UnitTests/EditorUiTests.cpp", "#include <imgui.h>\n")
        self.write("Editor/Panels/Log.cpp", "// a panel\n#include <ImGuizmo.h>\n")
        self.write("Engine/Graphics/Ui.cpp", '#include "imgui_internal.h"\n')

        violations = check_layers.find_imgui_violations(self.repo_root)

        self.assertEqual(violations, [("Engine/Graphics/Ui.cpp", 1), ("Editor/Panels/Log.cpp", 2)])

    def test_the_editor_model_uses_no_ui_and_the_panels_no_app(self):
        for header in ("UI/Widgets.h", "Model/State.h", "Panels/Log.h", "App/App.h"):
            self.write(f"Editor/{header}")
        self.write("Editor/Model/State.cpp", '#include "State.h"\n#include "Widgets.h"\n')
        self.write("Editor/UI/Widgets.cpp", '#include "Widgets.h"\n#include "Model/State.h"\n')
        self.write("Editor/Panels/Log.cpp", '#include "Log.h"\n#include "Widgets.h"\n#include "../App/App.h"\n')
        self.write("Editor/App/App.cpp", '#include "App.h"\n#include "Panels/Log.h"\n#include "Widgets.h"\n')

        self.assertEqual(
            check_layers.find_editor_layer_violations(self.repo_root),
            [
                ("Editor/Model/State.cpp", 2, "Model", "UI"),
                ("Editor/Panels/Log.cpp", 3, "Panels", "App"),
                ("Editor/UI/Widgets.cpp", 2, "UI", "Model"),
            ],
        )
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(check_layers.main([str(self.repo_root)]), 1)

    def test_the_test_engine_is_only_used_by_the_unit_tests(self):
        self.write("UnitTests/UiTestEngine.cpp", "#include <imgui_te_engine.h>\n")
        self.write("UnitTests/CMakeLists.txt", "target_link_libraries(UnitTests PRIVATE EditorUITest)\n")
        self.write("Editor/UI/CMakeLists.txt", "add_library(EditorUITest STATIC)\n")
        self.write("Editor/UI/Widgets.cpp", "#include <imgui.h>\n#include <imgui_te_context.h>\n")
        self.write("Editor/App/CMakeLists.txt", "target_link_libraries(Editor PRIVATE EditorUITest)\n")
        self.write("EngineTest/EngineTest.vcxproj", '<ProjectReference Include="..\\Editor\\UI\\EditorUITest.vcxproj">\n')

        violations = check_layers.find_test_engine_violations(self.repo_root)

        self.assertEqual(
            sorted(violations),
            [("Editor/App/CMakeLists.txt", 1), ("Editor/UI/Widgets.cpp", 2), ("EngineTest/EngineTest.vcxproj", 1)],
        )

    def test_unreviewed_dependency_fails(self):
        self.write("Engine/Utilities/Source.h", '#include "Graphics/Renderer.h"\n')
        self.write("Engine/Graphics/Renderer.h")

        graph = check_layers.build_graph(self.repo_root)
        violations = check_layers.find_layer_violations(graph)

        self.assertEqual(len(violations), 1)
        self.assertEqual(violations[0][:2], ("Utilities", "Graphics"))

    def test_dependency_from_a_new_engine_folder_is_not_ignored(self):
        self.write("Engine/Experimental/Source.h", '#include "Core/Log.h"\n')
        self.write("Engine/Core/Log.h")

        violations = check_layers.find_layer_violations(check_layers.build_graph(self.repo_root))

        self.assertEqual(len(violations), 1)
        self.assertEqual(violations[0][:2], ("Experimental", "Core"))

    def test_recommended_cycles_and_components_graphics_edge_are_disallowed(self):
        self.write("Engine/Common/CommonHeaders.h", '#include "Utilities/Math.h"\n')
        self.write("Engine/Components/Geometry.cpp", '#include "Graphics/Renderer.h"\n')
        self.write("Engine/Content/ContentLoader.cpp", '#include "Graphics/Renderer.h"\n')
        self.write("Engine/Utilities/Math.h")
        self.write("Engine/Graphics/Renderer.h")

        graph = check_layers.build_graph(self.repo_root)
        violations = check_layers.find_layer_violations(graph)

        self.assertEqual(
            [(source_layer, target_layer) for source_layer, target_layer, _ in violations],
            [("Common", "Utilities"), ("Components", "Graphics")],
        )
        self.assertEqual(
            check_layers.find_layer_dependencies(graph)[("Content", "Graphics")],
            [("Engine/Content/ContentLoader.cpp", "Engine/Graphics/Renderer.h")],
        )

    def test_existing_documented_dependency_is_allowed(self):
        self.write("Engine/Components/Geometry.cpp", '#include "Utilities/MathSimd.h"\n')
        self.write("Engine/Utilities/MathSimd.h")

        graph = check_layers.build_graph(self.repo_root)

        self.assertEqual(check_layers.find_layer_violations(graph), [])
        self.assertEqual(
            check_layers.find_layer_dependencies(graph)[("Components", "Utilities")],
            [("Engine/Components/Geometry.cpp", "Engine/Utilities/MathSimd.h")],
        )

    def test_components_and_game_api_can_use_the_public_logger(self):
        self.write("Engine/Components/Script.cpp", '#include "../Core/Log.h"\n')
        self.write("Engine/EngineAPI/GameEntity.h", '#include "../Common/Id.h"\n#include "../Core/Log.h"\n')
        self.write("Engine/Common/Id.h")
        self.write("Engine/Core/Log.h")

        graph = check_layers.build_graph(self.repo_root)

        self.assertEqual(check_layers.find_layer_violations(graph), [])
        self.assertEqual(check_layers.find_api_include_violations(self.repo_root, graph), [])

    def test_platform_can_use_its_window_id_free_list(self):
        self.write("Engine/Platform/PlatformLinux.cpp", '#include "Utilities/FreeList.h"\n')
        self.write("Engine/Utilities/FreeList.h")

        graph = check_layers.build_graph(self.repo_root)

        self.assertEqual(check_layers.find_layer_violations(graph), [])

    def test_game_api_accepts_public_headers_and_sibling_api_headers(self):
        self.write(
            "Engine/EngineAPI/Component.h",
            '#include "../Common/Id.h"\n#include "../Utilities/MathTypes.h"\n#include "Entity.h"\n#include <string>\n',
        )
        self.write("Engine/EngineAPI/Entity.h", '#include "Component.h"\n')
        self.write("Engine/Common/Id.h")
        self.write("Engine/Utilities/MathTypes.h")

        violations = check_layers.find_api_include_violations(
            self.repo_root, check_layers.build_graph(self.repo_root)
        )

        self.assertEqual(violations, [])

    def test_game_api_accepts_a_sibling_generated_header(self):
        self.write("Engine/EngineAPI/Component.h", '#include "Component.generated.h"\n')

        violations = check_layers.find_api_include_violations(
            self.repo_root, check_layers.build_graph(self.repo_root)
        )

        self.assertEqual(violations, [])

    def test_game_api_rejects_internal_and_unresolved_project_includes(self):
        self.write(
            "Engine/EngineAPI/Component.h",
            '#include "Graphics/Renderer.h"\n#include "Missing/EngineHeader.h"\n',
        )
        self.write("Engine/Graphics/Renderer.h")

        violations = check_layers.find_api_include_violations(
            self.repo_root, check_layers.build_graph(self.repo_root)
        )

        self.assertEqual(
            violations,
            [
                (
                    "Engine/EngineAPI/Component.h",
                    1,
                    "Graphics/Renderer.h",
                    "Engine/Graphics/Renderer.h",
                ),
                ("Engine/EngineAPI/Component.h", 2, "Missing/EngineHeader.h", "unresolved project include"),
            ],
        )

    def test_graph_flag_prints_layer_edges(self):
        self.write("Engine/Components/Geometry.cpp", '#include "EngineAPI/GameEntity.h"\n')
        self.write("Engine/EngineAPI/GameEntity.h")

        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            result = check_layers.main([str(self.repo_root), "--graph"])

        self.assertEqual(result, 0)
        self.assertIn("Components -> EngineAPI", output.getvalue())


if __name__ == "__main__":
    unittest.main()