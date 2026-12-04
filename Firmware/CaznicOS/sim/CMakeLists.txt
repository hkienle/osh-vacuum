# CaznicOS simulator build (plain host CMake, PLAN §10.1): the portable core plus sim/port_host, the Unity test
# suites and caznic-tool. Configure with sim/run-tests.sh, or:
#   cmake -S sim -B sim/out/host -G Ninja && cmake --build sim/out/host && ctest --test-dir sim/out/host
cmake_minimum_required(VERSION 3.20)
project(caznic_sim C)

option(CAZNIC_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(CAZNIC_EM_TESTS "With Emscripten: also build test_vm as a Node program (sim/wasm/test-vm.sh)" OFF)

set(CAZNIC_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
get_filename_component(CAZNIC_ROOT "${CAZNIC_ROOT}" ABSOLUTE)

if(CAZNIC_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

set(CAZNIC_WARNINGS -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes)

# core and port_host link each other (the core calls the HAL); Apple's linker reports the repeated archives.
if(APPLE)
  include(CheckLinkerFlag)
  check_linker_flag(C "-Wl,-no_warn_duplicate_libraries" CAZNIC_LD_NO_DUP_WARN)
  if(CAZNIC_LD_NO_DUP_WARN)
    add_link_options("-Wl,-no_warn_duplicate_libraries")
  endif()
endif()

# ---------------------------------------------------------------- core
add_subdirectory("${CAZNIC_ROOT}/firmware/components/wamr" wamr)
add_subdirectory("${CAZNIC_ROOT}/firmware/components/core" core)
include("${CAZNIC_ROOT}/firmware/components/core/driver/native_packages.cmake" OPTIONAL RESULT_VARIABLE CAZNIC_NATIVE_CMAKE)
if(CAZNIC_NATIVE_CMAKE)
  caznic_native_packages(caznic_core)
endif()

# ---------------------------------------------------------------- embedded assets
# The bundled drivers and the default configuration are compiled into the image, exactly like EMBED_TXTFILES on the
# device (PLAN §3.6), so host builds need no repository files at runtime.
file(GLOB CAZNIC_DRIVER_FILES CONFIGURE_DEPENDS "${CAZNIC_ROOT}/drivers/*.json")
set(CAZNIC_DEFAULT_CONFIG "${CAZNIC_ROOT}/configs/default.json")
set(CAZNIC_ASSETS_C "${CMAKE_CURRENT_BINARY_DIR}/embedded_assets.c")
string(REPLACE ";" "|" CAZNIC_DRIVER_ARG "${CAZNIC_DRIVER_FILES}")  # a shell would split a ;-list
add_custom_command(
  OUTPUT "${CAZNIC_ASSETS_C}"
  COMMAND ${CMAKE_COMMAND} -DOUT=${CAZNIC_ASSETS_C} -DDEFAULT_CONFIG=${CAZNIC_DEFAULT_CONFIG}
          "-DDRIVERS=${CAZNIC_DRIVER_ARG}" -P "${CMAKE_CURRENT_LIST_DIR}/embed_assets.cmake"
  DEPENDS ${CAZNIC_DRIVER_FILES} "${CAZNIC_DEFAULT_CONFIG}" "${CMAKE_CURRENT_LIST_DIR}/embed_assets.cmake"
  COMMENT "Embedding bundled drivers and the default configuration"
  VERBATIM)

# ---------------------------------------------------------------- host port
file(GLOB CAZNIC_PORT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/port_host/*.c")
add_library(caznic_port_host STATIC ${CAZNIC_PORT_SOURCES} "${CAZNIC_ASSETS_C}")
target_include_directories(caznic_port_host PUBLIC "${CMAKE_CURRENT_LIST_DIR}/port_host")
target_link_libraries(caznic_port_host PUBLIC caznic_core)
target_link_libraries(caznic_core PUBLIC caznic_port_host)  # the core calls the HAL implemented here
set_target_properties(caznic_port_host PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
target_compile_options(caznic_port_host PRIVATE ${CAZNIC_WARNINGS})

# ---------------------------------------------------------------- test support
# Unity and the shared fixtures: for the host tests, and with Emscripten for CAZNIC_EM_TESTS.
if(NOT EMSCRIPTEN OR CAZNIC_EM_TESTS)
  add_library(caznic_unity STATIC "${CMAKE_CURRENT_LIST_DIR}/third_party/unity/unity.c")
  target_include_directories(caznic_unity PUBLIC "${CMAKE_CURRENT_LIST_DIR}/third_party/unity")
  target_compile_definitions(caznic_unity PUBLIC UNITY_INCLUDE_DOUBLE UNITY_SUPPORT_64)

  file(GLOB CAZNIC_TEST_SUPPORT CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/tests/support/*.c")
  add_library(caznic_test_support STATIC ${CAZNIC_TEST_SUPPORT})
  target_include_directories(caznic_test_support PUBLIC "${CMAKE_CURRENT_LIST_DIR}/tests/support")
  target_link_libraries(caznic_test_support PUBLIC caznic_core caznic_port_host caznic_unity)
  target_compile_definitions(caznic_test_support PUBLIC CAZNIC_ROOT="${CAZNIC_ROOT}")
  target_compile_options(caznic_test_support PRIVATE ${CAZNIC_WARNINGS})
endif()

# ---------------------------------------------------------------- WebAssembly simulator
# With the Emscripten toolchain (sim/wasm/build.sh) only the simulator module is built: an ES module plus its .wasm,
# loaded by @caznic/sim in a Web Worker (browser) or in-process (Node, Vitest). Tests and caznic-tool are host only,
# except test_vm with CAZNIC_EM_TESTS.
if(EMSCRIPTEN)
  set(CAZNIC_SIM_OUT "${CAZNIC_ROOT}/sim/js/wasm" CACHE PATH "Where the simulator module is written")
  add_executable(caznic-sim "${CMAKE_CURRENT_LIST_DIR}/wasm/sim_main.c")
  target_link_libraries(caznic-sim PRIVATE caznic_core caznic_port_host)
  target_compile_options(caznic-sim PRIVATE ${CAZNIC_WARNINGS})
  set_target_properties(caznic-sim PROPERTIES SUFFIX ".mjs" RUNTIME_OUTPUT_DIRECTORY "${CAZNIC_SIM_OUT}")
  target_link_options(caznic-sim PRIVATE
    -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createCaznicSim
    -sENVIRONMENT=web,worker,node
    -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=16MB -sSTACK_SIZE=1MB
    -sFORCE_FILESYSTEM=1 -lidbfs.js
    -sEXPORTED_RUNTIME_METHODS=FS,IDBFS,HEAPU8,UTF8ToString,stringToUTF8,lengthBytesUTF8
    -sEXPORTED_FUNCTIONS=_sim_init,_sim_step,_sim_rx,_sim_rx_buffer,_sim_rx_buffer_size,_sim_speed,_sim_slot_ms,_sim_fs_changes,_sim_stop,_malloc,_free
    -sINCOMING_MODULE_JS_API=wasmBinary,print,printErr
    -sEXIT_RUNTIME=0 -sINVOKE_RUN=0)
  # The display screens alone, for the app's mirror and preview: small, the .wasm inlined so every shell loads it alike.
  add_executable(caznic-gfx "${CMAKE_CURRENT_LIST_DIR}/wasm/gfx_main.c")
  target_link_libraries(caznic-gfx PRIVATE caznic_core caznic_port_host)
  target_compile_options(caznic-gfx PRIVATE ${CAZNIC_WARNINGS})
  set_target_properties(caznic-gfx PROPERTIES SUFFIX ".mjs" RUNTIME_OUTPUT_DIRECTORY "${CAZNIC_SIM_OUT}")
  target_link_options(caznic-gfx PRIVATE
    -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createCaznicGfx -sSINGLE_FILE=1
    -sENVIRONMENT=web,worker,node
    -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=256KB
    -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString,stringToUTF8,lengthBytesUTF8
    -sEXPORTED_FUNCTIONS=_gfx_render,_gfx_screens,_malloc,_free
    -sEXIT_RUNTIME=0 -sINVOKE_RUN=0)
  # The code-block VM's tests as a Node program (sim/wasm/test-vm.sh): WAMR in the 32-bit build the simulator uses.
  if(CAZNIC_EM_TESTS)
    add_executable(test_vm "${CMAKE_CURRENT_LIST_DIR}/tests/test_vm.c")
    target_link_libraries(test_vm PRIVATE caznic_test_support)
    target_compile_options(test_vm PRIVATE ${CAZNIC_WARNINGS})
    set_target_properties(test_vm PROPERTIES SUFFIX ".js")
    target_link_options(test_vm PRIVATE -sENVIRONMENT=node -sNODERAWFS=1 -sEXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1)
  endif()
  return()
endif()

# ---------------------------------------------------------------- tests
enable_testing()
file(GLOB CAZNIC_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/tests/test_*.c")
foreach(test_src ${CAZNIC_TESTS})
  get_filename_component(test_name "${test_src}" NAME_WE)
  add_executable(${test_name} "${test_src}")
  target_link_libraries(${test_name} PRIVATE caznic_test_support)
  target_compile_options(${test_name} PRIVATE ${CAZNIC_WARNINGS})
  add_test(NAME ${test_name} COMMAND ${test_name} WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endforeach()

# Layering rule of PLAN §3.1, checked on every test run.
add_test(NAME check_layers
         COMMAND ${CMAKE_COMMAND} -DCORE=${CAZNIC_ROOT}/firmware/components/core -P "${CMAKE_CURRENT_LIST_DIR}/tests/check_layers.cmake")

# ---------------------------------------------------------------- caznic-tool
file(GLOB CAZNIC_TOOL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/tool/*.c")
if(CAZNIC_TOOL_SOURCES)
  add_executable(caznic-tool ${CAZNIC_TOOL_SOURCES})
  target_include_directories(caznic-tool PRIVATE "${CMAKE_CURRENT_LIST_DIR}/tool")
  target_link_libraries(caznic-tool PRIVATE caznic_core caznic_port_host)
  target_compile_options(caznic-tool PRIVATE ${CAZNIC_WARNINGS})
  set_target_properties(caznic-tool PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
  target_compile_definitions(caznic-tool PRIVATE CAZNIC_ROOT="${CAZNIC_ROOT}")
endif()
