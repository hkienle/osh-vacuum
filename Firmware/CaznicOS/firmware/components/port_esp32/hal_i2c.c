// hal_i2c.c – The Qwiic I2C bus on IO8 (SDA) and IO9 (SCL), pull-ups 2k2 to 3V3_EXT.
// The core serialises access (one mutex in services/i2cbus), so nothing here locks. The bus is created on first use
// and dropped by halI2cRecover() and halI2cLineLevels(), which need the pins as plain GPIOs.
#include "board.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "hal/hal.h"
#include "port.h"

enum {
  kTimeoutMs  = 20,  // per transaction plus 1 ms per 4 bytes (256-byte code-block transfers); bounds clock stretching
  kMaxDevices = 24,  // cached device handles (each holds its address and speed)
  kHalfBitUs  = 5,   // bit-banged recovery clock: 100 kHz
};

typedef struct {
  uint8_t                 addr;
  i2c_master_dev_handle_t handle;
} i2c_dev_t;

static i2c_master_bus_handle_t m_bus = NULL;
static i2c_dev_t               m_devs[kMaxDevices];
static int                     m_devCount = 0;
static uint32_t                m_speedHz  = 400000;

static void dropDevices( void ) {

  for ( int k = 0; k < m_devCount; ++k ) {

    i2c_master_bus_rm_device( m_devs[k].handle );
  }
  m_devCount = 0;
}

static void busDelete( void ) {

  if ( m_bus ) {

    dropDevices();
    i2c_del_master_bus( m_bus );
    m_bus = NULL;
  }
}

static bool busEnsure( void ) {

  if ( m_bus ) {

    return true;
  }
  i2c_master_bus_config_t cfg = {
    .i2c_port                     = I2C_NUM_0,
    .sda_io_num                   = PIN_I2C_SDA,
    .scl_io_num                   = PIN_I2C_SCL,
    .clk_source                   = I2C_CLK_SRC_DEFAULT,
    .glitch_ignore_cnt            = 7,
    .flags.enable_internal_pullup = false,  // the board's 2k2 pull-ups on 3V3_EXT
  };
  if ( ESP_OK != i2c_new_master_bus( &cfg, &m_bus ) ) {

    m_bus = NULL;
  }
  return NULL != m_bus;
}

// The cached handle for an address; when the cache is full the oldest one makes room.
static i2c_master_dev_handle_t device( uint8_t t_addr ) {

  for ( int k = 0; k < m_devCount; ++k ) {

    if ( m_devs[k].addr == t_addr ) {

      return m_devs[k].handle;
    }
  }
  if ( m_devCount >= kMaxDevices ) {

    i2c_master_bus_rm_device( m_devs[0].handle );
    for ( int k = 1; k < m_devCount; ++k ) {

      m_devs[k - 1] = m_devs[k];
    }
    m_devCount--;
  }
  i2c_device_config_t dc = {
    .dev_addr_length = I2C_ADDR_BIT_LEN_7,
    .device_address  = t_addr,
    .scl_speed_hz    = m_speedHz,
  };
  i2c_master_dev_handle_t handle;
  if ( ESP_OK != i2c_master_bus_add_device( m_bus, &dc, &handle ) ) {

    return NULL;
  }
  m_devs[m_devCount++] = ( i2c_dev_t ){ t_addr, handle };
  return handle;
}

static err_t fromEsp( esp_err_t t_e ) {

  switch ( t_e ) {

  case ESP_OK:                   return ERR_OK;
  case ESP_ERR_NOT_FOUND:        return ERR_NACK;  // probe: no ACK
  case ESP_ERR_INVALID_RESPONSE: return ERR_NACK;  // transfer: NACK received
  case ESP_ERR_TIMEOUT:          return ERR_TIMEOUT;
  default:                       return ERR_BUS;
  }
}

static esp_err_t transfer( i2c_master_dev_handle_t t_h, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  int ms = (int)( kTimeoutMs + ( t_wn + t_rn ) / 4 );
  if ( t_wn && t_rn ) {

    return i2c_master_transmit_receive( t_h, t_w, t_wn, t_r, t_rn, ms );
  }
  return t_rn ? i2c_master_receive( t_h, t_r, t_rn, ms ) : i2c_master_transmit( t_h, t_w, t_wn, ms );
}

void portI2cInit( void ) {

  esp_log_level_set( "i2c.master", ESP_LOG_NONE );  // a missing sensor is normal; the core reports what matters
}

err_t halI2cXfer( uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  if ( !halRailGet( RAIL_3V3_EXT ) || !busEnsure() ) {

    return ERR_BUS;  // pull-ups unpowered: SDA and SCL sit low
  }
  if ( 0 == t_wn && 0 == t_rn ) {

    return fromEsp( i2c_master_probe( m_bus, t_addr, kTimeoutMs ) );
  }
  i2c_master_dev_handle_t h = device( t_addr );
  return h ? fromEsp( transfer( h, t_w, t_wn, t_r, t_rn ) ) : ERR_BUS;
}

void halI2cSetSpeed( uint32_t t_hz ) {

  if ( t_hz != m_speedHz ) {

    m_speedHz = t_hz;
    dropDevices();  // the speed belongs to the device handles
  }
}

// Plain inputs: the levels then show the pull-ups and whoever holds a line low.
static void pinsAsInputs( void ) {

  gpio_config_t in = { .pin_bit_mask = ( 1ULL << PIN_I2C_SDA ) | ( 1ULL << PIN_I2C_SCL ), .mode = GPIO_MODE_INPUT };
  gpio_config( &in );
}

static void sclPulse( void ) {

  gpio_set_level( PIN_I2C_SCL, 0 );
  esp_rom_delay_us( kHalfBitUs );
  gpio_set_level( PIN_I2C_SCL, 1 );
  esp_rom_delay_us( kHalfBitUs );
}

// Up to nine clocks until a device releases SDA, then a STOP condition (as in the V2 test suite).
err_t halI2cRecover( void ) {

  busDelete();
  if ( !halRailGet( RAIL_3V3_EXT ) ) {

    return ERR_BUS;
  }
  gpio_set_level( PIN_I2C_SCL, 1 );
  gpio_set_level( PIN_I2C_SDA, 1 );
  gpio_config_t od = { .pin_bit_mask = ( 1ULL << PIN_I2C_SDA ) | ( 1ULL << PIN_I2C_SCL ), .mode = GPIO_MODE_INPUT_OUTPUT_OD };
  gpio_config( &od );
  for ( int k = 0; k < 9 && 0 == gpio_get_level( PIN_I2C_SDA ); ++k ) {

    sclPulse();
  }
  gpio_set_level( PIN_I2C_SDA, 0 );  // STOP: SDA rises while SCL is high
  esp_rom_delay_us( kHalfBitUs );
  gpio_set_level( PIN_I2C_SCL, 1 );
  esp_rom_delay_us( kHalfBitUs );
  gpio_set_level( PIN_I2C_SDA, 1 );
  esp_rom_delay_us( kHalfBitUs );
  bool released = 1 == gpio_get_level( PIN_I2C_SDA ) && 1 == gpio_get_level( PIN_I2C_SCL );
  pinsAsInputs();
  return released ? ERR_OK : ERR_BUS;
}

void halI2cLineLevels( bool * t_sda, bool * t_scl ) {

  busDelete();
  pinsAsInputs();
  esp_rom_delay_us( 50 );  // let the pull-ups charge the lines
  *t_sda = 1 == gpio_get_level( PIN_I2C_SDA );
  *t_scl = 1 == gpio_get_level( PIN_I2C_SCL );
}
