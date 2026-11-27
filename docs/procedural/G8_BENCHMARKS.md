# G8 — benchmarks

Criteria: [G8_METRICS.md](G8_METRICS.md#b--benchmarks-roadmap-item-1). Script: `docs/procedural/smoke/g8_benchmark.py` (commit `77722ab`).

```text
cmd /c build_ninja.bat
python docs/procedural/smoke/g8_benchmark.py --output scratchpad/NEW_DIR [--record-2000] [--compare OLD/benchmark.tsv]
```

Each run starts a fresh private `rme.exe` with an application-entry probe that drives the real Generate Area dialog (Preview, Place, Undo, Redo). Memory is sampled from the process (working set and private bytes, about every 1 ms and at step boundaries) and reported as the increase over the value right before the step. The generator's own estimate is reported beside it.

## I70 baseline (2026-11-26)

| Item | Value |
|---|---|
| CPU | Intel Core i7-11850H, 8 cores / 16 threads |
| RAM | 32 GiB |
| GPU | Intel UHD Graphics |
| Disk | Samsung PM991a NVMe 512 GB |
| OS | Windows 11 Pro 10.0.26300 |
| Power | mains, Balanced plan |
| Build | `build_ninja.bat` (MSVC x64 Release) |
| Client | 10.98 (1098-BlackTek) |
| Commit | `77722ab`, tracked tree clean |

Seed 1729, N=1, 5 runs per case (2000×2000: 1 run). "Several floors" wrote 3 Z levels in every case. Run A (`--record-2000`); medians:

| Case | Preview | Place | Undo | Redo | Preview WS added | Preview private added | Generator estimate | Longest GUI step (max) | Preview max/min |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 100², 1 floor | 486 ms | 27 ms | 2 ms | 4 ms | 3.9 MiB | 4.5 MiB | 17.6 MiB | 24 (26) ms | 1.35 |
| 100², several | 746 ms | 56 ms | 2 ms | 2 ms | 7.5 MiB | 7.8 MiB | 33.3 MiB | 25 (26) ms | 1.26 |
| 500², 1 floor | 2.40 s | 179 ms | 27 ms | 30 ms | 70.8 MiB | 72.6 MiB | 418 MiB | 31 (36) ms | 1.24 |
| 500², several | 3.44 s | 249 ms | 30 ms | 33 ms | 135 MiB | 131 MiB | 788 MiB | 36 (37) ms | 1.43 |
| 1000², 1 floor | 8.00 s | 702 ms | 104 ms | 120 ms | 275 MiB | 279 MiB | 1.63 GiB | 73 (102) ms | 1.26 |
| 1000², several | 10.85 s | 885 ms | 115 ms | 131 ms | 521 MiB | 541 MiB | 3.06 GiB | 80 (98) ms | 1.12 |
| 2000², 1 floor (record) | 34.0 s | 2.76 s | 459 ms | 572 ms | 1.07 GiB | 1.10 GiB | 6.49 GiB | 372 ms | – |
| 2000², several (record) | 49.0 s | 3.62 s | 452 ms | 524 ms | 2.02 GiB | 2.10 GiB | 12.2 GiB | 387 ms | – |
| M06 100², 1 floor | 439 ms | 25 ms | 1 ms | 2 ms | 2.2 MiB | 2.2 MiB | 21.3 MiB | 27 (34) ms | 1.37 |

Run B (without 2000²) gave Preview medians within 12 % of run A and memory within 1 %; Place at 500² 1 floor differed most (235 ms against 179 ms); its Preview max/min ranged 1.10–1.43.

## Evaluation against G8_METRICS

- **B1: PASS.** One command, TSV with one row per run and the hardware header.
- **B2: PASS.** This file.
- **B3: PASS.** Runs A and B gave identical fingerprints for all 7 shared cases. The script's `--compare` reported a mismatch only because run A also contained the 2000² cases; the 7 shared rows were compared directly and are identical.
- **B4: PASS.** Largest Preview max/min 1.43 (limit 1.5).
- **B5: PASS.** No out-of-memory refusal; 2000² several floors finished.
- **Table B thresholds: all PASS** on medians. Largest margins used: 1000² 1 floor GUI step 73 ms of 100 ms (one run reached 102 ms), 500² several floors GUI step 36 ms of 50 ms. Several floors / 1 floor ratio at most 1.93 (memory, 500²).

## Observations for O (not yet decisions)

- The generator's memory estimate is 5.6–6.4 times the measured increase. It decides when a series is refused, so it limits the area more than memory does.
- At 2000² the longest GUI-thread step is 372–387 ms, far above the 50 ms target of I61; at 1000² single runs touch 100 ms.
- Preview time grows a little faster than area (1000² 1 floor is 3.3× 500²; area is 4×), so there is no sign of a super-linear step up to 1000².

## Not verified

- Peak memory inside a step is sampled every ~1 ms; a shorter spike can be missed.
- The memory increase of Place/Undo/Redo reflects the state after Preview; memory freed after Preview is not reported separately.
- Seeds other than 1729, N > 1 and other clients.
- The 2000² cases ran once.

## I73 — preview tick optimization (2026-11-27)

Baseline `scratchpad/i73-before` (commit `1876c90`) and result runs on the same machine and day, full script with `--record-2000` (5 runs per case, 2000²: 1 run). Medians; fingerprints identical in every case (B3).

Instrumented runs (not committed) showed where the GUI thread waits and blocks:

- `OnPreviewTick` ran one `advance()` (≤ 8 ms slice) per `wxTimer::StartOnce(1)`, and on Windows that timer fires about 15 ms later, so most of Preview was idle waiting.
- The longest single step at 2000² (about 290 ms) was `TerrainPreview::currentFingerprint()`, one pass over all changes at the end of `prepareTerrainPreviewSteps`.

Changes:

1. `575164b` refactor: the fingerprint scan split into `beginFingerprint` / `continueFingerprint` (same hash).
2. `b3953e3` the fingerprint scan runs in the same 8 ms slices as the rest of the preview.
3. `9ba3e48` one timer tick runs steps until 16 ms have passed. `gui_step_ms` is now measured per tick (what the GUI sees), not per step, so small sizes show a higher value by construction.

| Case | Preview before → after | GUI step before → after | Place before → after |
|---|---:|---:|---:|
| 100², 1 floor | 433 → 199 ms (−54 %) | 24 → 32 ms | 30 → 32 ms |
| 100², several | 659 → 393 ms (−40 %) | 23 → 36 ms | 57 → 57 ms |
| 500², 1 floor | 1.78 → 1.60 s (−10 %) | 26 → 40 ms | 185 → 189 ms |
| 500², several | 3.00 → 2.44 s (−19 %) | 27 → 36 ms | 249 → 254 ms |
| 1000², 1 floor | 7.25 → 6.44 s (−11 %) | 71 → 63 ms | 692 → 701 ms |
| 1000², several | 9.56 → 8.89 s (−7 %) | 76 → 69 ms | 850 → 865 ms |
| 2000², 1 floor (1 run) | 28.9 → 25.1 s (−13 %) | 290 → 255 ms | 2.72 → 2.94 s |
| 2000², several (1 run) | 41.6 → 36.4 s (−13 %) | 290 → 234 ms | 3.40 → 3.49 s |
| M06 100², 1 floor | 591 → 215 ms (−64 %) | 22 → 32 ms | 28 → 32 ms |

Memory columns changed by at most 0.1 MiB except M06 (2 MiB, +9 %, rounding of a 2 MiB value). Undo/Redo stayed within the per-run range of the baseline.

Rejected attempts, measured:

- Fingerprint slicing alone: GUI step −14 % to −24 % at 1000²/2000², but Preview +9 % to +16 %, because every extra slice waited for a timer tick.
- `CallAfter` instead of the timer: Preview −39 % to −75 %, but `wxYield` and idle processing drain the pending-event queue until it is empty, so the whole Preview ran without returning to the message loop. R1, R3 and R4 failed (Cancel never reached a running Preview). Reverted.
- A 24 ms tick budget: Preview −16 % to −60 %, but the GUI step at 500² several reached 50 ms (limit < 50 ms).

Evaluation (G8_METRICS O):

- **O1/O3 PASS.** Before/after on the same machine; numbers above.
- **O2 PARTIAL.** Improvement ≥ 15 % on Preview at 100², M06 and 500² several; 7–13 % elsewhere. Columns worse by more than 5 %: GUI step at 100²/500² (by the new per-tick measurement; all under the 50 ms limit), Place at 100² (+2 ms) and at 2000² 1 floor (+8 %, one run). Accepted because every B threshold still holds.
- **O4 PASS.** Fingerprints identical (B3), G5 logs identical, SUITE_PASS, LEARNING_DIALOG_PASS, G8_ROBUSTNESS_PASS.
- The 2000² longest step is still 234–255 ms: other unsliced stages remain (level world post-processing after the reachability worker, about 200–250 ms; the stage after the repair worker, about 200 ms). Not changed in I73.

Not verified: the memory estimate (about 6× the measured increase) was not changed — it caps nothing below `maxSide` 2000 (2000² several floors estimates 12.2 GiB of the 20 GiB budget), so tightening it brings no measurable gain and would weaken a safety bound; 2000² ran once per case; other machines and Windows timer resolutions; manual interaction during Preview.
