"""Check clang-format on the C++ lines changed between a Git revision and HEAD.

Only added or modified lines are checked, so untouched legacy formatting does not fail the job.
"""

import argparse
import bisect
import os
from pathlib import Path
import re
import subprocess
from xml.etree import ElementTree


CPP_SUFFIXES = {".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp", ".ixx"}
HUNK = re.compile(rb"^@@ -\S+ \+(\d+)(?:,(\d+))? @@")


def unquote(name):
    """Decode a path from a diff header; Git still C-quotes names with quotes, backslashes or control characters."""
    if not name.startswith(b'"'):
        return os.fsdecode(name)
    escapes = {b"a": 7, b"b": 8, b"t": 9, b"n": 10, b"v": 11, b"f": 12, b"r": 13, b'"': 34, b"\\": 92}
    out, i, body = bytearray(), 0, name[1:-1]
    while i < len(body):
        if body[i:i + 1] != b"\\":
            out += body[i:i + 1]
            i += 1
        elif body[i + 1:i + 2] in escapes:
            out.append(escapes[body[i + 1:i + 2]])
            i += 2
        else:
            out.append(int(body[i + 1:i + 4], 8))
            i += 4
    return os.fsdecode(bytes(out))


def changed_cpp_lines(base, head="HEAD", cwd=None):
    """Map each changed C++ path to the (first, last) line ranges added or modified in head."""
    diff = subprocess.check_output(
        ["git", "-c", "core.quotePath=false", "diff", "-U0", "--no-color", "--no-ext-diff", "--diff-filter=ACMRT",
         base, head, "--"],
        cwd=cwd,
    )
    ranges = {}
    path = None
    for line in diff.splitlines():
        if line.startswith(b"+++ "):
            # Git ends the name with a tab when it contains a space.
            path = unquote(line[4:].rstrip(b"\t"))
            path = path[2:] if path.startswith("b/") else None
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


def violations(source, ranges, replacements_xml):
    """Return the 1-based lines of replacements that lie wholly inside the changed ranges.

    A replacement that reaches into an unchanged line (such as the indentation before a legacy line)
    belongs to that line and is not counted.
    """
    changed = {line for first, last in ranges for line in range(first, last + 1)}
    starts = [0]
    for index, byte in enumerate(source):
        if byte == ord("\n"):
            starts.append(index + 1)
    found = []
    for item in ElementTree.fromstring(replacements_xml).iter("replacement"):
        offset = int(item.get("offset"))
        first = bisect.bisect_right(starts, offset)
        last = bisect.bisect_right(starts, offset + int(item.get("length")))
        if all(line in changed for line in range(first, last + 1)):
            found.append(first)
    return found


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
        # The committed blob, not the checkout: core.autocrlf would add CR that .clang-format rejects.
        source = subprocess.check_output(["git", "show", f"HEAD:{path}"])
        xml = subprocess.check_output(
            [args.clang_format, "--style=file", f"--assume-filename=./{path}", "--output-replacements-xml", *lines],
            input=source,
        )
        bad = violations(source, ranges, xml)
        if bad:
            print(f"{path}: not clang-formatted at lines {', '.join(map(str, sorted(set(bad))))}")
            failed += 1
    if failed:
        print(f"clang-format failed on changed lines in {failed} of {len(changed)} files")
    return int(failed > 0)


if __name__ == "__main__":
    raise SystemExit(main())
