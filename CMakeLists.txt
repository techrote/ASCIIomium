cmake_minimum_required(VERSION 3.21)

# ASCIIomium intentionally supports only the configurations exercised by the
# pinned CEF binary distribution at this stage.
set(CMAKE_CONFIGURATION_TYPES "Debug;Release" CACHE STRING "" FORCE)

project(ASCIIomium VERSION 0.1.0 LANGUAGES CXX)

if(NOT WIN32)
  message(FATAL_ERROR "ASCIIomium currently targets Windows x64 only.")
endif()
if(NOT MSVC)
  message(FATAL_ERROR "ASCIIomium requires the Visual Studio 2022/MSVC toolchain.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "ASCIIomium requires an x64 generator (for example -A x64).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# CEF's official Windows C++ wrapper is built with the static MSVC runtime.
# Issue #9 links that wrapper into the same executable as render/terminal code,
# so keep one CRT model across all native targets instead of crossing allocator
# boundaries between /MD and /MT static libraries.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

foreach(config DEBUG RELEASE)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/bin/${config}")
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/bin/${config}")
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/lib/${config}")
endforeach()

include(cmake/BuildIdentity.cmake)
include(cmake/AcquireCEF.cmake)
asciiomium_acquire_cef(CEF_ROOT)

# Issue #8 begins using CEF's C++ wrapper library. Load the official CMake
# configuration from the exact binary distribution pinned by issue #2.
#
# The initial direct-executable prototype intentionally keeps USE_SANDBOX off.
# CEF 151's sandboxed Windows path uses the newer bootstrap executable/client
# DLL architecture, while issue #2 established a traditional executable linked
# directly to libcef. This temporary exception is documented in docs/CEF_OSR.md
# and will be revisited before distribution rather than hidden behind a switch.
set(USE_SANDBOX OFF CACHE BOOL "ASCIIomium direct-executable OSR prototype" FORCE)
list(PREPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
find_package(CEF REQUIRED)
add_subdirectory("${CEF_LIBCEF_DLL_WRAPPER_PATH}" "${CMAKE_BINARY_DIR}/libcef_dll_wrapper")
ADD_LOGICAL_TARGET("libcef_lib" "${CEF_LIB_DEBUG}" "${CEF_LIB_RELEASE}")
set_target_properties(libcef_dll_wrapper PROPERTIES FOLDER "CEF")

# Retain the small imported target used by the original build-info bootstrap.
add_library(CEF::libcef SHARED IMPORTED GLOBAL)
set_target_properties(CEF::libcef PROPERTIES
  IMPORTED_CONFIGURATIONS "DEBUG;RELEASE"
  IMPORTED_LOCATION_DEBUG "${CEF_ROOT}/Debug/libcef.dll"
  IMPORTED_IMPLIB_DEBUG "${CEF_ROOT}/Debug/libcef.lib"
  IMPORTED_LOCATION_RELEASE "${CEF_ROOT}/Release/libcef.dll"
  IMPORTED_IMPLIB_RELEASE "${CEF_ROOT}/Release/libcef.lib"
  INTERFACE_INCLUDE_DIRECTORIES "${CEF_ROOT}")

# Build identity is refreshed before every dependent compilation.
add_library(asciiomium_build_info STATIC
  src/app/build_info.cpp
  src/app/build_info.h)
asciiomium_add_build_identity(asciiomium_build_info)
target_include_directories(asciiomium_build_info PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(asciiomium_build_info PRIVATE CEF::libcef)
target_compile_features(asciiomium_build_info PUBLIC cxx_std_20)
target_compile_definitions(asciiomium_build_info PRIVATE
  __STDC_CONSTANT_MACROS
  __STDC_FORMAT_MACROS
  NOMINMAX
  ASCIIOMIUM_VERSION="${PROJECT_VERSION}"
  ASCIIOMIUM_BUILD_TYPE="$<CONFIG>"
  ASCIIOMIUM_ARCH="x64"
  ASCIIOMIUM_COMPILER="${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}")
set_target_properties(asciiomium_build_info PROPERTIES FOLDER "ASCIIomium")

add_library(asciiomium_resources STATIC src/app/resource_paths.cpp src/app/resource_paths.h)
target_include_directories(asciiomium_resources PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(asciiomium_resources PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)

# Browser/terminal geometry is a neutral subsystem shared by rendering and
# later input. Keep it free of CEF and Win32 so coordinate semantics are
# deterministic and directly unit-testable.
add_library(asciiomium_geometry STATIC
  src/geometry/viewport_transform.cpp
  src/geometry/viewport_transform.h)
target_include_directories(asciiomium_geometry PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(asciiomium_geometry PUBLIC cxx_std_20)
set_target_properties(asciiomium_geometry PROPERTIES FOLDER "ASCIIomium")

add_library(asciiomium_terminal STATIC
  src/terminal/differential_frame_emitter.cpp
  src/terminal/differential_frame_emitter.h
  src/terminal/full_frame_emitter.cpp
  src/terminal/full_frame_emitter.h
  src/terminal/terminal_diagnostics.cpp
  src/terminal/terminal_diagnostics.h
  src/terminal/terminal_geometry.cpp
  src/terminal/terminal_geometry.h
  src/terminal/terminal_input_reader.cpp
  src/terminal/terminal_input_reader.h
  src/terminal/terminal_sequences.cpp
  src/terminal/terminal_sequences.h
  src/terminal/terminal_session.cpp
  src/terminal/terminal_session.h
  src/terminal/terminal_console_api.h)
target_include_directories(asciiomium_terminal PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(asciiomium_terminal PUBLIC cxx_std_20)
target_compile_definitions(asciiomium_terminal PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(asciiomium_terminal PROPERTIES FOLDER "ASCIIomium")

# Transport-neutral terminal keyboard decoding. Keep this free of CEF so raw
# byte-stream behaviour and fragmentation can be tested deterministically.
add_library(asciiomium_input STATIC
  src/input/input_event.h
  src/input/keyboard_event.h
  src/input/pointer_event.h
  src/input/vt_input_parser.cpp
  src/input/vt_input_parser.h)
target_include_directories(asciiomium_input PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(asciiomium_input PUBLIC cxx_std_20)
set_target_properties(asciiomium_input PROPERTIES FOLDER "ASCIIomium")

# Pure offline renderer. This target deliberately has no dependency on CEF,
# Win32 terminal I/O, stdout or the terminal runtime.
add_library(asciiomium_render STATIC
  src/render/adaptive_glyphs.cpp
  src/render/adaptive_glyphs.h
  src/render/color_quantizer.cpp
  src/render/color_quantizer.h
  src/render/glyph_atlas.cpp
  src/render/glyph_atlas.h
  src/render/halfblock_renderer.cpp
  src/render/halfblock_renderer.h
  src/render/ppm_loader.cpp
  src/render/ppm_loader.h
  src/render/render_types.h)
target_include_directories(asciiomium_render PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(asciiomium_render PUBLIC asciiomium_geometry)
target_compile_features(asciiomium_render PUBLIC cxx_std_20)
set_target_properties(asciiomium_render PROPERTIES FOLDER "ASCIIomium")

add_library(asciiomium_render_settings STATIC src/app/render_settings.cpp src/app/render_settings.h)
target_link_libraries(asciiomium_render_settings PUBLIC asciiomium_render)
target_compile_features(asciiomium_render_settings PUBLIC cxx_std_20)

add_library(asciiomium_benchmark_support STATIC
  src/benchmark/benchmark_result.cpp
  src/benchmark/benchmark_result.h)
target_include_directories(asciiomium_benchmark_support PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(asciiomium_benchmark_support PUBLIC cxx_std_20)
set_target_properties(asciiomium_benchmark_support PROPERTIES FOLDER "ASCIIomium")

# Central live-loop pacing and bounded instrumentation are independent of both
# CEF and the terminal backend so scheduler behaviour is deterministic in unit
# tests and cannot accidentally absorb subsystem responsibilities.
add_library(asciiomium_runtime STATIC
  src/runtime/frame_scheduler.cpp
  src/runtime/frame_scheduler.h
  src/runtime/recent_performance.cpp
  src/runtime/recent_performance.h
  src/runtime/timing_series.cpp
  src/runtime/timing_series.h
  src/runtime/process_metrics.cpp
  src/runtime/process_metrics.h
  src/runtime/telemetry.cpp
  src/runtime/telemetry.h)
target_include_directories(asciiomium_runtime PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(asciiomium_runtime PUBLIC cxx_std_20)
set_target_properties(asciiomium_runtime PROPERTIES FOLDER "ASCIIomium")
target_link_libraries(asciiomium_runtime PRIVATE psapi)

# Newest-frame storage and popup composition are kept free of CEF headers so
# ownership/composition semantics can be unit-tested independently.
add_library(asciiomium_source_frame STATIC
  src/browser/popup_compositor.cpp
  src/browser/popup_compositor.h
  src/browser/source_frame.cpp
  src/browser/source_frame.h)
target_include_directories(asciiomium_source_frame PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(asciiomium_source_frame PUBLIC cxx_std_20)
set_target_properties(asciiomium_source_frame PROPERTIES
  FOLDER "ASCIIomium"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(asciiomium_browser STATIC
  src/browser/bounded_text.cpp
  src/browser/bounded_text.h
  src/browser/browser_commands.cpp
  src/browser/browser_commands.h
  src/browser/callback_state.h
  src/browser/profile_session.cpp
  src/browser/profile_session.h
  src/browser/private_process.cpp
  src/browser/private_process.h
  src/browser/runtime_app.h
  src/browser/cef_profile.h
  src/browser/cef_runtime_session.h
  src/browser/cef_key_translator.cpp
  src/browser/cef_key_translator.h
  src/browser/cef_pointer_translator.cpp
  src/browser/cef_pointer_translator.h
  src/browser/fixture_observation.cpp
  src/browser/fixture_observation.h
  src/browser/osr_client.cpp
  src/browser/osr_client.h)
target_include_directories(asciiomium_browser PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${CEF_ROOT}")
target_link_libraries(asciiomium_browser PUBLIC
  asciiomium_geometry
  asciiomium_input
  asciiomium_source_frame
  libcef_dll_wrapper
  libcef_lib
  Shell32
  ${CEF_STANDARD_LIBS})
target_compile_features(asciiomium_browser PUBLIC cxx_std_20)
target_compile_definitions(asciiomium_browser PRIVATE
  __STDC_CONSTANT_MACROS
  __STDC_FORMAT_MACROS
  NOMINMAX
  WIN32_LEAN_AND_MEAN)
add_dependencies(asciiomium_browser libcef_dll_wrapper)
set_target_properties(asciiomium_browser PROPERTIES
  FOLDER "ASCIIomium"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(asciiomium src/app/main.cpp)
target_link_libraries(asciiomium PRIVATE
  asciiomium_build_info
  asciiomium_terminal
  CEF::libcef)
target_compile_features(asciiomium PRIVATE cxx_std_20)
set_target_properties(asciiomium PROPERTIES FOLDER "ASCIIomium")

add_executable(asciiomium_live src/app/live_main.cpp src/app/windows_glyph_atlas.cpp src/app/windows_glyph_atlas.h)
target_link_libraries(asciiomium_live PRIVATE
  asciiomium_render_settings
  asciiomium_build_info
  asciiomium_resources
  asciiomium_browser
  asciiomium_render
  asciiomium_runtime
  asciiomium_terminal
  Gdi32)
target_compile_features(asciiomium_live PRIVATE cxx_std_20)
target_compile_definitions(asciiomium_live PRIVATE
  __STDC_CONSTANT_MACROS
  __STDC_FORMAT_MACROS
  NOMINMAX
  WIN32_LEAN_AND_MEAN)
set_target_properties(asciiomium_live PROPERTIES
  FOLDER "ASCIIomium"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(asciiomium_frame_dump tools/frame_dump.cpp)
target_link_libraries(asciiomium_frame_dump PRIVATE
  asciiomium_render
  asciiomium_terminal)
target_compile_features(asciiomium_frame_dump PRIVATE cxx_std_20)
set_target_properties(asciiomium_frame_dump PROPERTIES FOLDER "Tools")

add_executable(asciiomium_color_ramp tools/color_ramp.cpp)
target_link_libraries(asciiomium_color_ramp PRIVATE asciiomium_render)
target_compile_features(asciiomium_color_ramp PRIVATE cxx_std_20)
set_target_properties(asciiomium_color_ramp PROPERTIES FOLDER "Tools")

add_executable(asciiomium_vt_preview tools/vt_preview.cpp)
target_link_libraries(asciiomium_vt_preview PRIVATE
  asciiomium_render
  asciiomium_terminal)
target_compile_features(asciiomium_vt_preview PRIVATE cxx_std_20)
set_target_properties(asciiomium_vt_preview PROPERTIES FOLDER "Tools")

add_executable(asciiomium_benchmark tools/offline_benchmark.cpp)
target_link_libraries(asciiomium_benchmark PRIVATE
  asciiomium_benchmark_support
  asciiomium_render
  asciiomium_terminal
  Psapi)
target_compile_features(asciiomium_benchmark PRIVATE cxx_std_20)
target_compile_definitions(asciiomium_benchmark PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(asciiomium_benchmark PROPERTIES FOLDER "Tools")

add_executable(asciiomium_cef_capture tools/cef_capture.cpp)
target_link_libraries(asciiomium_cef_capture PRIVATE asciiomium_browser asciiomium_resources asciiomium_build_info)
target_compile_features(asciiomium_cef_capture PRIVATE cxx_std_20)
target_compile_definitions(asciiomium_cef_capture PRIVATE
  __STDC_CONSTANT_MACROS
  __STDC_FORMAT_MACROS
  NOMINMAX
  WIN32_LEAN_AND_MEAN)
set_target_properties(asciiomium_cef_capture PROPERTIES
  FOLDER "Tools"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(asciiomium_runtime_probe tools/browser_runtime_probe.cpp)
target_link_libraries(asciiomium_runtime_probe PRIVATE asciiomium_browser asciiomium_build_info)
target_compile_definitions(asciiomium_runtime_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN
  ASCIIOMIUM_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# Even a version-only executable can cause the Windows loader to resolve CEF's
# sibling DLL dependencies before main(), so stage the complete DLL manifest
# declared by the pinned CEF release.
function(asciiomium_stage_cef_runtime target)
  foreach(cef_runtime_dll IN LISTS ASCIIOMIUM_CEF_RUNTIME_DLLS)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${CEF_ROOT}/$<CONFIG>/${cef_runtime_dll}"
              "$<TARGET_FILE_DIR:${target}>"
      COMMENT "Staging ${cef_runtime_dll} for ${target}")
  endforeach()
endfunction()

# A functioning browser additionally needs V8/Vulkan metadata and the CEF
# resource/locales payload beside the executable.
function(asciiomium_stage_cef_browser_runtime target)
  asciiomium_stage_cef_runtime(${target})

  foreach(cef_config_file IN ITEMS v8_context_snapshot.bin vk_swiftshader_icd.json)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${CEF_ROOT}/$<CONFIG>/${cef_config_file}"
              "$<TARGET_FILE_DIR:${target}>"
      COMMENT "Staging ${cef_config_file} for ${target}")
  endforeach()

  foreach(cef_resource_file IN ITEMS
      chrome_100_percent.pak
      chrome_200_percent.pak
      resources.pak
      icudtl.dat)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${CEF_ROOT}/Resources/${cef_resource_file}"
              "$<TARGET_FILE_DIR:${target}>"
      COMMENT "Staging CEF resource ${cef_resource_file} for ${target}")
  endforeach()

  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CEF_ROOT}/Resources/locales"
            "$<TARGET_FILE_DIR:${target}>/locales"
    COMMENT "Staging CEF locales for ${target}")
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/fixtures/web"
            "$<TARGET_FILE_DIR:${target}>/fixtures/web"
    COMMENT "Staging executable-relative web fixtures for ${target}")
endfunction()

asciiomium_stage_cef_runtime(asciiomium)
asciiomium_stage_cef_browser_runtime(asciiomium_live)
asciiomium_stage_cef_browser_runtime(asciiomium_cef_capture)
asciiomium_stage_cef_browser_runtime(asciiomium_runtime_probe)


# Independent Renaissance oracles consume production pixels/cells but implement
# their own decoding and receipt checks. They are not packaged as browser APIs.
add_executable(asciiomium_adaptive_probe tools/adaptive_native_probe.cpp)
target_link_libraries(asciiomium_adaptive_probe PRIVATE asciiomium_render)
target_compile_features(asciiomium_adaptive_probe PRIVATE cxx_std_20)
target_include_directories(asciiomium_adaptive_probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_dependencies(asciiomium_adaptive_probe asciiomium_refresh_build_identity)
set_target_properties(asciiomium_adaptive_probe PROPERTIES FOLDER "Tools")

add_executable(asciiomium_vt_corpus tools/vt_corpus.cpp)
target_link_libraries(asciiomium_vt_corpus PRIVATE asciiomium_terminal asciiomium_render)
target_compile_features(asciiomium_vt_corpus PRIVATE cxx_std_20)
set_target_properties(asciiomium_vt_corpus PROPERTIES FOLDER "Tools")

add_executable(asciiomium_vt_throughput_benchmark tools/vt_throughput_benchmark.cpp)
target_link_libraries(asciiomium_vt_throughput_benchmark PRIVATE asciiomium_terminal asciiomium_render asciiomium_runtime)
target_compile_features(asciiomium_vt_throughput_benchmark PRIVATE cxx_std_20)
set_target_properties(asciiomium_vt_throughput_benchmark PROPERTIES FOLDER "Tools")

enable_testing()
add_executable(navigation_status_tests tests/navigation_status_test.cpp)
target_include_directories(navigation_status_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(navigation_status_tests PRIVATE cxx_std_20)
add_test(NAME navigation_status COMMAND "$<TARGET_FILE:navigation_status_tests>")
add_executable(adaptive_glyph_tests tests/adaptive_glyph_test.cpp)
target_link_libraries(adaptive_glyph_tests PRIVATE asciiomium_render)
add_test(NAME adaptive_glyph COMMAND "$<TARGET_FILE:adaptive_glyph_tests>")
add_executable(render_settings_tests tests/render_settings_test.cpp)
target_link_libraries(render_settings_tests PRIVATE asciiomium_render_settings)
add_test(NAME render_settings COMMAND "$<TARGET_FILE:render_settings_tests>")
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME vt_independent_decoder
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_vt_replay.py" --self-test)
add_test(NAME vt_replay_negative_controls
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/vt_replay_negative_test.py")
add_test(NAME live_throughput_contract
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/live_throughput_test.py")
add_test(NAME adaptive_native_probe
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/adaptive_native_probe_test.py"
    --probe "$<TARGET_FILE:asciiomium_adaptive_probe>")
set_tests_properties(adaptive_native_probe PROPERTIES TIMEOUT 120)
add_test(NAME runtime_process_evidence
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/runtime_process_test.py")
set_tests_properties(runtime_process_evidence PROPERTIES TIMEOUT 60)
add_test(NAME package_inventory
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/package_inventory_test.py")
add_test(NAME build_identity_refresh
  COMMAND "${CMAKE_COMMAND}"
    "-DTEST_SOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DTEST_BINARY_ROOT=${CMAKE_CURRENT_BINARY_DIR}/identity-regression"
    "-DTEST_GENERATOR=${CMAKE_GENERATOR}"
    "-DTEST_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
    "-DTEST_BUILD_CONFIG=$<CONFIG>"
    "-P" "${CMAKE_CURRENT_SOURCE_DIR}/tests/build_identity_test.cmake")
set_tests_properties(build_identity_refresh PROPERTIES TIMEOUT 120)

add_executable(asciiomium_tests tests/build_info_test.cpp)
target_link_libraries(asciiomium_tests PRIVATE asciiomium_build_info CEF::libcef)
target_compile_features(asciiomium_tests PRIVATE cxx_std_20)
set_target_properties(asciiomium_tests PROPERTIES FOLDER "Tests")
asciiomium_stage_cef_runtime(asciiomium_tests)
add_test(NAME build_info COMMAND "$<TARGET_FILE:asciiomium_tests>")

add_executable(terminal_logic_tests tests/terminal_logic_test.cpp)
target_link_libraries(terminal_logic_tests PRIVATE asciiomium_terminal)
target_compile_features(terminal_logic_tests PRIVATE cxx_std_20)
set_target_properties(terminal_logic_tests PROPERTIES FOLDER "Tests")
add_test(NAME terminal_logic COMMAND "$<TARGET_FILE:terminal_logic_tests>")

add_executable(terminal_console_smoke tests/terminal_console_smoke.cpp)
target_link_libraries(terminal_console_smoke PRIVATE asciiomium_terminal)
target_compile_features(terminal_console_smoke PRIVATE cxx_std_20)
set_target_properties(terminal_console_smoke PROPERTIES FOLDER "Tests")
add_test(NAME terminal_console_smoke COMMAND "$<TARGET_FILE:terminal_console_smoke>")

add_executable(terminal_lifecycle_tests tests/terminal_lifecycle_test.cpp)
target_link_libraries(terminal_lifecycle_tests PRIVATE asciiomium_terminal)
target_compile_features(terminal_lifecycle_tests PRIVATE cxx_std_20)
set_target_properties(terminal_lifecycle_tests PROPERTIES FOLDER "Tests")
add_test(NAME terminal_lifecycle COMMAND "$<TARGET_FILE:terminal_lifecycle_tests>")
set_tests_properties(terminal_lifecycle PROPERTIES TIMEOUT 30)

add_executable(terminal_input_tests tests/terminal_input_test.cpp)
target_link_libraries(terminal_input_tests PRIVATE asciiomium_terminal)
set_target_properties(terminal_input_tests PROPERTIES FOLDER "Tests")
add_test(NAME terminal_input COMMAND "$<TARGET_FILE:terminal_input_tests>")
set_tests_properties(terminal_input PROPERTIES TIMEOUT 20)

add_executable(terminal_input_console tests/terminal_input_console_test.cpp)
target_link_libraries(terminal_input_console PRIVATE asciiomium_terminal)
set_target_properties(terminal_input_console PROPERTIES FOLDER "Tests")
add_test(NAME terminal_input_console COMMAND "$<TARGET_FILE:terminal_input_console>")
set_tests_properties(terminal_input_console PROPERTIES TIMEOUT 60)

add_executable(full_frame_emitter_tests tests/full_frame_emitter_test.cpp)
target_link_libraries(full_frame_emitter_tests PRIVATE asciiomium_terminal)
target_compile_features(full_frame_emitter_tests PRIVATE cxx_std_20)
set_target_properties(full_frame_emitter_tests PROPERTIES FOLDER "Tests")
add_test(NAME full_frame_emitter COMMAND "$<TARGET_FILE:full_frame_emitter_tests>")

add_executable(vt_console_smoke tests/vt_console_smoke.cpp)
target_link_libraries(vt_console_smoke PRIVATE asciiomium_terminal)
target_compile_features(vt_console_smoke PRIVATE cxx_std_20)
set_target_properties(vt_console_smoke PROPERTIES FOLDER "Tests")
add_test(NAME vt_console_smoke COMMAND "$<TARGET_FILE:vt_console_smoke>")

add_executable(render_golden_tests tests/render_golden_test.cpp)
target_link_libraries(render_golden_tests PRIVATE asciiomium_render)
target_compile_features(render_golden_tests PRIVATE cxx_std_20)
target_compile_definitions(render_golden_tests PRIVATE
  ASCIIOMIUM_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(render_golden_tests PROPERTIES FOLDER "Tests")
add_test(NAME render_golden COMMAND "$<TARGET_FILE:render_golden_tests>")

add_executable(color_quantizer_tests tests/color_quantizer_test.cpp)
target_link_libraries(color_quantizer_tests PRIVATE asciiomium_render)
target_compile_features(color_quantizer_tests PRIVATE cxx_std_20)
set_target_properties(color_quantizer_tests PROPERTIES FOLDER "Tests")
add_test(NAME color_quantizer COMMAND "$<TARGET_FILE:color_quantizer_tests>")

add_executable(benchmark_result_tests tests/benchmark_result_test.cpp)
target_link_libraries(benchmark_result_tests PRIVATE asciiomium_benchmark_support)
target_compile_features(benchmark_result_tests PRIVATE cxx_std_20)
set_target_properties(benchmark_result_tests PROPERTIES FOLDER "Tests")
add_test(NAME benchmark_result COMMAND "$<TARGET_FILE:benchmark_result_tests>")

add_executable(input_parser_tests tests/input_parser_test.cpp)
target_link_libraries(input_parser_tests PRIVATE asciiomium_input)
target_compile_features(input_parser_tests PRIVATE cxx_std_20)
set_target_properties(input_parser_tests PROPERTIES FOLDER "Tests")
add_test(NAME input_parser COMMAND "$<TARGET_FILE:input_parser_tests>")

add_executable(browser_commands_tests tests/browser_commands_test.cpp)
target_link_libraries(browser_commands_tests PRIVATE asciiomium_browser)
add_test(NAME browser_commands COMMAND "$<TARGET_FILE:browser_commands_tests>")

add_executable(profile_session_tests tests/profile_session_test.cpp)
target_link_libraries(profile_session_tests PRIVATE asciiomium_browser)
add_test(NAME profile_session COMMAND "$<TARGET_FILE:profile_session_tests>")

add_executable(private_process_tests tests/private_process_test.cpp)
target_link_libraries(private_process_tests PRIVATE asciiomium_browser)
add_test(NAME private_process COMMAND "$<TARGET_FILE:private_process_tests>")

add_executable(cef_key_translator_tests tests/cef_key_translator_test.cpp)
target_link_libraries(cef_key_translator_tests PRIVATE asciiomium_browser)
target_compile_features(cef_key_translator_tests PRIVATE cxx_std_20)
set_target_properties(cef_key_translator_tests PROPERTIES
  FOLDER "Tests"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_test(NAME cef_key_translator COMMAND "$<TARGET_FILE:cef_key_translator_tests>")

add_executable(cef_pointer_translator_tests tests/cef_pointer_translator_test.cpp)
target_link_libraries(cef_pointer_translator_tests PRIVATE
  asciiomium_browser
  asciiomium_geometry)
target_compile_features(cef_pointer_translator_tests PRIVATE cxx_std_20)
set_target_properties(cef_pointer_translator_tests PROPERTIES
  FOLDER "Tests"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_test(NAME cef_pointer_translator
         COMMAND "$<TARGET_FILE:cef_pointer_translator_tests>")

add_executable(fixture_observation_tests tests/fixture_observation_test.cpp)
target_link_libraries(fixture_observation_tests PRIVATE asciiomium_browser)
target_compile_features(fixture_observation_tests PRIVATE cxx_std_20)
set_target_properties(fixture_observation_tests PROPERTIES
  FOLDER "Tests"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_test(NAME fixture_observation COMMAND "$<TARGET_FILE:fixture_observation_tests>")

add_executable(source_frame_tests tests/source_frame_test.cpp)
target_link_libraries(source_frame_tests PRIVATE asciiomium_source_frame)
target_compile_features(source_frame_tests PRIVATE cxx_std_20)
set_target_properties(source_frame_tests PROPERTIES
  FOLDER "Tests"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_test(NAME source_frame COMMAND "$<TARGET_FILE:source_frame_tests>")
set_tests_properties(source_frame PROPERTIES TIMEOUT 30)

add_executable(callback_boundary_tests tests/callback_boundary_test.cpp)
target_link_libraries(callback_boundary_tests PRIVATE asciiomium_browser)
set_target_properties(callback_boundary_tests PROPERTIES
  FOLDER "Tests"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_test(NAME callback_boundary COMMAND "$<TARGET_FILE:callback_boundary_tests>")
set_tests_properties(callback_boundary PROPERTIES TIMEOUT 30)

add_executable(osr_callback_tests tests/osr_callback_test.cpp)
target_link_libraries(osr_callback_tests PRIVATE asciiomium_browser)
target_compile_definitions(osr_callback_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(osr_callback_tests PROPERTIES
  FOLDER "Tests"
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
asciiomium_stage_cef_runtime(osr_callback_tests)
add_test(NAME osr_callback COMMAND "$<TARGET_FILE:osr_callback_tests>")
set_tests_properties(osr_callback PROPERTIES TIMEOUT 30)

add_executable(live_runtime_tests tests/live_runtime_test.cpp)
target_link_libraries(live_runtime_tests PRIVATE
  asciiomium_runtime
  asciiomium_source_frame)
target_compile_features(live_runtime_tests PRIVATE cxx_std_20)
set_target_properties(live_runtime_tests PROPERTIES FOLDER "Tests")
add_test(NAME live_runtime COMMAND "$<TARGET_FILE:live_runtime_tests>")

add_executable(viewport_transform_tests tests/viewport_transform_test.cpp)
target_link_libraries(viewport_transform_tests PRIVATE asciiomium_geometry)
target_compile_features(viewport_transform_tests PRIVATE cxx_std_20)
set_target_properties(viewport_transform_tests PROPERTIES FOLDER "Tests")
add_test(NAME viewport_transform COMMAND "$<TARGET_FILE:viewport_transform_tests>")

message(STATUS "ASCIIomium version: ${PROJECT_VERSION}")
message(STATUS "Pinned CEF: ${ASCIIOMIUM_CEF_VERSION}")
message(STATUS "CEF root: ${CEF_ROOT}")
message(STATUS "CEF sandbox for direct OSR prototype: ${USE_SANDBOX}")
message(STATUS "Target architecture: x64")

# Issue #14 keeps differential planning/serialization independently replayable.
add_executable(differential_frame_emitter_tests tests/differential_frame_emitter_test.cpp)
target_link_libraries(differential_frame_emitter_tests PRIVATE asciiomium_terminal asciiomium_render)
target_compile_features(differential_frame_emitter_tests PRIVATE cxx_std_20)
set_target_properties(differential_frame_emitter_tests PROPERTIES FOLDER "Tests")
add_test(NAME differential_frame_emitter COMMAND "$<TARGET_FILE:differential_frame_emitter_tests>")

add_executable(asciiomium_differential_benchmark tools/differential_benchmark.cpp)
target_link_libraries(asciiomium_differential_benchmark PRIVATE
  asciiomium_terminal asciiomium_render asciiomium_runtime)
target_compile_features(asciiomium_differential_benchmark PRIVATE cxx_std_20)
set_target_properties(asciiomium_differential_benchmark PROPERTIES FOLDER "Tools")

# Issue #15's report/duration/process arithmetic remains portable and testable
# without constructing a live CEF browser.
add_executable(runtime_telemetry_tests tests/runtime_telemetry_test.cpp)
target_link_libraries(runtime_telemetry_tests PRIVATE asciiomium_runtime)
target_compile_features(runtime_telemetry_tests PRIVATE cxx_std_20)
set_target_properties(runtime_telemetry_tests PROPERTIES FOLDER "Tests")
add_test(NAME runtime_telemetry COMMAND "$<TARGET_FILE:runtime_telemetry_tests>")

add_executable(asciiomium_telemetry_overhead tools/telemetry_overhead.cpp)
target_link_libraries(asciiomium_telemetry_overhead PRIVATE asciiomium_runtime)
target_compile_features(asciiomium_telemetry_overhead PRIVATE cxx_std_20)
set_target_properties(asciiomium_telemetry_overhead PROPERTIES FOLDER "Tools")


add_executable(recent_performance_tests tests/recent_performance_test.cpp)
target_link_libraries(recent_performance_tests PRIVATE asciiomium_runtime)
target_compile_features(recent_performance_tests PRIVATE cxx_std_20)
set_target_properties(recent_performance_tests PROPERTIES FOLDER "Tests")
add_test(NAME recent_performance COMMAND "$<TARGET_FILE:recent_performance_tests>")
