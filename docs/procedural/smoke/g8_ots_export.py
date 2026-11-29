"""Generate a 500x500 several-floor area on a copy of a server map, save it and reload it (G8 S2).

The probe (tests/test_procedural_ots_export.cpp) runs in a fresh private RME process. It finds a free 500x500 area,
generates and places it with seed 1729, saves `generated.otbm`, reopens the saved file and compares the area tile by
tile. It writes per-floor counts (`FLOOR z tiles ground items`) and one ground position per floor (`VISIT x y z`).
The server map is only read: it and its house/spawn/zone files are copied into a new output directory.
Build first with build_ninja.bat. Exit code 0 when the probe printed ROUNDTRIP_PASS and DONE.
"""

import argparse
from datetime import datetime
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from g5_local_data import main_checkout_local_data
from g8_benchmark import BUILD, REPO, SMOKE, default_profile, prepare_profile


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("map", type=Path, help="Server map (.otbm); only read")
    parser.add_argument("--output", type=Path, default=REPO / "local-data/procedural-smoke"
                        / datetime.now().strftime("g8-ots-export-%Y%m%d-%H%M%S"))
    args = parser.parse_args()
    output = args.output.resolve()
    if not any(output != root and output.is_relative_to(root) for root in (REPO / "local-data", REPO / "scratchpad")):
        parser.error("Use a new output directory under local-data or scratchpad")
    if not (BUILD / "rme.exe").is_file():
        parser.error("Run build_ninja.bat first")
    source = args.map.resolve()
    if source.suffix.lower() != ".otbm" or not source.is_file():
        parser.error("The map must be an existing .otbm file")
    profile, config = default_profile(main_checkout_local_data(REPO).resolve())
    if profile is None or config is None:
        parser.error("No complete private G5 suite fixture")
    output.mkdir(parents=True)
    prepare_profile(output, profile, config, None)
    subprocess.run([sys.executable, str(SMOKE / "g1_build_input_probe.py"), str(output), "--application-entry",
                    "--source", str(REPO / "tests/test_procedural_ots_export.cpp")], cwd=REPO, check=True)
    (output / "snapshot_probe.exe").rename(output / "rme.exe")
    shutil.copytree(BUILD / "assets", output / "assets")

    run = output / "run"
    run.mkdir()
    shutil.copy2(output / "config-template.toml", run / "config.toml")
    (run / ".g8-ots-export").touch()
    shutil.copy2(source, run / "source.otbm")
    # House, spawn and zone files by the server's naming convention. RME takes their names from the map header, so the
    # renamed copy still finds them. Files only: a directory with the same prefix could hold the output directory.
    for companion in source.parent.glob(source.stem + "-*.xml"):
        if companion.is_file():
            shutil.copy2(companion, run / companion.name)
    env = dict(os.environ, PATH=str(BUILD) + os.pathsep + os.environ.get("PATH", ""))
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 1
    with (run / "stdout.log").open("wb") as out, (run / "stderr.log").open("wb") as err:
        try:
            code = subprocess.run([str(output / "rme.exe")], cwd=run, env=env, startupinfo=startup,
                                  stdout=out, stderr=err, timeout=1800).returncode
        except subprocess.TimeoutExpired:
            code = "timeout"
    report = run / "ots-export.tsv"
    lines = report.read_text(encoding="utf-8", errors="replace").splitlines() if report.is_file() else []
    for line in lines:
        print("  " + line, flush=True)
    markers = {line.split("\t", 1)[0] for line in lines}
    passed = code == 0 and {"ROUNDTRIP_PASS", "DONE"} <= markers and "FAILED" not in markers
    print(f"G8_OTS_EXPORT_{'PASS' if passed else 'FAIL'} exit={code} map={run / 'generated.otbm'}")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
