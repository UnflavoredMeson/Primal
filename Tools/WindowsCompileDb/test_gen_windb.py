import json
import tempfile
import unittest
from pathlib import Path

import gen_windb


REPO = Path(__file__).resolve().parents[2]


class WindowsCompileDatabaseTests(unittest.TestCase):
    def test_generates_all_project_configuration_databases(self):
        with tempfile.TemporaryDirectory(dir=REPO / "build") as temporary_directory:
            temporary_root = Path(temporary_directory)
            xwin = temporary_root / "xwin"
            output = temporary_root / "compile-db"
            (xwin / "sysroot").mkdir(parents=True)

            result = gen_windb.main(["gen_windb.py", str(REPO), str(xwin), str(output)])

            self.assertEqual(result, 0)
            databases = sorted(output.glob("*/compile_commands.json"))
            self.assertEqual(len(databases), 10)
            database_names = json.loads((output / "databases.json").read_text(encoding="utf-8"))
            self.assertEqual(set(database_names), {database.parent.name for database in databases})
            entries = [(database, json.loads(database.read_text(encoding="utf-8"))) for database in databases]
            self.assertEqual(sum(len(items) for _, items in entries), 136)

            for _, items in entries:
                for item in items:
                    self.assertTrue(Path(item["file"]).is_file())
                    self.assertIn("/std:c++23preview", item["arguments"])
                    self.assertIn("/winsysroot", item["arguments"])
                    self.assertFalse(item["file"].lower().endswith(".c"))

            engine_debug_editor = json.loads(
                (output / "engine-debugeditor" / "compile_commands.json").read_text(encoding="utf-8")
            )[0]["arguments"]
            engine_release = json.loads(
                (output / "engine-release" / "compile_commands.json").read_text(encoding="utf-8")
            )[0]["arguments"]
            self.assertIn("/DUSE_WITH_EDITOR", engine_debug_editor)
            self.assertIn("/D_DEBUG", engine_debug_editor)
            self.assertIn("/DNDEBUG", engine_release)
            self.assertNotIn("/D_DEBUG", engine_release)

            contenttools = json.loads(
                (output / "contenttools-debugeditor" / "compile_commands.json").read_text(encoding="utf-8")
            )[0]["arguments"]
            self.assertIn(f"-I{xwin / 'contenttools-inc'}", contenttools)


if __name__ == "__main__":
    unittest.main()