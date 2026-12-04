// spibus.c – SPI on J40. The port starts the bus lazily on the first transaction; releasing it hands the pins back.
#include "services/spibus.h"

#include "hal/hal.h"

static hal_mutex_t m_lock;
static uint32_t    m_errors;
static bool        m_used;  // a transaction ran since the last release

void spibusInit( void ) {

  if ( !m_lock ) {

    m_lock = halMutexCreate();
  }
  m_errors = 0;
  m_used   = false;
}

err_t spibusXfer( const spibus_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n ) {

  if ( !t_dev || t_dev->hz < kSpiMinHz || t_dev->hz > kSpiMaxHz || t_dev->mode > 3 || t_dev->cs >= SPIBUS_CS_COUNT ||
       ( t_dev->dc >= 0 && SPIBUS_CS_IO2 == t_dev->cs ) ) {

    return ERR_BAD_ARGS;
  }
  hal_spi_dev_t dev = { .hz = t_dev->hz, .mode = t_dev->mode, .dc = t_dev->dc,
                        .cs = SPIBUS_CS_IO2 == t_dev->cs ? HAL_SPI_CS_IO2 : HAL_SPI_CS_IO10 };
  halMutexLock( m_lock );
  m_used    = true;
  err_t err = t_n ? halSpiXfer( &dev, t_tx, t_rx, t_n ) : ERR_OK;
  m_errors += ERR_OK != err;
  halMutexUnlock( m_lock );
  return err;
}

void spibusRelease( void ) {

  halMutexLock( m_lock );
  if ( m_used ) {

    halSpiRelease();
    m_used = false;
  }
  halMutexUnlock( m_lock );
}

uint32_t spibusErrors( void ) { return m_errors; }
