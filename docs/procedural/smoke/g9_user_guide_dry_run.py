"""Run the G9 user guide in a private Windows editor process and capture its dialogs.

The run uses a probe executable linked from the same sources as rme.exe, which drives the guide's
menus and dialogs in process; with --package it runs from the extracted ZIP layout, but it never
starts the untouched CI rme.exe. The CI ZIP walkthrough is confirmed by hand (gate criterion D2).
"""

import argparse
import binascii
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import zipfile
import zlib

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
FRAME_MS = 500
RELEASE_IMAGES = {
    "floor-6.png": "floor-6.png",
    "floor-7.png": "floor-7.png",
    "floor-8.png": "floor-8.png",
    "generate-area.png": "gallery.png",
}


def png_chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", binascii.crc32(kind + data))


def png_frame(path):
    signature = b"\x89PNG\r\n\x1a\n"
    data = path.read_bytes()
    if not data.startswith(signature):
        raise ValueError(f"{path.name} is not a PNG")
    offset = len(signature)
    header = None
    pixels = bytearray()
    while offset < len(data):
        size, kind = struct.unpack_from(">I4s", data, offset)
        payload = data[offset + 8:offset + 8 + size]
        if kind == b"IHDR":
            header = payload
        elif kind == b"IDAT":
            pixels.extend(payload)
        elif kind == b"IEND":
            break
        offset += size + 12
    if not header or header[8:] != bytes((8, 2, 0, 0, 0)) or not pixels:
        raise ValueError(f"{path.name} must be a noninterlaced RGB PNG")
    width, height = struct.unpack_from(">II", header)
    stride = 3 * width + 1
    decoded = zlib.decompress(pixels)
    if len(decoded) != stride * height or any(decoded[::stride]):
        raise ValueError(f"{path.name} must use unfiltered PNG rows")
    return header, [decoded[offset + 1:offset + stride] for offset in range(0, len(decoded), stride)]


def frame_bounds(current, previous, width, height):
    if previous is None:
        return (0, 0, width, height)
    left, top, right, bottom = width, height, 0, 0
    for y, (row, old) in enumerate(zip(current, previous, strict=True)):
        if row == old:
            continue
        top = min(top, y)
        bottom = y + 1
        if row[:left * 3] != old[:left * 3]:
            left = next(x for x in range(left) if row[x * 3:x * 3 + 3] != old[x * 3:x * 3 + 3])
        if row[right * 3:] != old[right * 3:]:
            right = next(x + 1 for x in range(width - 1, right - 1, -1) if row[x * 3:x * 3 + 3] != old[x * 3:x * 3 + 3])
    return (left, top, right, bottom) if left < right else None


def write_apng(paths, destination):
    # Keep the display cadence while storing only changed rectangles.
    # Round RGB channels to four-value steps to compress noisy map textures.
    channel_levels = bytes(min(255, (value + 2) // 4 * 4) for value in range(256))
    frames = []
    header = None
    previous = None
    for path in paths:
        frame_header, rows = png_frame(path)
        rows = [row.translate(channel_levels) for row in rows]
        if header is None:
            header = frame_header
            width, height = struct.unpack_from(">II", header)
        if frame_header != header:
            raise ValueError("Recording frame dimensions changed")
        bounds = frame_bounds(rows, previous, width, height)
        if bounds is None:
            rect, pixels, count = frames[-1]
            frames[-1] = (rect, pixels, count + 1)
        else:
            left, top, right, bottom = bounds
            pixels = zlib.compress(b"".join(b"\0" + row[left * 3:right * 3] for row in rows[top:bottom]), level=9)
            frames.append(((left, top, right - left, bottom - top), pixels, 1))
        previous = rows
    with destination.open("wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n")
        out.write(png_chunk(b"IHDR", header))
        out.write(png_chunk(b"acTL", struct.pack(">II", len(frames), 1)))
        sequence = 0
        for index, ((left, top, width, height), pixels, count) in enumerate(frames):
            control = struct.pack(">IIIIIHHBB", sequence, width, height, left, top, count, 1000 // FRAME_MS, 0, 0)
            out.write(png_chunk(b"fcTL", control))
            sequence += 1
            if index == 0:
                out.write(png_chunk(b"IDAT", pixels))
            else:
                out.write(png_chunk(b"fdAT", struct.pack(">I", sequence) + pixels))
                sequence += 1
        out.write(png_chunk(b"IEND", b""))


def assemble_release_media(run):
    media = run / "release"
    media.mkdir()
    for source, target in RELEASE_IMAGES.items():
        shutil.copy2(run / "screenshots" / source, media / target)
    frames = sorted((run / "release-frames").glob("*.png"))
    if len(frames) != 85 or [frame.stem for frame in frames] != [f"{i:04}" for i in range(len(frames))]:
        raise SystemExit("Expected 85 consecutive frames for all workflow steps.")
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg:
        subprocess.run(
            [ffmpeg, "-nostdin", "-loglevel", "error", "-framerate", f"1000/{FRAME_MS}",
             "-i", str(frames[0].parent / "%04d.png"), "-c:v", "libx264", "-pix_fmt", "yuv420p",
             "-movflags", "+faststart", str(media / "workflow.mp4")],
            check=True,
        )
        encoder = "ffmpeg"
    else:
        write_apng(frames, media / "workflow.png")
        encoder = "Python standard library (APNG)"
    size = sum(path.stat().st_size for path in media.iterdir())
    duration = len(frames) * FRAME_MS / 1000
    if size > 8_000_000 or duration > 180:
        raise SystemExit(f"Release media exceeds the size or duration limit: {size} bytes, {duration:g} seconds.")
    print(f"G9_RELEASE_MEDIA_PASS: {size} bytes, {duration:g} seconds, {encoder}. See {media}.")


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
    parser.add_argument("--release-media", action="store_true", help="capture generated floors and record the sample workflow")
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
    if args.release_media:
        (run / ".g9-release-media").touch()
        (run / "release-frames").mkdir()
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
    if args.release_media:
        expected |= set(RELEASE_IMAGES)
    if {image.name for image in images} != expected or sum(
        image.stat().st_size for image in images if image.name in SCREENSHOTS or image.name in optional_images.values()
    ) > 3_000_000:
        raise SystemExit("Expected each guide screenshot and at most 3 MB total.")
    if args.release_media:
        assemble_release_media(run)
    print("G9_USER_GUIDE_DRY_RUN_PASS")


if __name__ == "__main__":
    main()
