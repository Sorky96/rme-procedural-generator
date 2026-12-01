# Procedural generator architecture

The editor opens `source/ui/dialogs/terrain_generator_dialog.cpp#TerrainGeneratorDialog` for the current map. Classic rolls weighted ground types. Natural surface builds semantic terrain, optional structures, decoration and additional floors. See [Configuration](CONFIGURATION.md) for user inputs and [Formats](FORMATS.md) for saved settings.

## Preview

1. The dialog's `ReadRequest` builds a `GenerationConfig` and a brush-based `GroundProfile`. It can capture a nonrectangular mask through `captureGenerationSelection`. The selection, map identity and loaded client assets constrain the request.
2. `source/procedural/adapter/terrain_preparation.cpp#prepareTerrainSteps` preflights bounds, masks, budgets and available floors. `captureGenerationSnapshot` captures the writable area and a clipped two-cell halo. Occupied or protected cells remain unchanged. The protection margin can exclude nearby empty cells.
3. `source/procedural/core/generation.cpp#generateTerrain` implements Classic. `source/procedural/core/surface.cpp#generateSurface` implements Natural surface. The staged adapter can run core calculations on owned data in a worker. Client brush lookups and live map access stay on the GUI thread. `StableRandom` uses local deterministic streams. The optional cave, upper-floor and access passes are described in [Extending](EXTENDING.md).
4. `resolveSurfacePlan` translates the surface into concrete items using available brushes and the existing drawing rules. `source/editor/operations/procedural_draw_operations.cpp` prepares borders against a working copy. A border requiring changes outside the writable mask can refuse the preview. The resulting `PreparedTerrain` owns its concrete changes and the information needed for revalidation, including generated floors.
5. The dialog's `StartCandidate` starts each variant. `candidateSeed` derives repeatable candidate seeds. The dialog uses `scoreCandidateMetrics` with available ranking bands and presents statistics from `terrainReportOf`. `assessCopy` checks the surface against an optional local index using rotation- and reflection-invariant windows. The gallery can rebuild the selected candidate, checking its fingerprints against the retained result.

## Validate, place and save

`validatePreparedTerrainSteps` checks that the preview still matches the inputs, current map and assets. The preview source fingerprint from `source/editor/operations/procedural_draw_operations.cpp#hashPreviewSource` covers the inputs used to prepare its concrete changes. Place rechecks the target with `validateTerrainTarget` or `validateSelectedTerrainTarget`. The map must still be the original offline map and the prepared result must be admissible.

`source/editor/operations/procedural_commit_operations.cpp#commitTerrainUnits` collects concrete changes across generated floors and applies them through the editor's undo history. `TileReservation` reserves tile locations before the swaps. `ActionQueue` publishes the result as one undoable change. Place uses the prepared changes without rerolling brushes or rerunning borders. Normal save continues through `EditorPersistence::saveMap` and the existing OTBM and companion-file writers.

## Learn and configure

`source/ui/dialogs/style_learning_dialog.cpp#StyleLearningDialog` reads surface rectangles from open maps for local learning. `fitLearningSample` fits a profile using the sampled semantics. The profile stores measured targets and tuning, and the optional copy index stores window fingerprints. The generator offers profiles compatible with the loaded client. A dialog preset stores editable settings and can select a local profile by name.

The original audit and stage-by-stage measurements are recorded in [G0](G0_FINAL_20261102.md), [G1](G1_GATE_STATUS.md) and the [G9 gate status](G9_GATE_STATUS.md).
