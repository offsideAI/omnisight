set(OMNISIGHT_ASSETS_DIR "${CMAKE_SOURCE_DIR}/assets")
set(OMNISIGHT_FIXTURES_DIR "${CMAKE_SOURCE_DIR}/tests/fixtures")
set(OMNISIGHT_OUTPUT_DIR "${CMAKE_BINARY_DIR}/test-output")
file(MAKE_DIRECTORY "${OMNISIGHT_OUTPUT_DIR}")

function(omnisight_test_target name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE omnisight_headless)
  target_include_directories(${name} PRIVATE "${CMAKE_SOURCE_DIR}/tests")
  target_compile_definitions(${name} PRIVATE
    OMNISIGHT_ASSETS_DIR="${OMNISIGHT_ASSETS_DIR}"
    OMNISIGHT_FIXTURES_DIR="${OMNISIGHT_FIXTURES_DIR}"
    OMNISIGHT_SHADERS_DIR="${CMAKE_SOURCE_DIR}/shaders"
    OMNISIGHT_OUTPUT_DIR="${OMNISIGHT_OUTPUT_DIR}")
endfunction()

file(GLOB OMNISIGHT_UNIT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/unit/*.cpp")
omnisight_test_target(omnisight_tests test_main.cpp ${OMNISIGHT_UNIT_SOURCES})
add_test(NAME unit COMMAND omnisight_tests)

file(GLOB OMNISIGHT_E2E_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/e2e/*.cpp")
omnisight_test_target(omnisight_e2e test_main.cpp ${OMNISIGHT_E2E_SOURCES})
add_test(NAME e2e COMMAND omnisight_e2e)

# Frame-cost benchmark (run by hand).
omnisight_test_target(omnisight_bench bench/bench_main.cpp)

# Live smoke test and screenshot tool: the real network through libcurl.
find_package(CURL QUIET)
if(CURL_FOUND)
  omnisight_test_target(omnisight_live live/live_main.cpp "${CMAKE_SOURCE_DIR}/src/platform/common/http_curl.cpp")
  target_include_directories(omnisight_live PRIVATE "${CMAKE_SOURCE_DIR}/src")
  target_link_libraries(omnisight_live PRIVATE CURL::libcurl)
endif()

# HLSL syntax and type check with an independent compiler, when one is installed.
find_program(OMNISIGHT_GLSLANG NAMES glslang glslangValidator)
if(OMNISIGHT_GLSLANG)
  add_test(NAME shaders COMMAND "${CMAKE_SOURCE_DIR}/tests/tools/check_shaders.sh" "${OMNISIGHT_GLSLANG}" "${CMAKE_SOURCE_DIR}/shaders")
else()
  message(STATUS "Omnisight: glslang not found; the HLSL check is skipped")
endif()
