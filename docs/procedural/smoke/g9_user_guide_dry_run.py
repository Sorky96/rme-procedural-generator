"""Run the G9 user guide in a private Windows editor process and capture its dialogs.

The run uses a probe executable linked from the same sources as rme.exe, which drives the guide's
menus and dialogs in process; with --package it runs from the extracted ZIP layout, but it never
starts the untouched CI rme.exe. The CI ZIP walkthrough is confirmed by hand (gate criterion D2).
"""

import argparse
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

SMOKE = Path(__file__).resolve().parent
REPO = SMOKE.parents[2]
BUILD = REPO / "build-ninja"
sys.dont_write_bytecode = True
sys.path.insert(0, str(SMOKE))

from g1_probe_process import build_probe, read_report, wait_for_probe

SCREENSHOTS = {
    "client-version.png", "import-map.png", "learn-from-open-map.png", "generate-area.png",
    "go-to-position.png", "welcome.png", "import-success.png",
    "welcome-load.png",
}
PASS = "G9_USER_GUIDE_GUI_PASS"


def prepare_runtime(run, client, package):
    data = run / "data"
    if package:
        with zipfile.ZipFile(package) as archive:
            archive.extractall(run)
        with (run / "rme.exe").open("rb") as packaged, (BUILD / "rme.exe").open("rb") as built:
            if hashlib.file_digest(packaged, "sha256").digest() != hashlib.file_digest(built, "sha256").digest():
                raise SystemExit("Package must contain the same rme.exe as the probe build.")
    else:
        shutil.copytree(BUILD / "data", data)
        shutil.copytree(BUILD / "assets", run / "assets")
        for folder in ("brushes", "extensions"):
            shutil.copytree(REPO / folder, run / folder)
    (run / "client").mkdir()
    for filename in ("Tibia.dat", "Tibia.spr"):
        shutil.copy2(client / filename, run / "client")
    (run / "config.toml").write_text(
        "[editor]\nonly_one_instance = false\n"
        "[general]\ngoto_website_on_boot = false\nuse_updater = false\n"
        "[version]\nindirectory_installation = 1\nuse_custom_data_directory = 1\n"
        f"data_directory = {json.dumps(data.as_posix() + '/')}\n"
        "[window]\nwelcome_dialog = true\n"
        "[graphics]\nscreenshot_directory = 'screenshots'\n",
        encoding="utf-8",
    )
    (run / ".g9-user-guide-probe").touch()


def run_editor(exe, run, env, phase, marker):
    with (run / f"{phase}.stdout.log").open("wb") as out, (run / f"{phase}.stderr.log").open("wb") as err:
        with subprocess.Popen([exe], cwd=run, env=env, stdout=out, stderr=err) as process:
            try:
                code = wait_for_probe(process, 180, run)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
    report = read_report(run / "user-guide.tsv", code)
    if code or report.splitlines()[-1:] != [marker]:
        print(report, end="", flush=True)
        raise SystemExit(f"User guide probe {phase} failed with exit {code}. See {run}.")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", required=True, type=Path, help="matching 1098-BlackTek DAT/SPR directory")
    parser.add_argument("--package", type=Path, help="optional CI-format ZIP from this build")
    args = parser.parse_args()
    client = args.client.resolve()
    if not (BUILD / "rme.exe").is_file():
        parser.error("build the Release rme target in build-ninja first")
    if not all((client / name).is_file() for name in ("Tibia.dat", "Tibia.spr")):
        parser.error("--client must contain Tibia.dat and Tibia.spr")
    output = REPO / "local-data/procedural-smoke" / datetime.now().strftime("g9-user-guide-%Y%m%d-%H%M%S-%f")
    output.mkdir(parents=True)
    print(f"Output directory: {output}", flush=True)
    build_probe(
        [sys.executable, "-I", str(SMOKE / "g1_build_input_probe.py"), str(output),
         "--application-entry", "--source", str(REPO / "tests/test_procedural_user_guide_gui.cpp")],
        REPO, output,
    )
    run = output / "run"
    run.mkdir()
    prepare_runtime(run, client, args.package)
    exe = shutil.copy2(output / "snapshot_probe.exe", run / "rme.exe")
    env = None if args.package else dict(os.environ, PATH=str(BUILD) + os.pathsep + os.environ.get("PATH", ""))
    run_editor(exe, run, env, "save", "G9_USER_GUIDE_GUI_SAVED")
    (run / ".g9-user-guide-reopen").touch()
    report = run_editor(exe, run, env, "reopen", PASS)
    print(report, end="", flush=True)
    images = list((run / "screenshots").glob("*.png"))
    optional_images = {
        "CLIENT_WARNINGS": "client-load-warnings.png",
        "DECLINED_CREATURE_IMPORT": "missing-creatures.png",
    }
    expected = SCREENSHOTS | {optional_images[step] for step in report.splitlines() if step in optional_images}
    if {image.name for image in images} != expected or sum(image.stat().st_size for image in images) > 3_000_000:
        raise SystemExit("Expected each guide screenshot and at most 3 MB total.")
    print("G9_USER_GUIDE_DRY_RUN_PASS")


if __name__ == "__main__":
    main()
