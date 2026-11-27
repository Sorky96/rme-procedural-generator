"""Check the C++ paths changed between two Git revisions."""

import argparse
import os
from pathlib import Path
import subprocess


CPP_SUFFIXES = {".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp", ".ixx"}


def changed_cpp_files(base, head="HEAD", cwd=None):
    names = subprocess.check_output(
        ["git", "diff", "--name-only", "-z", "--diff-filter=ACMRT", base, head, "--"],
        cwd=cwd,
    )
    paths = map(os.fsdecode, names.split(b"\0"))
    return [path for path in paths if Path(path).suffix.lower() in CPP_SUFFIXES]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", help="Base commit or tree to compare with HEAD")
    parser.add_argument("--clang-format", default="clang-format", help="Path to clang-format")
    args = parser.parse_args()

    paths = changed_cpp_files(args.base)
    print(f"Checking {len(paths)} changed C++ files", flush=True)
    failed = 0
    for path in paths:
        result = subprocess.run(
            [args.clang_format, "--style=file", "--dry-run", "--Werror", "--ferror-limit=1", f"./{path}"],
            check=False,
        )
        failed += result.returncode != 0
    if failed:
        print(f"clang-format failed on {failed} of {len(paths)} files")
    return int(failed > 0)


if __name__ == "__main__":
    raise SystemExit(main())
