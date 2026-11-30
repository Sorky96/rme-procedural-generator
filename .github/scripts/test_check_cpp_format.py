import subprocess
import tempfile
import unittest
from pathlib import Path

from check_cpp_format import changed_cpp_lines, unquote, violations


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
            (repo / "caf\u00e9.cpp").write_text("z\n", encoding="utf-8")
            (repo / "notes.txt").write_text("new text", encoding="utf-8")
            git("add", "-A")
            git("commit", "--quiet", "-m", "Changes")

            self.assertEqual(
                changed_cpp_lines("HEAD^", cwd=repo),
                {"edit.hpp": [(2, 2), (4, 4)], "new source.cpp": [(1, 2)], "caf\u00e9.cpp": [(1, 1)]},
            )
            self.assertEqual(changed_cpp_lines("HEAD", cwd=repo), {})


class ViolationsTest(unittest.TestCase):
    SOURCE = b"int a;\nint  b;\n\tint c;\n"
    XML = (
        b"<replacements>"
        b"<replacement offset='10' length='2'> </replacement>"
        b"<replacement offset='14' length='2'>\n  </replacement>"
        b"</replacements>"
    )

    def test_counts_replacements_inside_changed_lines(self):
        self.assertEqual(violations(self.SOURCE, [(2, 2)], self.XML), [2])

    def test_ignores_whitespace_reaching_into_an_unchanged_line(self):
        self.assertEqual(violations(self.SOURCE, [(1, 1)], self.XML), [])
        self.assertEqual(violations(self.SOURCE, [(2, 3)], self.XML), [2, 2])


class UnquoteTest(unittest.TestCase):
    def test_decodes_git_c_quoted_paths(self):
        self.assertEqual(unquote(b'"b/a\\"b\\\\c\\303\\251.cpp"'), 'b/a"b\\c\u00e9.cpp')
        self.assertEqual(unquote(b"b/plain.cpp"), "b/plain.cpp")


if __name__ == "__main__":
    unittest.main()
