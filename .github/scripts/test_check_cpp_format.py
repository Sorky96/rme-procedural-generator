import subprocess
import tempfile
import unittest
from pathlib import Path

from check_cpp_format import changed_cpp_files


class ChangedCppFilesTest(unittest.TestCase):
    def test_selects_new_modified_and_renamed_cpp_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory)

            def git(*args):
                return subprocess.check_output(["git", *args], cwd=repo)

            git("init", "--quiet")
            git("config", "user.name", "Format check test")
            git("config", "user.email", "format-check@example.invalid")
            for name in ("rename.cpp", "delete.cpp", "keep.cpp", "edit.hpp"):
                (repo / name).write_text(name, encoding="utf-8")
            git("add", ".")
            git("commit", "--quiet", "-m", "Base")

            (repo / "edit.hpp").write_text("modified", encoding="utf-8")
            (repo / "delete.cpp").unlink()
            (repo / "rename.cpp").rename(repo / "renamed header.HPP")
            (repo / "new source.cpp").write_text("new C++", encoding="utf-8")
            (repo / "notes.txt").write_text("new text", encoding="utf-8")
            git("add", "-A")
            git("commit", "--quiet", "-m", "Changes")

            self.assertCountEqual(
                changed_cpp_files("HEAD^", cwd=repo),
                ["edit.hpp", "new source.cpp", "renamed header.HPP"],
            )
            self.assertEqual(changed_cpp_files("HEAD", cwd=repo), [])


if __name__ == "__main__":
    unittest.main()
