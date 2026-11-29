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
- **Table B thresholds: all PASS** on medians as measured in I70. **Corrected in I73:** the I70 GUI step was the longest single `advance()`, not the whole timer handler; the handler that finishes Preview (validation, full fingerprint, bitmap) was not timed. Measured whole (I73), the GUI-step threshold fails from 500² up; see I73. Largest margins used: 1000² 1 floor GUI step 73 ms of 100 ms (one run reached 102 ms), 500² several floors GUI step 36 ms of 50 ms. Several floors / 1 floor ratio at most 1.93 (memory, 500²).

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
3. `9ba3e48` one timer tick runs steps until 16 ms have passed.
4. After review: the tick ends when a step returns within 0.5 ms (a step that only polls a worker thread), so worker waits do not hold the GUI thread; and the benchmark's GUI step is now the longest **whole timer handler** since Preview was pressed (`preview_longest_tick_`), which includes the final handler that validates the preview and builds the bitmap.

Final numbers (`scratchpad/i73-after5`, commits up to the review fixes):

| Case | Preview before → after | GUI step (whole handler) | Place before → after |
|---|---:|---:|---:|
| 100², 1 floor | 433 → 346 ms (−20 %) | 31 ms | 30 → 30 ms |
| 100², several | 659 → 515 ms (−22 %) | 59 ms | 57 → 60 ms |
| 500², 1 floor | 1.78 → 1.64 s (−8 %) | 82 ms | 185 → 190 ms |
| 500², several | 3.00 → 2.47 s (−18 %) | 143 ms | 249 → 252 ms |
| 1000², 1 floor | 7.25 → 6.21 s (−14 %) | 284 ms | 692 → 683 ms |
| 1000², several | 9.56 → 9.01 s (−6 %) | 438 ms | 850 → 846 ms |
| 2000², 1 floor (1 run) | 28.9 → 25.0 s (−14 %) | 1134 ms | 2.72 → 2.84 s |
| 2000², several (1 run) | 41.6 → 35.4 s (−15 %) | 1695 ms | 3.40 → 3.49 s |
| M06 100², 1 floor | 591 → 417 ms (−29 %) | 29 ms | 28 → 30 ms |

The GUI-step column cannot be compared with the baseline: the baseline value was the longest single step. Before the review fix the same build measured per batch gave 32–77 ms up to 1000²; the difference to the table is the final handler, which existed before I73 and was never timed. Memory columns unchanged (≤ 0.1 MiB, M06 rounding of a 2 MiB value). Undo/Redo within the per-run range of the baseline except 2000² Undo +6 % (one run).

Rejected attempts, measured:

- Fingerprint slicing alone: Preview +9 % to +16 % at 1000²/2000², because every extra slice waited for a timer tick.
- `CallAfter` instead of the timer: Preview −39 % to −75 %, but `wxYield` and idle processing drain the pending-event queue until it is empty, so the whole Preview ran without returning to the message loop. R1, R3 and R4 failed. Reverted.
- A 24 ms tick budget: the per-batch step at 500² several reached 50 ms.
- Batching without the worker-wait exit: Preview −7 % to −64 %, but it polled worker threads on the GUI thread for up to 16 ms per tick (review finding).

Evaluation (G8_METRICS O):

- **O1/O3 PASS.** Before/after on the same machine; fingerprints identical, G5 logs identical, SUITE_PASS, LEARNING_DIALOG_PASS, G8_ROBUSTNESS_PASS.
- **O2 FAIL.** ≥ 15 % only at 100², M06, 500² several and 2000² several; 6–14 % elsewhere; Undo at 100² (1→2 ms) and 2000² (+6 %, one run) are worse by more than 5 %. Kept because Preview is faster in every case, the generated output is identical and robustness passes; this is a deviation from O2, not a pass.
- **O4 NOT VERIFIED / FAIL on the step limit.** Whether the first candidate image appears before an N > 1 series finishes was not observed. The table-B GUI-step limit fails from 500² up once the whole handler is timed.
- **New debt:** the handler that completes a Preview runs the validation (including another full fingerprint scan) and the bitmap build in one GUI-thread call: 143 ms at 500² several, 438 ms at 1000² several, 1.7 s at 2000². It needs to be split into steps like the preparation; not done in I73.

Not verified: the memory estimate (about 6× the measured increase) was not changed — it caps nothing below `maxSide` 2000 (2000² several floors estimates 12.2 GiB of the 20 GiB budget), so tightening it brings no measurable gain and would weaken a safety bound; 2000² ran once per case; other machines and Windows timer resolutions; manual interaction during Preview; which part of the final handler costs most (not profiled).

## I74 — completing-handler steps (2026-11-27)

Before: `scratchpad/i73-after5` (whole-handler GUI step). After: `scratchpad/i74-b`. Same machine, same script (`--record-2000`, 5 runs, 2000²: 1 run). Fingerprints identical (B3).

Profile first (O5, instrumented build, not committed), the handler that completes a candidate at 1000² 1 floor / 1000² several / 2000² several:

| Part | 1000², 1 floor | 1000², several | 2000², several |
|---|---:|---:|---:|
| Target validation (source-map compare, fingerprint per floor) | 97 ms | 187 ms | 630 ms |
| Freeing the finished result (`prepared_.reset()`, Tile/Item destructors) | 112 ms | 169 ms | 734 ms |
| Preview bitmap | 42 ms | 42 ms | 178 ms |
| Thumbnail and comparison image | 11 ms | 11 ms | 48 ms |
| hardFail, fingerprints, score | 0 ms | 0 ms | 0 ms |

Changes:

1. `e4cc99a`, `64ff405`: a finished result is moved to a release queue and its preview and source tiles are freed in parts of up to 16 ms per tick, before the next step runs (two results are never held). Destruction stays on the GUI thread: `Tile` and `Item` destructors notify the Lua lifetime registry.
2. `368b85b` (refactor), `28cc7b5`, `aaa0e8b`: the target validation runs as steps (`validateTerrainTargetSteps`): the source-map compare goes 16 rows at a time and the fingerprint 1024 changes at a time, about 8 ms per step. Before every resume the target editor is looked up again and the map/client revision stamps are rechecked; after the last step the preflight (and the selection check) runs again. Place keeps the synchronous validation directly before mutating.

| Case | GUI step (whole handler) before → after | Preview before → after |
|---|---:|---:|
| 100², 1 floor | 31 → 27 ms | 346 → 350 ms (+1 %) |
| 100², several | 59 → 59 ms | 515 → 603 ms (+17 %) |
| 500², 1 floor | 82 → 41 ms | 1.64 → 1.80 s (+10 %) |
| 500², several | 143 → 80 ms | 2.47 → 2.51 s (+2 %) |
| 1000², 1 floor | 284 → 69 ms | 6.21 → 6.33 s (+2 %) |
| 1000², several | 438 → 76 ms | 9.01 → 9.28 s (+3 %) |
| 2000², 1 floor (1 run) | 1134 → 270 ms | 25.0 → 27.8 s (+11 %) |
| 2000², several (1 run) | 1695 → 259 ms | 35.4 → 37.9 s (+7 %) |
| M06 100², 1 floor | 29 → 28 ms | 417 → 485 ms (+16 %) |

Memory, Place, Undo and Redo within the baseline run ranges (2000² Redo +6 %, one run).

Evaluation:

- **Table B GUI step:** 1000² PASS (69 and 76 ms, limit 100; one 1000² 1 floor run reached 113 ms). 500² 1 floor PASS (41 ms). **500² several FAIL (80 ms, limit 50)**, **100² several FAIL (59 ms, limit 50)**. 2000² 259–270 ms (no limit; recorded).
- **O2 FAIL:** the target (GUI step) improves by 44–85 % from 500² up, but Preview is slower by 2–17 % (more ticks, each waiting for the timer).
- **O3 PASS:** fingerprints identical; G5 logs identical; SUITE_PASS, LEARNING_DIALOG_PASS, G8_ROBUSTNESS_PASS (all six).

Review (Codex, medium) and fixes (`540c93d`, `e782b5c`, `bbfd809`):

- Cancel, Close and switching to another candidate no longer free a large result in one GUI event: the result goes to the release queue, drained by its own timer when no preview job runs.
- A release call checks its deadline before every chunk of 1024 tiles, so it overruns the 16 ms target by at most one chunk (not a hard limit).
- The stepped fingerprint now rechecks the map and client stamps after every resume, like the row compare.
- Known limit, documented in `terrain_validation.h`: a location edit that does not advance the map revision (adding a waypoint to an existing tile) on a row the stepped validation already compared is not seen by it. Place runs the synchronous validation before mutating, which compares every row again and refuses it, so nothing stale is written; the gallery can show such a candidate as validated until Place.
- Rerun after the fixes: `ctest` 28/28, G8_ROBUSTNESS_PASS (R4 private growth 47 MiB of 64), SUITE_PASS, LEARNING_DIALOG_PASS, G5_GATE_PASS (16/16 logs identical), benchmark `scratchpad/i74-c` within ±11 % of `i74-b` on every Preview median and ±6 % on the GUI step, fingerprints identical.

Not verified: what remains in the 59–80 ms ticks at 100²/500² several and the 260 ms ticks at 2000² (expected: bitmap build, thumbnail scaling, report and list updates; not profiled after the change); a map edit or tab switch exactly during the stepped validation (covered by the revision recheck in code, not by a probe); manual GUI use.

## G8 closing fixes (2026-11-29)

Profiled with temporary timers (removed before commit). The remaining long ticks at 100² and 500² came from the item
catalog fingerprint (`fingerprintGenerationAssets`, about 12 ms whatever the area size): the stepped validation
computed it once per floor inside one step (37–40 ms for three floors), each floor's preview build computed it in the
same step as the snapshot check, and the last validation step and `FinishCandidate` (bitmap, thumbnail, report, about
20 ms) shared one timer handler.

Changes (`e6bf618`, `a3aa33f`, style `0f919fd`): the validation computes the fingerprint once for all floors as its own
step; the preview build suspends after it and before the plan and source hashes; `FinishCandidate` runs in the tick
after the validation.

Run `scratchpad/g8fix-bench` against `scratchpad/i74-c` (same machine, five runs per case, one at 2000²), medians:

| Case | GUI step I74 (ms) | GUI step now (ms) | Threshold | Preview I74 (ms) | Preview now (ms) |
|---|---|---|---|---|---|
| M06 100² one | 28 | 17 | 50 | 463 | 483 |
| 100² one | 27 | 22 | 50 | 386 | 402 |
| 100² several | 59 | 26 | 50 | 594 | 571 |
| 500² one | 41 | 28 | 50 | 1693 | 1762 |
| 500² several | 81 | 31 | 50 | 2538 | 2520 |
| 1000² one | 65 | 62 | 100 | 6377 | 6569 |
| 1000² several | 78 | 69 | 100 | 9192 | 8824 |
| 2000² one (1 run) | 260 | 257 | recorded | 26128 | 26848 |
| 2000² several (1 run) | 252 | 251 | recorded | 36866 | 37558 |

- **GUI-step thresholds: PASS** from 100² to 1000² on every run (largest single run: 500² several 32 ms, 1000² several
  76 ms). 2000² stays recorded only (about 250 ms; not profiled).
- Preview within the run-to-run spread (−4 % to +4 % on medians); B3 fingerprints match; all runs PASS.
- O2 stays a recorded deviation from I73/I74 (it is about Preview gains, which this change does not claim).

After the review of these fixes (`4361811`, `e38b45b`: the catalog fingerprint is also computed as the last validation
step), run `scratchpad/g8r2-bench`, GUI-step medians: M06 27 ms, 100² one 26, 100² several 27, 500² one 31, 500² several
33, 1000² one 75 (largest run 90), 1000² several 72, 2000² 289 / 314 (one run each). All thresholds still PASS; B3
fingerprints match; Preview medians within the run-to-run spread.
