# G9 sample profiles, presets, and demo

The [sample package](../../data/procedural/samples/) includes the Temperate and Snow
profiles, five biome presets, a multi-floor preset, and a generated OTBM demo.
The [provenance](../../data/procedural/samples/PROVENANCE.md) records how the
editor generated and learned the samples. Use them to try the workflow, then
learn profiles from your own maps.

With the matching 10.98 client loaded, copy the two `.profile` files into
`<local data>/procedural/styles` and the six `.preset` files into
`<local data>/procedural/styles/presets`. Reopen **Generate Area** to see them.
Choose **multi-floor** to use the Temperate profile with caves, dungeons and
upper storeys. To inspect the result, open `demo.otbm` with its companion XML
files alongside it.

## Regenerate and verify

Use a secondary Windows worktree so the private probe output sits outside the
main checkout's `local-data`. Build with `build_ninja.bat` and build the
`copy_index` target from an x64 Developer Command Prompt. From the
repository root, run:

```powershell
cmake --build build-ninja --target copy_index
python docs/procedural/smoke/g9_generate_samples.py --repeat --publish
python docs/procedural/smoke/g9_check_samples.py --regenerate
```

Generation defaults to the 10.98 client and config from the main checkout's
`local-data/procedural-smoke/suite-commit-20261118-090105/run`. The
`--profile-data` and `--config` options select another copy of that fixture.
The runner saves the demo, reopens it, and compares the generated area tile by
tile. A fresh editor process reads the copied profiles and presets, then
previews every preset. Omit `--publish` to leave the package in the worktree's
`local-data/procedural-smoke` for review.

The checker looks for SHA-256 matches anywhere in the main checkout's
`local-data` and in the BlackTek world directory when present. It also runs I53
copy-guard on the saved demo surface using the private G4 reference corpus
(M01–M19) and the original M06/M19 `i53-index/2` generic-window filter.
The check uses the verified G4 surface rasters, which cover floors of at
least 4,000 cells. With `--regenerate`, it also checks the four profile
source rectangles, compares the regenerated files, and requires the preview
fingerprint from provenance. A successful check prints `G9_SAMPLES_PASS`.
