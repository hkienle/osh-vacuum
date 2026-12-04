# CaznicOS portable core. Dual-use (PLAN §2):
#  - inside an ESP-IDF build (ESP_PLATFORM set) it registers itself as the component "core";
#  - everywhere else (host tests, caznic-tool, WebAssembly) it is a plain static library `caznic_core`.
# The core includes no ESP-IDF or FreeRTOS header; a platform links its own implementation of hal/hal.h.

# ESP-IDF first reads every component's CMakeLists.txt in script mode (to collect requirements), where
# CONFIGURE_DEPENDS is an error; the real configure run re-globs on every build.
set(CAZNIC_GLOB_FLAGS CONFIGURE_DEPENDS)
if(CMAKE_BUILD_EARLY_EXPANSION)
  set(CAZNIC_GLOB_FLAGS "")
endif()

file(GLOB_RECURSE CAZNIC_CORE_SOURCES ${CAZNIC_GLOB_FLAGS}
  "${CMAKE_CURRENT_LIST_DIR}/base/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/services/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/graph/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/nodes/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/driver/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/link/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/system/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/vm/*.c")
set(CAZNIC_CJSON_SOURCES "${CMAKE_CURRENT_LIST_DIR}/third_party/cjson/cJSON.c")
# Deepest JSON the core parses (cJSON's default is 1000): every document it reads (requests, configurations, drivers
# with ops nested kDrvMaxDepth levels) fits in 16, and recursive walkers stay far from the 8–12 KB task stacks.
set(CAZNIC_JSON_DEPTH 16)
set(CAZNIC_CORE_INCLUDES
  "${CMAKE_CURRENT_LIST_DIR}"
  "${CMAKE_CURRENT_LIST_DIR}/include"
  "${CMAKE_CURRENT_LIST_DIR}/third_party/cjson"
  "${CMAKE_CURRENT_LIST_DIR}/../../../sdk/include")  # caznic_driver.h (code blocks); never sdk/include/libc

if(ESP_PLATFORM)
  idf_component_register(
    SRCS ${CAZNIC_CORE_SOURCES} ${CAZNIC_CJSON_SOURCES}
    INCLUDE_DIRS ${CAZNIC_CORE_INCLUDES}
    PRIV_REQUIRES wamr)
  # Problem paths ("nodes/3/params/…") are cut to their buffers on purpose; GCC's truncation analysis would flag every
  # one of those snprintf calls (clang on the host does not have this warning).
  target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -Wno-format-truncation)
  target_compile_definitions(${COMPONENT_LIB} PUBLIC CJSON_NESTING_LIMIT=${CAZNIC_JSON_DEPTH})
  # Bundled code packages with code.native (M23): compiled into the image, plus the table drv_native.c reads.
  # (The host build calls this from sim/CMakeLists.txt.)
  if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    include("${CMAKE_CURRENT_LIST_DIR}/driver/native_packages.cmake")
    caznic_native_packages(${COMPONENT_LIB})
  endif()
else()
  add_library(caznic_cjson STATIC ${CAZNIC_CJSON_SOURCES})
  target_include_directories(caznic_cjson PUBLIC "${CMAKE_CURRENT_LIST_DIR}/third_party/cjson")
  target_compile_definitions(caznic_cjson PUBLIC CJSON_NESTING_LIMIT=${CAZNIC_JSON_DEPTH})

  add_library(caznic_core STATIC ${CAZNIC_CORE_SOURCES})
  if(TARGET caznic_wamr)
    target_link_libraries(caznic_core PRIVATE caznic_wamr)
  endif()
  target_include_directories(caznic_core PUBLIC ${CAZNIC_CORE_INCLUDES})
  target_link_libraries(caznic_core PUBLIC caznic_cjson m)
  set_target_properties(caznic_core caznic_cjson PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  target_compile_options(caznic_core PRIVATE -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()
