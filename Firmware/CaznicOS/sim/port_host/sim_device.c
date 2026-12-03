// sim_device.c – The device loop on the virtual clock. Slots are 5 ms apart; I2C transactions advance the clock
// inside a slot, and when they overrun it the following slots run back to back (like a busy device catching up).
#include "sim_device.h"

#include "caznic/core.h"
#include "caznic/limits.h"
#include "embedded_assets.h"
#include "fake_i2c.h"
#include "graph/runtime.h"
#include "hal_host.h"
#include "plant.h"

enum { kWatchdogMs = 100 };

static uint64_t m_slotUs;  // virtual time of the next slot
static uint32_t m_slot;
static bool     m_stalled;
static void ( *m_linkHook )( void );

static void boot( void ) {

  core_platform_t p = { .drivers       = g_embeddedDrivers,
                        .driverCount   = g_embeddedDriverCount,
                        .defaultConfig = &g_embeddedDefaultConfig,
                        .fwVersion     = "0.1.0",
                        .build         = "host",
                        .board         = "main-pcb-v2",
                        .sim           = true };
  coreInit( &p );
  m_slotUs  = halNowUs();
  m_slot    = 0;
  m_stalled = false;
}

void simDeviceStart( void ) {

  halHostReset( true );
  fakeI2cReset();
  plantReset();
  m_linkHook = NULL;
  boot();
}

void simDeviceReboot( void ) {

  coreShutdown();
  halHostReset( false );  // keeps the boot counter and the wake cause, like RTC memory
  boot();
}

void simDeviceStop( void ) {

  coreShutdown();
  halHostSetI2c( NULL );
}

void simDeviceStallControl( bool t_stalled ) { m_stalled = t_stalled; }

void simDeviceSetLinkHook( void ( *t_hook )( void ) ) { m_linkHook = t_hook; }

static void slot( void ) {

  plantStep( kIoStepMs );
  if ( 0 == m_slot % ( kTickMs / kIoStepMs ) ) {

    safetyStep();
    if ( !m_stalled ) {

      controlStep();
    }
  }
  ioStep();
  if ( m_linkHook ) {

    m_linkHook();
  }
  else {

    runtimeCollect();
  }
  if ( 0 == m_slot % ( kWatchdogMs / kIoStepMs ) ) {

    safetyWatchdog();
  }
}

void simDeviceRun( uint32_t t_ms ) {

  uint64_t end = m_slotUs + (uint64_t)t_ms * 1000u;
  while ( m_slotUs < end ) {

    uint64_t now = halNowUs();
    if ( now < m_slotUs ) {

      halHostAdvanceUs( m_slotUs - now );
    }
    slot();
    m_slot++;
    m_slotUs += kIoStepMs * 1000u;
  }
}
