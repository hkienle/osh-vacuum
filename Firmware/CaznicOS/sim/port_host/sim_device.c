// sim_device.c – The device loop on the virtual clock. Slots are 5 ms apart; I2C transactions advance the clock
// inside a slot, and when they overrun it the following slots run back to back (like a busy device catching up).
// A halReset becomes a reboot after the slot (HAL_RESET_SAFE sets the boot counter to 3 like the ESP32 port); after
// halSleep only the plant runs until TRIG, PLUS or MINUS is pressed, which boots with the wake cause "button".
#include "sim_device.h"

#include "caznic/core.h"
#include "caznic/limits.h"
#include "embedded_assets.h"
#include "fake_i2c.h"
#include "fake_j40.h"
#include "hal_host.h"
#include "plant.h"
#include "sim_cmds.h"

enum { kWatchdogMs = 100 };

static uint64_t m_slotUs;      // virtual time of the next slot
static uint32_t m_slot;
static bool     m_stalled;
static uint32_t m_resetsSeen;  // halReset calls already turned into reboots

static void boot( void ) {

  core_platform_t p = { .drivers       = g_embeddedDrivers,
                        .driverCount   = g_embeddedDriverCount,
                        .defaultConfig = &g_embeddedDefaultConfig,
                        .fwVersion     = "0.1.0",
                        .build         = "host",
                        .board         = "main-pcb-v2",
                        .sim           = true };
  coreInit( &p );
  simCmdsRegister();
  m_slotUs     = halNowUs();
  m_slot       = 0;
  m_stalled    = false;
  m_resetsSeen = halHostBoard()->resetRequests;
}

void simDeviceStart( void ) {

  halHostReset( true );
  fakeI2cReset();
  fakeJ40Reset();
  plantReset();
  simCmdsReset();
  boot();
}

void simDeviceReboot( void ) {

  coreShutdown();
  halHostReset( false );  // keeps the boot counter and the wake cause, like RTC memory
  boot();
}

void simDeviceStop( void ) {

  coreShutdown();
  simCmdsReset();
  halHostSetI2c( NULL );
  halHostSetSpi( NULL );
  halHostSetUart( NULL );
}

void simDeviceStallControl( bool t_stalled ) { m_stalled = t_stalled; }

bool simDeviceAsleep( void ) { return halHostBoard()->sleepRequested; }

// A reset or sleep the core asked for during the slot.
static void afterSlot( void ) {

  host_board_t * b = halHostBoard();
  if ( b->resetRequests != m_resetsSeen ) {

    if ( HAL_RESET_SAFE == b->lastReset ) {

      b->bootCounter = 3;  // what the ESP32 port does before esp_restart()
    }
    b->wake = HAL_WAKE_OTHER;
    simDeviceReboot();
  }
}

// Asleep: the plant runs, a button press wakes the device (a fresh boot with the wake cause).
static void sleepSlot( void ) {

  host_board_t * b = halHostBoard();
  plantStep( kIoStepMs );
  for ( int k = BTN_TRIG; k <= BTN_MINUS; ++k ) {

    if ( b->buttons[k] ) {

      b->sleepRequested = false;
      b->wake           = HAL_WAKE_BUTTON;
      b->wakeBtn        = (hal_button_t)k;
      simDeviceReboot();
      return;
    }
  }
}

static void slot( void ) {

  if ( halHostBoard()->sleepRequested ) {

    sleepSlot();
    return;
  }
  plantStep( kIoStepMs );
  if ( 0 == m_slot % ( kTickMs / kIoStepMs ) ) {

    safetyStep();
    if ( !m_stalled ) {

      controlStep();
    }
  }
  if ( 0 == m_slot % ( kSenseStepMs / kIoStepMs ) ) {

    senseStep();
  }
  ioStep();
  linkStep();
  simCmdsStep();
  if ( 0 == m_slot % ( kWatchdogMs / kIoStepMs ) ) {

    safetyWatchdog();
  }
  afterSlot();
}

void simDeviceRun( uint32_t t_ms ) {

  for ( uint32_t n = t_ms / kIoStepMs; n > 0; --n ) {

    uint64_t now = halNowUs();
    if ( now < m_slotUs ) {

      halHostAdvanceUs( m_slotUs - now );
    }
    slot();
    m_slot++;
    m_slotUs += kIoStepMs * 1000u;
  }
}
