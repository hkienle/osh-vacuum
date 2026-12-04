# CaznicOS firmware for Main PCB V2 (ESP32-S3-WROOM-1-N16R8), ESP-IDF 6.0.1. Build with ./build.sh.
# Components: core (portable, also built for host and WebAssembly), port_esp32 (hal.h on ESP-IDF), main (app_main).
cmake_minimum_required(VERSION 3.22)

# The firmware carries the repository version, so the device, the apps and the flash manifest agree.
file(READ "${CMAKE_CURRENT_LIST_DIR}/../package.json" CAZNIC_PACKAGE_JSON)
string(JSON PROJECT_VER GET "${CAZNIC_PACKAGE_JSON}" version)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(caznicos)
