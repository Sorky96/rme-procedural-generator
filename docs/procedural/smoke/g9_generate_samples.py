"""Generate and recheck the G9 examples in two isolated editor processes."""

import argparse
from datetime import datetime
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from g5_local_data import main_checkout_local_data
from g8_benchmark import BUILD, REPO, SMOKE, prepare_profile

SAMPLES = REPO / "data/procedural/samples"
PRIVATE = REPO / "local-data/procedural-smoke"
FIXTURE = "procedural-smoke/suite-commit-20261118-090105/run"
PROFILES = ("sample-temperate", "sample-snow")
PRESETS = ("temperate", "snow", "desert", "jungle", "swamp", "multi-floor")
MAP_FILES = ("demo.otbm", "demo-house.xml", "demo-spawn.xml")
ARTIFACTS = {
    *(f"{name}.profile" for name in PROFILES),
    *(f"presets/{name}.preset" for name in PRESETS),
    *MAP_FILES,
}
PROVENANCE = "PROVENANCE.md"


def timestamped_output(prefix):
    return PRIVATE / datetime.now().strftime(f"{prefix}-%Y%m%d-%H%M%S-%f")


def run_probe(output, case, args, installed=None, demo=None, *, sources_only=False):
    run = output / case
    run.mkdir()
    default = main_checkout_local_data(REPO) / FIXTURE
    prepare_profile(run, args.profile_data or default / "data", args.config or default / "config.toml", None)
    shutil.copy2(run / "config-template.toml", run / "config.toml")
    (run / ".g9-samples-probe").touch()
    if sources_only:
        (run / ".g9-sources-only").touch()
    styles = run / "data/user/data/procedural/styles"
    if installed is not None:
        styles.mkdir(parents=True)
        for name in PROFILES:
            shutil.copy2(installed / f"{name}.profile", styles)
        shutil.copytree(installed / "presets", styles / "presets")
        (run / ".g9-verify-installed").touch()
    if demo is not None:
        for name in MAP_FILES:
            shutil.copy2(demo / name, run)
        (run / ".g9-check-map").touch()
    env = dict(os.environ, PATH=str(BUILD) + os.pathsep + os.environ.get("PATH", ""))
    with (run / "stdout.log").open("wb") as out, (run / "stderr.log").open("wb") as err:
        code = subprocess.run([str(output / "rme.exe")], cwd=run, env=env, stdout=out, stderr=err,
                              timeout=900).returncode
    report_path = run / "samples-probe.tsv"
    if not report_path.is_file():
        raise ValueError(f"{case} produced no report (exit {code}); see {run}")
    report = report_path.read_text(encoding="utf-8", errors="replace")
    encoding = sys.stdout.encoding or "utf-8"
    print(report.encode(encoding, errors="backslashreplace").decode(encoding), end="", flush=True)
    if code or report.splitlines()[-1:] != ["DONE"]:
        raise ValueError(f"{case} failed (exit {code}); see {run}")
    return run, styles, report


def preview_receipt(report, stage):
    section = report.split(f"\n{stage}\n", 1)[1]
    row = next(line for line in section.splitlines() if line.startswith("seed\t"))
    _, requested, actual, _, fingerprint = row.split("\t")
    return requested, actual, fingerprint


def source_settings(report, name):
    section = report.split(f"\nSOURCE\t{name}\n", 1)[1]
    row = next(line for line in section.splitlines() if line.startswith("SETTINGS\t"))
    return row.split("\t")[1:]


def package(run, styles, report, destination, tool_commit):
    map_files = [run / name for name in MAP_FILES]
    if {path.name for path in run.glob("demo-*.xml")} != set(MAP_FILES[1:]):
        raise ValueError(f"Unexpected set of demo XML companions in {run}")
    demo = preview_receipt(report, "DEMO")
    destination.mkdir()
    for name in PROFILES:
        shutil.copy2(styles / f"{name}.profile", destination)
    (destination / "presets").mkdir()
    for name in PRESETS:
        shutil.copy2(styles / "presets" / f"{name}.preset", destination / "presets")
    for file in map_files:
        target = destination / file.name
        if file.suffix == ".xml":
            # Empty companions can be byte-identical across unrelated maps.
            # Identify these generated documents without changing any XML data.
            target.write_bytes(file.read_bytes() + f"<!-- G9 generated demo {demo[2]} -->\n".encode("ascii"))
        else:
            shutil.copy2(file, target)
    if sum((destination / file.name).stat().st_size for file in map_files) > 5_000_000:
        raise ValueError("Demo and companions exceed 5 MB")

    _, client, otb, dat = report.splitlines()[0].split("\t")
    temperate = preview_receipt(report, "SOURCE\tsample-temperate")
    snow = preview_receipt(report, "SOURCE\tsample-snow")
    temperate_settings = " | ".join(source_settings(report, PROFILES[0]))
    snow_settings = " | ".join(source_settings(report, PROFILES[1]))
    (destination / PROVENANCE).write_text(f"""# G9 sample provenance

All source maps were generated from empty maps in RME Redux. The source maps were used only to
learn these workflow examples. Each user can learn a profile from their own maps.

Tool commit `{tool_commit}`. Client 10.98 (`{client}`).

- `items.otb` SHA-256 `{otb}`
- `Tibia.dat` SHA-256 `{dat}`

| Profile | Source | Requested seed | Validated seed | Area |
|---|---|---:|---:|---|
| `sample-temperate` | Generated Temperate map | {temperate[0]} | {temperate[1]} | 512 × 512 |
| `sample-snow` | Generated Snow map | {snow[0]} | {snow[1]} | 512 × 512 |

Both source maps use Natural surface at (100, 100, 7), one candidate and reachability
repair. The probe tries a fixed list of path, building and access settings at the
requested seed and keeps the first placeable Preview.

| Source | Path length | Building density | Ford length | Rock passes |
|---|---:|---:|---:|---|
| Temperate | {temperate_settings} |
| Snow | {snow_settings} |

Learning reads two 128 × 128 samples starting at (100, 100, 7) and (356, 356, 7),
with permission checked. The Snow samples assign walkable snow
to the primary land class (Grass) in the learning dialog's ground mapping.

The five biome presets were saved in Generate Area with seed 1729 and a 256 × 256 area.
`multi-floor` selects `sample-temperate` and enables caves, dungeons, upper storeys,
walls, doors and reachability repair. The preset files record the dialog settings.

`demo.otbm` uses `sample-temperate` and `multi-floor` at (100, 100, 7), 256 × 256.
Requested seed {demo[0]}, validated seed {demo[1]}. Preview fingerprint `{demo[2]}`.
The probe saved through the editor, reopened the OTBM and compared every tile in the
area on all 16 floors. The packaged empty companion XMLs carry a generated-demo
provenance comment.

The [verification workflow](../../../docs/procedural/G9_SAMPLES.md#regenerate-and-verify)
checks each populated demo floor and the four learning rectangles against the
private reference corpus.
""", encoding="utf-8", newline="\n")
    return demo[2]


def check_package(directory):
    expected = ARTIFACTS | {PROVENANCE}
    actual = {path.relative_to(directory).as_posix() for path in directory.rglob("*") if path.is_file()}
    if actual != expected:
        raise ValueError(f"Unexpected sample package contents in {directory}. "
                         f"Missing {sorted(expected - actual)}, extra {sorted(actual - expected)}")


def compare_packages(expected, actual, *, compare_provenance=False):
    check_package(expected)
    check_package(actual)
    files = ARTIFACTS | {PROVENANCE} if compare_provenance else ARTIFACTS
    for name in sorted(files):
        if (expected / name).read_bytes() != (actual / name).read_bytes():
            raise ValueError(f"Sample file differs: {name} ({expected} vs {actual})")
    print(f"Compared {len(files)} sample files byte for byte", flush=True)


def build_probe(output):
    output = output.resolve()
    if not output.is_relative_to(PRIVATE) or output == PRIVATE:
        raise ValueError(f"Use a new private path under {PRIVATE}")
    output.mkdir(parents=True)
    subprocess.run([sys.executable, str(SMOKE / "g1_build_input_probe.py"), str(output), "--application-entry",
                    "--source", str(REPO / "tests/test_procedural_samples_gui.cpp")], cwd=REPO, check=True)
    (output / "snapshot_probe.exe").rename(output / "rme.exe")
    shutil.copytree(BUILD / "assets", output / "assets")


def generate(args, output, repeat=False):
    output = output.resolve()
    build_probe(output)
    tool_commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=REPO, text=True).strip()
    run, styles, report = run_probe(output, "generate", args)
    samples = output / "samples"
    fingerprint = package(run, styles, report, samples, tool_commit)
    _, _, checked = run_probe(output, "installed", args, samples)
    if tuple(line.split("\t")[1] for line in checked.splitlines() if line.startswith("PRESET\t")) != PRESETS:
        raise ValueError("Installed probe did not preview all presets")
    if repeat:
        repeated_run, repeated_styles, repeated = run_probe(output, "repeat", args)
        if preview_receipt(repeated, "DEMO") != preview_receipt(report, "DEMO"):
            raise ValueError("Demo preview fingerprint or seed changed on repetition")
        repeated_samples = output / "repeat-samples"
        package(repeated_run, repeated_styles, repeated, repeated_samples, tool_commit)
        compare_packages(samples, repeated_samples, compare_provenance=True)
    if args.publish:
        shutil.copytree(samples, SAMPLES, dirs_exist_ok=True)
    print(f"G9_SAMPLE_PROBE_PASS {fingerprint} {samples}")
    return fingerprint


def add_fixture_args(parser):
    parser.add_argument("--profile-data", type=Path)
    parser.add_argument("--config", type=Path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    add_fixture_args(parser)
    parser.add_argument("--output", type=Path, default=timestamped_output("g9-samples"))
    parser.add_argument("--publish", action="store_true", help="Copy the verified package into data/procedural/samples")
    parser.add_argument("--repeat", action="store_true", help="Run generation in a fresh editor and compare every packaged file")
    args = parser.parse_args()
    generate(args, args.output, args.repeat)


if __name__ == "__main__":
    main()
