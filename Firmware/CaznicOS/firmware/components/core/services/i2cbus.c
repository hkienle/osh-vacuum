// i2cbus.c – Qwiic bus access. With a PCA9546 configured every transaction first writes the channel register (the
// main segment with all channels off), so a multiplexer that was power-cycled or replugged never leaves a stale
// selection and equal addresses on the main segment and a channel never answer together. A multiplexer that only a
// scan found (not in the configuration) is opened per transaction and closed right after it. A transaction that fails
// with a bus error while a line reads low clocks the bus free (nine clocks + STOP, at most once per second).
#include "services/i2cbus.h"

#include "base/log.h"
#include "hal/hal.h"

enum { kRecoverGapMs = 1000 };

static hal_mutex_t m_lock;
static int         m_mux   = -1;  // the running configuration's multiplexer
static int         m_found = -1;  // one the last scan found while the configuration has none (until i2cbusScanDone)
static uint32_t    m_errors;
static uint32_t    m_recoveries;
static uint32_t    m_recoverAt;  // earliest next automatic recovery

void i2cbusInit( void ) {

  if ( !m_lock ) {

    m_lock = halMutexCreate();
  }
  m_mux        = -1;
  m_found      = -1;
  m_errors     = 0;
  m_recoveries = 0;
  m_recoverAt  = halNowMs();
}

void i2cbusConfigure( uint32_t t_speedHz, int t_mux ) {

  halMutexLock( m_lock );
  halI2cSetSpeed( t_speedHz );
  m_mux   = t_mux;
  m_found = -1;
  halMutexUnlock( m_lock );
}

int i2cbusMux( void ) { return m_mux; }

void i2cbusLock( void ) { halMutexLock( m_lock ); }

void i2cbusUnlock( void ) { halMutexUnlock( m_lock ); }

// The multiplexer transactions on a channel go through: the configured one, else one the scan found.
static int segmentMux( void ) { return m_mux >= 0 ? m_mux : m_found; }

// Connects exactly the segment of t_ch (-1 = main segment: all channels off). For the main segment a NACK is fine:
// a multiplexer that does not answer (not plugged in, unpowered) has every switch open, and the on-board INA237 keeps
// working without it. Any other failure may have left a channel connected, so the transaction fails (and the stuck-bus
// recovery gets its chance). A found multiplexer is never open between transactions, so the main segment needs no
// select. Caller holds the lock.
static err_t selectSegment( int t_ch ) {

  int mux = segmentMux();
  if ( mux < 0 || ( m_mux < 0 && t_ch < 0 ) ) {

    return ERR_OK;
  }
  uint8_t mask = t_ch < 0 ? 0 : (uint8_t)( 1u << t_ch );
  err_t   err  = halI2cXfer( (uint8_t)mux, &mask, 1, NULL, 0 );
  return t_ch < 0 && ERR_NACK == err ? ERR_OK : err;
}

// After a transaction on a channel of a found multiplexer: all channels off again. Caller holds the lock.
static void closeFound( int t_ch ) {

  if ( m_mux < 0 && m_found >= 0 && t_ch >= 0 ) {

    uint8_t off = 0;
    halI2cXfer( (uint8_t)m_found, &off, 1, NULL, 0 );
  }
}

// After a bus error or timeout (a NACK means the bus works): if SDA or SCL reads low, a device was cut off mid-byte
// (hot plug) and holds the line; clock it free. Caller holds the lock. True if a recovery ran.
static bool recoverIfStuck( err_t t_err ) {

  uint32_t now = halNowMs();
  if ( ( ERR_BUS != t_err && ERR_TIMEOUT != t_err ) || !halRailGet( RAIL_3V3_EXT ) ||
       (int32_t)( now - m_recoverAt ) < 0 ) {

    return false;
  }
  m_recoverAt = now + kRecoverGapMs;
  bool sda = true, scl = true;
  halI2cLineLevels( &sda, &scl );
  if ( sda && scl ) {

    return false;
  }
  halI2cRecover();
  m_recoveries++;
  return true;
}

err_t i2cbusXfer( int t_muxCh, uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  if ( t_muxCh >= kI2cMuxChans || ( t_muxCh >= 0 && segmentMux() < 0 ) || t_wn > kI2cXferBig || t_rn > kI2cXferBig ) {

    return ERR_BAD_ARGS;
  }
  halMutexLock( m_lock );
  err_t err = selectSegment( t_muxCh );
  if ( ERR_OK == err ) {

    err = halI2cXfer( t_addr, t_w, t_wn, t_r, t_rn );
  }
  closeFound( t_muxCh );
  m_errors += ERR_OK != err;
  bool recovered = ERR_OK != err && recoverIfStuck( err );
  halMutexUnlock( m_lock );
  if ( recovered ) {

    logWrite( HAL_LOG_WARN, "I2C bus was held low; recovered with nine clocks" );
  }
  return err;
}

bool i2cbusProtected( uint8_t t_addr ) { return kI2cInaAddr == t_addr || ( m_mux >= 0 && t_addr == (uint8_t)m_mux ); }

static bool answers( int t_ch, uint8_t t_addr ) {

  halMutexLock( m_lock );
  err_t err = selectSegment( t_ch );
  if ( ERR_OK == err ) {

    err = halI2cXfer( t_addr, NULL, 0, NULL, 0 );
  }
  closeFound( t_ch );
  halMutexUnlock( m_lock );
  return ERR_OK == err;
}

bool i2cbusIsMux( uint8_t t_addr ) {

  // two masks with every channel bit used once, then all off; the upper four bits are not compared (TCA9548A)
  static const uint8_t kMasks[] = { 0x05, 0x0A, 0x00 };
  bool                 ok       = true;
  halMutexLock( m_lock );
  for ( size_t k = 0; ok && k < sizeof kMasks; ++k ) {

    uint8_t back = 0xFF;
    ok           = ERR_OK == halI2cXfer( t_addr, &kMasks[k], 1, NULL, 0 ) &&
         ERR_OK == halI2cXfer( t_addr, NULL, 0, &back, 1 ) && ( back & 0x0F ) == kMasks[k];
  }
  if ( !ok ) {

    uint8_t off = 0;
    halI2cXfer( t_addr, &off, 1, NULL, 0 );  // whatever it is: leave no channel open
  }
  halMutexUnlock( m_lock );
  return ok;
}

// A PCA9546 on the main segment (the lowest address that behaves like one), -1 = none.
static int findMux( const bool * t_onMain, bool ( *t_mayTest )( uint8_t t_addr ) ) {

  for ( uint8_t a = kI2cMuxFirst; a <= kI2cMuxLast; ++a ) {

    if ( t_onMain[a] && t_mayTest( a ) && i2cbusIsMux( a ) ) {

      return a;
    }
  }
  return -1;
}

int i2cbusScan( bool ( *t_mayTest )( uint8_t t_addr ), void ( *t_fn )( void * t_ctx, int t_muxCh, uint8_t t_addr ),
                void * t_ctx ) {

  bool onMain[kI2cAddrMax + 1] = { false };
  for ( uint8_t a = kI2cAddrMin; a <= kI2cAddrMax; ++a ) {

    onMain[a] = answers( -1, a );
    if ( onMain[a] ) {

      t_fn( t_ctx, -1, a );
    }
  }
  int mux = m_mux >= 0 ? m_mux : findMux( onMain, t_mayTest );
  if ( m_mux < 0 ) {

    halMutexLock( m_lock );
    m_found = mux;
    halMutexUnlock( m_lock );
  }
  for ( int ch = 0; mux >= 0 && ch < kI2cMuxChans; ++ch ) {

    for ( uint8_t a = kI2cAddrMin; a <= kI2cAddrMax; ++a ) {

      if ( !onMain[a] && a != (uint8_t)mux && answers( ch, a ) ) {

        t_fn( t_ctx, ch, a );
      }
    }
  }
  return mux;
}

void i2cbusScanDone( void ) {

  halMutexLock( m_lock );
  m_found = -1;
  halMutexUnlock( m_lock );
}

err_t i2cbusRecover( void ) {

  halMutexLock( m_lock );
  err_t err = halI2cRecover();
  halMutexUnlock( m_lock );
  return err;
}

// Reading the lines drops the bus driver (the pins become plain GPIOs), so it must not cut into a transfer.
void i2cbusLines( bool * t_sda, bool * t_scl ) {

  halMutexLock( m_lock );
  halI2cLineLevels( t_sda, t_scl );
  halMutexUnlock( m_lock );
}

uint32_t i2cbusErrors( void ) { return m_errors; }

uint32_t i2cbusRecoveries( void ) { return m_recoveries; }

uint64_t i2cbusNowUs( void ) { return halNowUs(); }

void i2cbusWaitUs( uint32_t t_us ) {

  if ( t_us >= 1000 ) {

    halDelayMs( t_us / 1000 );
  }
  if ( t_us % 1000 ) {

    halDelayUs( t_us % 1000 );
  }
}
