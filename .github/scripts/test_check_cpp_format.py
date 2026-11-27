import subprocess
import tempfile
import unittest
from pathlib import Path

from check_cpp_format import changed_cpp_lines


class ChangedCppFilesTest(unittest.TestCase):
    def test_selects_added_and_modified_cpp_lines(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory)

            def git(*args):
                return subprocess.check_output(["git", *args], cwd=repo)

            git("init", "--quiet")
            git("config", "user.name", "Format check test")
            git("config", "user.email", "format-check@example.invalid")
            for name in ("rename.cpp", "delete.cpp", "keep.cpp", "edit.hpp"):
                (repo / name).write_text("a\nb\nc\n", encoding="utf-8")
            git("add", ".")
            git("commit", "--quiet", "-m", "Base")

            (repo / "edit.hpp").write_text("a\nB\nc\nd\n", encoding="utf-8")
            (repo / "delete.cpp").unlink()
            (repo / "rename.cpp").rename(repo / "renamed header.HPP")
            (repo / "new source.cpp").write_text("x\ny\n", encoding="utf-8")
            (repo / "notes.txt").write_text("new text", encoding="utf-8")
            git("add", "-A")
            git("commit", "--quiet", "-m", "Changes")

            self.assertEqual(
                changed_cpp_lines("HEAD^", cwd=repo),
                {"edit.hpp": [(2, 2), (4, 4)], "new source.cpp": [(1, 2)]},
            )
            self.assertEqual(changed_cpp_lines("HEAD", cwd=repo), {})


if __name__ == "__main__":
    unittest.main()
