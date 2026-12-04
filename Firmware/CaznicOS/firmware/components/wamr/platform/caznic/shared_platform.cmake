# WAMR platform "caznic" (M23), in WAMR's convention for platform directories: the sources and the include directory
# of the OS layer. Included by ../../CMakeLists.txt; it adds no definitions of its own.
set(PLATFORM_SHARED_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(PLATFORM_SHARED_SOURCE "${PLATFORM_SHARED_DIR}/caznic_platform.c")
