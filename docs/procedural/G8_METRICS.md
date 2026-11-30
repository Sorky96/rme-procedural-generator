# G8 — criteria (written before implementation, 2026-11-26)

Phase: PHASE 8 "Optimization and reliability" in [PROJECT_RME_PROCEDURAL_GENERATOR.md](../PROJECT_RME_PROCEDURAL_GENERATOR.md).
**G8 gate:** no critical errors, benchmarks documented, regressions pass automatically.

These criteria are fixed before any G8 code. A threshold is not relaxed after a measurement misses it; a miss is recorded as FAIL in [G8_GATE_STATUS.md](G8_GATE_STATUS.md) and changing a threshold needs the user's decision, recorded with the reason.

## Measurement machine

| Item | Value |
|---|---|
| CPU | Intel Core i7-11850H, 8 cores / 16 threads, 2.5 GHz base |
| RAM | 32 GB |
| GPU | Intel UHD Graphics (integrated) |
| Disk | Samsung PM991a NVMe, 512 GB |
| OS | Windows 11 Pro 10.0.26300 |
| Build | `build_ninja.bat` (MSVC, Release-with-debug-info as configured there), `build-ninja/rme.exe` |
| Client data | 10.98 (BlackTek) from `local-data`, as in G5–G7 probes |

Every benchmark report repeats this table, plus the commit, the power plan and whether the laptop was on mains. Runs on battery do not count.

## Common measurement rules

- **Area sizes:** 100×100, 500×500, 1000×1000. The dialog allows up to 2000×2000 (`terrain_generator_limits.h`); 2000×2000 is measured once for the record, without a threshold.
- **Floors:** "1 floor" = Natural surface. "Several floors" = Natural surface with caves and buildings with upper storeys, as G5 generates them; the report states the actual number of Z levels written.
- **Map:** a new empty map of the same client, area at a fixed position; and the M06 reference (where local data allows) for the case with existing content.
- **Repetitions:** 5 runs per case, report median, min and max. Seed fixed per case (listed in the report), candidate count N=1 unless stated.
- **Timed steps:** Preview (from the click to the finished series, including reachability and repair), Place (Commit, one Undo), Undo, Redo. Learning a profile from a 512×512 area is timed once per run.
- **Memory:** peak working set and peak private bytes of `rme.exe` during the step, minus the value right before the step. Read from the process, not from the generator's own estimate; the estimate is reported next to it.
- **GUI thread:** longest GUI-thread step during Preview (the I61 log line).

## B — Benchmarks (roadmap item 1)

Thresholds on the measurement machine, median of 5:

| Case | Preview | Place | Undo / Redo | Peak working set added | Longest GUI-thread step |
|---|---|---|---|---|---|
| 100×100, 1 floor | ≤ 2 s | ≤ 1 s | ≤ 1 s | ≤ 128 MiB | < 50 ms |
| 500×500, 1 floor | ≤ 20 s | ≤ 10 s | ≤ 10 s | ≤ 768 MiB | < 50 ms |
| 1000×1000, 1 floor | ≤ 90 s | ≤ 40 s | ≤ 40 s | ≤ 2.5 GiB | < 100 ms |
| each size, several floors | ≤ 2.5 × the 1-floor value | ≤ 2.5 × | ≤ 2.5 × | ≤ 2.5 × | same as 1 floor |

B1. The script lives in `docs/procedural/smoke/` and runs all cases with one command; it writes a TSV with one row per run and the hardware table above.
B2. Results, hardware and commit are in `G8_BENCHMARKS.md`.
B3. Two complete runs of the script give the same generated-result fingerprints for every case (timings may differ).
B4. Max/min of the 5 Preview times per case ≤ 1.5; otherwise the case is reported as noisy and repeated once.
B5. No run ends with an out-of-memory refusal below 1000×1000 on several floors. A refusal at 2000×2000 is allowed if it is the clean "too large / not enough memory" message with the map unchanged.

## O — Optimizations (roadmap item 2: chunking, caching, memory, incremental preview)

O1. No optimization is merged without a before/after measurement on 1000×1000 (1 floor and several floors), 5 runs each, same machine, in `G8_BENCHMARKS.md`.
O2. An optimization is kept only if it improves its target (time or peak memory) by at least 15 % median, and no other benchmark column gets worse by more than 5 %.
O3. Identity: the G5 `--i47` logs are identical to the previous run apart from timings, and the core fingerprint test (seed 1729) passes. An optimization that changes generated output is a functional change and needs its own criteria.
O4. Incremental preview: for 1000×1000, the first candidate image appears before the series finishes, and the GUI-thread step limit from table B holds.
O5. Each candidate area (chunking, caches, memory) is first profiled; the profile and the chosen target are recorded before code. Areas without a measured cost are not optimized.

## R — Robustness tests (roadmap item 3)

Each test states its expected result; "no change" means the map, Undo history and selection are byte-identical to before (checked as in G1).

| ID | Test | Expected |
|---|---|---|
| R1 | Cancel Preview at each stage (terrain, reachability, repair, preview image), 1000×1000 | cancelled message, no change, next Preview works |
| R2 | Cancel learning and copy-index hashing | no profile or index file written or changed |
| R3 | Cancel/close the dialog or the map tab during Preview | no crash, no result applied (scenario 11) |
| R4 | 50 Preview+Cancel cycles at 500×500 | private bytes after cycle 50 within 64 MiB of cycle 5 |
| R5 | 2000×2000 several floors, and an area over the limit | finishes, or refused with the clean message; no change |
| R6 | Odd item IDs in a profile, preset or copy index: 0, 65535, an ID missing from `items.otb`, an ID above the client's item count | refused with a reason naming the ID; nothing generated or written; no crash |
| R7 | Missing brushes: profile or preset naming a brush that the loaded client lacks | refused with the brush name; inputs unchanged (I59 behaviour extended to profiles) |
| R8 | Corrupt files: truncated, zero-length, random bytes, wrong schema for profile, preset, copy index | refused with a reason; file not modified |
| R9 | Injected failure during prepare and during apply (scenario 12) | no partial mutation, history intact, next manual edit is a separate Undo |
| R10 | Process killed during profile, preset and index save (between temp write and rename) | the previous file loads unchanged; leftover temp files are ignored or cleaned on next save |
| R11 | Wrong client loaded after Preview, or assets reloaded | Place refused as stale (scenario 11) |

R-pass: all R tests PASS; core tests run in the unit suite, GUI ones in the probe; each records its marker in `G8_GATE_STATUS.md`. A crash, hang over 5 minutes, partial map change or corrupted file in any R test is a critical error and blocks G8.

## C — CI (roadmap item 4)

The repository has no `.github/workflows/` (removed in PR #2 "ci: disable GitHub Actions workflows"); the new workflow must not re-enable the old ones.

C1. GitHub Actions workflow on pull requests to `master` and on push to `master`: Windows x64 build of `rme` and the procedural core tests with MSVC and vcpkg (binary cache allowed).
C2. Runs all core unit tests that `g5_run_suite.py` runs (today 26) and fails on any failure.
C3. Headless smoke: one generation of 100×100 and one of 500×500 (several floors) through a core test or CLI, checking the result fingerprint against a committed value; no GUI, no private maps, no client data that is not in the repository.
C4. Format check: `clang-format --dry-run --Werror` on the C++ files changed by the PR, with the repository's `.clang-format`.
C5. Release artifact: zipped `rme.exe` with the data folders, uploaded as a workflow artifact (not a GitHub release).
C6. A deliberately broken core test on a scratch branch makes the workflow fail; the run is linked in the gate status.
C7. Wall time of the workflow ≤ 45 min with a warm cache; the cold-cache time is recorded.
Not in CI (needs client data or a desktop session): GUI probes, G5 `--i47`, benchmarks B. These stay in the local verification list.

## S — Save/load with OTS (roadmap item 5)

S1. Only if a server or client is available locally. Candidate: the BlackTek iomap probe from G0 (`g0_build_blacktek_iomap.py`), if its source is present.
S2. A generated 500×500 several-floor area saved by RME loads in the server's map loader with no errors and the same tile and item counts; if a client is available, the area is entered at three points (surface, cave, upper storey).
S3. If neither is available, S is recorded as **BLOCKED** with the reason; G8 can close with S blocked only by the user's decision.

## Gate decision

G8 closes when B, O (for the optimizations done), R and C all pass, there are no critical errors open, and S passes or is BLOCKED by decision. Per-iteration verification (build, `g5_run_suite.py --probes` SUITE_PASS, `--learn --visible` LEARNING_DIALOG_PASS, G5 `--i47` logs identical) applies to every iteration.
