import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import check_log_usage


class LogUsageTests(unittest.TestCase):
    SCRIPT = Path(__file__).with_name("check_log_usage.py")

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

    def test_discovers_project_sources_but_skips_generated_and_vendor_files(self):
        self.write("Engine/Engine.cpp")
        self.write("PrimalEditor/Editor.h")
        self.write("ContentTools/x64/Compiled/Generated.cpp")
        self.write("Engine/ThirdParty/Dependency.cpp")
        self.write("Tools/NotProjectSource.cpp")

        self.assertEqual(
            check_log_usage.discover_sources(self.repo_root),
            ["Engine/Engine.cpp", "PrimalEditor/Editor.h", "Tools/NotProjectSource.cpp"],
        )

    def test_ignores_comments_and_string_literals(self):
        source = '''
// printf("not a call");
/* std::cout << value; */
const char *text{"OutputDebugStringA(value); fprintf(stderr, text);"};
const char *raw{R"tag(printf("not a call");)tag"};
primal::log::info(primal::log::Category::core, "ready");
'''

        self.assertEqual(check_log_usage.find_direct_output_calls("Engine/Source.cpp", source), [])

    def test_finds_supported_direct_output_apis_with_source_lines(self):
        source = '''printf("one");
std::cout << value;
::OutputDebugStringA(value);
std::println("four");
'''

        self.assertEqual(
            check_log_usage.find_direct_output_calls("Engine/Source.cpp", source),
            [
                (1, "printf/fprintf"),
                (2, "std::cout/cerr/clog"),
                (3, "OutputDebugString"),
                (4, "std::print/println"),
            ],
        )

    def test_allows_the_logger_low_level_output_implementation(self):
        source = "std::fprintf(stderr, \"logger output\");\n::OutputDebugStringA(text);\n"

        self.assertEqual(check_log_usage.find_direct_output_calls("Engine/Core/Log.cpp", source), [])

    def test_clean_project_returns_success_and_direct_output_fails(self):
        self.write("Engine/Good.cpp", 'primal::log::info(category, "ready");\n')
        clean = self.run_checker(self.repo_root)
        self.assertEqual(clean.returncode, 0)
        self.assertEqual(clean.stdout, "1 files, 0 direct output call(s)\n")
        self.assertEqual(clean.stderr, "")

        self.write("Engine/Bad.cpp", "std::cerr << \"no\";\n")
        failing = self.run_checker(self.repo_root)
        self.assertEqual(failing.returncode, 1)
        self.assertEqual(
            failing.stdout,
            "Engine/Bad.cpp:1: direct output via std::cout/cerr/clog; use primal::log\n"
            "2 files, 1 direct output call(s)\n",
        )


if __name__ == "__main__":
    unittest.main()