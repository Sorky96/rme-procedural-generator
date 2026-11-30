# G8 — gate status

**G8 closed (2026-11-29).** Criteria: [G8_METRICS.md](G8_METRICS.md) (`1428fa9`). G7 closed with debt (`70357aa`).

## I70 — benchmarks (2026-11-26)

Criteria: [G8_METRICS.md, B](G8_METRICS.md#b--benchmarks-roadmap-item-1). Script by Codex in a worktree, cherry-picked as `77722ab` after review; results in [G8_BENCHMARKS.md](G8_BENCHMARKS.md).

1. **Benchmarks: PASS.** B1–B5 and every table B threshold met on medians of 5 runs. 1000² several floors: Preview 10.9 s, Place 0.9 s, 521 MiB working set added, longest GUI-thread step 80 ms (limit 100). Two complete runs gave identical fingerprints for all shared cases.
2. **GUI probe: PASS** (`--learn --visible`, client 1098, `LEARNING_DIALOG_PASS`, empty stderr).
3. **Identity: PASS.** G5 `--i47` `G5_GATE_PASS`, 16/16 logs identical to I69 apart from timings.
4. **Regression: PASS.** `g5_run_suite.py --probes` `SUITE_PASS`, core 26/26, Commit and Surface probes PASS.

Production change: one `friend` declaration in `terrain_generator_dialog.h` so the probe reads finished Preview metrics; no behaviour change.

Found for O: the generator's memory estimate is about 6 times the measured increase, and at 2000² the longest GUI-thread step is 372–387 ms.

Not verified: memory spikes shorter than ~1 ms; seeds other than 1729, N > 1, other clients; 2000² repeated (1 run each). The script's `--compare` treats extra cases as a mismatch, so B3 was checked on the shared rows by hand.

## I71 — robustness tests (2026-11-26)

Criteria: [G8_METRICS.md, R](G8_METRICS.md#r--robustness-tests-roadmap-item-3). GUI part mine: `6f831f4` (shared probe helpers, refactor), `7659905` (`tests/test_procedural_robustness_gui.cpp`, runner `g8_robustness.py`). Core part by Codex in a worktree, reviewed and cherry-picked: `48daf20`, `1fa3603` (fixes), `f14ccff` (`tests/test_procedural_robustness.cpp`).

1. **GUI scenarios: PASS** (`G8_ROBUSTNESS_PASS`, client 1098).
   - R1 `R1_CANCEL_STAGES_PASS`: 1000² three floors, Cancel at 5, 25, 50, 75 and 95 % of a full Preview (11.9 s); 5/5 cancels hit a running Preview; map and Undo unchanged; the next Preview gives the same fingerprints. Stages are reached by time, not named.
   - R3 `R3_CLOSE_PASS`, `R3_TAB_SWITCH_PASS`: closing the dialog during a 1000² Preview applies nothing; a map tab opened during Preview makes Place refuse as stale.
   - R4 `R4_CANCEL_CYCLES_PASS`: 50 Preview+Cancel cycles at 500², 50/50 cancelled; private bytes grew 40 MiB from cycle 5 to 50 (limit 64; 49 MiB in an earlier run).
   - R5 `R5_AREA_LIMIT_PASS`: width and height stop at 2000; 2000² three floors finished in I70.
   - R9 `R9_APPLY_REFUSED_PASS`, `R9_RETRY_ONE_UNDO_PASS`: Place refused by a 1 MiB Undo limit changes nothing; after a new Preview within the limit, Place adds exactly one Undo and Undo restores the map.
   - R11 `R11_STALE_PASS`: a tile created inside the area after Preview makes Place refuse as stale.
2. **Core tests: PASS.** `R6_PROFILE_ITEM_IDS_PASS` (0, 65535, an ID missing from the catalog, an ID above the client item count; refusals name the ID, input bytes and folder unchanged), `R7_PROFILE_MISSING_BRUSH_PASS`, `R8_CORRUPT_FILES_PASS` (profile, preset, copy index `/2` and `/3`: truncated at three offsets, empty, seeded random bytes, wrong schema; bytes unchanged), `R10_INTERRUPTED_SAVES_PASS` (profile, preset, copy index).
3. **Bugs found and fixed.**
   - `48daf20`: a save interrupted between writing the temporary file and the rename left its lock directory behind, and every later save of that kind reported "busy" forever. Saves now hold an OS file lock that is released when the process ends.
   - `1fa3603`: profiles with item ID 0, unknown or out-of-range items, missing brushes or a truncated last row were offered; they are now refused with a named reason. Profiles saved by the editor always end with a newline, so existing files still load.
4. **Identity: PASS.** G5 `--i47` `G5_GATE_PASS`, 16/16 logs identical to I70 apart from timings.
5. **Regression: PASS.** `g5_run_suite.py --probes` `SUITE_PASS`, core 27/27, Commit and Surface probes; `--learn --visible` `LEARNING_DIALOG_PASS`. The benchmark probe after the helper refactor gave the I70 fingerprints at 100².

6. **Review (Codex, medium): done, probe strengthened** (commit after `592b3f8`). Every cancel in R1 and the 5th/50th sample in R4 must hit a running Preview (rerun: 5/5, and 50 of 50 attempts with 12 MiB growth). R3 checks that Close itself ends the dialog, that Preview was running at the tab switch, that the new tab is active, and that the second map and its Undo stay unchanged. R9 checks the Undo-limit message. R11 adds a forced client reload (`R11_ASSET_RELOAD_PASS`: asset revision advanced, map revision unchanged, Place refused as stale). A sentinel tile outside the area is compared after every scenario. `waitFor` checks its deadline after the last poll too. Not changed: R5 still checks only the clamped controls (the area guard behind Preview is not reached with 2001); R9 starts with an empty history and retries with a generator Place, not a manual edit; selection contents are not compared; named Preview stages are not observable from the GUI, so R1 cancels by time.

Probe errors found while writing the GUI probe (not generator bugs): a repeated Preview with unchanged settings reuses the series (I65), so each cancel cycle needs a new seed; `IsModal()` stays true after `EndModal`, so a Place is detected by the return code.

Not verified:
- R9 prepare failure in this probe: the preparation budget is a fixed 20 GiB and the series budget counts only candidate images, so no dialog setting reaches a prepare refusal (16 candidates at 2000² three floors ran over 5 minutes). Prepare and apply faults are covered by the G1 allocator-injection probes (`test_procedural_dialog_refusals.cpp`, `test_procedural_preview.cpp`), which were not rerun for G8.
- R6 for presets (they store brush names, not item IDs) and copy indices (no item IDs).
- R10 with a real process kill; R10 on Linux/macOS locking.
- How the new profile refusal reasons (`ProfileOffer::problems`) are shown in the GUI; the dialog only counts unusable profiles today.

## I72 — CI (2026-11-27)

Workflow `.github/workflows/procedural-ci.yml` (commits `cdfbc33`, `756b044`, delegated to Codex, reviewed and cherry-picked). The workflows removed in PR #2 stay removed.

| Criterion | Result |
|---|---|
| C1 Windows x64 build | Implemented: `windows-latest`, MSVC x64, Ninja, vcpkg file binary cache keyed by MSVC version and `vcpkg.json`. Not run on GitHub yet. |
| C2 core tests | PASS locally: `ctest -R ^test_procedural_` 28/28 (27 + the new smoke). CI builds only `rme` and the procedural tests, because `test_universal_rotator` has an existing linker error. |
| C3 headless smoke | PASS locally: `test_procedural_ci_smoke` checks committed fingerprints for 100² surface and 500² surface + cave + exits + upper storeys, using only the procedural core (no client data). |
| C4 format check | PASS locally against `origin/master`: clang-format 20.1.7 checks only added or modified lines (`.github/scripts/check_cpp_format.py`, 3 unit tests); a fix that reaches into an unchanged legacy line (old tab indentation) is not counted. The G8 lines were formatted in a separate style commit (`4946be6`: whitespace, line wrapping, include order and braces added by `InsertBraces`; `rme` builds and 28/28 core tests pass after it). |
| C5 artifact zip | Verified locally (editor, DLLs, VC runtime, assets, data). Upload not verified. |
| C6 failing run proven | BLOCKED: needs a hosted run; locally a wrong fingerprint made CTest fail. |
| C7 wall time ≤ 45 min | BLOCKED: hosted timing unmeasured; job has `timeout-minutes: 45` and writes elapsed time and cache state to the summary. |

Not verified: any GitHub-hosted run; the suite, learn probe and G5 after the style commit (only `ctest` ran); cold vcpkg build time; the format job on a real PR.

## I73 — optimization (2026-11-27)

Details and the full table: [G8_BENCHMARKS.md](G8_BENCHMARKS.md#i73--preview-tick-optimization-2026-11-27).

- Commits `575164b` (refactor), `b3953e3`, `9ba3e48`; review fixes: worker-wait exit from the tick batch, whole-handler GUI-step measurement, format-check fixes (committed blobs, Git-quoted paths), `<windows.h>` before `<psapi.h>`, formatting of the I73 lines.
- Preview −6 % to −29 % (median), fingerprints identical.
- **O2 FAIL** (gains below 15 % in several cases, small Undo regressions); kept as a recorded deviation.
- **B GUI-step threshold FAIL from 500² up** once the whole timer handler is timed (143 ms at 500² several, 438 ms at 1000² several, 1.7 s at 2000²). The cost is the handler that completes Preview (validation with a full fingerprint scan, bitmap build); it predates I73 and the I70 measurement did not include it. The I70 B result is corrected in G8_BENCHMARKS.md.
- Verification on the review-fix commits: G8_ROBUSTNESS_PASS (all six), SUITE_PASS, LEARNING_DIALOG_PASS, G5_GATE_PASS with 16/16 logs identical to I71, `ctest` 28/28. One earlier R1 run on the 24 ms variant missed the 95 % cancel; reruns passed, so R1's 95 % point is timing-sensitive.
- Review (Codex, medium): 6 findings, all addressed (O2/O4 labels corrected as above).

Not verified: the memory estimate was left unchanged (reason in the benchmark file); first candidate image before an N > 1 series finishes (O4); which part of the completing handler costs most; manual GUI interaction during Preview.

## I74 — completing-handler steps (2026-11-27)

Details: [G8_BENCHMARKS.md](G8_BENCHMARKS.md#i74--completing-handler-steps-2026-11-27).

- Profiled first: target validation (97–630 ms) and freeing the finished result (112–734 ms) dominated the handler that completes a candidate; bitmap 42–178 ms.
- Freeing is queued and done in 16 ms parts before the next step; the target validation runs in steps with the editor and revision stamps rechecked on every resume and the preflight repeated at the end. Place still validates synchronously before mutating.
- GUI step (whole handler): 1000² 438 → 76 ms (PASS, limit 100), 500² several 143 → 80 ms (FAIL, limit 50), 100² several 59 ms (FAIL), 2000² 1.7 s → 259 ms.
- Preview +2 % to +17 %; O2 FAIL as a recorded deviation.
- Verification: `ctest` 28/28, G8_ROBUSTNESS_PASS, SUITE_PASS, LEARNING_DIALOG_PASS, G5_GATE_PASS with 16/16 logs identical to I71.

Review (Codex, medium) and fixes (`540c93d`, `e782b5c`, `bbfd809`):

- Cancel, Close and switching to another candidate no longer free a large result in one GUI event: the result goes to the release queue, drained by its own timer when no preview job runs.
- A release call checks its deadline before every chunk of 1024 tiles, so it overruns the 16 ms target by at most one chunk (not a hard limit).
- The stepped fingerprint now rechecks the map and client stamps after every resume, like the row compare.
- Known limit, documented in `terrain_validation.h`: a location edit that does not advance the map revision (adding a waypoint to an existing tile) on a row the stepped validation already compared is not seen by it. Place runs the synchronous validation before mutating, which compares every row again and refuses it, so nothing stale is written; the gallery can show such a candidate as validated until Place.
- Rerun after the fixes: `ctest` 28/28, G8_ROBUSTNESS_PASS (R4 private growth 47 MiB of 64), SUITE_PASS, LEARNING_DIALOG_PASS, G5_GATE_PASS (16/16 logs identical), benchmark `scratchpad/i74-c` within ±11 % of `i74-b` on every Preview median and ±6 % on the GUI step, fingerprints identical.

Not verified: the remaining 59–80 ms ticks at 100²/500² several and 260 ms at 2000² (not profiled after the change); a map edit during the stepped validation (no probe); manual GUI use.

## I75 — OTS save/load (2026-11-27)

Server: BlackTek (`C:/repo/ProjectSorky/BlackTek-Server`, commit `4f82d1b13`), client 10.98 (`1098-BlackTek`, the same items as RME). The Docker server was not touched.

1. RME side (`tests/test_procedural_ots_export.cpp`, runner `docs/procedural/smoke/g8_ots_export.py`, commit `962c4a3`): on a copy of `data/world/forgotten.otbm` the probe found the first free 500×500 area (x 610–1109, y 10–509, a 10-tile empty margin), generated it with seed 1729 (paths, buildings with storeys, walls, cave entrances, repair), placed it, saved `generated.otbm`, reopened the saved file and compared the area on floors 0–15 tile by tile: **ROUNDTRIP_PASS**; the whole-map tile count is equal too.
2. Server side (`docs/procedural/smoke/g8_blacktek_region_probe.cpp`, runner `g8_blacktek_region.py`, commit `f9743d2`, delegated to Codex and cherry-picked): BlackTek's own `IOMap::loadMap`, built from fresh per-source objects of the current server sources (MSVC 14.44, no unity; the server `.vcxproj` lists stale sources, so the objects were compiled directly), loaded `generated.otbm`: **LOAD_OK**, empty stderr.

| Floor | RME tiles / ground / items | BlackTek tiles / ground / items |
|---|---|---|
| 6 (upper storeys) | 1842 / 1842 / 828 | 1842 / 1842 / 828 |
| 7 (surface) | 250 000 / 250 000 / 37 862 | 250 000 / 250 000 / 37 862 |
| 8 (cave) | 29 902 / 27 035 / 15 378 | 29 902 / 27 035 / 15 378 |
| 0–5, 9–15 | 0 | 0 |

Items are top-level items without ground; container contents are not counted (the generator places none).

- **S1 PASS** (server source and client available).
- **S2 loader part PASS**: no load errors, identical tile, ground and item counts on every floor.
- **S2 client part PASS** (2026-11-29, checked by the user): the BlackTek server started with `generated.otbm` as `forgotten.otbm`, and the 10.98 client showed the area at the visit points (ground, no items, nearest the area centre): surface 860, 260, 7; cave 860, 320, 8; upper storey 944, 266, 6. A first start failed only because the copied file was named `forgotten.otbm.otbm`.

Review (Codex, medium) and fixes (`114bebe`, `886391c`, `7d536fb`):

- The free-area scan covered two offset 500x500 squares and missed two corners of the 10-tile margin; it now scans the whole 520x520 square on floors 0-15. The rerun found the same origin 610, 10.
- `ROUNDTRIP_PASS` now also requires every tile outside the generated area of the reopened `generated.otbm` to equal a fresh load of the server map copy, in both directions (before, only the total tile count was compared).
- The BlackTek runner takes the RME report (`--expect`), refuses a different region, fails on loader stderr output and compares every floor, printing `G8_BLACKTEK_MATCH`.
- Companion staging copies only `<map>-*.xml` files, so a directory with the map prefix (possibly holding the output) is never copied; the private marker is checked before the report file is opened.
- Not changed: companion names. RME takes the house, spawn and zone file names from the map header, so the renamed copy `source.otbm` still finds them.
- Rerun: G8_OTS_EXPORT_PASS (same origin, counts and visit points), G8_BLACKTEK_MATCH, empty loader stderr.
- Still not compared: house, spawn, town and zone records as records (only through tiles), and BlackTek content per coordinate (counts only).

Not verified: a full walk of the area in the client; server start-up beyond the map loader (spawns, houses, zones activation, database); whether the visit points are reachable on foot from each other (they were picked as plain ground, not by path); other seeds and areas.

## G8 closing fixes (2026-11-29)

1. GUI step (see `G8_BENCHMARKS.md`, "G8 closing fixes"): the item catalog fingerprint now has its own step, shared by
   all floors of a validation, and the candidate is finished in the tick after its validation. 100² several 59 → 26 ms,
   500² several 81 → 31 ms (medians): **the 50 ms threshold passes at 100² and 500², and 100 ms at 1000²**. 2000² stays
   about 250 ms, recorded.
2. Stepped validation and register edits (`6a3bab8`): edits that do not advance the map revision (a waypoint added to an
   existing tile) were missed on rows compared before a suspension. The validation now fingerprints the waypoint, town,
   house exit and spawn registers when it starts and compares them after every resume; new probe case
   `stepped_validation_registers` (suspend, add a waypoint, expect StaleMap).
3. Rerun: SUITE_PASS (with Commit and Surface probes), LEARNING_DIALOG_PASS, G5
   `--i47` 16/16 logs identical to I74, benchmark all runs PASS with B3 fingerprints matching, changed-line format check
   PASS, `ctest -R ^test_procedural_` 28/28, G8_ROBUSTNESS_PASS.

Correction: the first record of this section listed `stepped_validation_registers PASS` under the suite. That string
came from the compiled probe object, not from a run: the case is in the `--preview` probe, which the suite does not run.
It was run for the review fixes below.

Review (Codex, medium), 6 findings, and fixes (`4361811`, `e38b45b`):

- The catalog fingerprint could be stale after its own step: an item edit that leaves the asset epoch unchanged while
  the validation is suspended was not seen. It is now computed again as the last step and must equal the first. A
  catalog change during a preview build is seen there too, since the validation compares with the fingerprint the
  preview stored.
- The register fingerprint missed a waypoint replaced in place (same name and position; the tile count still rises)
  and a spawn radius edit. It now also covers the location counts at register positions and the spawn radii.
- `FinishCandidate` runs a tick after the validation; a register edit in between was not seen (`SeriesCurrent()` checks
  revisions only). The dialog keeps the register fingerprint from the validation start and compares it first.
- The probe added its waypoint before any row was compared, so the row scan alone caught it. It now suspends before
  the last step, after every row was compared, and also replaces a waypoint in place. With the register comparison
  disabled the probe fails ("Stepped validation missed a waypoint added while suspended"); restored, `--preview` probe
  PASS with `stepped_validation_registers PASS`.
- `WrongThread` and `NoClient` are reported again (they had become `StaleAssets`); every resume checks stop and the map
  and client stamps before the registers.
- Not changed: the register fingerprint covers the whole map, so a register edit far from the area also refuses the
  candidate (conservative; the user generates again). Its cost is O(register entries) per resume, not measured on a
  large server map.

Rerun after the review fixes: SUITE_PASS, `--preview` probe PASS, LEARNING_DIALOG_PASS, G5 `--i47` 16/16 logs
identical to I74, `ctest -R ^test_procedural_` 28/28, G8_ROBUSTNESS_PASS, format check PASS, benchmark
`scratchpad/g8r2-bench` all runs PASS with B3 fingerprints matching. GUI step medians: M06 27 ms, 100² one 26, 100²
several 27, 500² one 31, 500² several 33 (limit 50); 1000² one 75, 1000² several 72 (limit 100; largest single run
90 ms); 2000² one run 289 / 314 ms, recorded. The extra catalog step costs about 10 ms back at 100² and M06.

Not verified: a register edit outside those four registers that does not advance the revision (none known); the
register cost on a large server map; the 2000² ticks (not profiled); manual GUI use.

## Gate summary (2026-11-29)

| Area | Result |
|---|---|
| B benchmarks | PASS: every table B threshold on medians, including the GUI step from 100² to 1000² after the closing fixes; B3 fingerprints match. |
| O optimizations | O1, O3, O4, O5 PASS. O2: the 15 % Preview gain is not reached in every case (I73, I74); **accepted by the user on 2026-11-29 as an improvement, not as debt** (the target, the GUI step, improved in every case). |
| R robustness | PASS: G8_ROBUSTNESS_PASS (R1–R11). |
| C CI | PASS on PR #12 (see "GitHub-hosted CI" below). |
| S OTS | S1, S2 PASS (BlackTek loader counts equal to RME, client visit confirmed by the user). |

O4 (`2ab9325`): the series probe (`g1_run_resolver_probe.py --series`) runs three candidates at 1000×1000;
the first image is in the gallery after 4.1 s while Preview is still running, the series ends after 17.3 s:
`O4_FIRST_IMAGE_PASS first_ms=4057 series_ms=17253 shown_at_first=1`, CANDIDATE_DIALOG_PASS. The GUI-step limit at
1000² is measured by the benchmark with N = 1; the series itself was not timed per tick.

## GitHub-hosted CI (PR #12, 2026-11-29)

| Criterion | Result |
|---|---|
| C1 Windows x64 build | PASS: run [46314305457](https://github.com/Sorky96/rme-procedural-generator/actions/runs/46314305457) on `f7c1b45` (MSVC 14.52, `windows-latest`). |
| C2 core tests | PASS: 28/28 in the same run. |
| C4 format check | PASS in the same run. |
| C5 artifact | PASS: `rme-windows-x64.zip` (41.7 MB) uploaded. |
| C6 failing run proven | PASS by the user's decision: run [46298579017](https://github.com/Sorky96/rme-procedural-generator/actions/runs/46298579017) failed on a real test crash (below) instead of a deliberately broken test. |
| C7 wall time | PASS: 12 min 45 s with a warm vcpkg cache. Cold cache: about 44 min to the test step (the first cold run was cancelled at the former 45 min job limit, raised to 150 min in `4365963`). |

The first hosted runs crashed in `test_procedural_reachability` (`placeFords`, repair mode). The `cdb` stack and
disassembly from a temporary CI step showed MSVC 14.52 (x64 Release) using the whole 8-byte
`std::optional<uint32_t>` (value and engaged flag) as the index in `labels->label[*repairStart]`; MSVC 14.51 and
AddressSanitizer locally showed nothing. Fixed in `f7c1b45` by holding the start as `std::optional<size_t>`; the test
also checks a reachability result before reading it. The temporary diagnostics were reverted in the same branch.

**G8 closed.** B, O, R, C and S pass; O2 accepted by the user; no critical errors known.

Not verified: other `std::optional<uint32_t>` index uses under MSVC 14.52 beyond what the 28 core tests cover;
the GUI probes, G5 `--i47` and benchmarks on the CI compiler (they need client data and stay local).
