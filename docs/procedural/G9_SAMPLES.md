# G9 sample profiles, presets, and demo

The [sample package](../../data/procedural/samples/) includes the Temperate and Snow
profiles, five biome presets, a multi-floor preset, and a generated OTBM demo.
The [provenance](../../data/procedural/samples/PROVENANCE.md) records how the
editor generated and learned the samples. Use them to try the workflow, then
learn profiles from your own maps.

With the matching 10.98 client loaded, copy the two `.profile` files into
`<local data>/procedural/styles` and the six `.preset` files into
`<local data>/procedural/styles/presets`. Reopen **Map > Generate terrain...** (**Generate Terrain**) to see them.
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
py -I docs/procedural/smoke/g9_generate_samples.py --repeat
py -I docs/procedural/smoke/g9_check_samples.py --regenerate
```

Generation defaults to the 10.98 client and config from the main checkout's
`local-data/procedural-smoke/suite-commit-20261118-090105/run`. The
`--profile-data` and `--config` options select another copy of that fixture.
The runner saves the demo, reopens it, and compares the generated area tile by
tile. A fresh editor process reads the copied profiles and presets, then
previews every preset. The verification commands write to fresh directories in
the worktree's `local-data/procedural-smoke`. The generator's `--repeat`
compares both runs' packages byte for byte, including provenance. The
checker's `--regenerate` compares the profiles, presets, OTBM, and both XML
companions byte for byte against the shipped package and checks the preview
fingerprint recorded in provenance. The regenerated provenance records the
current tool commit.

The checker looks for SHA-256 matches anywhere in the main checkout's
`local-data`. Pass `--blacktek-world <directory>` to include a BlackTek world
directory in the hash scan. The checker reports when this optional scan is
skipped and fails if a supplied directory is missing or empty.

The checker always regenerates and checks the four learning rectangles. It
fingerprints every populated demo floor and independently parses the OTBM
header and tile areas to confirm the version, dimensions, and per-floor tile
counts reported by the editor. I53 reports any demo floor with fewer than its
16-window comparison threshold.

I53 reads every verified map export in the G4 reference bundle and requires
at least 16 distinct usable reference windows after applying the original
M06/M19 generic-window filter. The default bundle must cover the G4 inventory
in `local-data/procedural-smoke/g4-split/manifest.tsv`. When `local-data/maps`
exists, or when `--reference-maps <directory>` is supplied, the checker also
requires an export with matching SHA-256 for every OTBM in that directory
tree. Add verified exports for any new source maps to the bundle, or select a
bundle with `--g4-bundle`. The G4 projection uses the exported natural classes
on surface floors with at least 4,000 cells. A successful check prints
`G9_SAMPLES_PASS`.
