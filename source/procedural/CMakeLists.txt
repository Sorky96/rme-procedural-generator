add_library(rme_procedural_core STATIC core/generation.cpp core/surface.cpp core/decoration.cpp core/reference_header.cpp core/semantic_map.cpp core/topology.cpp core/features.cpp core/feature_report.cpp core/png_writer.cpp core/semantic_image.cpp core/similarity.cpp core/reference_split.cpp core/style_profile.cpp core/style_fit.cpp core/doodad_class.cpp core/decor_context.cpp core/style_profile_set.cpp core/water_shape.cpp core/scale_stats.cpp core/settlement_stats.cpp core/reachability.cpp core/level_repair.cpp core/mountain_pass.cpp core/building_storey.cpp core/building_dungeon.cpp core/region_graph.cpp core/underground.cpp core/grass_patches.cpp)
target_compile_features(rme_procedural_core PUBLIC cxx_std_23)
target_sources(rme_procedural_core PRIVATE core/candidate_score.cpp core/candidate_series.cpp core/copy_guard.cpp core/terrain_report.cpp core/terrain_preset.cpp core/preview_viewport.cpp)
find_package(nlohmann_json CONFIG REQUIRED)
target_sources(rme_procedural_core PRIVATE core/style_history.cpp)
target_sources(rme_procedural_core PRIVATE core/style_learning.cpp)
target_sources(rme_procedural_core PRIVATE core/atomic_save_lock.cpp)
target_sources(rme_procedural_core PRIVATE core/exemplar.cpp core/exemplar_guide.cpp)
target_sources(rme PRIVATE adapter/open_map_learning.cpp adapter/decor_source.cpp
    ${PROJECT_SOURCE_DIR}/source/ui/dialogs/style_learning_dialog.cpp)
add_executable(test_procedural_style_learning ${PROJECT_SOURCE_DIR}/tests/test_procedural_style_learning.cpp)
target_link_libraries(test_procedural_style_learning PRIVATE rme_procedural_core)
add_test(NAME test_procedural_style_learning COMMAND test_procedural_style_learning "${PROJECT_SOURCE_DIR}/scratchpad/style-learning-tests")
add_test(NAME test_procedural_learned_determinism
    COMMAND "${CMAKE_COMMAND}" "-DPROBE=$<TARGET_FILE:test_procedural_style_learning>"
        "-DPROFILE=${CMAKE_CURRENT_BINARY_DIR}/learned-determinism/fixture.profile"
        -P "${PROJECT_SOURCE_DIR}/tests/procedural_learned_determinism.cmake")
target_link_libraries(rme_procedural_core PRIVATE nlohmann_json::nlohmann_json)
add_executable(test_procedural_style_history ${PROJECT_SOURCE_DIR}/tests/test_procedural_style_history.cpp)
target_link_libraries(test_procedural_style_history PRIVATE rme_procedural_core)
add_test(NAME test_procedural_style_history COMMAND test_procedural_style_history "${PROJECT_SOURCE_DIR}/scratchpad/style-history-tests")
target_include_directories(rme_procedural_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(rme PRIVATE rme_procedural_core)
target_sources(rme PRIVATE adapter/generation_input.cpp adapter/generation_input.h)
target_sources(rme PRIVATE adapter/ground_resolver.cpp adapter/ground_resolver.h)
target_sources(rme PRIVATE adapter/surface_resolver.cpp adapter/surface_resolver.h)
target_sources(rme PRIVATE adapter/snapshot_memory.cpp adapter/snapshot_memory.h
    adapter/snapshot_equal.cpp adapter/snapshot_equal.h
    adapter/generation_snapshot.cpp adapter/generation_snapshot.h)

target_sources(rme PRIVATE adapter/terrain_preview.h
    ${PROJECT_SOURCE_DIR}/source/editor/operations/procedural_draw_operations.cpp)

target_sources(rme PRIVATE adapter/terrain_preparation.cpp adapter/terrain_preparation.h)
target_sources(rme PRIVATE adapter/generation_selection.cpp adapter/generation_selection.h)
target_sources(rme PRIVATE adapter/terrain_validation.cpp adapter/terrain_validation.h)
target_sources(rme PRIVATE adapter/generation_assets.cpp adapter/generation_assets.h)
target_sources(rme PRIVATE adapter/terrain_target.cpp adapter/terrain_target.h)

target_sources(rme PRIVATE adapter/reference_import.cpp adapter/reference_import.h)

target_sources(rme PRIVATE adapter/terrain_commit.h
    ${PROJECT_SOURCE_DIR}/source/editor/operations/procedural_commit_operations.cpp)

target_sources(rme PRIVATE
    ${PROJECT_SOURCE_DIR}/source/ui/dialogs/terrain_generator_dialog.cpp
    ${PROJECT_SOURCE_DIR}/source/ui/dialogs/terrain_generator_dialog.h)

add_executable(test_procedural_core ${PROJECT_SOURCE_DIR}/tests/test_procedural_core.cpp)
target_link_libraries(test_procedural_core PRIVATE rme_procedural_core)
add_test(NAME test_procedural_core COMMAND test_procedural_core)

add_executable(test_procedural_surface ${PROJECT_SOURCE_DIR}/tests/test_procedural_surface.cpp)
target_link_libraries(test_procedural_surface PRIVATE rme_procedural_core)
add_test(NAME test_procedural_surface COMMAND test_procedural_surface)

add_executable(test_procedural_reference_header ${PROJECT_SOURCE_DIR}/tests/test_procedural_reference_header.cpp)
target_link_libraries(test_procedural_reference_header PRIVATE rme_procedural_core)
add_test(NAME test_procedural_reference_header COMMAND test_procedural_reference_header)

add_executable(test_procedural_semantic_map ${PROJECT_SOURCE_DIR}/tests/test_procedural_semantic_map.cpp)
target_link_libraries(test_procedural_semantic_map PRIVATE rme_procedural_core)
add_test(NAME test_procedural_semantic_map COMMAND test_procedural_semantic_map)

add_executable(test_procedural_topology ${PROJECT_SOURCE_DIR}/tests/test_procedural_topology.cpp)
target_link_libraries(test_procedural_topology PRIVATE rme_procedural_core)
add_test(NAME test_procedural_topology COMMAND test_procedural_topology)

add_executable(test_procedural_features ${PROJECT_SOURCE_DIR}/tests/test_procedural_features.cpp)
target_link_libraries(test_procedural_features PRIVATE rme_procedural_core)
add_test(NAME test_procedural_features COMMAND test_procedural_features)

add_executable(test_procedural_semantic_image ${PROJECT_SOURCE_DIR}/tests/test_procedural_semantic_image.cpp)
target_link_libraries(test_procedural_semantic_image PRIVATE rme_procedural_core)
add_test(NAME test_procedural_semantic_image COMMAND test_procedural_semantic_image)

add_executable(test_procedural_similarity ${PROJECT_SOURCE_DIR}/tests/test_procedural_similarity.cpp)
target_link_libraries(test_procedural_similarity PRIVATE rme_procedural_core)
add_test(NAME test_procedural_similarity COMMAND test_procedural_similarity)

add_executable(test_procedural_style_profile ${PROJECT_SOURCE_DIR}/tests/test_procedural_style_profile.cpp)
target_link_libraries(test_procedural_style_profile PRIVATE rme_procedural_core)
add_test(NAME test_procedural_style_profile COMMAND test_procedural_style_profile)

add_executable(test_procedural_style_fit ${PROJECT_SOURCE_DIR}/tests/test_procedural_style_fit.cpp)
target_link_libraries(test_procedural_style_fit PRIVATE rme_procedural_core)
add_test(NAME test_procedural_style_fit COMMAND test_procedural_style_fit)

add_executable(reference_split ${CMAKE_CURRENT_SOURCE_DIR}/tools/reference_split_main.cpp)
target_link_libraries(reference_split PRIVATE rme_procedural_core)

add_executable(style_keymap ${CMAKE_CURRENT_SOURCE_DIR}/tools/style_keymap_main.cpp)
target_link_libraries(style_keymap PRIVATE rme_procedural_core)

add_executable(style_fit ${CMAKE_CURRENT_SOURCE_DIR}/tools/style_fit_main.cpp)
target_link_libraries(style_fit PRIVATE rme_procedural_core)

add_executable(test_procedural_decor ${PROJECT_SOURCE_DIR}/tests/test_procedural_decor.cpp)
target_link_libraries(test_procedural_decor PRIVATE rme_procedural_core)
add_test(NAME test_procedural_decor COMMAND test_procedural_decor)

add_executable(style_eval ${CMAKE_CURRENT_SOURCE_DIR}/tools/style_eval_main.cpp)
target_link_libraries(style_eval PRIVATE rme_procedural_core)

add_executable(style_styles ${CMAKE_CURRENT_SOURCE_DIR}/tools/style_styles_main.cpp)
target_link_libraries(style_styles PRIVATE rme_procedural_core)

add_executable(test_procedural_style_profile_set ${PROJECT_SOURCE_DIR}/tests/test_procedural_style_profile_set.cpp)
target_link_libraries(test_procedural_style_profile_set PRIVATE rme_procedural_core)
add_test(NAME test_procedural_style_profile_set COMMAND test_procedural_style_profile_set)

target_sources(rme PRIVATE adapter/style_profile_store.cpp adapter/style_profile_store.h)

add_executable(test_procedural_water ${PROJECT_SOURCE_DIR}/tests/test_procedural_water.cpp)
target_link_libraries(test_procedural_water PRIVATE rme_procedural_core)
add_test(NAME test_procedural_water COMMAND test_procedural_water)

add_executable(water_eval ${CMAKE_CURRENT_SOURCE_DIR}/tools/water_eval_main.cpp)
target_link_libraries(water_eval PRIVATE rme_procedural_core)

add_executable(style_render ${CMAKE_CURRENT_SOURCE_DIR}/tools/style_render_main.cpp)
target_link_libraries(style_render PRIVATE rme_procedural_core)

add_executable(test_procedural_scale ${PROJECT_SOURCE_DIR}/tests/test_procedural_scale.cpp)
target_link_libraries(test_procedural_scale PRIVATE rme_procedural_core)
add_test(NAME test_procedural_scale COMMAND test_procedural_scale)

add_executable(test_procedural_settlement ${PROJECT_SOURCE_DIR}/tests/test_procedural_settlement.cpp)
target_link_libraries(test_procedural_settlement PRIVATE rme_procedural_core)
add_test(NAME test_procedural_settlement COMMAND test_procedural_settlement)

add_executable(test_procedural_reachability ${PROJECT_SOURCE_DIR}/tests/test_procedural_reachability.cpp)
target_link_libraries(test_procedural_reachability PRIVATE rme_procedural_core)
add_test(NAME test_procedural_reachability COMMAND test_procedural_reachability)

add_executable(test_procedural_region_graph ${PROJECT_SOURCE_DIR}/tests/test_procedural_region_graph.cpp)
target_link_libraries(test_procedural_region_graph PRIVATE rme_procedural_core)
add_test(NAME test_procedural_region_graph COMMAND test_procedural_region_graph)

add_executable(test_procedural_underground ${PROJECT_SOURCE_DIR}/tests/test_procedural_underground.cpp)
target_link_libraries(test_procedural_underground PRIVATE rme_procedural_core)
add_test(NAME test_procedural_underground COMMAND test_procedural_underground)

add_executable(test_procedural_candidate_score ${PROJECT_SOURCE_DIR}/tests/test_procedural_candidate_score.cpp)
target_link_libraries(test_procedural_candidate_score PRIVATE rme_procedural_core)
add_test(NAME test_procedural_candidate_score COMMAND test_procedural_candidate_score)

add_executable(candidate_rank ${CMAKE_CURRENT_SOURCE_DIR}/tools/candidate_rank_main.cpp)
target_link_libraries(candidate_rank PRIVATE rme_procedural_core)

add_executable(copy_index ${CMAKE_CURRENT_SOURCE_DIR}/tools/copy_index_main.cpp)
target_link_libraries(copy_index PRIVATE rme_procedural_core)
add_executable(test_procedural_copy_guard ${PROJECT_SOURCE_DIR}/tests/test_procedural_copy_guard.cpp)
target_link_libraries(test_procedural_copy_guard PRIVATE rme_procedural_core)
add_test(NAME test_procedural_copy_guard COMMAND test_procedural_copy_guard)
add_executable(test_procedural_exemplar ${PROJECT_SOURCE_DIR}/tests/test_procedural_exemplar.cpp)
target_link_libraries(test_procedural_exemplar PRIVATE rme_procedural_core)
add_test(NAME test_procedural_exemplar COMMAND test_procedural_exemplar)

add_executable(test_procedural_learned_shores ${PROJECT_SOURCE_DIR}/tests/test_procedural_learned_shores.cpp)
target_link_libraries(test_procedural_learned_shores PRIVATE rme_procedural_core)
add_test(NAME test_procedural_learned_shores
    COMMAND test_procedural_learned_shores "${PROJECT_SOURCE_DIR}/tests/fixtures/procedural")

add_executable(test_procedural_candidate_series ${PROJECT_SOURCE_DIR}/tests/test_procedural_candidate_series.cpp)
target_link_libraries(test_procedural_candidate_series PRIVATE rme_procedural_core)
add_test(NAME test_procedural_candidate_series COMMAND test_procedural_candidate_series)

find_program(RME_PY_LAUNCHER py)
if(RME_PY_LAUNCHER)
    add_test(NAME test_g6_i55 COMMAND ${RME_PY_LAUNCHER} -I ${PROJECT_SOURCE_DIR}/tests/test_g6_i55.py)
    add_test(NAME test_g6_i55_intake COMMAND ${RME_PY_LAUNCHER} -B -I ${PROJECT_SOURCE_DIR}/tests/test_g6_i55_intake.py)
    add_test(NAME test_g6_copy COMMAND ${RME_PY_LAUNCHER} -I ${PROJECT_SOURCE_DIR}/tests/test_g6_copy.py ${PROJECT_SOURCE_DIR}/scratchpad/i53-python)
    add_test(NAME test_g6_i51b COMMAND ${RME_PY_LAUNCHER} -I ${PROJECT_SOURCE_DIR}/tests/test_g6_i51b.py)
    add_test(NAME test_g6_holdout COMMAND ${RME_PY_LAUNCHER} -I ${PROJECT_SOURCE_DIR}/tests/test_g6_holdout.py)
    add_test(NAME test_candidate_rank_cli COMMAND ${RME_PY_LAUNCHER} -I ${PROJECT_SOURCE_DIR}/tests/test_candidate_rank.py
        $<TARGET_FILE:candidate_rank> ${PROJECT_SOURCE_DIR}/scratchpad/candidate-rank-cli)
endif()

add_executable(test_procedural_terrain_report ${PROJECT_SOURCE_DIR}/tests/test_procedural_terrain_report.cpp)
target_link_libraries(test_procedural_terrain_report PRIVATE rme_procedural_core)
add_test(NAME test_procedural_terrain_report COMMAND test_procedural_terrain_report)

add_executable(test_procedural_terrain_preset ${PROJECT_SOURCE_DIR}/tests/test_procedural_terrain_preset.cpp)
target_link_libraries(test_procedural_terrain_preset PRIVATE rme_procedural_core)
add_test(NAME test_procedural_terrain_preset
    COMMAND test_procedural_terrain_preset "${PROJECT_SOURCE_DIR}/data/procedural/samples/presets")

add_executable(test_procedural_robustness ${PROJECT_SOURCE_DIR}/tests/test_procedural_robustness.cpp)
target_link_libraries(test_procedural_robustness PRIVATE rme_procedural_core)
add_test(NAME test_procedural_robustness COMMAND test_procedural_robustness)

add_executable(test_procedural_preview_viewport ${PROJECT_SOURCE_DIR}/tests/test_procedural_preview_viewport.cpp)
target_link_libraries(test_procedural_preview_viewport PRIVATE rme_procedural_core)
add_test(NAME test_procedural_preview_viewport COMMAND test_procedural_preview_viewport)

add_executable(test_procedural_ci_smoke ${PROJECT_SOURCE_DIR}/tests/test_procedural_ci_smoke.cpp)
target_link_libraries(test_procedural_ci_smoke PRIVATE rme_procedural_core)
add_test(NAME test_procedural_ci_smoke COMMAND test_procedural_ci_smoke)

# These checks read the source and Markdown directly and need no compiled target.
find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    set(procedural_docs_python "${Python3_EXECUTABLE}")
elseif(WIN32)
    set(procedural_docs_python py)
else()
    set(procedural_docs_python python3)
endif()
foreach(check IN ITEMS formats configuration troubleshooting extending architecture)
    add_test(NAME test_procedural_docs_${check}
        COMMAND "${procedural_docs_python}" -I
            "${PROJECT_SOURCE_DIR}/docs/procedural/smoke/check_reference_docs.py" "${check}")
endforeach()
