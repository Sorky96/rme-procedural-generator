"""Run the G9 final test (E1-E4) and print G9_FINAL_E1_E4_PASS.

E1-E3 run in one private RME probe process (tests/test_procedural_final_gui.cpp): a 1000x1000 multi-floor area from
the shipped sample profile and multi-floor preset, in a new map and in the middle of a copy of an existing map, with
three candidates, Place, Undo/Redo, save and reopen, the non-destruction compare and an independent walker. E4 loads
each saved map with BlackTek's own IOMap::loadMap (g8_blacktek_region.py) and compares the per-floor counts. The
existing map, the client files and the server binaries are only read. E5 (unseen maps) is not part of this script.
Build first with build_ninja.bat.
"""

import argparse
from datetime import datetime
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from g5_local_data import main_checkout_local_data
from g8_benchmark import BUILD, REPO, SMOKE, default_profile, prepare_profile

BLACKTEK_FLOORS = (0, 15)


def run_probe(output):
    run = output / "run"
    run.mkdir()
    shutil.copy2(output / "config-template.toml", run / "config.toml")
    (run / ".g9-final").touch()
    shutil.copytree(REPO / "data/procedural/samples", run / "samples")
    env = dict(os.environ, PATH=str(BUILD) + os.pathsep + os.environ.get("PATH", ""))
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 1
    return run, env, startup


def blacktek(args, run, case, lines):
    """E4: per-floor counts of the saved map read by BlackTek's loader must equal the RME counts."""
    expect = run / f"{case}-expect.tsv"
    expect.write_text("".join("\t".join(line) + "\n" for line in lines), encoding="utf-8")
    origin = next(line[1:] for line in lines if line[0] == "ORIGIN")
    # The loader wrapper keeps its output in the main checkout (a linked worktree has no .git directory).
    checkout = main_checkout_local_data(REPO).resolve().parent
    try:
        result = subprocess.run(
            [sys.executable, "-I", str(SMOKE / "g8_blacktek_region.py"), "--checkout", str(checkout), "--expect", str(expect),
             str(args.blacktek_probe), str(args.vcpkg_bin), str(args.dat), str(run / f"{case}-generated.otbm"),
             *origin, *map(str, BLACKTEK_FLOORS)],
            cwd=REPO, capture_output=True, text=True, timeout=1800)
    except subprocess.TimeoutExpired:
        print(f"BlackTek loader timed out for {case}", flush=True)
        return False
    print(result.stdout, end="", flush=True)
    print(result.stderr, end="", file=sys.stderr, flush=True)
    return result.returncode == 0 and "G8_BLACKTEK_MATCH" in result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("existing", type=Path, help="Existing map (.otbm) of at least 1000x1000; only read")
    parser.add_argument("--blacktek-probe", type=Path, help="g8_blacktek_region_probe executable (E4)")
    parser.add_argument("--vcpkg-bin", type=Path, help="BlackTek vcpkg bin directory (E4)")
    parser.add_argument("--dat", type=Path, help="1098-BlackTek Tibia.dat (E4)")
    parser.add_argument("--output", type=Path, default=REPO / "local-data/procedural-smoke"
                        / datetime.now().strftime("g9-final-%Y%m%d-%H%M%S"))
    args = parser.parse_args()
    for name in ("blacktek_probe", "vcpkg_bin", "dat"):
        if getattr(args, name):
            setattr(args, name, getattr(args, name).resolve())
    output = args.output.resolve()
    if not any(output != root and output.is_relative_to(root) for root in (REPO / "local-data", REPO / "scratchpad")):
        parser.error("Use a new output directory under local-data or scratchpad")
    e4 = (args.blacktek_probe, args.vcpkg_bin, args.dat)
    if any(e4) and not all(e4):
        parser.error("E4 needs --blacktek-probe, --vcpkg-bin and --dat together")
    if not (BUILD / "rme.exe").is_file():
        parser.error("Run build_ninja.bat first")
    existing = args.existing.resolve()
    if existing.suffix.lower() != ".otbm" or not existing.is_file():
        parser.error("The existing map must be an .otbm file")
    profile, config = default_profile(main_checkout_local_data(REPO).resolve())
    if profile is None or config is None:
        parser.error("No complete private G5 suite fixture")
    output.mkdir(parents=True)
    prepare_profile(output, profile, config, None)
    subprocess.run([sys.executable, "-I", str(SMOKE / "g1_build_input_probe.py"), str(output), "--application-entry",
                    "--source", str(REPO / "tests/test_procedural_final_gui.cpp")], cwd=REPO, check=True)
    (output / "snapshot_probe.exe").rename(output / "rme.exe")
    shutil.copytree(BUILD / "assets", output / "assets")

    run, env, startup = run_probe(output)
    shutil.copy2(existing, run / "existing.otbm")
    # House, spawn and zone files: RME takes their names from the map header, else from the map's naming convention.
    named = {name.decode() for name in re.findall(rb"[\w.-]+\.xml", existing.read_bytes()[:4096])}
    staged = []
    for companion in [existing.parent / name for name in sorted(named)] + sorted(existing.parent.glob(existing.stem + "-*.xml")):
        if companion.is_file() and companion.name not in staged:
            shutil.copy2(companion, run / companion.name)
            staged.append(companion.name)
    missing = sorted(named - set(staged))
    print(f"Companions staged: {staged or 'none'}; named in the header but absent: {missing or 'none'}", flush=True)
    with (run / "stdout.log").open("wb") as out, (run / "stderr.log").open("wb") as err:
        try:
            code = subprocess.run([str(output / "rme.exe")], cwd=run, env=env, startupinfo=startup,
                                  stdout=out, stderr=err, timeout=7200).returncode
        except subprocess.TimeoutExpired:
            code = "timeout"
    report = run / "final.tsv"
    lines = report.read_text(encoding="utf-8", errors="replace").splitlines() if report.is_file() else []
    for line in lines:
        print("  " + line, flush=True)
    rows = [line.split("\t") for line in lines]
    markers = [row[0] for row in rows]
    passed = code == 0 and "DONE" in markers and "FAILED" not in markers and markers.count("CASE_PASS") == 2
    for marker in ("E1_UNDO_REDO_PASS", "E1_ROUNDTRIP_PASS", "E2_NON_DESTRUCTION_PASS", "E3_WALK_PASS"):
        passed = passed and markers.count(marker) == 2

    e4_passed = None
    if passed and all(e4):
        e4_passed = True
        cases = [i for i, row in enumerate(rows) if row[0] == "CASE"] + [len(rows)]
        for start, end in zip(cases, cases[1:]):
            case = rows[start][1]
            block = [row for row in rows[start:end] if row[0] in ("ORIGIN", "FLOOR")]
            matched = blacktek(args, run, case, block)
            print(f"E4_{'PASS' if matched else 'FAIL'}\t{case}", flush=True)
            e4_passed = e4_passed and matched
    elif not all(e4):
        print("E4 skipped (--blacktek-probe, --vcpkg-bin and --dat were omitted)", flush=True)

    print(f"E1_E3_{'PASS' if passed else 'FAIL'} exit={code} run={run}")
    if passed and e4_passed:
        # G9_FINAL_PASS is reserved for E6, which also needs E5 (unseen maps).
        print("G9_FINAL_E1_E4_PASS")
        return 0
    return 1


if __name__ == "__main__":
    sys.exit(main())
