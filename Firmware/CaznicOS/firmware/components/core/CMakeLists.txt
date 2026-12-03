# CaznicOS portable core. Dual-use (PLAN §2):
#  - inside an ESP-IDF build (ESP_PLATFORM set) it registers itself as the component "core";
#  - everywhere else (host tests, caznic-tool, WebAssembly) it is a plain static library `caznic_core`.
# The core includes no ESP-IDF or FreeRTOS header; a platform links its own implementation of hal/hal.h.

file(GLOB_RECURSE CAZNIC_CORE_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_LIST_DIR}/base/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/services/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/graph/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/nodes/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/driver/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/link/*.c"
  "${CMAKE_CURRENT_LIST_DIR}/system/*.c")
set(CAZNIC_CJSON_SOURCES "${CMAKE_CURRENT_LIST_DIR}/third_party/cjson/cJSON.c")
set(CAZNIC_CORE_INCLUDES
  "${CMAKE_CURRENT_LIST_DIR}"
  "${CMAKE_CURRENT_LIST_DIR}/include"
  "${CMAKE_CURRENT_LIST_DIR}/third_party/cjson")

if(ESP_PLATFORM)
  idf_component_register(
    SRCS ${CAZNIC_CORE_SOURCES} ${CAZNIC_CJSON_SOURCES}
    INCLUDE_DIRS ${CAZNIC_CORE_INCLUDES})
  target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
else()
  add_library(caznic_cjson STATIC ${CAZNIC_CJSON_SOURCES})
  target_include_directories(caznic_cjson PUBLIC "${CMAKE_CURRENT_LIST_DIR}/third_party/cjson")

  add_library(caznic_core STATIC ${CAZNIC_CORE_SOURCES})
  target_include_directories(caznic_core PUBLIC ${CAZNIC_CORE_INCLUDES})
  target_link_libraries(caznic_core PUBLIC caznic_cjson m)
  set_target_properties(caznic_core caznic_cjson PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  target_compile_options(caznic_core PRIVATE -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()
