// hal_sys.c – Board bring-up (halInit) and the system group of hal.h: reset, deep sleep, wake cause, chip
// information and the boot counter of the boot-loop guard (PLAN §3.7 step 4).
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "esp_attr.h"
#include "esp_flash.h"
#include "esp_mac.h"
#include "esp_psram.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "hal/hal.h"
#include "port.h"
#include "port_esp32.h"
#include "sdkconfig.h"
#include "soc/rtc_cntl_reg.h"

enum {
  kBootMagic          = 0xCA21B007u,  // marks the RTC words as written by this firmware
  kSafeModeBootCount  = 3,            // PLAN §3.7 step 4: this many boots without 20 s uptime enter safe mode
};

// RTC slow memory keeps its contents across resets and deep sleep, not across power loss.
static RTC_NOINIT_ATTR uint32_t m_bootMagic;
static RTC_NOINIT_ATTR uint32_t m_bootCounter;

static const uint64_t kWakeMask = ( 1ULL << PIN_BTN_TRIG ) | ( 1ULL << PIN_BTN_PLUS ) | ( 1ULL << PIN_BTN_MINUS );

// After power loss the RTC words hold noise: start the boot counter at 0.
static void bootCounterValidate( void ) {

  if ( kBootMagic != m_bootMagic || ESP_RST_POWERON == esp_reset_reason() ) {

    halBootCounterSet( 0 );
  }
}

// Power outputs first: until portPowerInit() runs, only the pull-down resistors hold them low.
void halInit( void ) {

  portPowerInit();
  bootCounterValidate();
  portGpioInit();
  portMotorInit();
  portAdcInit();
  portLedsInit();
  portI2cInit();
}

void halLinksStart( const char * t_name ) {

  portUsbStart();
  portBleStart( t_name );
}

// ---------------------------------------------------------------- reset and sleep

// HAL_RESET_SAFE sets the boot counter to the safe-mode threshold, so the next boot takes the safe-mode path of the
// boot-loop guard. HAL_RESET_BOOTLOADER makes the ROM wait for a flasher on USB instead of starting the app.
void halReset( hal_reset_t t_mode ) {

  halOutputsKill();
  if ( HAL_RESET_SAFE == t_mode ) {

    halBootCounterSet( kSafeModeBootCount );
  }
  else if ( HAL_RESET_BOOTLOADER == t_mode ) {

    REG_WRITE( RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT );
  }
  esp_restart();
}

// Wakes on TRIG, PLUS or MINUS (RTC GPIOs, external pull-ups). The core has switched rails and outputs off before.
void halSleep( void ) {

  halOutputsKill();
  esp_sleep_enable_ext1_wakeup_io( kWakeMask, ESP_EXT1_WAKEUP_ANY_LOW );
  esp_deep_sleep_start();
}

static hal_button_t buttonForPins( uint64_t t_pins ) {

  if ( t_pins & ( 1ULL << PIN_BTN_PLUS ) ) {

    return BTN_PLUS;
  }
  return ( t_pins & ( 1ULL << PIN_BTN_MINUS ) ) ? BTN_MINUS : BTN_TRIG;
}

hal_wake_t halWakeCause( hal_button_t * t_btn ) {

  uint32_t causes = esp_sleep_get_wakeup_causes();
  if ( causes & ( 1u << ESP_SLEEP_WAKEUP_EXT1 ) ) {

    if ( t_btn ) {

      *t_btn = buttonForPins( esp_sleep_get_ext1_wakeup_status() );
    }
    return HAL_WAKE_BUTTON;
  }
  return ESP_RST_POWERON == esp_reset_reason() ? HAL_WAKE_POWER_ON : HAL_WAKE_OTHER;
}

// ---------------------------------------------------------------- information

static const char * resetReasonName( esp_reset_reason_t t_reason ) {

  switch ( t_reason ) {

  case ESP_RST_POWERON:   return "power_on";
  case ESP_RST_EXT:       return "external";
  case ESP_RST_SW:        return "software";
  case ESP_RST_PANIC:     return "panic";
  case ESP_RST_INT_WDT:
  case ESP_RST_TASK_WDT:
  case ESP_RST_WDT:       return "watchdog";
  case ESP_RST_DEEPSLEEP: return "deep_sleep";
  case ESP_RST_BROWNOUT:  return "brownout";
  case ESP_RST_USB:       return "usb";
  case ESP_RST_JTAG:      return "jtag";
  default:                return "unknown";
  }
}

void halChipInfo( hal_chip_info_t * t_info ) {

  memset( t_info, 0, sizeof *t_info );
  snprintf( t_info->model, sizeof t_info->model, "%s", CONFIG_IDF_TARGET );
  uint8_t mac[6] = { 0 };
  esp_efuse_mac_get_default( mac );
  snprintf( t_info->mac, sizeof t_info->mac, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4],
            mac[5] );
  snprintf( t_info->resetReason, sizeof t_info->resetReason, "%s", resetReasonName( esp_reset_reason() ) );
  uint32_t flash = 0;
  esp_flash_get_size( NULL, &flash );
  t_info->flashBytes = flash;
  t_info->psramBytes = (uint32_t)esp_psram_get_size();
  t_info->cpuMhz     = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
}

// ---------------------------------------------------------------- boot counter

uint32_t halBootCounterGet( void ) { return m_bootCounter; }

void halBootCounterSet( uint32_t t_value ) {

  m_bootCounter = t_value;
  m_bootMagic   = kBootMagic;
}
