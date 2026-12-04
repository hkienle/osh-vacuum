// sim_main.c – The WebAssembly face of the simulated device (PLAN §7.9). The device itself is sim_device.c with the
// host HAL; this file only wires its USB link to JavaScript and exposes the few calls the worker needs.
//
// JavaScript owns time: it calls sim_step() with the milliseconds that passed (scaled by sim.time) and feeds received
// bytes through the shared RX buffer. Bytes the device sends arrive in JavaScript through Module.onTx.
#include <emscripten/emscripten.h>
#include <stdint.h>

#include "caznic/core.h"
#include "caznic/limits.h"
#include "hal_host.h"
#include "sim_cmds.h"
#include "sim_device.h"

enum { kRxBufferSize = 4096 };

static uint8_t m_rx[kRxBufferSize];
static bool    m_running;

// Hands TX bytes to JavaScript as a copy (the heap may grow and move before the receiver reads them).
EM_JS( void, simTxToJs, ( const uint8_t * t_buf, size_t t_n ), {
  if ( Module.onTx ) Module.onTx( HEAPU8.slice( t_buf, t_buf + t_n ) );
} );

static void onTx( hal_link_t t_link, const uint8_t * t_buf, size_t t_n ) {

  (void)t_link;
  simTxToJs( t_buf, t_n );
}

// Boots the device with its storage below t_fsRoot (JavaScript mounts MEMFS or IDBFS there first).
EMSCRIPTEN_KEEPALIVE void sim_init( const char * t_fsRoot ) {

  if ( m_running ) {

    simDeviceStop();
  }
  halHostSetLogEcho( false );
  halHostSetFsRoot( t_fsRoot );
  simDeviceStart();
  halHostSetLink( LINK_USB, onTx, true );
  m_running = true;
}

// Advances virtual time; whole 5 ms slots only, the caller keeps the remainder.
EMSCRIPTEN_KEEPALIVE void sim_step( uint32_t t_ms ) {

  if ( m_running ) {

    simDeviceRun( t_ms );
  }
}

// Where JavaScript writes received bytes before calling sim_rx.
EMSCRIPTEN_KEEPALIVE uint8_t * sim_rx_buffer( void ) { return m_rx; }

EMSCRIPTEN_KEEPALIVE uint32_t sim_rx_buffer_size( void ) { return kRxBufferSize; }

// Passes the first t_n bytes of the RX buffer to the protocol, as if they arrived over USB.
EMSCRIPTEN_KEEPALIVE void sim_rx( uint32_t t_n ) {

  if ( m_running && t_n <= kRxBufferSize ) {

    linkRxBytes( LINK_USB, m_rx, t_n );
  }
}

// The factor sim.time set: 1 = real time, 0 = paused.
EMSCRIPTEN_KEEPALIVE double sim_speed( void ) { return simCmdsSpeed(); }

// The slot length the step size should be a multiple of.
EMSCRIPTEN_KEEPALIVE uint32_t sim_slot_ms( void ) { return kIoStepMs; }

// Changes to storage so far; the worker mirrors them to IndexedDB before it passes the device's answer on.
EMSCRIPTEN_KEEPALIVE uint32_t sim_fs_changes( void ) { return halHostFsChanges(); }

// Shuts the core down (the app disconnected). Storage stays where it is.
EMSCRIPTEN_KEEPALIVE void sim_stop( void ) {

  if ( m_running ) {

    halHostSetLink( LINK_USB, NULL, false );
    simDeviceStop();
    m_running = false;
  }
}
