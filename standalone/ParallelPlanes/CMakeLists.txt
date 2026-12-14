cmake_minimum_required(VERSION 3.20)
project(HyperionCollisionPlanes LANGUAGES C CXX)
set(HYPERION_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "Hyperion repository")
set(GTA_TEST_EXE "" CACHE FILEPATH "Optional offline file for fingerprint tests")
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "This experiment requires MSVC Win32.")
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_subdirectory(minhook EXCLUDE_FROM_ALL)
set(registry "${CMAKE_CURRENT_SOURCE_DIR}/OptimizationRegistry.json")
set(generator "${CMAKE_CURRENT_SOURCE_DIR}/Generate-OptimizationRegistry.ps1")
set(registry_header "${CMAKE_CURRENT_BINARY_DIR}/optimization_registry.hpp")
add_custom_command(OUTPUT "${registry_header}"
    COMMAND pwsh.exe -NoProfile -File "${generator}" -Registry "${registry}" -Header "${registry_header}"
    DEPENDS "${registry}" "${generator}" VERBATIM)
add_custom_target(HyperionRegistry DEPENDS "${registry_header}")
add_library(HyperionCollision MODULE collision_planes.cpp collision_prefetch.cpp benchmark_route.cpp thermal_pressure.cpp
    "../FramePacing/frame_pacing.cpp"
    "../VisibilityResearch/visibility_probe.cpp"
    "../RenderingResearch/shadow_edge_adapter.cpp"
    "../StreamingProfile/NativeTextureCopyAdapter.cpp"
    "../StreamingProfile/ModelTriangleShuffle.cpp"
    "../SimulationResearch/AnimationRootDecode.cpp"
    "${HYPERION_ROOT}/native/src/scheduler.cpp")
target_compile_features(HyperionCollision PRIVATE cxx_std_20)
target_compile_options(HyperionCollision PRIVATE /W4 /WX /wd4458)
target_include_directories(HyperionCollision PRIVATE "${HYPERION_ROOT}/native/include")
target_include_directories(HyperionCollision PRIVATE "../FramePacing" "../VisibilityResearch" "../RenderingResearch"
    "../StreamingProfile" "../SimulationResearch")
target_link_libraries(HyperionCollision PRIVATE minhook bcrypt pdh)
add_dependencies(HyperionCollision HyperionRegistry)
target_include_directories(HyperionCollision PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(HyperionCollision PROPERTIES SUFFIX ".asi")




include(CTest)
if(BUILD_TESTING)
    add_executable(HyperionPlaneScalingChecks EXCLUDE_FROM_ALL plane_scaling_checks.cpp
        "${HYPERION_ROOT}/native/src/scheduler.cpp")
    target_include_directories(HyperionPlaneScalingChecks PRIVATE "${HYPERION_ROOT}/native/include")
    target_compile_features(HyperionPlaneScalingChecks PRIVATE cxx_std_20)
    target_compile_options(HyperionPlaneScalingChecks PRIVATE /W4 /WX /wd4458)
    target_link_libraries(HyperionPlaneScalingChecks PRIVATE bcrypt)
    add_executable(HyperionAnimationRootDecodeChecks "../SimulationResearch/AnimationRootDecodeChecks.cpp"
        "../SimulationResearch/AnimationRootDecode.cpp")
    target_compile_features(HyperionAnimationRootDecodeChecks PRIVATE cxx_std_20)
    target_compile_options(HyperionAnimationRootDecodeChecks PRIVATE /W4 /WX)
    target_link_libraries(HyperionAnimationRootDecodeChecks PRIVATE minhook)
    if(GTA_TEST_EXE)
        add_test(NAME HyperionAnimationRootDecodeChecks COMMAND HyperionAnimationRootDecodeChecks
        "${GTA_TEST_EXE}")
    endif()
    add_executable(HyperionModelTriangleShuffleChecks "../StreamingProfile/ModelTriangleShuffleChecks.cpp"
        "../StreamingProfile/ModelTriangleShuffle.cpp")
    target_compile_features(HyperionModelTriangleShuffleChecks PRIVATE cxx_std_20)
    target_compile_options(HyperionModelTriangleShuffleChecks PRIVATE /W4 /WX)
    target_link_libraries(HyperionModelTriangleShuffleChecks PRIVATE minhook)
    add_test(NAME HyperionModelTriangleShuffleChecks COMMAND HyperionModelTriangleShuffleChecks)
    add_executable(HyperionCollisionSnapshotChecks collision_snapshot_checks.cpp)
    target_compile_features(HyperionCollisionSnapshotChecks PRIVATE cxx_std_20)
    target_compile_options(HyperionCollisionSnapshotChecks PRIVATE /W4 /WX)
    add_test(NAME HyperionCollisionSnapshotChecks COMMAND HyperionCollisionSnapshotChecks)
    add_executable(HyperionWorkerCapacityChecks worker_capacity_checks.cpp)
    target_compile_features(HyperionWorkerCapacityChecks PRIVATE cxx_std_20)
    target_compile_options(HyperionWorkerCapacityChecks PRIVATE /W4 /WX)
    add_test(NAME HyperionWorkerCapacityChecks COMMAND HyperionWorkerCapacityChecks)
    add_executable(HyperionThermalPressureChecks thermal_pressure_checks.cpp thermal_pressure.cpp)
    target_compile_features(HyperionThermalPressureChecks PRIVATE cxx_std_20)
    target_compile_options(HyperionThermalPressureChecks PRIVATE /W4 /WX)
    target_link_libraries(HyperionThermalPressureChecks PRIVATE pdh)
    add_test(NAME HyperionThermalPressureChecks COMMAND HyperionThermalPressureChecks)
    add_executable(HyperionCorePolicyChecks core_policy_checks.cpp)
    target_compile_features(HyperionCorePolicyChecks PRIVATE cxx_std_20)
    target_compile_options(HyperionCorePolicyChecks PRIVATE /W4 /WX)
    add_test(NAME HyperionCorePolicyChecks COMMAND HyperionCorePolicyChecks)
    add_executable(HyperionManualOptionsChecks manual_options_checks.cpp)
    add_dependencies(HyperionManualOptionsChecks HyperionRegistry)
    target_include_directories(HyperionManualOptionsChecks PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_features(HyperionManualOptionsChecks PRIVATE cxx_std_20)
    target_compile_options(HyperionManualOptionsChecks PRIVATE /W4 /WX)
    add_test(NAME HyperionManualOptionsChecks COMMAND HyperionManualOptionsChecks)
    add_executable(HyperionFingerprintChecks engine_fingerprint_checks.cpp)
    add_dependencies(HyperionFingerprintChecks HyperionRegistry)
    target_include_directories(HyperionFingerprintChecks PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_features(HyperionFingerprintChecks PRIVATE cxx_std_20)
    target_compile_options(HyperionFingerprintChecks PRIVATE /W4 /WX)
    target_link_libraries(HyperionFingerprintChecks PRIVATE bcrypt)
    if(GTA_TEST_EXE)
        add_test(NAME HyperionFingerprintChecks COMMAND HyperionFingerprintChecks
        "${GTA_TEST_EXE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt")
    endif()
endif()




