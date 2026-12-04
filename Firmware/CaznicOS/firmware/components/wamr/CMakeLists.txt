# WAMR 2.4.6 for code blocks (proposal §1.4, M23): the fast interpreter with instruction metering, nothing else.
# Dual-use like the core:
#  - inside an ESP-IDF build (ESP_PLATFORM set) it registers itself as the component "wamr";
#  - on the host and under Emscripten it is the static library `caznic_wamr`.
# Both give their users CAZNIC_HAVE_WAMR=1 and the directory of wasm_export.h, so vm/drvvm.c replaces vm/vm_stub.c.
# Sources and definitions are listed here explicitly; WAMR's runtime_lib.cmake is not used (it adds directory-wide
# definitions and, on some hosts, -m32). README.caznic.md explains every definition.

set(CAZNIC_WAMR_ROOT "${CMAKE_CURRENT_LIST_DIR}/wasm-micro-runtime")
set(CAZNIC_WAMR_CORE "${CAZNIC_WAMR_ROOT}/core")
include("${CMAKE_CURRENT_LIST_DIR}/platform/caznic/shared_platform.cmake")

set(CAZNIC_WAMR_SOURCES
  ${PLATFORM_SHARED_SOURCE}
  "${CAZNIC_WAMR_CORE}/iwasm/common/arch/invokeNative_general.c"  # never called: every import is a raw native
  "${CAZNIC_WAMR_CORE}/iwasm/common/wasm_exec_env.c"
  "${CAZNIC_WAMR_CORE}/iwasm/common/wasm_loader_common.c"
  "${CAZNIC_WAMR_CORE}/iwasm/common/wasm_memory.c"
  "${CAZNIC_WAMR_CORE}/iwasm/common/wasm_native.c"
  "${CAZNIC_WAMR_CORE}/iwasm/common/wasm_runtime_common.c"
  "${CAZNIC_WAMR_CORE}/iwasm/interpreter/wasm_interp_fast.c"
  "${CAZNIC_WAMR_CORE}/iwasm/interpreter/wasm_loader.c"
  "${CAZNIC_WAMR_CORE}/iwasm/interpreter/wasm_runtime.c"
  "${CAZNIC_WAMR_CORE}/shared/mem-alloc/ems/ems_alloc.c"
  "${CAZNIC_WAMR_CORE}/shared/mem-alloc/ems/ems_hmu.c"
  "${CAZNIC_WAMR_CORE}/shared/mem-alloc/ems/ems_kfc.c"
  "${CAZNIC_WAMR_CORE}/shared/mem-alloc/mem_alloc.c"
  "${CAZNIC_WAMR_CORE}/shared/utils/bh_assert.c"
  "${CAZNIC_WAMR_CORE}/shared/utils/bh_bitmap.c"
  "${CAZNIC_WAMR_CORE}/shared/utils/bh_common.c"
  "${CAZNIC_WAMR_CORE}/shared/utils/bh_hashmap.c"
  "${CAZNIC_WAMR_CORE}/shared/utils/bh_leb128.c"
  "${CAZNIC_WAMR_CORE}/shared/utils/bh_list.c"
  "${CAZNIC_WAMR_CORE}/shared/utils/bh_log.c"
  "${CAZNIC_WAMR_CORE}/shared/utils/bh_vector.c")

set(CAZNIC_WAMR_PRIVATE_INCLUDES
  "${PLATFORM_SHARED_DIR}"
  "${CAZNIC_WAMR_CORE}/shared/platform/include"
  "${CAZNIC_WAMR_CORE}/shared/utils"
  "${CAZNIC_WAMR_CORE}/shared/mem-alloc"
  "${CAZNIC_WAMR_CORE}/iwasm/common"
  "${CAZNIC_WAMR_CORE}/iwasm/interpreter")
set(CAZNIC_WAMR_PUBLIC_INCLUDES "${CAZNIC_WAMR_CORE}/iwasm/include")

set(CAZNIC_WAMR_DEFINITIONS
  BH_MALLOC=wasm_runtime_malloc BH_FREE=wasm_runtime_free BH_DEBUG=0
  # What runs: the fast interpreter with the full (validating) loader, metered per dispatch.
  WASM_ENABLE_INTERP=1 WASM_ENABLE_FAST_INTERP=1 WASM_ENABLE_LABELS_AS_VALUES=1 WASM_ENABLE_MINI_LOADER=0
  WASM_ENABLE_INSTRUCTION_METERING=1
  WASM_ENABLE_AOT=0 WASM_ENABLE_JIT=0 WASM_ENABLE_LAZY_JIT=0 WASM_ENABLE_FAST_JIT=0 WASM_ENABLE_QUICK_AOT_ENTRY=0
  # Language features beyond MVP that are off (R6): one bulk-memory instruction would do unbounded work.
  WASM_ENABLE_BULK_MEMORY=0 WASM_ENABLE_REF_TYPES=0 WASM_ENABLE_SIMD=0 WASM_ENABLE_SIMDE=0 WASM_ENABLE_GC=0
  WASM_ENABLE_STRINGREF=0 WASM_ENABLE_TAIL_CALL=0 WASM_ENABLE_EXCE_HANDLING=0 WASM_ENABLE_TAGS=0
  WASM_ENABLE_MEMORY64=0 WASM_ENABLE_MULTI_MEMORY=0 WASM_ENABLE_EXTENDED_CONST_EXPR=0
  # No threads, shared memory, other modules, WASI or built-in libraries.
  WASM_ENABLE_SHARED_MEMORY=0 WASM_ENABLE_THREAD_MGR=0 WASM_ENABLE_LIB_PTHREAD=0 WASM_ENABLE_LIB_WASI_THREADS=0
  WASM_ENABLE_MULTI_MODULE=0 WASM_ENABLE_LIBC_WASI=0 WASM_ENABLE_LIBC_BUILTIN=0 WASM_ENABLE_LIBC_EMCC=0
  WASM_ENABLE_SPEC_TEST=0 WASM_ENABLE_SHARED_HEAP=0 WASM_ENABLE_WASM_CACHE=0
  # Software bounds checks only; the linear memory stays exactly as declared (no shrinking to __heap_base).
  WASM_DISABLE_HW_BOUND_CHECK=1 WASM_DISABLE_STACK_HW_BOUND_CHECK=1 WASM_DISABLE_WRITE_GS_BASE=1
  WASM_CONFIGURABLE_BOUNDS_CHECKS=0 WASM_ENABLE_SHRUNK_MEMORY=0
  # The ESP32-S3's code layout everywhere (2-byte aligned, 4-byte handler addresses or offsets): the host and the
  # simulator run the device's interpreter paths, and their PSRAM figures are the device's.
  WASM_CPU_SUPPORTS_UNALIGNED_ADDR_ACCESS=0
  # Every byte through drvvm's allocator (memAlloc(MEM_BIG)), linear memories included.
  WASM_MEM_ALLOC_WITH_USAGE=1 WASM_MEM_ALLOC_WITH_USER_DATA=0 WASM_ENABLE_GLOBAL_HEAP_POOL=0
  # No debugging or profiling support, no custom sections.
  WASM_ENABLE_DEBUG_INTERP=0 WASM_ENABLE_LOAD_CUSTOM_SECTION=0 WASM_ENABLE_CUSTOM_NAME_SECTION=0
  WASM_ENABLE_DUMP_CALL_STACK=0 WASM_ENABLE_PERF_PROFILING=0 WASM_ENABLE_MEMORY_PROFILING=0
  WASM_ENABLE_MEMORY_TRACING=0 WASM_ENABLE_OPCODE_COUNTER=0 WASM_ENABLE_LOG=1)

# Emscripten has no WAMR target of its own (config.h stops without one); wasm32 is a 32-bit little-endian machine,
# which is what WAMR's X86_32 target assumes outside invokeNative (never called: raw natives only).
if(EMSCRIPTEN)
  list(APPEND CAZNIC_WAMR_DEFINITIONS BUILD_TARGET_X86_32)
endif()

# Vendored code: warnings stay visible, but never fail the build.
set(CAZNIC_WAMR_OPTIONS -Wno-error -Wno-unused-parameter -Wno-unused-variable -Wno-unused-function
    -Wno-sign-compare -Wno-missing-field-initializers)

if(ESP_PLATFORM)
  idf_component_register(
    SRCS ${CAZNIC_WAMR_SOURCES}
    INCLUDE_DIRS ${CAZNIC_WAMR_PUBLIC_INCLUDES}
    PRIV_INCLUDE_DIRS ${CAZNIC_WAMR_PRIVATE_INCLUDES}
    PRIV_REQUIRES core)
  target_compile_definitions(${COMPONENT_LIB} PUBLIC CAZNIC_HAVE_WAMR=1)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE ${CAZNIC_WAMR_DEFINITIONS})
  target_compile_options(${COMPONENT_LIB} PRIVATE ${CAZNIC_WAMR_OPTIONS} -std=gnu99)
else()
  add_library(caznic_wamr STATIC ${CAZNIC_WAMR_SOURCES})
  target_include_directories(caznic_wamr PUBLIC ${CAZNIC_WAMR_PUBLIC_INCLUDES})
  target_include_directories(caznic_wamr PRIVATE ${CAZNIC_WAMR_PRIVATE_INCLUDES})
  target_compile_definitions(caznic_wamr PUBLIC CAZNIC_HAVE_WAMR=1)
  target_compile_definitions(caznic_wamr PRIVATE ${CAZNIC_WAMR_DEFINITIONS})
  target_compile_options(caznic_wamr PRIVATE ${CAZNIC_WAMR_OPTIONS})
  set_target_properties(caznic_wamr PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)
  # WAMR keeps interpreter frames, which hold pointers, 4-byte aligned on its wasm stack: aligned on the 32-bit device
  # and in wasm32, misaligned (and harmless) on 64-bit hosts. UBSan checks everything else (sim/run-tests.sh --asan).
  if(CAZNIC_SANITIZE)
    target_compile_options(caznic_wamr PRIVATE -fno-sanitize=alignment)
  endif()
  # The platform layer calls the core (memAlloc, logWrite, halNowUs), which links this library: a cycle of static
  # libraries that CMake repeats on the link line. caznic_core is defined after this directory is read.
  target_link_libraries(caznic_wamr PRIVATE caznic_core)
endif()
