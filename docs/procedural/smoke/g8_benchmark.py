"""Run the G8 Windows GUI benchmark using a fresh private RME process per row.

Build first with build_ninja.bat. Run with no arguments for the six empty-map
cases (five repetitions each), plus one M06 case if the private map is available.
Use --profile-data and --config to point at the same inputs as the G5 suite.
--record-2000 adds one run per empty-map floor configuration at 2000x2000.
--compare PREVIOUS.tsv checks B3 across two reports with the same case matrix.
"""

import argparse
from collections import defaultdict
import csv
import ctypes
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from g5_local_data import main_checkout_local_data

REPO = Path(__file__).resolve().parents[3]
BUILD = REPO / "build-ninja"
SMOKE = Path(__file__).resolve().parent
SEED = 1729
PHASES = ("preview", "place", "undo", "redo", "learn")
PHASE_COLUMNS = ("ms", "working_set_added_bytes", "private_added_bytes")
RESULT_COLUMNS = ("estimate_bytes", "z_levels", "gui_step_ms", "actual_seed", "attempts", "fingerprint")
METRICS = tuple(f"{phase}_{column}" for phase in PHASES for column in PHASE_COLUMNS) + RESULT_COLUMNS[:3]
CASE_COLUMNS = ("map", "side", "floors", "seed", "candidates")
COLUMNS = CASE_COLUMNS + ("x", "y", "batch", "run", "status", "message", "fingerprint", "actual_seed", "attempts") + METRICS


def case_key(row):
    return tuple(str(row[key]) for key in CASE_COLUMNS)


def summarize(rows):
    good = [row for row in rows if row["status"] == "PASS"]
    metrics = {}
    for column in METRICS:
        values = [float(row[column]) for row in good if column in row]
        if values:
            metrics[column] = (statistics.median(values), min(values), max(values))
    preview = metrics.get("preview_ms")
    ratio = preview[2] / preview[1] if preview else None
    fingerprints = {row["fingerprint"] for row in good}
    identical = len(fingerprints) == 1 if len(good) >= 2 else None
    return metrics, ratio, identical


def fingerprint_sets(rows):
    cases = defaultdict(set)
    for row in rows:
        if row["status"] != "PASS":
            continue
        identity = (str(row["x"]), str(row["y"]), str(row["actual_seed"]), row["fingerprint"])
        cases[case_key(row)].add(identity)
    return dict(cases)


def compare_reports(current, previous):
    def outcomes(rows):
        result = defaultdict(set)
        for row in rows:
            result[case_key(row)].add(row["status"])
        return dict(result)

    before, after = fingerprint_sets(previous), fingerprint_sets(current)
    return (bool(before) and before == after and outcomes(current) == outcomes(previous)
            and all(len(values) == 1 for values in after.values())
            and all(status in ({"PASS"}, {"REFUSED"}) for status in outcomes(current).values()))


def metadata():
    script = r"""
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$cpu = Get-CimInstance Win32_Processor
$os = Get-CimInstance Win32_OperatingSystem
$ram = Get-CimInstance Win32_PhysicalMemory
$drive = Get-Partition -DriveLetter $args[0] | Get-Disk
$osDisk = Get-PhysicalDisk | Where-Object DeviceId -eq $drive.Number
[ordered]@{
    CPU = ($cpu | ForEach-Object { $_.Name.Trim() }) -join ', '
    Cores = ($cpu | Measure-Object NumberOfCores -Sum).Sum
    Threads = ($cpu | Measure-Object NumberOfLogicalProcessors -Sum).Sum
    RAM = "$([math]::Round(($ram | Measure-Object Capacity -Sum).Sum / 1GB, 1)) GiB"
    GPU = (Get-CimInstance Win32_VideoController).Name -join ', '
    Disk = "$($drive.FriendlyName) $($drive.BusType) $([math]::Round($drive.Size / 1e9)) GB $($osDisk.MediaType)"
    OS = "$($os.Caption) $($os.Version)"
} | ConvertTo-Json -Compress
"""
    try:
        collected = subprocess.run(
            ["powershell.exe", "-NoProfile", "-Command", f"& {{ {script} }} '{BUILD.drive[0]}'"],
            capture_output=True, encoding="utf-8", errors="replace", timeout=30, check=True)
        info = json.loads(collected.stdout)
    except (OSError, subprocess.SubprocessError, ValueError):
        info = {}
    power = (ctypes.c_ubyte * 12)()  # SYSTEM_POWER_STATUS; ACLineStatus is byte zero
    kernel = ctypes.windll.kernel32
    ac = kernel.GetSystemPowerStatus(ctypes.byref(power))
    source = {0: "battery", 1: "mains"}.get(power[0], "unknown") if ac else "unknown"
    try:
        console_cp = kernel.GetConsoleOutputCP() or kernel.GetOEMCP()
        plan = subprocess.check_output(["powercfg", "/getactivescheme"], timeout=10,
                                       encoding=f"cp{console_cp}", errors="replace").strip()
    except (OSError, subprocess.SubprocessError):
        plan = "unavailable"
    git = lambda *args: subprocess.check_output(["git", "-C", str(REPO), *args], text=True).strip()
    return {
        **{key: info.get(key) or "unavailable" for key in ("CPU", "Cores", "Threads", "RAM", "GPU", "Disk", "OS")},
        "Power plan": plan,
        "Power source": source,
        "Build": "build_ninja.bat (MSVC x64 Release), application-entry probe linked from build-ninja",
        "Client": "10.98 (1098-BlackTek)",
        "Commit": git("rev-parse", "HEAD"),
        "Tracked tree modified": bool(git("status", "--porcelain", "--untracked-files=no")),
        "Memory": "Win32 sampled current working set and private bytes (~1 ms request, plus boundaries); "
                  "working set also uses a new OS lifetime high if set during the phase",
    }


def input_path(path, local_data):
    return (path if path.is_absolute() or path.exists() else local_data / path).resolve()


def default_profile(local_data):
    """Use the newest complete private commit-probe fixture from the G5 suite."""
    for run in sorted((local_data / "procedural-smoke").glob("suite-commit-*/run"), reverse=True):
        if all(path.exists() for path in (run / "data/1098", run / "data/clients.toml", run / "config.toml")):
            return run / "data", run / "config.toml"
    return None, None


def prepare_profile(output, profile_data, config_path, reference):
    data = output / "data"
    data.mkdir()
    shutil.copytree(profile_data / "1098", data / "1098")
    shutil.copy2(profile_data / "clients.toml", data)
    shutil.copy2(REPO / "data/menubar.xml", data)
    config = config_path.read_text(encoding="utf-8")
    config = re.sub(r"^recent_edited_map_path = .*?$", "recent_edited_map_path = ''", config, flags=re.M)
    config = re.sub(r"^recent_files = \[[\s\S]*?^\]", "recent_files = []", config, flags=re.M)
    settings = {
        "data_directory": json.dumps(data.as_posix() + "/", ensure_ascii=False),
        "use_custom_data_directory": "1", "indirectory_installation": "1", "only_one_instance": "false",
        "welcome_dialog": "false", "use_updater": "false", "goto_website_on_boot": "false",
    }
    for key, value in settings.items():
        config, count = re.subn(rf"^{key} = .*?$", lambda _: f"{key} = {value}", config, flags=re.M)
        if count != 1:
            raise ValueError(f"Expected one private setting named {key} in {config_path}")
    if reference:
        shutil.copy2(reference, output / "reference.otbm")
        # Same companion naming as the reference importer. The source folder stays read-only.
        for companion in reference.parent.glob(f"{reference.stem}-*.xml"):
            shutil.copy2(companion, output / ("reference" + companion.name[len(reference.stem):]))
    (output / "config-template.toml").write_text(config, encoding="utf-8")


def parse_probe(path, row):
    if not path.is_file():
        return
    for fields in csv.reader(path.read_text(encoding="utf-8", errors="replace").splitlines(), delimiter="\t",
                             quoting=csv.QUOTE_NONE):
        if fields[0] == "phase":
            row.update((f"{fields[1]}_{column}", v) for column, v in zip(PHASE_COLUMNS, fields[2:], strict=True))
        elif fields[0] == "result":
            row.update(zip(RESULT_COLUMNS, fields[1:], strict=True))
        elif fields[0] == "origin":
            row["x"], row["y"] = fields[1:]
        elif fields[0] == "PASS":
            row["status"], row["message"] = "PASS", ""
        elif fields[0] in ("FAILED", "REFUSED"):
            row["status"], row["message"] = fields[0], " ".join(fields[1:])


def run_case(output, row):
    run = output / f"{row['map']}-{row['side']}-{row['floors']}-{row['batch']}-{row['run']}"
    run.mkdir()
    shutil.copy2(output / "config-template.toml", run / "config.toml")
    if row["map"] == "M06":
        for path in output.glob("reference*"):
            os.link(path, run / path.name)
    (run / ".g8-benchmark-probe").touch()
    several = int(row["floors"] == "several")
    reference = int(row["map"] == "M06")
    (run / "benchmark-case.txt").write_text(
        f"{row['side']} {row['seed']} {several} {reference} {row['x']} {row['y']}\n", encoding="ascii")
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
    row.update(status="FAILED", message="Probe did not finish")
    parse_probe(run / "benchmark-probe.tsv", row)
    if code != 0:
        row.update(status="FAILED", message=f"Probe exit {code}: {row['message']}")
    if row["status"] == "PASS" and any(column not in row for column in COLUMNS):
        row.update(status="FAILED", message="Incomplete probe metrics")
    print(f"{run.name} {row['status']} Preview {row.get('preview_ms', '-')} ms {row['message']}", flush=True)


def summary_lines(rows):
    batches = defaultdict(list)
    for row in rows:
        batches[case_key(row), row["batch"]].append(row)
    for (case, batch), group in batches.items():
        metrics, ratio, identical = summarize(group)
        noise = " NOISY" if ratio is not None and ratio > 1.5 else ""
        ratio_text = f"{ratio:.3f}{noise}" if ratio is not None else "unavailable"
        fingerprint_text = {True: "yes", False: "no", None: "insufficient runs"}[identical]
        yield ("summary", *case, f"batch={batch}", f"preview_max/min={ratio_text}",
               f"fingerprints_identical={fingerprint_text}", f"passed={sum(r['status'] == 'PASS' for r in group)}/{len(group)}")
        for metric, (median, low, high) in metrics.items():
            yield ("median/min/max", metric, f"{median:.3f}", f"{low:.3f}", f"{high:.3f}")
    for case, identities in fingerprint_sets(rows).items():
        yield ("case_fingerprints", *case, "identical" if len(identities) == 1 else "MISMATCH",
               *(identity[-1] for identity in sorted(identities)))


def write_report(path, info, rows):
    with path.open("w", newline="", encoding="utf-8") as out:
        header = csv.writer(out, delimiter="\t", lineterminator="\n")
        for name, value in info.items():
            header.writerow(("# hardware", name, value))
        for line in summary_lines(rows):
            header.writerow(("# " + line[0], *line[1:]))
        writer = csv.DictWriter(out, COLUMNS, delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--profile-data", type=Path, help="G5 suite profile data (default: newest complete private fixture)")
    parser.add_argument("--config", type=Path, help="G5 suite config.toml (default: newest complete private fixture)")
    parser.add_argument("--local-data", type=Path)
    parser.add_argument("--m06-map", type=Path, help="Override the M06 OTBM under private local-data")
    parser.add_argument("--empty-only", action="store_true", help="Run only the new-empty-map cases")
    parser.add_argument("--output", type=Path, default=REPO / "local-data/procedural-smoke"
                        / datetime.now().strftime("g8-benchmark-%Y%m%d-%H%M%S"))
    parser.add_argument("--sizes", nargs="+", type=int, choices=(100, 500, 1000), default=(100, 500, 1000))
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--record-2000", action="store_true")
    parser.add_argument("--compare", type=Path, metavar="PREVIOUS.tsv")
    args = parser.parse_args()
    if os.name != "nt" or args.runs < 1 or len(set(args.sizes)) != len(args.sizes):
        parser.error("Windows, a positive run count and distinct sizes are required")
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
    for path in (profile / "1098", profile / "clients.toml", config):
        if not path.exists():
            parser.error(f"Missing {path}. Provide the G5 suite's --profile-data and --config inputs.")
    reference = input_path(args.m06_map or Path("procedural-smoke/d9-bottleneck-probe/M06/run/reference.otbm"), local_data)
    if args.empty_only or not reference.is_file():
        if args.m06_map and not args.empty_only:
            parser.error(f"M06 map missing: {reference}")
        print("Skipping M06 (empty-only requested)." if args.empty_only else f"Skipping M06 (local map missing: {reference}).")
        reference = None

    output.mkdir(parents=True)
    info = metadata()
    prepare_profile(output, profile, config, reference)
    info["M06 SHA-256"] = "skipped"
    if reference:
        with (output / "reference.otbm").open("rb") as stream:
            info["M06 SHA-256"] = hashlib.file_digest(stream, "sha256").hexdigest()
    if info["Power source"] != "mains":
        print(f"Power source {info['Power source']}. These measurements do not establish the G8 mains requirement.")
    subprocess.run([sys.executable, str(SMOKE / "g1_build_input_probe.py"), str(output), "--application-entry",
                    "--source", str(REPO / "tests/test_procedural_benchmark.cpp")], cwd=REPO, check=True)
    (output / "snapshot_probe.exe").rename(output / "rme.exe")
    shutil.copytree(BUILD / "assets", output / "assets")

    cases = [("empty", side, floors, args.runs) for side in args.sizes for floors in ("one", "several")]
    if args.record_2000:
        cases.extend(("empty", 2000, floors, 1) for floors in ("one", "several"))
    if reference:
        cases.append(("M06", 100, "one", args.runs))
    rows = []
    tsv = output / "benchmark.tsv"
    for map_name, side, floors, count in cases:
        def batch(number):
            group = []
            for run in range(1, count + 1):
                row = dict(map=map_name, side=side, floors=floors, seed=SEED, candidates=1,
                           x=-1 if map_name == "M06" else 100, y=-1 if map_name == "M06" else 100,
                           batch=number, run=run)
                run_case(output, row)
                group.append(row)
                rows.append(row)
                write_report(tsv, info, rows)
            return group

        _, ratio, _ = summarize(batch(1))
        if ratio is not None and ratio > 1.5:
            print(f"{map_name} {side} {floors}: Preview max/min {ratio:.3f}; repeating once.", flush=True)
            batch(2)

    for line in summary_lines(rows):
        if line[0] != "median/min/max":
            print(" | ".join(line))
    print(tsv)
    if args.compare:
        with args.compare.open(encoding="utf-8", newline="") as stream:
            previous = list(csv.DictReader((line for line in stream if not line.startswith("# ")), delimiter="\t"))
        match = compare_reports(rows, previous)
        print("B3 fingerprints match" if match else "B3 fingerprint or case mismatch")
        if not match:
            return 1
    return int(any(row["status"] == "FAILED" for row in rows)
               or any(len(identities) != 1 for identities in fingerprint_sets(rows).values()))


if __name__ == "__main__":
    sys.exit(main())
