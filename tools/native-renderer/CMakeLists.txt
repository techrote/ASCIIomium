cmake_minimum_required(VERSION 3.21)
project(ASCIIomiumRendererOracle LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
get_filename_component(ASCIIOMIUM_SOURCE_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
find_package(Git REQUIRED)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(identity_header "${CMAKE_CURRENT_BINARY_DIR}/generated/asciiomium_build_identity.h")
add_custom_target(refresh_identity
  COMMAND "${CMAKE_COMMAND}"
    "-DASCIIOMIUM_IDENTITY_SOURCE_DIR=${ASCIIOMIUM_SOURCE_ROOT}"
    "-DASCIIOMIUM_IDENTITY_OUTPUT=${identity_header}"
    "-DASCIIOMIUM_IDENTITY_GIT=${GIT_EXECUTABLE}"
    -P "${ASCIIOMIUM_SOURCE_ROOT}/cmake/WriteBuildIdentity.cmake"
  BYPRODUCTS "${identity_header}" VERBATIM)
add_library(renderer STATIC
  "${ASCIIOMIUM_SOURCE_ROOT}/src/render/halfblock_renderer.cpp"
  "${ASCIIOMIUM_SOURCE_ROOT}/src/render/adaptive_glyphs.cpp"
  "${ASCIIOMIUM_SOURCE_ROOT}/src/render/color_quantizer.cpp"
  "${ASCIIOMIUM_SOURCE_ROOT}/src/render/glyph_atlas.cpp"
  "${ASCIIOMIUM_SOURCE_ROOT}/src/render/ppm_loader.cpp"
  "${ASCIIOMIUM_SOURCE_ROOT}/src/geometry/viewport_transform.cpp")
target_include_directories(renderer PUBLIC "${ASCIIOMIUM_SOURCE_ROOT}/src")
add_executable(adaptive_probe "${ASCIIOMIUM_SOURCE_ROOT}/tools/adaptive_native_probe.cpp")
target_link_libraries(adaptive_probe PRIVATE renderer)
target_include_directories(adaptive_probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_dependencies(adaptive_probe refresh_identity)
add_executable(adaptive_glyph_tests "${ASCIIOMIUM_SOURCE_ROOT}/tests/adaptive_glyph_test.cpp")
target_link_libraries(adaptive_glyph_tests PRIVATE renderer)
add_executable(render_golden_tests "${ASCIIOMIUM_SOURCE_ROOT}/tests/render_golden_test.cpp")
target_link_libraries(render_golden_tests PRIVATE renderer)
target_compile_definitions(render_golden_tests PRIVATE ASCIIOMIUM_SOURCE_DIR="${ASCIIOMIUM_SOURCE_ROOT}")
enable_testing()
add_test(NAME adaptive_glyph COMMAND adaptive_glyph_tests)
add_test(NAME render_golden COMMAND render_golden_tests)
add_test(NAME adaptive_native_probe COMMAND "${Python3_EXECUTABLE}"
  "${ASCIIOMIUM_SOURCE_ROOT}/tests/adaptive_native_probe_test.py" --probe "$<TARGET_FILE:adaptive_probe>")
set_tests_properties(adaptive_glyph render_golden adaptive_native_probe PROPERTIES TIMEOUT 120)
