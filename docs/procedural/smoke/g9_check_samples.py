"""Check the published G9 sample package against private reference data."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
from itertools import batched, islice
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from g5_local_data import main_checkout_local_data
from g6_build_copy_index import INDEX_HEADER, build, copy_index_fp, indexed_png
from g6_measure_d10 import assess, read_index
from g9_generate_samples import (
    BUILD, MAP_FILES, PROFILES, PROVENANCE, REPO, SAMPLES, add_fixture_args, build_probe, check_package,
    compare_packages, generate, run_probe, timestamped_output,
)

GENERIC_FILTER_REFS = ("M06", "M19")
MIN_REFERENCE_WINDOWS = 16


def sha256(path):
    with path.open("rb") as data:
        return hashlib.file_digest(data, "sha256").hexdigest()


def read_demo_otbm(path):
    """Read the demo's OTBM node framing, header and tile coordinates."""
    data = path.read_bytes()
    escape, start, end = 0xFD, 0xFE, 0xFF
    root, map_data, tile_area, tile, house_tile = 0, 2, 4, 5, 14
    if data[:4] not in (b"\x00" * 4, b"OTBM"):
        raise ValueError(f"{path}: invalid OTBM signature")
    offset = 4
    header = None
    positions = set()
    counts = Counter()
    map_nodes = 0

    def node(parent=None, area=None, depth=0):
        nonlocal offset, header, map_nodes
        if depth > 64 or data[offset:offset + 1] != bytes([start]):
            raise ValueError(f"{path}: invalid OTBM node at byte {offset}")
        offset += 1
        fields = bytearray()
        while offset < len(data) and data[offset] not in (start, end):
            if data[offset] == escape:
                offset += 1
                if offset == len(data):
                    raise ValueError(f"{path}: truncated OTBM escape")
            fields.append(data[offset])
            offset += 1
        if not fields:
            raise ValueError(f"{path}: empty OTBM node")
        kind = fields[0]
        if parent is None:
            if kind not in (root, 1) or len(fields) != 17:
                raise ValueError(f"{path}: invalid OTBM root header")
            version, width, height, _, _ = struct.unpack_from("<IHHII", fields, 1)
            if version not in range(4) or not width or not height:
                raise ValueError(f"{path}: unsupported OTBM version or empty dimensions")
            header = version, width, height
        elif depth == 1:
            if kind != map_data or map_nodes:
                raise ValueError(f"{path}: expected one OTBM map-data node")
            map_nodes += 1
        elif kind == tile_area and depth == 2:
            if len(fields) != 6:
                raise ValueError(f"{path}: malformed OTBM tile area")
            area = struct.unpack_from("<HHB", fields, 1)
            x, y, z = area
            if x % 256 or y % 256 or x >= header[1] or y >= header[2] or z >= 16:
                raise ValueError(f"{path}: invalid OTBM tile area {area}")
        elif parent == tile_area and depth == 3:
            if kind not in (tile, house_tile) or len(fields) < (7 if kind == house_tile else 3):
                raise ValueError(f"{path}: malformed OTBM tile")
            x, y, z = area
            position = x + fields[1], y + fields[2], z
            if position in positions or position[0] >= header[1] or position[1] >= header[2]:
                raise ValueError(f"{path}: duplicate or out-of-bounds OTBM tile at {position}")
            positions.add(position)
            counts[z] += 1

        while offset < len(data) and data[offset] == start:
            node(kind, area, depth + 1)
        if offset == len(data) or data[offset] != end:
            raise ValueError(f"{path}: missing OTBM node terminator at byte {offset}")
        offset += 1

    node()
    if offset != len(data) or not map_nodes or not counts:
        raise ValueError(f"{path}: incomplete OTBM map or trailing bytes")
    return header, dict(counts)


def demo_candidates(path, run, report):
    header, counts = read_demo_otbm(path)
    rows = [line.split("\t") for line in report.splitlines()]
    editor_headers = [tuple(map(int, row[1:])) for row in rows if row[0] == "OTBM"]
    editor_floors = [tuple(map(int, row[1:])) for row in rows if row[0] == "FLOOR"]
    if editor_headers != [header] or sorted(editor_floors) != sorted(counts.items()):
        raise ValueError(f"Independent OTBM header or floor tile counts differ from editor fingerprint inputs: "
                         f"{header}, {counts} vs {editor_headers}, {editor_floors}")
    print(f"Independent OTBM read agrees with editor version, dimensions and tile counts: {header}, {counts}")
    rasters = [run / f"demo-z{z:02}.raster" for z in sorted(counts)]
    if set(rasters) != {path for path in run.glob("demo-z*.raster") if path.is_file()}:
        raise ValueError("Demo raster floors differ from OTBM floors")
    return rasters


# Earlier runs of this checker, g9_generate_samples.py, the user guide dry run and the final test copy the package here. They
# are not private data, so they are left out of the duplicate scan.
SAMPLE_OUTPUT = re.compile(r"g9-(check|samples|user-guide|final)-\d{8}-\d{6}(-\d+)?")


def private_files(root):
    pending = [root]
    while pending:
        with os.scandir(pending.pop()) as entries:
            for entry in entries:
                if entry.is_dir(follow_symlinks=False) and not Path(entry.path).is_junction():
                    if Path(entry.path).parent.name == "procedural-smoke" and SAMPLE_OUTPUT.fullmatch(entry.name):
                        print(f"  Skipping regenerated sample output {entry.path}", flush=True)
                        continue
                    pending.append(entry.path)
                elif entry.is_file():
                    yield entry.path


def check_hashes(samples, roots):
    shipped = {sha256(sample): sample for sample in samples}

    def compare(paths):
        buffer = memoryview(bytearray(1 << 20))
        for path in paths:
            digest = hashlib.sha256()
            with open(path, "rb", buffering=0) as data:
                while size := data.readinto(buffer):
                    digest.update(buffer[:size])
            if (sample := shipped.get(digest.hexdigest())) is not None:
                raise ValueError(f"Sample {sample.name} duplicates a private file: {path}")
        return len(paths)

    workers = 24
    with ThreadPoolExecutor(max_workers=workers) as pool:
        for root in roots:
            if not root.is_dir():
                raise ValueError(f"Hash reference directory is missing: {root}")
            print(f"Comparing SHA-256 below {root}", flush=True)
            count = reported = 0
            batches = batched(private_files(root), 512)
            while group := list(islice(batches, 2 * workers)):
                count += sum(pool.map(compare, group))
                if count - reported >= 250_000:
                    print(f"  {count:,} files checked", flush=True)
                    reported = count
            if count == 0:
                raise ValueError(f"No private files to hash under {root}")
            print(f"Checked {count:,} private files under {root}", flush=True)


def windows(exe, raster):
    result = subprocess.run([str(exe), str(raster)], capture_output=True, check=True)
    if result.stderr:
        raise ValueError(result.stderr.decode(errors="replace"))
    return copy_index_fp(result.stdout)[1]


def reference_surface(reference):
    run = reference / "run"
    receipt = json.loads((reference / "verification.json").read_text())
    semantic = json.loads((run / "semantic-report.json").read_text())
    imported = json.loads((run / "reference-report.json").read_text())
    map_sha = sha256(run / "reference.otbm")
    if (receipt["result"], receipt["exit_code"], imported["compatibility"], imported["schema"], semantic["schema"]) != (
        "PASS", 0, "compatible", "g3-import-report/1", "g3-semantic-report/1",
    ) or map_sha not in receipt["source_hashes_unchanged"].values() or map_sha != semantic["sha256"] or map_sha != imported["sha256"]:
        raise ValueError(f"{reference.name} has no verified semantic surface")
    return map_sha, semantic["floors"]


def other_reference_windows(exe, reference, floors, output):
    run = reference / "run"
    hashes = set()
    for floor in floors:
        z, w, h = (floor[k] for k in ("z", "width", "height"))
        # The verified G4 exporter omits kind images smaller than 4,000 cells.
        if z > 7 or w < 16 or h < 16 or w * h < 4_000:
            continue
        gw, gh, ground = indexed_png(run / "analysis" / f"kind-map-z{z:02}.png")
        uw, uh, unknown = indexed_png(run / "analysis/semantic" / f"floor-{z:02}.png")
        if (gw, gh) != (w, h) or (uw, uh) != (w, h) or max(ground) > 8:
            raise ValueError(f"Invalid surface raster for {reference.name} z{z}")
        path = output / "reference.raster"
        try:
            path.write_bytes(f"i53-raster/1 {w} {h}\n".encode() + bytes(
                c if c < 5 and u != 1 else 255 for c, u in zip(ground, unknown, strict=True)
            ))
            hashes.update(windows(exe, path))
        finally:
            path.unlink(missing_ok=True)
    return hashes


def reference_directories(bundle):
    if not bundle.is_dir():
        raise ValueError(f"Copy-guard reference bundle is missing: {bundle}")
    references = {path.name: path for path in sorted(bundle.iterdir()) if path.is_dir()}
    if not references:
        raise ValueError(f"No copy-guard references in {bundle}")
    for alias in GENERIC_FILTER_REFS:
        if alias not in references:
            raise ValueError(f"Missing generic-filter reference {alias} in {bundle}")
    return references


def require_reference_coverage(surfaces, inventory, maps):
    covered = {digest for digest, _ in surfaces.values()}
    if inventory is not None:
        lines = inventory.read_text(encoding="utf-8").splitlines()
        if lines[:1] != ["g4-manifest/1"]:
            raise ValueError(f"Invalid G4 reference inventory: {inventory}")
        source_rows = [line.split("\t") for line in lines[1:] if line and not line.startswith("#")]
        if not source_rows:
            raise ValueError(f"Empty G4 reference inventory: {inventory}")
        for alias, digest, *_ in source_rows:
            if digest not in covered:
                raise ValueError(f"No verified G4 reference export for {alias} from {inventory}")
    if maps is not None:
        if not maps.is_dir():
            raise ValueError(f"Source maps directory is missing: {maps}")
        sources = sorted(Path(path) for path in private_files(maps)
                         if Path(path).suffix.lower() == ".otbm")
        if not sources:
            raise ValueError(f"No OTBM source maps in {maps}")
        for path in sources:
            if sha256(path) not in covered:
                raise ValueError(f"No verified G4 reference export for source map: {path}")
        print(f"Verified copy-guard input coverage for {len(sources)} source map files under {maps}")


def validate_reference_windows(refs):
    usable = len(set().union(*refs.values()))
    if usable < MIN_REFERENCE_WINDOWS:
        raise ValueError(f"Copy guard scanned {usable} usable reference windows; need at least {MIN_REFERENCE_WINDOWS}")
    empty = [alias for alias, hashes in refs.items() if not hashes]
    print(f"Scanned {len(refs)} maps with {usable} distinct usable reference windows")
    if empty:
        print(f"References with no usable windows after filtering: {', '.join(empty)}")


def check_copy_guard(exe, bundle, profiles, references, surfaces, candidates, output):
    index_dir = output / "scratchpad/i53"
    build(exe, bundle, profiles, index_dir)
    header, _, refs = read_index(index_dir / "references.i53")
    if header != INDEX_HEADER:
        raise ValueError("Expected the I53 /2 index")
    # Reconstruct the generic windows removed by the original M06/M19 index builder.
    before = {}
    for alias in refs:
        before[alias] = set().union(*(windows(exe, path) for path in index_dir.glob(f"{alias}-z*.raster")))
    generic = set.intersection(*(before[alias] for alias in GENERIC_FILTER_REFS))
    for alias, reference in references.items():
        if alias not in refs:
            refs[alias] = other_reference_windows(exe, reference, surfaces[alias][1], index_dir) - generic
    validate_reference_windows(refs)
    testable_demo = False
    for candidate in candidates:
        result = assess(windows(exe, candidate), refs, generic)
        demo_floor = candidate.name.startswith("demo-z")
        if result["state"] == "too-small" and demo_floor:
            print(f"I53 {candidate.stem}: {result['after']} usable windows (threshold is {MIN_REFERENCE_WINDOWS})")
            continue
        if result["state"] == "copy":
            matches = [f"{alias} ({row['shared']} shared windows)"
                       for alias, row in result["references"].items()
                       if row["shared"] >= MIN_REFERENCE_WINDOWS and row["permille"] >= 100]
            raise ValueError(f"I53 {candidate.stem} found copied windows in {', '.join(matches)}")
        if result["state"] != "clear":
            raise ValueError(f"I53 {candidate.stem} has only {result['after']} usable windows")
        testable_demo |= demo_floor
        max_shared = max(row["shared"] for row in result["references"].values())
        print(f"I53 {candidate.stem} against {len(refs)} references: 0 suspicious windows (max shared {max_shared})")
    if not testable_demo:
        raise ValueError("No demo floor met the I53 window threshold")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    add_fixture_args(parser)
    parser.add_argument("--g4-bundle", type=Path)
    parser.add_argument("--g4-profiles", type=Path)
    parser.add_argument("--reference-maps", type=Path,
                        help="Require a verified G4 export for every OTBM here (default: local-data/maps if present)")
    parser.add_argument("--blacktek-world", type=Path, help="Also hash private files under this BlackTek world directory")
    parser.add_argument("--regenerate", action="store_true", help="Also regenerate and compare every shipped sample artifact")
    args = parser.parse_args()
    args.publish = False
    local_data = main_checkout_local_data(REPO)
    if not local_data.is_dir():
        raise ValueError(f"Main checkout local-data directory is missing: {local_data}")
    roots = [local_data]
    if args.blacktek_world is None:
        print("BlackTek world hash scan skipped (--blacktek-world was omitted)", flush=True)
    elif not args.blacktek_world.is_dir():
        raise ValueError(f"BlackTek world directory is missing: {args.blacktek_world}")
    else:
        roots.append(args.blacktek_world)
    smoke = local_data / "procedural-smoke"
    bundle = (args.g4_bundle or smoke / "g4-kindmap-20261108a").resolve()
    references = reference_directories(bundle)
    surfaces = {alias: reference_surface(path) for alias, path in references.items()}
    default_maps = local_data / "maps"
    require_reference_coverage(surfaces, smoke / "g4-split/manifest.tsv" if args.g4_bundle is None else None,
                               args.reference_maps or (default_maps if default_maps.exists() else None))
    check_package(SAMPLES)
    provenance = SAMPLES / PROVENANCE
    if sum((SAMPLES / name).stat().st_size for name in MAP_FILES) > 5_000_000:
        raise ValueError("Demo and companions exceed 5 MB")
    check_hashes([path for path in SAMPLES.rglob("*") if path.is_file()], roots)

    output = timestamped_output("g9-check")
    if args.regenerate:
        fingerprint = generate(args, output)
        expected = re.search(r"Preview fingerprint `([0-9a-f]+)`", provenance.read_text(encoding="utf-8"))
        if not expected or fingerprint != expected[1]:
            raise ValueError("Regenerated preview fingerprint differs from provenance")
        compare_packages(SAMPLES, output / "samples")
    else:
        build_probe(output)
        _, styles, _ = run_probe(output, "generate", args, sources_only=True)
        for name in PROFILES:
            profile = f"{name}.profile"
            if (styles / profile).read_bytes() != (SAMPLES / profile).read_bytes():
                raise ValueError(f"Regenerated profile differs: {profile}")
    run, _, report = run_probe(output, "published-map", args, demo=SAMPLES)
    candidates = demo_candidates(SAMPLES / "demo.otbm", run, report)
    source_windows = [output / "generate" / f"{name}-{sample}.raster"
                      for name in PROFILES for sample in (1, 2)]
    if set(source_windows) != set((output / "generate").glob("sample-*.raster")):
        raise ValueError("Missing or unexpected regenerated profile source windows")
    candidates.extend(source_windows)
    # copy_index is not part of the default build; build it so a fresh build-ninja works.
    subprocess.run(["cmake", "--build", str(BUILD), "--target", "copy_index"], cwd=REPO, check=True)
    check_copy_guard(
        BUILD / "source/procedural/copy_index.exe", bundle, args.g4_profiles or smoke / "g4-profiles/10.98-v10",
        references, surfaces, candidates, output,
    )
    print("G9_SAMPLES_PASS")


if __name__ == "__main__":
    main()
