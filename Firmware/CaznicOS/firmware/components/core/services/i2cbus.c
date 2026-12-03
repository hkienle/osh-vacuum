// i2cbus.c – Qwiic bus access. The PCA9546 channel register is written only when the channel changes; a recovery or
// a failed select forgets it, so the next transaction selects again.
#include "services/i2cbus.h"

#include "hal/hal.h"

enum { kNoChannel = -2 };

static hal_mutex_t m_lock;
static int         m_mux = -1;
static int         m_channel = kNoChannel;  // selected multiplexer channel, kNoChannel = unknown
static uint32_t    m_errors;

void i2cbusInit( void ) {

  if ( !m_lock ) {

    m_lock = halMutexCreate();
  }
  m_mux     = -1;
  m_channel = kNoChannel;
  m_errors  = 0;
}

void i2cbusConfigure( uint32_t t_speedHz, int t_mux ) {

  halMutexLock( m_lock );
  halI2cSetSpeed( t_speedHz );
  m_mux     = t_mux;
  m_channel = kNoChannel;
  halMutexUnlock( m_lock );
}

int i2cbusMux( void ) { return m_mux; }

// Selects t_ch on the multiplexer if needed. Caller holds the lock.
static err_t selectChannel( int t_ch ) {

  if ( t_ch < 0 || t_ch == m_channel ) {

    return ERR_OK;
  }
  uint8_t mask = (uint8_t)( 1u << t_ch );
  err_t   err  = halI2cXfer( (uint8_t)m_mux, &mask, 1, NULL, 0 );
  m_channel    = ERR_OK == err ? t_ch : kNoChannel;
  return err;
}

err_t i2cbusXfer( int t_muxCh, uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  if ( t_muxCh >= kI2cMuxChans || ( t_muxCh >= 0 && m_mux < 0 ) || t_wn > kI2cXferMax || t_rn > kI2cXferMax ) {

    return ERR_BAD_ARGS;
  }
  halMutexLock( m_lock );
  err_t err = selectChannel( t_muxCh );
  if ( ERR_OK == err ) {

    err = halI2cXfer( t_addr, t_w, t_wn, t_r, t_rn );
  }
  m_errors += ERR_OK != err;
  halMutexUnlock( m_lock );
  return err;
}

bool i2cbusProtected( uint8_t t_addr ) { return kI2cInaAddr == t_addr || ( m_mux >= 0 && t_addr == (uint8_t)m_mux ); }

static bool answers( int t_ch, uint8_t t_addr ) {

  halMutexLock( m_lock );
  err_t err = selectChannel( t_ch );
  if ( ERR_OK == err ) {

    err = halI2cXfer( t_addr, NULL, 0, NULL, 0 );
  }
  halMutexUnlock( m_lock );
  return ERR_OK == err;
}

void i2cbusScan( void ( *t_fn )( void * t_ctx, int t_muxCh, uint8_t t_addr ), void * t_ctx ) {

  bool onMain[kI2cAddrMax + 1] = { false };
  if ( m_mux >= 0 ) {

    halMutexLock( m_lock );
    uint8_t none = 0;  // all channels off: only the main segment answers
    m_channel    = ERR_OK == halI2cXfer( (uint8_t)m_mux, &none, 1, NULL, 0 ) ? -1 : kNoChannel;
    halMutexUnlock( m_lock );
  }
  for ( uint8_t a = kI2cAddrMin; a <= kI2cAddrMax; ++a ) {

    onMain[a] = answers( -1, a );
    if ( onMain[a] ) {

      t_fn( t_ctx, -1, a );
    }
  }
  for ( int ch = 0; m_mux >= 0 && ch < kI2cMuxChans; ++ch ) {

    for ( uint8_t a = kI2cAddrMin; a <= kI2cAddrMax; ++a ) {

      if ( !onMain[a] && a != (uint8_t)m_mux && answers( ch, a ) ) {

        t_fn( t_ctx, ch, a );
      }
    }
  }
}

err_t i2cbusRecover( void ) {

  halMutexLock( m_lock );
  err_t err = halI2cRecover();
  m_channel = kNoChannel;
  halMutexUnlock( m_lock );
  return err;
}

void i2cbusLines( bool * t_sda, bool * t_scl ) { halI2cLineLevels( t_sda, t_scl ); }

uint32_t i2cbusErrors( void ) { return m_errors; }

uint64_t i2cbusNowUs( void ) { return halNowUs(); }

void i2cbusWaitUs( uint32_t t_us ) {

  if ( t_us >= 1000 ) {

    halDelayMs( t_us / 1000 );
  }
  if ( t_us % 1000 ) {

    halDelayUs( t_us % 1000 );
  }
}
