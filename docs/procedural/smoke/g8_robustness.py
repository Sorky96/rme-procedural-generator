"""Run the G8 GUI robustness scenarios (R1, R3, R4, R5, R9, R11 in G8_METRICS.md).

Each scenario runs in a fresh private RME process built from tests/test_procedural_robustness_gui.cpp.
Build first with build_ninja.bat. Inputs default to the newest complete G5 suite fixture, like g8_benchmark.py.
Exit code 0 when every scenario printed its PASS markers and DONE.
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
from g8_benchmark import BUILD, REPO, SMOKE, default_profile, input_path, prepare_profile

EXPECTED = {
    "R1": ("R1_CANCEL_STAGES_PASS",),
    "R3": ("R3_CLOSE_PASS", "R3_TAB_SWITCH_PASS"),
    "R4": ("R4_CANCEL_CYCLES_PASS",),
    "R5": ("R5_AREA_LIMIT_PASS",),
    "R9": ("R9_APPLY_REFUSED_PASS", "R9_RETRY_ONE_UNDO_PASS", "I77_FAILED_PLACE_MANUAL_UNDO_PASS"),
    "R11": ("R11_ASSET_RELOAD_PASS", "R11_STALE_PASS"),
    "I77-progress": ("I77_PREVIEW_PROGRESS_PASS",),
    "I77-place": ("I77_AID_PREVIEW_PLACE_UNDO_REDO_PASS", "I77_PLACE_CANCEL_CLOSE_DEFERRED_PASS"),
    "I77-stale-history": ("I77_UNDO_REDO_STALE_PASS",),
    "I77-ordering": ("I77_CANCELLED_PREVIEW_ORDER_PASS",),
}


def run_scenario(output, name):
    run = output / name
    run.mkdir()
    shutil.copy2(output / "config-template.toml", run / "config.toml")
    (run / ".g8-robustness-probe").touch()
    (run / "robustness-case.txt").write_text(name + "\n", encoding="ascii")
    env = dict(os.environ, PATH=str(BUILD) + os.pathsep + os.environ.get("PATH", ""))
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 1
    with (run / "stdout.log").open("wb") as out, (run / "stderr.log").open("wb") as err:
        try:
            code = subprocess.run([str(output / "rme.exe")], cwd=run, env=env, startupinfo=startup,
                                  stdout=out, stderr=err, timeout=900).returncode
        except subprocess.TimeoutExpired:
            code = "timeout"
    report = run / "robustness-probe.tsv"
    lines = report.read_text(encoding="utf-8", errors="replace").splitlines() if report.is_file() else []
    markers = {line.split("\t", 1)[0] for line in lines}
    passed = code == 0 and "DONE" in markers and "FAILED" not in markers and all(m in markers for m in EXPECTED[name])
    print(f"{name} {'PASS' if passed else 'FAIL'} exit={code}", flush=True)
    for line in lines:
        print("  " + line, flush=True)
    return passed


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--profile-data", type=Path)
    parser.add_argument("--config", type=Path)
    parser.add_argument("--local-data", type=Path)
    parser.add_argument("--output", type=Path, default=REPO / "local-data/procedural-smoke"
                        / datetime.now().strftime("g8-robustness-%Y%m%d-%H%M%S"))
    parser.add_argument("--only", nargs="+", choices=tuple(EXPECTED), default=tuple(EXPECTED))
    args = parser.parse_args()
    output = args.output.resolve()
    if not any(output != root and output.is_relative_to(root) for root in (REPO / "local-data", REPO / "scratchpad")):
        parser.error("Use a new output directory under local-data or scratchpad")
    if not (BUILD / "rme.exe").is_file():
        parser.error("Run build_ninja.bat first")
    local_data = (args.local_data or main_checkout_local_data(REPO)).resolve()
    profile, config = default_profile(local_data)
    if args.profile_data:
        profile = input_path(args.profile_data, local_data)
    if args.config:
        config = input_path(args.config, local_data)
    if profile is None or config is None:
        parser.error("No complete private G5 suite fixture. Provide --profile-data and --config.")
    output.mkdir(parents=True)
    prepare_profile(output, profile, config, None)
    subprocess.run([sys.executable, str(SMOKE / "g1_build_input_probe.py"), str(output), "--application-entry",
                    "--source", str(REPO / "tests/test_procedural_robustness_gui.cpp")], cwd=REPO, check=True)
    (output / "snapshot_probe.exe").rename(output / "rme.exe")
    shutil.copytree(BUILD / "assets", output / "assets")
    results = [run_scenario(output, name) for name in args.only]
    print("G8_ROBUSTNESS_PASS" if all(results) else "G8_ROBUSTNESS_FAIL")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
