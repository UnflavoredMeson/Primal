import json
import tempfile
import unittest
from pathlib import Path

import gen_windb


REPO = Path(__file__).resolve().parents[2]


class WindowsCompileDatabaseTests(unittest.TestCase):
    def test_discovers_eligible_headers_under_project_roots(self):
        with tempfile.TemporaryDirectory() as temporary_directory:
            repo = Path(temporary_directory)
            for relative_path in (
                "Engine/Engine.h",
                "ShaderCompiler/Compiler.h",
                "EngineTest/Test.h",
                "ContentTools/Tool.h",
                "ContentTools/MikkTSpace/mikktspace.h",
                "Engine/ThirdParty/Dependency.h",
                "ContentTools/FbxImporter.h",
                "Engine/Platform/IncludeWindowCpp.h",
                "UnitTests/UnitTests.h",
                "Engine/Unsupported.hpp",
                "Other/Outside.h",
            ):
                path = repo / relative_path
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()

            self.assertEqual(
                gen_windb.discover_headers(repo),
                [
                    "ContentTools/FbxImporter.h",
                    "ContentTools/Tool.h",
                    "Engine/Engine.h",
                    "EngineTest/Test.h",
                    "ShaderCompiler/Compiler.h",
                ],
            )

    def test_generates_all_project_configuration_databases(self):
        with tempfile.TemporaryDirectory() as temporary_directory:
            temporary_root = Path(temporary_directory)
            xwin = temporary_root / "xwin"
            output = temporary_root / "compile-db"
            (xwin / "sysroot").mkdir(parents=True)

            result = gen_windb.main(["gen_windb.py", str(REPO), str(xwin), str(output)])

            self.assertEqual(result, 0)
            databases = sorted(output.glob("*/compile_commands.json"))
            self.assertEqual(len(databases), 33)
            database_names = json.loads((output / "databases.json").read_text(encoding="utf-8"))
            self.assertEqual(set(database_names), {database.parent.name for database in databases})
            self.assertIn("headers", database_names)
            entries = [(database, json.loads(database.read_text(encoding="utf-8"))) for database in databases]
            self.assertEqual(
                sum(len(items) for database, items in entries if database.parent.name != "headers"),
                734,
            )

            for _, items in entries:
                for item in items:
                    self.assertTrue(Path(item["file"]).is_file())
                    self.assertIn("/std:c++23preview", item["arguments"])
                    self.assertIn("/winsysroot", item["arguments"])
                    self.assertFalse(item["file"].lower().endswith(".c"))

            header_entries = json.loads((output / "headers" / "compile_commands.json").read_text(encoding="utf-8"))
            self.assertEqual(len(header_entries), len(gen_windb.discover_headers(REPO)))
            self.assertTrue(header_entries)
            generated_headers = set()
            for entry in header_entries:
                translation_unit = Path(entry["file"])
                self.assertEqual(entry["arguments"][-1], str(translation_unit))
                self.assertEqual(translation_unit.parent, output / "headers" / "tu")
                generated_headers.add(translation_unit.read_text(encoding="utf-8"))
                for define in (
                    "/D_DEBUG",
                    "/D_LIB",
                    "/DUSE_WITH_EDITOR",
                    "/DTEST_ENTITY_COMPONENTS=0",
                    "/DTEST_WINDOW=0",
                    "/DTEST_RENDERER=0",
                    "/DVK_NO_PROTOTYPES",
                ):
                    self.assertIn(define, entry["arguments"])
                for include in (
                    REPO / "ContentTools",
                    xwin / "directxtex",
                    xwin / "contenttools-inc",
                    xwin / "vk-include",
                ):
                    self.assertIn(f"-I{include}", entry["arguments"])
            self.assertEqual(
                generated_headers,
                {f'#include "{REPO}/{header}"\n' for header in gen_windb.discover_headers(REPO)},
            )

            engine_debug_editor = json.loads(
                (output / "engine-debugeditor" / "compile_commands.json").read_text(encoding="utf-8")
            )[0]["arguments"]
            engine_release = json.loads(
                (output / "engine-release" / "compile_commands.json").read_text(encoding="utf-8")
            )[0]["arguments"]
            generated_include = f"-I{REPO / 'build' / 'linux-debug' / 'Engine' / 'reflection' / 'Engine'}"
            self.assertIn(generated_include, engine_debug_editor)
            self.assertIn(generated_include, engine_release)
            self.assertIn("/DUSE_WITH_EDITOR", engine_debug_editor)
            self.assertIn("/D_DEBUG", engine_debug_editor)
            self.assertIn("/DNDEBUG", engine_release)
            self.assertNotIn("/D_DEBUG", engine_release)

            contenttools = json.loads(
                (output / "contenttools-debugeditor" / "compile_commands.json").read_text(encoding="utf-8")
            )
            self.assertEqual(
                {Path(entry["file"]).name for entry in contenttools},
                {
                    "AssetImport.cpp",
                    "ContentTools.cpp",
                    "EnvMapProcessing.cpp",
                    "ImageLoading.cpp",
                    "NormalMapIdentification.cpp",
                    "TextureImporter.cpp",
                    "TexturePacking.cpp",
                    "VulkanCompute.cpp",
                    "VulkanLoader.cpp",
                },
            )
            contenttools_args = contenttools[0]["arguments"]
            self.assertIn(f"-I{xwin / 'contenttools-inc'}", contenttools_args)
            self.assertIn(f"-I{REPO / 'ContentTools'}", contenttools_args)
            self.assertIn(f"-I{REPO / 'Engine'}", contenttools_args)
            self.assertIn("/D_DEBUG", contenttools_args)
            self.assertIn("/DVK_NO_PROTOTYPES", contenttools_args)

            contenttools_geometry = json.loads(
                (output / "contenttoolsgeometry-debug" / "compile_commands.json").read_text(encoding="utf-8")
            )
            self.assertEqual(
                {Path(entry["file"]).name for entry in contenttools_geometry},
                {"EnginePacking.cpp", "FbxImporter.cpp", "Geometry.cpp", "PrimitiveMesh.cpp"},
            )
            geometry_args = contenttools_geometry[0]["arguments"]
            self.assertIn(f"-I{REPO / 'ContentTools'}", geometry_args)
            self.assertNotIn("/DVK_NO_PROTOTYPES", geometry_args)
            self.assertNotIn(f"-I{xwin / 'directxtex'}", " ".join(geometry_args))

            primalimport_debug = json.loads(
                (output / "primalimport-debug" / "compile_commands.json").read_text(encoding="utf-8")
            )
            self.assertEqual(
                {Path(entry["file"]).name for entry in primalimport_debug},
                {"Main.cpp", "Arguments.cpp", "Import.cpp", "Batch.cpp"},
            )
            for entry in primalimport_debug:
                self.assertIn(f"-I{REPO / 'PrimalImport'}", entry["arguments"])
                self.assertIn(f"-I{xwin / 'directxtex'}", entry["arguments"])
                self.assertIn(f"-I{xwin / 'vk-include'}", entry["arguments"])
                self.assertIn("/DVK_NO_PROTOTYPES", entry["arguments"])

            primal_import_define = f'/DPRIMAL_IMPORT_PATH="{REPO}/x64/Debug/PrimalImport.exe"'

            unittests_debug = json.loads(
                (output / "unittests-debug" / "compile_commands.json").read_text(encoding="utf-8")
            )
            self.assertEqual(len(unittests_debug), 72)
            data_directory_define = f'/DPRIMAL_TEST_DATA_DIR="{REPO / "UnitTests" / "Data"}/"'
            self.assertTrue(
                any(entry["file"].endswith("/ReflectionTool/ReflectParser.cpp") for entry in unittests_debug)
            )
            for entry in unittests_debug:
                self.assertIn("/D_DEBUG", entry["arguments"])
                self.assertIn("/D_CONSOLE", entry["arguments"])
                self.assertIn(f"-I{REPO / 'build' / 'linux-debug' / '_deps' / 'doctest-src'}", entry["arguments"])
                self.assertIn(generated_include, entry["arguments"])
                self.assertIn(data_directory_define, entry["arguments"])
                self.assertIn(primal_import_define, entry["arguments"])
                self.assertIn("/DVK_NO_PROTOTYPES", entry["arguments"])

            self.assertTrue(
                all(generated_include in entry["arguments"] for entry in header_entries),
                "the generated engine include directory must be available to standalone header checks",
            )


if __name__ == "__main__":
    unittest.main()