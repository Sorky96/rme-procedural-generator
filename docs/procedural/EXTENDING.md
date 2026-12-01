# Extending the procedural generator

## Add a biome

Add an entry to `source/procedural/core/terrain_preset.cpp#biomePresets` using the existing helper. Supply a unique display name, Classic weights, ground brushes for grass/dirt/water/rock/shore and doodad brushes for trees/bushes/stones. Use brush names from the intended client catalogs. Both selectors are populated from this list. `OnBiomeChosen` applies the primary choices and leaves unavailable brushes alone. `ReadRequest` adds a secondary grass-mix slot in Natural surface and validates the required brushes and remaining share. Test both choices with and without vegetation. Update the expected biome count and its failure text in the [terrain preset test](../../tests/test_procedural_terrain_preset.cpp), which also checks uniqueness and shipped preset round trips.

## Add a feature pass

Use `source/procedural/core/mountain_pass.cpp#placeMountainPasses` for an example of a pass that edits a semantic grid. Give an optional pass a disabled default in `SurfaceTuning`, check its input in `validateSurface`, and route the setting from `ReadRequest` if exposed in the dialog. Use `StableRandom` with a dedicated deterministic stream when the pass needs randomness, and check its stop token during long scans.

Choose the stage by what the pass consumes. `source/procedural/adapter/terrain_preparation.cpp#buildMountains` runs on surface data. For cross-floor geometry, follow the `generateCave` call inside `source/procedural/adapter/terrain_preparation.cpp#runPreparation`, or see `generatePlateau` and the building storey and dungeon code in `source/procedural/core/building_storey.cpp` and `source/procedural/core/building_dungeon.cpp`. Plan within preflight bounds, mask and protection. Account for the new pass's working buffers and retained output in the joint `PreparationBudget` before allocating them. If a new setting changes the preview, include it in `source/editor/operations/procedural_draw_operations.cpp#hashPreviewSource` so revalidation rejects a preview made with different inputs.

Pass semantic output through `resolveSurfacePlan` or the matching floor resolver. Leave item lookup, border application and editor mutation to the adapter and existing Place path. Include any new floor transitions in the plan inspected by `repairLevelReach` and verify walkability through the placed result. Add focused cases for a fixed seed, protected cells, mask holes, cancellation and relevant budgets. [Surface tests](../../tests/test_procedural_surface.cpp) and [underground tests](../../tests/test_procedural_underground.cpp) cover the corresponding stages.

## Add a metric

For a candidate shape metric, start in `source/procedural/core/candidate_score.cpp#candidateMetricsOf`. Calculate it from the semantic surface using the same measurement for learned samples and generated candidates. Add its stable name in `source/procedural/core/candidate_score.h#candidateMetricNames` and return its value at the matching index. Use an empty optional when the metric does not apply. Preserve the existing metric ordering because serialized profile bands and ranking use it. If the metric should affect ranking, deliberately update the band policy and the reference fixtures, including `learnableCandidateMetric` and `learnedCandidateBand` where applicable. Cover signedness, units, missing values and exact boundaries in the [candidate score test](../../tests/test_procedural_candidate_score.cpp).

For a preview-only statistic, add a row in `source/procedural/core/terrain_report.cpp#terrainReportOf` and test the report in the [terrain report test](../../tests/test_procedural_terrain_report.cpp). The dialog renders the returned rows without adding ranking criteria.
