
include_directories(src "${CMAKE_CURRENT_BINARY_DIR}")
add_library(WorldCore OBJECT src/trees/tree_species.cpp src/trees/tree_skeleton.cpp
    src/trees/tree_placement.cpp src/trees/tree_voxelize.cpp
    src/trees/oak_wood.cpp src/trees/tree_canopy.cpp)
add_library(World STATIC src/world.cpp src/terrain_mesh.cpp src/trees/tree_mesher.cpp
    src/trees/tree_cache.cpp $<TARGET_OBJECTS:WorldCore>)
add_library(Adaptive OBJECT src/sdf_editor.cpp
    src/sdf_scenes.cpp src/mesh/FlexiPolish.cu)
target_include_directories(Adaptive PRIVATE ${CMAKE_CUDA_TOOLKIT_INCLUDE_DIRECTORIES})
# The oracle keeps the imported CUDA launchers. Generate runtime variants
# separately to preserve the original floating point compilation flags.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(mesh "${CMAKE_CURRENT_SOURCE_DIR}/src/mesh")
set(launchers "${CMAKE_CURRENT_SOURCE_DIR}/../GenerateLaunchers.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${launchers}"
    "${mesh}/../sdf/SDFEval.cuh" "${mesh}/AdaptiveRefine.cu" "${mesh}/CoarseDualMesh.cu" "${mesh}/VulkanExport.cu")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${launchers}" "${mesh}" "${CMAKE_CURRENT_BINARY_DIR}"
    COMMAND_ERROR_IS_FATAL ANY)
add_library(RuntimeRefine OBJECT RuntimeRefine.cu RuntimeExtract.cu RuntimeExport.cu)
target_include_directories(RuntimeRefine PRIVATE src/mesh ..)
# Keep kernel launches, CUB, events, synchronous copies and the clipping
# readback on the same per-thread stream throughout each worker's job.
target_compile_options(RuntimeRefine PRIVATE --default-stream=per-thread)
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/../Clip.cu"
    TARGET_DIRECTORY SdfCuda PROPERTIES COMPILE_OPTIONS "--default-stream=per-thread")
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/RuntimeEngine.cpp"
    TARGET_DIRECTORY SdfCuda PROPERTIES COMPILE_DEFINITIONS CUDA_API_PER_THREAD_DEFAULT_STREAM=1)
target_sources(SdfCuda PRIVATE $<TARGET_OBJECTS:RuntimeRefine>)
set(engine "${CMAKE_CURRENT_SOURCE_DIR}/src/mesh/ChunkSDFEngine.cpp")
set(generator "${CMAKE_CURRENT_SOURCE_DIR}/../GenerateClip.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${engine}" "${generator}")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${generator}" "${engine}" "${CMAKE_CURRENT_BINARY_DIR}"
    COMMAND_ERROR_IS_FATAL ANY)
target_sources(SdfCuda PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/RuntimeEngine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../Clip.cu")
target_include_directories(SdfCuda PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_SOURCE_DIR}/src/mesh")
set(core "${CMAKE_CURRENT_BINARY_DIR}/terrain_bench_core.inl")
add_custom_command(OUTPUT "${core}"
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate_terrain_core.py" "${core}"
    DEPENDS tools/generate_terrain_core.py src/terrain_gpu_snapshot.inl src/terrain_mesh.cpp
        src/world.cpp src/world.h src/vecmath.h src/blocks.h VERBATIM)
target_sources(SdfCuda PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../Geometry.cu" "${core}")
target_include_directories(SdfCuda PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
if(NOT BUILD_TESTING)
    return()
endif()
add_library(ReferenceRefine OBJECT src/mesh/AdaptiveRefine.cu src/mesh/CoarseDualMesh.cu
    src/mesh/VulkanExport.cu src/mesh/ChunkSDFEngine.cpp)
target_include_directories(ReferenceRefine PRIVATE ${CMAKE_CUDA_TOOLKIT_INCLUDE_DIRECTORIES})
add_executable(FlipTests ../FlipTests.cu $<TARGET_OBJECTS:RuntimeRefine>)
target_include_directories(FlipTests PRIVATE src/mesh)
target_compile_options(FlipTests PRIVATE --default-stream=per-thread)
add_test(NAME AdaptiveFlipParity COMMAND FlipTests)
add_executable(RefineShapeTests ../RefineShapeTests.cu)
target_include_directories(RefineShapeTests PRIVATE src/mesh ..)
add_test(NAME RefinementShapeParity COMMAND RefineShapeTests)
add_executable(TerrainBench16 benchmarks/terrain_bench.cu "${core}")
target_compile_definitions(TerrainBench16 PRIVATE BENCH_CHUNK_SIZE=16)
target_compile_options(TerrainBench16 PRIVATE --fmad=false)
target_link_libraries(TerrainBench16 PRIVATE World)
add_test(NAME TerrainMesherProductionOracle COMMAND TerrainBench16 5)
find_package(Vulkan REQUIRED)
add_executable(SDFTests tests/sdf_tests.cpp src/sdf_world.cpp $<TARGET_OBJECTS:Adaptive> $<TARGET_OBJECTS:ReferenceRefine>)
target_link_libraries(SDFTests PRIVATE World)
add_test(NAME SDFWorldAndGPU COMMAND SDFTests)
# Run the same topology and accuracy checks with the batched launchers.
# The two suites write the same temporary OBJ and state files.
add_executable(RuntimeSDFTests tests/sdf_tests.cpp src/sdf_world.cpp src/mesh/ChunkSDFEngine.cpp
    $<TARGET_OBJECTS:Adaptive> $<TARGET_OBJECTS:RuntimeRefine>)
target_include_directories(RuntimeSDFTests PRIVATE ${Vulkan_INCLUDE_DIRS} ${CMAKE_CUDA_TOOLKIT_INCLUDE_DIRECTORIES})
target_link_libraries(RuntimeSDFTests PRIVATE World)
add_test(NAME RuntimeSDFWorldAndGPU COMMAND RuntimeSDFTests)
set_tests_properties(SDFWorldAndGPU RuntimeSDFWorldAndGPU PROPERTIES RESOURCE_LOCK SdfWorldFiles)
target_include_directories(SDFTests PRIVATE ${Vulkan_INCLUDE_DIRS})
add_executable(CpuTests ../CpuTests.cpp)
target_include_directories(CpuTests PRIVATE tests ../../Plugins/SdfTerrain/Source/SdfTerrain/Public)
target_link_libraries(CpuTests PRIVATE World)
add_test(NAME CpuMeshAndCoordinates COMMAND CpuTests)


