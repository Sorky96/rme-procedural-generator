"""Run the G8 BlackTek IOMap probe against a private copy of an OTBM."""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


def complete_report(output, z_min, z_max):
    lines = output.splitlines()
    if lines.count(b"LOAD_OK") != 1 or any(line.startswith(b"LOAD_FAIL ") for line in lines):
        return False
    report = lines[lines.index(b"LOAD_OK") + 1:]
    floors = range(z_min, z_max + 1)
    return (
        len(report) == len(floors) + 1
        and report[-1] == b"DONE"
        and all(
            re.fullmatch(rb"FLOOR\t%d\t[0-9]+\t[0-9]+\t[0-9]+" % z, line)
            for z, line in zip(floors, report)
        )
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--checkout", required=True, type=Path, help="Main RME checkout for run artifacts")
    parser.add_argument("--expect", required=True, type=Path,
                        help="ots-export.tsv from g8_ots_export.py; its ORIGIN and FLOOR lines must match")
    for name in ("probe", "vcpkg_bin", "dat", "map"):
        parser.add_argument(name, type=Path)
    for name in ("x", "y", "width", "height", "z_min", "z_max"):
        parser.add_argument(name, type=int)
    args = parser.parse_args()
    if not 0 <= args.z_min <= args.z_max < 16:
        parser.error("expected 0 <= z_min <= z_max < 16")
    expected = [line.split("\t") for line in args.expect.read_text(encoding="utf-8").splitlines()]
    origin = next((line[1:] for line in expected if line[0] == "ORIGIN"), None)
    if origin != [str(v) for v in (args.x, args.y, args.width, args.height)]:
        parser.error(f"region differs from the RME report ORIGIN {origin}")
    floors = {int(line[1]): line[2:] for line in expected if line[0] == "FLOOR"}

    try:
        checkout = args.checkout.resolve(strict=True)
        if not (checkout / ".git").is_dir():
            parser.error("--checkout must point to the main RME checkout")
        scratch = (checkout / "local-data" / "procedural-smoke").resolve()
        if not scratch.is_relative_to(checkout):
            parser.error("run output directory must be inside the checkout")
        vcpkg_bin = args.vcpkg_bin.resolve(strict=True)
        if not vcpkg_bin.is_dir():
            parser.error("vcpkg_bin must be a directory")
        probe = args.probe.resolve(strict=True)
        dat = args.dat.resolve(strict=True)
        source_map = args.map.resolve(strict=True)

        scratch.mkdir(parents=True, exist_ok=True)
        output = Path(tempfile.mkdtemp(prefix="g8-blacktek-region-", dir=scratch))
        print(f"Run directory: {output}", file=sys.stderr)
        map_copy = output / "input.otbm"
        shutil.copyfile(source_map, map_copy)
        (output / ".g8-ots-probe").touch()
        (output / "config").mkdir()  # BlackTek can generate private object-pool defaults here.
        env = os.environ.copy()
        env["PATH"] = str(vcpkg_bin) + os.pathsep + env.get("PATH", "")
        region = (args.x, args.y, args.width, args.height, args.z_min, args.z_max)
        with (output / "stdout.log").open("wb") as stdout, (output / "stderr.log").open("wb") as stderr:
            result = subprocess.run(
                [str(probe), str(dat), map_copy.name, *map(str, region)],
                cwd=output,
                env=env,
                stdout=stdout,
                stderr=stderr,
                check=False,
                timeout=1700,
            )
        report = (output / "stdout.log").read_bytes()
        sys.stdout.buffer.write(report)
        if result.returncode or not complete_report(report, args.z_min, args.z_max):
            print(f"Incomplete probe report (process exit {result.returncode}).", file=sys.stderr)
            return 1
        if (output / "stderr.log").stat().st_size:
            print("The loader wrote diagnostics to stderr.log.", file=sys.stderr)
            return 1
        mismatches = []
        for line in report.decode().splitlines():
            fields = line.split("\t")
            if fields[0] == "FLOOR":
                z = int(fields[1])
                if fields[2:] != floors.get(z, ["0", "0", "0"]):
                    mismatches.append(f"floor {z}: BlackTek {fields[2:]}, RME {floors.get(z)}")
        if mismatches or not set(floors) <= set(range(args.z_min, args.z_max + 1)):
            print("Counts differ from RME: " + "; ".join(mismatches or ["RME floors outside z range"]), file=sys.stderr)
            return 1
        print("G8_BLACKTEK_MATCH")
        return 0
    except (OSError, subprocess.TimeoutExpired) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
