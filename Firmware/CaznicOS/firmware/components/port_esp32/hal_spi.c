// hal_spi.c – SPI on J40: SPI2 with DMA on IO12/IO11/IO13, chip select IO10 or IO2, IO2 as a display's D/C line.
// The bus starts on first use. One device handle per chip select / clock / mode, kept until the bus is released.
// A transaction longer than the DMA bounce buffers is sent in pieces with CS held low throughout. A code block may keep
// CS low across transfers (halSpiXferEx): the bus then stays acquired until a transfer without keepCs ends it.
// MISO has no pull resistor on the board: the port pulls it up, so an empty bus reads FF instead of noise.
#include <string.h>

#include "board.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "hal/hal.h"
#include "port.h"

#define SPI_HOST_J40 SPI2_HOST

static const char * const kTag = "spi";

enum {
  kBounce     = 2048,      // DMA-capable bytes per piece, each way
  kDevices    = 4,         // cached device handles
  kMinHz      = 100000,
  kMaxHz      = 40000000,
  kTimeoutMs  = 200,       // one piece; 2 kB at 100 kHz take 164 ms
};

typedef struct {
  spi_device_handle_t handle;
  uint32_t            hz;
  uint8_t             mode;
  uint8_t             cs;
} device_t;

static bool      m_busOn = false;
static device_t  m_devs[kDevices];
static uint8_t   m_next  = 0;  // slot evicted next when all are in use
static uint8_t * m_tx    = NULL;
static uint8_t * m_rx    = NULL;
static bool      m_dcOut = false;
static bool      m_io2   = false;  // SPI routed IO2 (a chip select or the D/C output): the release floats it again
static int       m_kept  = -1;  // slot whose chip select a halSpiXferEx left low (it holds the acquired bus)

static bool busEnsure( void ) {

  if ( m_busOn ) {

    return true;
  }
  if ( !m_tx ) {

    m_tx = heap_caps_malloc( kBounce, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL );
    m_rx = heap_caps_malloc( kBounce, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL );
  }
  if ( !m_tx || !m_rx ) {

    ESP_LOGE( kTag, "no DMA memory for SPI" );
    return false;
  }
  spi_bus_config_t bus = {
    .mosi_io_num     = PIN_J40_MOSI,
    .miso_io_num     = PIN_J40_MISO,
    .sclk_io_num     = PIN_J40_SCK,
    .quadwp_io_num   = -1,
    .quadhd_io_num   = -1,
    .max_transfer_sz = kBounce,
  };
  esp_err_t err = spi_bus_initialize( SPI_HOST_J40, &bus, SPI_DMA_CH_AUTO );
  if ( ESP_OK != err ) {

    ESP_LOGE( kTag, "SPI bus did not start (%s)", esp_err_to_name( err ) );
    return false;
  }
  gpio_set_pull_mode( PIN_J40_MISO, GPIO_PULLUP_ONLY );  // after the bus routed it; nothing on the board pulls it
  m_busOn = true;
  return true;
}

// Raises a kept chip select: an empty transaction without the keep flag ends it, then the bus is released.
static void endKeep( void ) {

  if ( m_kept < 0 ) {

    return;
  }
  spi_device_handle_t h = m_devs[m_kept].handle;
  spi_transaction_t   t = { 0 };
  spi_device_polling_transmit( h, &t );
  spi_device_release_bus( h );
  m_kept = -1;
}

void portSpiForgetIo2( void ) {

  endKeep();
  for ( uint8_t k = 0; k < kDevices; ++k ) {

    if ( m_devs[k].handle && HAL_SPI_CS_IO2 == m_devs[k].cs ) {

      spi_bus_remove_device( m_devs[k].handle );
      m_devs[k].handle = NULL;
    }
  }
  m_dcOut = false;
  m_io2   = false;
}

static uint32_t clampHz( uint32_t t_hz ) { return t_hz < kMinHz ? kMinHz : t_hz > kMaxHz ? kMaxHz : t_hz; }

static int findDevice( const hal_spi_dev_t * t_dev ) {

  uint32_t hz = clampHz( t_dev->hz );
  for ( uint8_t k = 0; k < kDevices; ++k ) {

    if ( m_devs[k].handle && m_devs[k].hz == hz && m_devs[k].mode == t_dev->mode && m_devs[k].cs == t_dev->cs ) {

      return k;
    }
  }
  return -1;
}

static spi_device_handle_t device( const hal_spi_dev_t * t_dev ) {

  uint32_t hz  = clampHz( t_dev->hz );
  int      hit = findDevice( t_dev );
  if ( hit >= 0 ) {

    return m_devs[hit].handle;
  }
  device_t * d = &m_devs[m_next];
  m_next       = (uint8_t)( ( m_next + 1 ) % kDevices );
  if ( d->handle ) {

    spi_bus_remove_device( d->handle );
    d->handle = NULL;
  }
  if ( HAL_SPI_CS_IO2 == t_dev->cs ) {

    m_dcOut = false;  // adding the device routes IO2 to its chip select
    m_io2   = true;
  }
  spi_device_interface_config_t cfg = {
    .mode           = (uint8_t)( t_dev->mode & 3 ),
    .clock_speed_hz = (int)hz,
    .spics_io_num   = HAL_SPI_CS_IO2 == t_dev->cs ? PIN_J40_IO2 : PIN_J40_CS,
    .queue_size     = 1,
  };
  esp_err_t err = spi_bus_add_device( SPI_HOST_J40, &cfg, &d->handle );
  if ( ESP_OK != err ) {

    ESP_LOGE( kTag, "SPI device did not start (%s)", esp_err_to_name( err ) );
    d->handle = NULL;
    return NULL;
  }
  d->hz   = hz;
  d->mode = t_dev->mode;
  d->cs   = t_dev->cs;
  return d->handle;
}

err_t halSpiXferEx( const hal_spi_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n, bool t_keepCs ) {

  if ( !t_dev || t_dev->cs >= HAL_SPI_CS_COUNT || ( t_dev->dc >= 0 && HAL_SPI_CS_IO2 == t_dev->cs ) ) {

    return ERR_BAD_ARGS;
  }
  if ( m_kept >= 0 && findDevice( t_dev ) != m_kept ) {

    endKeep();  // another device: the kept chip select rises first, and its handle may be evicted below
  }
  if ( 0 == t_n ) {

    if ( !t_keepCs ) {

      endKeep();
    }
    return ERR_OK;
  }
  spi_device_handle_t h = busEnsure() ? device( t_dev ) : NULL;
  if ( !h ) {

    return ERR_BUS;
  }
  if ( t_dev->dc >= 0 ) {

    if ( !m_dcOut ) {

      portSpiForgetIo2();  // IO2 was a chip select or the RS-485 line
      gpio_reset_pin( PIN_J40_IO2 );
      gpio_set_direction( PIN_J40_IO2, GPIO_MODE_OUTPUT );
      m_dcOut = true;
      m_io2   = true;
    }
    gpio_set_level( PIN_J40_IO2, (uint32_t)t_dev->dc );
  }
  bool acquired = m_kept >= 0;  // this device's kept chip select already holds the bus
  if ( !acquired && ESP_OK != spi_device_acquire_bus( h, pdMS_TO_TICKS( kTimeoutMs ) ) ) {

    return ERR_TIMEOUT;
  }
  m_kept    = -1;
  err_t err = ERR_OK;
  for ( size_t off = 0; off < t_n && ERR_OK == err; off += kBounce ) {

    size_t len = t_n - off < kBounce ? t_n - off : kBounce;
    if ( t_tx ) {

      memcpy( m_tx, t_tx + off, len );
    }
    else {

      memset( m_tx, 0, len );
    }
    spi_transaction_t t = {
      .flags     = off + len < t_n || t_keepCs ? SPI_TRANS_CS_KEEP_ACTIVE : 0,
      .length    = len * 8,
      .rxlength  = t_rx ? len * 8 : 0,
      .tx_buffer = m_tx,
      .rx_buffer = t_rx ? m_rx : NULL,
    };
    esp_err_t e = spi_device_polling_transmit( h, &t );
    if ( ESP_OK != e ) {

      err = ESP_ERR_TIMEOUT == e ? ERR_TIMEOUT : ERR_BUS;
    }
    else if ( t_rx ) {

      memcpy( t_rx + off, m_rx, len );
    }
  }
  if ( t_keepCs && ERR_OK == err ) {

    m_kept = findDevice( t_dev );  // the bus stays acquired until a transfer without keepCs
    return err;
  }
  if ( t_keepCs ) {

    spi_transaction_t t = { 0 };  // failed while keeping: raise the chip select before the bus goes
    spi_device_polling_transmit( h, &t );
  }
  spi_device_release_bus( h );
  return err;
}

err_t halSpiXfer( const hal_spi_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n ) {

  return halSpiXferEx( t_dev, t_tx, t_rx, t_n, false );
}

void halSpiRelease( void ) {

  endKeep();
  for ( uint8_t k = 0; k < kDevices; ++k ) {

    if ( m_devs[k].handle ) {

      spi_bus_remove_device( m_devs[k].handle );
      m_devs[k].handle = NULL;
    }
  }
  if ( m_busOn ) {

    spi_bus_free( SPI_HOST_J40 );
    m_busOn = false;
  }
  // IO2 only if SPI drove it, and never while it is the RS-485 direction line of an open J40 UART: resetting it would
  // cut that UART's DE route, and the port is not opened again while its settings stay the same.
  bool io2 = m_io2 && !portUartRs485();
  static const int kPins[] = { PIN_J40_CS, PIN_J40_MOSI, PIN_J40_SCK, PIN_J40_MISO, PIN_J40_IO2 };
  for ( size_t k = 0; k < sizeof kPins / sizeof kPins[0]; ++k ) {

    if ( PIN_J40_IO2 == kPins[k] && !io2 ) {

      continue;
    }
    gpio_reset_pin( kPins[k] );
    gpio_set_direction( kPins[k], GPIO_MODE_INPUT );
    // Reset enables the pull-up. Float the outputs (IO2 may be an RS-485 DE line, pulled down on the adapter); MISO
    // stays pulled up, so a read of an empty bus gives FF.
    gpio_set_pull_mode( kPins[k], PIN_J40_MISO == kPins[k] ? GPIO_PULLUP_ONLY : GPIO_FLOATING );
  }
  m_dcOut = false;
  m_io2   = false;
}
