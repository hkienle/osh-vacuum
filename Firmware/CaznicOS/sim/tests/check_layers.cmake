# Checks the layering rule of PLAN §3.1 by include paths (cmake -P script, run by ctest as `check_layers`):
# a module may include only its own layer or layers below it, and nothing in the core includes ESP-IDF or FreeRTOS.
# Layers from bottom to top: base + hal (the bottom layer: hal.h uses err_t, base uses time and locks) < services <
# graph < nodes, driver < link < system.

set(rank_base 0)
set(rank_hal 0)
set(rank_services 2)
set(rank_vm 2)
set(rank_graph 3)
set(rank_nodes 4)
set(rank_driver 4)
set(rank_link 5)
set(rank_system 6)

set(failures "")
foreach(layer base hal services vm graph nodes driver link system)
  file(GLOB_RECURSE files "${CORE}/${layer}/*.c" "${CORE}/${layer}/*.h" "${CORE}/${layer}/*.def")
  foreach(file ${files})
    file(STRINGS "${file}" includes REGEX "^#include")
    foreach(line ${includes})
      if(line MATCHES "freertos|esp_|driver/gpio|sdkconfig")
        list(APPEND failures "${file}: platform include: ${line}")
      endif()
      if(line MATCHES "#include \"([a-z_]+)/")
        set(target "${CMAKE_MATCH_1}")
        if(DEFINED rank_${target} AND rank_${target} GREATER rank_${layer})
          list(APPEND failures "${file}: ${layer} must not include ${target}: ${line}")
        endif()
      endif()
    endforeach()
  endforeach()
endforeach()

# nodes/ and driver/ never include hal.h directly (PLAN §3.1); they use services.
file(GLOB_RECURSE upper "${CORE}/nodes/*.c" "${CORE}/nodes/*.h" "${CORE}/driver/*.c" "${CORE}/driver/*.h")
foreach(file ${upper})
  file(STRINGS "${file}" includes REGEX "^#include \"hal/hal.h\"")
  if(includes)
    list(APPEND failures "${file}: nodes and drivers must not include hal/hal.h")
  endif()
endforeach()

if(failures)
  string(REPLACE ";" "\n" text "${failures}")
  message(FATAL_ERROR "Layering violations:\n${text}")
endif()
message(STATUS "Layering rules hold")
