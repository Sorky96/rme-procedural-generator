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
