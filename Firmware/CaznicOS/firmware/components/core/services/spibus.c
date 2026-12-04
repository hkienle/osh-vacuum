// spibus.c – SPI on J40. The port starts the bus lazily on the first transaction; releasing it hands the pins back.
#include "services/spibus.h"

#include "hal/hal.h"

static hal_mutex_t  m_lock;
static uint32_t     m_errors;
static bool         m_used;  // a transaction ran since the last release
static bool         m_kept;  // a code block's chip select is low: the drvvm task holds m_lock
static spibus_dev_t m_keptDev;

void spibusInit( void ) {

  if ( !m_lock ) {

    m_lock = halMutexCreate();
  }
  m_errors = 0;
  m_used   = false;
  m_kept   = false;
}

static bool devValid( const spibus_dev_t * t_dev ) {

  return t_dev && t_dev->hz >= kSpiMinHz && t_dev->hz <= kSpiMaxHz && t_dev->mode <= 3 && t_dev->cs < SPIBUS_CS_COUNT &&
         !( t_dev->dc >= 0 && SPIBUS_CS_IO2 == t_dev->cs );
}

static hal_spi_dev_t halDev( const spibus_dev_t * t_dev ) {

  return ( hal_spi_dev_t ){ .hz = t_dev->hz, .mode = t_dev->mode, .dc = t_dev->dc,
                            .cs = SPIBUS_CS_IO2 == t_dev->cs ? HAL_SPI_CS_IO2 : HAL_SPI_CS_IO10 };
}

err_t spibusXfer( const spibus_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n ) {

  if ( !devValid( t_dev ) ) {

    return ERR_BAD_ARGS;
  }
  hal_spi_dev_t dev = halDev( t_dev );
  halMutexLock( m_lock );
  m_used    = true;
  err_t err = t_n ? halSpiXfer( &dev, t_tx, t_rx, t_n ) : ERR_OK;
  m_errors += ERR_OK != err;
  halMutexUnlock( m_lock );
  return err;
}

// While a chip select is kept low the lock stays taken, so no other task's transfer can run between the pieces of
// one code-block transaction. Only the drvvm task calls this, so m_kept is never read by a task that does not own it.
err_t spibusXferEx( const spibus_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n, bool t_keepCs ) {

  if ( !devValid( t_dev ) ) {

    return ERR_BAD_ARGS;
  }
  hal_spi_dev_t dev = halDev( t_dev );
  bool same = m_keptDev.hz == t_dev->hz && m_keptDev.mode == t_dev->mode && m_keptDev.cs == t_dev->cs;
  if ( m_kept && !same ) {

    spibusEndKeep();  // another device: the kept chip select rises first
  }
  if ( !m_kept ) {

    halMutexLock( m_lock );
  }
  m_used    = true;
  err_t err = halSpiXferEx( &dev, t_tx, t_rx, t_n, t_keepCs );
  m_errors += ERR_OK != err;
  m_kept    = t_keepCs && ERR_OK == err;
  m_keptDev = *t_dev;
  if ( !m_kept ) {

    halMutexUnlock( m_lock );
  }
  return err;
}

void spibusEndKeep( void ) {

  if ( !m_kept ) {

    return;
  }
  hal_spi_dev_t dev = halDev( &m_keptDev );
  halSpiXferEx( &dev, NULL, NULL, 0, false );
  m_kept = false;
  halMutexUnlock( m_lock );
}

void spibusRelease( void ) {

  halMutexLock( m_lock );
  if ( m_used ) {

    halSpiRelease();
    m_used = false;
  }
  halMutexUnlock( m_lock );
}

void spibusLock( void ) { halMutexLock( m_lock ); }

void spibusUnlock( void ) { halMutexUnlock( m_lock ); }

uint32_t spibusErrors( void ) { return m_errors; }
