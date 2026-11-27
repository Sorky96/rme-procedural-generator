"""Check clang-format on the C++ lines changed between a Git revision and HEAD.

Only added or modified lines are checked, so untouched legacy formatting does not fail the job.
"""

import argparse
import os
from pathlib import Path
import re
import subprocess


CPP_SUFFIXES = {".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp", ".ixx"}
HUNK = re.compile(rb"^@@ -\S+ \+(\d+)(?:,(\d+))? @@")


def changed_cpp_lines(base, head="HEAD", cwd=None):
    """Map each changed C++ path to the (first, last) line ranges added or modified in head."""
    diff = subprocess.check_output(
        ["git", "diff", "-U0", "--no-color", "--no-ext-diff", "--diff-filter=ACMRT", base, head, "--"],
        cwd=cwd,
    )
    ranges = {}
    path = None
    for line in diff.splitlines():
        if line.startswith(b"+++ "):
            # Git ends the name with a tab when it contains a space.
            name = os.fsdecode(line[4:].rstrip(b"\t"))
            path = name[2:] if name.startswith("b/") else None
            if path is not None and Path(path).suffix.lower() not in CPP_SUFFIXES:
                path = None
            continue
        match = HUNK.match(line)
        if path is None or not match:
            continue
        count = 1 if match.group(2) is None else int(match.group(2))
        if count:
            first = int(match.group(1))
            ranges.setdefault(path, []).append((first, first + count - 1))
    return ranges


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", help="Base commit or tree to compare with HEAD")
    parser.add_argument("--clang-format", default="clang-format", help="Path to clang-format")
    args = parser.parse_args()

    changed = changed_cpp_lines(args.base)
    print(f"Checking changed lines in {len(changed)} C++ files", flush=True)
    failed = 0
    for path, ranges in changed.items():
        lines = [f"--lines={first}:{last}" for first, last in ranges]
        result = subprocess.run(
            [args.clang_format, "--style=file", "--dry-run", "--Werror", *lines, f"./{path}"],
            check=False,
        )
        failed += result.returncode != 0
    if failed:
        print(f"clang-format failed on changed lines in {failed} of {len(changed)} files")
    return int(failed > 0)


if __name__ == "__main__":
    raise SystemExit(main())
