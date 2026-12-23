import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import check_include_cycles


class IncludeGraphTests(unittest.TestCase):
    SCRIPT = Path(__file__).with_name("check_include_cycles.py")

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

    def run_checker(self, *arguments):
        return subprocess.run(
            [sys.executable, str(self.SCRIPT), *map(str, arguments)],
            cwd=self.repo_root,
            capture_output=True,
            text=True,
            check=False,
        )

    def test_discovers_only_supported_files_under_source_roots(self):
        self.write("Engine/Engine.h")
        self.write("ShaderCompiler/Compiler.cpp")
        self.write("EngineTest/Test.hlsli")
        self.write("ContentTools/Tool.hpp")
        self.write("Other/Outside.h")

        self.assertEqual(
            check_include_cycles.discover_sources(self.repo_root),
            ["Engine/Engine.h", "EngineTest/Test.hlsli", "ShaderCompiler/Compiler.cpp"],
        )

    def test_resolves_local_file_before_project_include_directories(self):
        self.write("Engine/Components/Source.h", '#include "Shared.h"\n#include "Fallback.h"\n')
        self.write("Engine/Components/Shared.h")
        self.write("Engine/Common/Shared.h")
        self.write("Engine/Fallback.h")
        self.write("Engine/Common/Fallback.h")
        source_files = set(check_include_cycles.discover_sources(self.repo_root))

        self.assertEqual(
            check_include_cycles.resolve_include("Engine/Components/Source.h", "Shared.h", source_files),
            "Engine/Components/Shared.h",
        )
        self.assertEqual(
            check_include_cycles.resolve_include("Engine/Components/Source.h", "Fallback.h", source_files),
            "Engine/Fallback.h",
        )

    def test_excludes_third_party_files_and_their_include_edges(self):
        self.write("Engine/Core.h", '#include "ThirdParty/Dependency.h"\n')
        self.write("Engine/ThirdParty/Dependency.h", '#include "Core.h"\n')
        self.write("ContentTools/vendor/third_party/Dependency.h")

        graph = check_include_cycles.build_graph(self.repo_root)

        self.assertEqual(graph, {"Engine/Core.h": []})
        self.assertNotIn(
            "Engine/ThirdParty/Dependency.h",
            check_include_cycles.discover_sources(self.repo_root),
        )

    def test_acyclic_includes_return_success_with_default_repository_root(self):
        self.write("Engine/A.h", '#include "B.h"\n')
        self.write("Engine/B.h")

        self.assertEqual(check_include_cycles.find_cycles(check_include_cycles.build_graph(self.repo_root)), [])
        result = self.run_checker()

        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "2 files, 0 include cycle(s)\n")
        self.assertEqual(result.stderr, "")

    def test_direct_cycle_has_stable_path_and_failing_status(self):
        self.write("Engine/Direct.h", '#if 0\n#include "Direct.h"\n#endif\n')
        expected = "include cycle: Engine/Direct.h -> Engine/Direct.h\n1 files, 1 include cycle(s)\n"

        first = self.run_checker(self.repo_root)
        second = self.run_checker(self.repo_root)

        self.assertEqual(first.returncode, 1)
        self.assertEqual(first.stdout, expected)
        self.assertEqual(second.stdout, first.stdout)

    def test_multi_file_cycle_reports_complete_path(self):
        self.write("Engine/A.h", '#include "B.h"\n')
        self.write("Engine/B.h", '#include "C.h"\n')
        self.write("Engine/C.h", '#include "A.h"\n')

        result = self.run_checker(self.repo_root)

        self.assertEqual(result.returncode, 1)
        self.assertEqual(
            result.stdout,
            "include cycle: Engine/A.h -> Engine/B.h -> Engine/C.h -> Engine/A.h\n"
            "3 files, 1 include cycle(s)\n",
        )


if __name__ == "__main__":
    unittest.main()