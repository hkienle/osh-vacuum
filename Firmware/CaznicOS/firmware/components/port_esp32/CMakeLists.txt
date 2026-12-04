# port_esp32 – hal.h on ESP-IDF for Main PCB V2 (PLAN §3.1). Thin wrappers around the peripheral drivers the V2 test
# suite proved on this board; no logic. The only component besides main that includes ESP-IDF headers.

idf_component_register(
  SRCS
    "hal_time.c"
    "hal_power.c"
    "hal_gpio.c"
    "hal_motor.c"
    "hal_adc.c"
    "hal_leds.c"
    "hal_i2c.c"
    "hal_spi.c"
    "hal_uart.c"
    "hal_fs.c"
    "hal_sys.c"
    "hal_link.c"
    "link_usb.c"
    "link_ble.c"
  INCLUDE_DIRS "include"
  REQUIRES core
  PRIV_REQUIRES
    bt
    esp_adc
    esp_driver_gpio
    esp_driver_i2c
    esp_driver_ledc
    esp_driver_spi
    esp_driver_pcnt
    esp_driver_tsens
    esp_driver_uart
    esp_driver_usb_serial_jtag
    esp_hw_support
    esp_psram
    esp_system
    esp_timer
    spi_flash
    espressif__led_strip
    joltwallet__littlefs
  LDFRAGMENTS "linker.lf")

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)

# The core calls hal.h and this component implements it: the two static libraries depend on each other. Linking the
# port into everything that links the core makes the linker repeat both, so every HAL function is found.
idf_component_get_property(core_lib core COMPONENT_LIB)
target_link_libraries(${core_lib} INTERFACE ${COMPONENT_LIB})
