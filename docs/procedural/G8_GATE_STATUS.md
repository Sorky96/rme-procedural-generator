# G8 — gate status

**G8 open.** Criteria: [G8_METRICS.md](G8_METRICS.md) (`1428fa9`). G7 closed with debt (`70357aa`).

## I70 — benchmarks (2026-11-26)

Criteria: [G8_METRICS.md, B](G8_METRICS.md#b--benchmarks-roadmap-item-1). Script by Codex in a worktree, cherry-picked as `77722ab` after review; results in [G8_BENCHMARKS.md](G8_BENCHMARKS.md).

1. **Benchmarks: PASS.** B1–B5 and every table B threshold met on medians of 5 runs. 1000² several floors: Preview 10.9 s, Place 0.9 s, 521 MiB working set added, longest GUI-thread step 80 ms (limit 100). Two complete runs gave identical fingerprints for all shared cases.
2. **GUI probe: PASS** (`--learn --visible`, client 1098, `LEARNING_DIALOG_PASS`, empty stderr).
3. **Identity: PASS.** G5 `--i47` `G5_GATE_PASS`, 16/16 logs identical to I69 apart from timings.
4. **Regression: PASS.** `g5_run_suite.py --probes` `SUITE_PASS`, core 26/26, Commit and Surface probes PASS.

Production change: one `friend` declaration in `terrain_generator_dialog.h` so the probe reads finished Preview metrics; no behaviour change.

Found for O: the generator's memory estimate is about 6 times the measured increase, and at 2000² the longest GUI-thread step is 372–387 ms.

Not verified: memory spikes shorter than ~1 ms; seeds other than 1729, N > 1, other clients; 2000² repeated (1 run each). The script's `--compare` treats extra cases as a mismatch, so B3 was checked on the shared rows by hand.
