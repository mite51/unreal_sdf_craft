cmake_minimum_required(VERSION 3.24)
project(SdfNative LANGUAGES CXX CUDA)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CUDA_STANDARD 17)
set(CMAKE_CUDA_RUNTIME_LIBRARY Static)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
add_compile_options("$<$<COMPILE_LANGUAGE:CUDA>:--expt-relaxed-constexpr;--extended-lambda>")
# Only the DLL consumes a complete batch on the submitting worker. The
# reference game continues to poll asynchronously across frames.
set(source_jobs "${CMAKE_CURRENT_SOURCE_DIR}/Reference/src/source_jobs.cu")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source_jobs}")
file(READ "${source_jobs}" source_code)
foreach(anchor "struct SourceJobs::Impl {" "p.pending = missing.size();")
    string(FIND "${source_code}" "${anchor}" offset)
    if(offset EQUAL -1)
        message(FATAL_ERROR "Review source batch completion hook at ${anchor}")
    endif()
endforeach()
string(REPLACE "struct SourceJobs::Impl {" "struct SourceJobs::Impl {\n    SourceCompletion completion;" source_code "${source_code}")
string(REPLACE "p.pending = missing.size();" "p.completion.wait(p.stream);\n    p.pending = missing.size();" source_code "${source_code}")
string(REPLACE "\"source_columns.h\"" "\"AlpineHeight.h\"" source_code "${source_code}")
string(REPLACE "SourceColumns::sampleHeight(" "SourceColumns::alpineHeight(" source_code "${source_code}")
file(CONFIGURE OUTPUT source_jobs.cu CONTENT "#include \"SourceCompletion.cuh\"\n@source_code@" @ONLY)
add_library(SdfCuda SHARED Reference/src/trees/tree_prefab.cpp Reference/src/trees/tree_prefab_io.cpp Device.cu Interop.cpp Tile.cpp Remesh.cpp "${CMAKE_CURRENT_BINARY_DIR}/source_jobs.cu")
target_include_directories(SdfCuda PUBLIC ../Plugins/SdfTerrain/Source/SdfTerrain PRIVATE Reference/src ${CMAKE_CUDA_TOOLKIT_INCLUDE_DIRECTORIES})
target_compile_options(SdfCuda PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>)
# Keep the oracle single-threaded and unmodified. The runtime gets a read-only
# lookup mode so mesh workers never update the LRU or evict another worker's tree.
set(cache_source "${CMAKE_CURRENT_SOURCE_DIR}/Reference/src/trees/tree_cache.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${cache_source}")
file(READ "${cache_source}" cache_code)
set(get_signature "const TreeSkeleton& TreeCache::get(const TreeKey& key) {")
string(FIND "${cache_code}" "${get_signature}" get_offset)
if(get_offset EQUAL -1)
    message(FATAL_ERROR "Recheck TreeCache::get before enabling parallel meshing")
endif()
string(REPLACE "${get_signature}" "thread_local bool SdfReadOnlyTrees = false;
${get_signature}
    if (SdfReadOnlyTrees) return static_cast<const decltype(entries_)&>(entries_).at(key).tree;"
    runtime_cache "${cache_code}")
file(CONFIGURE OUTPUT RuntimeTreeCache.cpp CONTENT "@runtime_cache@" @ONLY)
# Preserve float bits across history replay. Keep the original v3 text layout
# and compile the unmodified serializer for the independent reference tests.
set(world_source "${CMAKE_CURRENT_SOURCE_DIR}/Reference/src/sdf_world.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${world_source}")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(world_generator "${CMAKE_CURRENT_SOURCE_DIR}/GenerateWorld.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${world_generator}")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${world_generator}" "${world_source}"
    "${CMAKE_CURRENT_BINARY_DIR}/RuntimeWorld.cpp" COMMAND_ERROR_IS_FATAL ANY)
target_sources(SdfCuda PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/RuntimeWorld.cpp" "${CMAKE_CURRENT_BINARY_DIR}/RuntimeTreeCache.cpp" $<TARGET_OBJECTS:WorldCore>)
target_include_directories(SdfCuda PRIVATE Reference/src/trees "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(SdfCuda PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE
    "${CMAKE_CURRENT_SOURCE_DIR}/../Plugins/SdfTerrain/Binaries/Win64")
include(CTest)
add_subdirectory(Reference)
# Header-relative includes must resolve the same extended primitive definitions
# for editing, picking, mesh extraction, polishing, refinement and export.
set(runtime "${CMAKE_CURRENT_BINARY_DIR}/Reference/Runtime")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Reference/src/sdf/SDFTypes.cuh")
foreach(file sdf_editor.cpp sdf_editor.h sdf_scenes.cpp sdf_scenes.h sdf_world.h
             terrain_mesh.h mesh/AdaptiveMesh.cuh mesh/ChunkSDFEngine.h mesh/FlexiPolish.cu)
    configure_file("Reference/src/${file}" "${runtime}/${file}" COPYONLY)
endforeach()
target_sources(SdfCuda PRIVATE "${runtime}/sdf_editor.cpp" "${runtime}/sdf_scenes.cpp" "${runtime}/mesh/FlexiPolish.cu")
foreach(target SdfCuda RuntimeRefine)
    target_include_directories(${target} BEFORE PRIVATE "${runtime}" "${runtime}/mesh")
endforeach()
if(BUILD_TESTING)
    target_include_directories(RefineShapeTests BEFORE PRIVATE "${runtime}/mesh")
endif()
# Runtime CPU generation, CUDA source jobs and the resident column kernel
# share terrain rules. Leave the imported reference and its tests untouched.
set(runtime_terrain "${CMAKE_CURRENT_SOURCE_DIR}/GenerateTerrain.py")
set(ref_src "${CMAKE_CURRENT_SOURCE_DIR}/Reference/src")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${runtime_terrain}"
    "${ref_src}/source_columns.h" "${ref_src}/terrain_mesh.cpp" "${ref_src}/trees/tree_mesher.cpp"
    "${ref_src}/trees/tree_placement.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ref_src}/world.cpp")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${runtime_terrain}" "${ref_src}"
    "${CMAKE_CURRENT_BINARY_DIR}" COMMAND_ERROR_IS_FATAL ANY)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/RuntimeColumns.inl"
    COMMAND Python3::Interpreter "${runtime_terrain}" "${CMAKE_CURRENT_BINARY_DIR}/Reference/terrain_bench_core.inl"
        "${CMAKE_CURRENT_BINARY_DIR}" --device
    DEPENDS "${runtime_terrain}" "${CMAKE_CURRENT_BINARY_DIR}/Reference/terrain_bench_core.inl" VERBATIM)
target_sources(SdfCuda PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/RuntimeColumns.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/RuntimeColumns.inl" "${CMAKE_CURRENT_BINARY_DIR}/RuntimeTerrain.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/RuntimeBark.cpp" "${CMAKE_CURRENT_BINARY_DIR}/RuntimePlacement.cpp")
if(BUILD_TESTING)
    add_executable(GrassTests GrassTests.cpp)
    target_include_directories(GrassTests PRIVATE ../Plugins/SdfTerrain/Source/SdfTerrain)
    add_test(NAME RuntimeGrassPlacement COMMAND GrassTests)
    add_executable(PacingTests PacingTests.cpp)
    add_test(NAME AdaptiveGpuPacing COMMAND PacingTests)
    add_executable(DeviceRoundTests DeviceRoundTests.cu)
    target_include_directories(DeviceRoundTests PRIVATE Reference/src/mesh)
    add_test(NAME DeviceRefinementRounds COMMAND DeviceRoundTests)
    add_executable(SceneUploadTests SceneUploadTests.cu Clip.cu)
    target_include_directories(SceneUploadTests PRIVATE Reference/src Reference/src/mesh "${CMAKE_CURRENT_BINARY_DIR}/Reference")
    target_compile_options(SceneUploadTests PRIVATE --default-stream=per-thread --fmad=false)
    add_test(NAME AdaptiveSceneUpload COMMAND SceneUploadTests)
    set_tests_properties(AdaptiveSceneUpload PROPERTIES ENVIRONMENT "SDF_BATCH_SUBMISSION=1")
    add_executable(TransferTests TransferTests.cpp)
    target_link_libraries(TransferTests PRIVATE SdfCuda d3d12 dxgi)
    add_test(NAME CudaD3D12TerrainTransfer COMMAND TransferTests)
    add_test(NAME QueuedCudaD3D12Transfer COMMAND TransferTests --queued)
    set_tests_properties(QueuedCudaD3D12Transfer PROPERTIES ENVIRONMENT
        "SDF_ROUND_GRAPH=2;SDF_QUEUE_SUBMISSION=1;SDF_GPU_ROUNDS=1;SDF_WARP_FLIPS=0;SDF_BATCH_SUBMISSION=1;SDF_INCREMENTAL=1;SDF_INCREMENTAL_REFINE=1;SDF_VERIFY_INCREMENTAL=0")
    set_tests_properties(CudaD3D12TerrainTransfer PROPERTIES ENVIRONMENT "SDF_COMPARE_CLIP=1;SDF_TEST_CLIP_RETRY=1;SDF_TEST_ROUND_GROW=1;SDF_GPU_ROUNDS=1;SDF_WARP_FLIPS=1;SDF_INCREMENTAL=1;SDF_INCREMENTAL_REFINE=1;SDF_VERIFY_INCREMENTAL=1")
    add_executable(TreeProfile TreeProfile.cpp)
    target_include_directories(TreeProfile PRIVATE Reference/src)
    target_link_libraries(TreeProfile PRIVATE World)
    add_executable(TileTests TileTests.cpp SceneParity.cpp Reference/src/sdf_world.cpp $<TARGET_OBJECTS:Adaptive> $<TARGET_OBJECTS:ReferenceRefine>)
    target_include_directories(TileTests PRIVATE Reference/src ${CMAKE_CUDA_TOOLKIT_INCLUDE_DIRECTORIES})
    target_link_libraries(TileTests PRIVATE World)
    target_link_libraries(TileTests PRIVATE SdfCuda)
    add_test(NAME StreamingTileParity COMMAND TileTests)
    set_tests_properties(StreamingTileParity PROPERTIES ENVIRONMENT "SDF_QUEUE_SUBMISSION=1;SDF_ROUND_GRAPH=2")
    add_custom_command(TARGET SdfCuda POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:SdfCuda>" "$<TARGET_FILE_DIR:TileTests>" VERBATIM)
endif()

# Offline editor input. Packaged games need only the cooked material assets.
set(original "${CMAKE_CURRENT_SOURCE_DIR}/../../minecraft_sdf")
if(EXISTS "${original}/src/sprites.cpp")
    add_executable(AtlasBake EXCLUDE_FROM_ALL Atlases.cpp "${original}/src/sprites.cpp")
    target_include_directories(AtlasBake PRIVATE "${original}/src" "${original}/third_party")
    target_compile_definitions(AtlasBake PRIVATE ASSET_DIR="${original}/assets")
endif()
