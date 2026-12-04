#include "i2cbus.h"

#include "app.h"
#include "board.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_rom_sys.h"
#include "power.h"

#define TIMEOUT_MS 20
#define MAX_DEVS   24

typedef struct {
  uint8_t                 addr;
  i2c_master_dev_handle_t h;
} dev_t;

static i2c_master_bus_handle_t m_bus = NULL;
static dev_t                   m_devs[MAX_DEVS];
static int                     m_devCount = 0;
static uint32_t                m_hz       = 400000;
static uint8_t                 m_mux      = 0;
static int                     m_ch       = -2;
static uint32_t                m_err      = 0;

static void dropDevices( void ) {

  for ( int k = 0; k < m_devCount; ++k ) {

    i2c_master_bus_rm_device( m_devs[k].h );
  }
  m_devCount = 0;
}

static void busDelete( void ) {

  if ( m_bus ) {

    dropDevices();
    i2c_del_master_bus( m_bus );
    m_bus = NULL;
  }
  m_ch = -2;
}

static bool ensure( void ) {

  if ( !powerIsOn( RAIL_3V3 ) ) {

    return false;
  }
  if ( m_bus ) {

    return true;
  }
  i2c_master_bus_config_t cfg = {
    .i2c_port                     = I2C_NUM_0,
    .sda_io_num                   = PIN_I2C_SDA,
    .scl_io_num                   = PIN_I2C_SCL,
    .clk_source                   = I2C_CLK_SRC_DEFAULT,
    .glitch_ignore_cnt            = 7,
    .flags.enable_internal_pullup = false,  // 2k2 on 3V3_EXT
  };
  if ( ESP_OK != i2c_new_master_bus( &cfg, &m_bus ) ) {

    m_bus = NULL;
    return false;
  }
  return true;
}

static i2c_master_dev_handle_t dev( uint8_t t_addr ) {

  for ( int k = 0; k < m_devCount; ++k ) {

    if ( m_devs[k].addr == t_addr ) {

      return m_devs[k].h;
    }
  }
  if ( m_devCount >= MAX_DEVS ) {

    i2c_master_bus_rm_device( m_devs[0].h );
    for ( int k = 1; k < m_devCount; ++k ) {

      m_devs[k - 1] = m_devs[k];
    }
    m_devCount--;
  }
  i2c_device_config_t dc = {
    .dev_addr_length = I2C_ADDR_BIT_LEN_7,
    .device_address  = t_addr,
    .scl_speed_hz    = m_hz,
  };
  i2c_master_dev_handle_t h;
  if ( ESP_OK != i2c_master_bus_add_device( m_bus, &dc, &h ) ) {

    return NULL;
  }
  m_devs[m_devCount++] = ( dev_t ){ t_addr, h };
  return h;
}

void i2cInit( void ) {}

bool i2cPowered( void ) { return powerIsOn( RAIL_3V3 ); }

void i2cBusReset( void ) { busDelete(); }

void i2cSetSpeed( uint32_t t_hz ) {

  m_hz = t_hz;
  dropDevices();  // speed is per device handle
}

uint32_t i2cSpeed( void ) { return m_hz; }

void i2cSetMux( uint8_t t_addr ) {

  m_mux = t_addr;
  m_ch  = -2;
}

uint8_t i2cMuxAddr( void ) { return m_mux; }

bool i2cSelect( int t_ch ) {

  if ( t_ch < 0 || !m_mux ) {

    return true;
  }
  if ( t_ch == m_ch ) {

    return true;
  }
  if ( !ensure() ) {

    return false;
  }
  i2c_master_dev_handle_t h   = dev( m_mux );
  uint8_t                 bit = (uint8_t)( 1u << t_ch );
  bool ok = h && ESP_OK == i2c_master_transmit( h, &bit, 1, TIMEOUT_MS );
  m_ch    = ok ? t_ch : -2;
  if ( !ok ) {

    m_err++;
  }
  return ok;
}

bool i2cProbe( uint8_t t_addr, int t_ch ) {

  if ( !ensure() || !i2cSelect( t_ch ) ) {

    return false;
  }
  return ESP_OK == i2c_master_probe( m_bus, t_addr, TIMEOUT_MS );
}

bool i2cWrite( uint8_t t_addr, const uint8_t * t_b, size_t t_n, int t_ch ) {

  if ( !ensure() || !i2cSelect( t_ch ) ) {

    return false;
  }
  i2c_master_dev_handle_t h = dev( t_addr );
  bool ok = h && ESP_OK == i2c_master_transmit( h, t_b, t_n, TIMEOUT_MS );
  if ( !ok ) {

    m_err++;
  }
  return ok;
}

bool i2cWriteRead( uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn, int t_ch ) {

  if ( !ensure() || !i2cSelect( t_ch ) ) {

    return false;
  }
  i2c_master_dev_handle_t h = dev( t_addr );
  bool ok = h && ESP_OK == i2c_master_transmit_receive( h, t_w, t_wn, t_r, t_rn, TIMEOUT_MS );
  if ( !ok ) {

    m_err++;
  }
  return ok;
}

bool i2cRead( uint8_t t_addr, uint8_t * t_r, size_t t_rn, int t_ch ) {

  if ( !ensure() || !i2cSelect( t_ch ) ) {

    return false;
  }
  i2c_master_dev_handle_t h = dev( t_addr );
  bool ok = h && ESP_OK == i2c_master_receive( h, t_r, t_rn, TIMEOUT_MS );
  if ( !ok ) {

    m_err++;
  }
  return ok;
}

bool i2cReg8( uint8_t t_addr, uint8_t t_reg, uint8_t t_val, int t_ch ) {

  uint8_t b[2] = { t_reg, t_val };
  return i2cWrite( t_addr, b, 2, t_ch );
}

bool i2cReadReg( uint8_t t_addr, uint8_t t_reg, uint8_t * t_r, size_t t_rn, int t_ch ) {

  return i2cWriteRead( t_addr, &t_reg, 1, t_r, t_rn, t_ch );
}

int i2cScan( int t_ch, uint8_t * t_out, int t_max ) {

  if ( !ensure() || !i2cSelect( t_ch ) ) {

    return -1;
  }
  int n = 0;
  for ( uint8_t a = 0x08; a < 0x78 && n < t_max; ++a ) {

    if ( ESP_OK == i2c_master_probe( m_bus, a, TIMEOUT_MS ) ) {

      t_out[n++] = a;
    }
  }
  return n;
}

void i2cLevels( int * t_sda, int * t_scl ) {

  busDelete();
  gpio_reset_pin( PIN_I2C_SDA );
  gpio_reset_pin( PIN_I2C_SCL );
  gpio_set_pull_mode( PIN_I2C_SDA, GPIO_FLOATING );  // only the board's 2k2 pull-ups count
  gpio_set_pull_mode( PIN_I2C_SCL, GPIO_FLOATING );
  gpio_set_direction( PIN_I2C_SDA, GPIO_MODE_INPUT );
  gpio_set_direction( PIN_I2C_SCL, GPIO_MODE_INPUT );
  esp_rom_delay_us( 50 );
  *t_sda = gpio_get_level( PIN_I2C_SDA );
  *t_scl = gpio_get_level( PIN_I2C_SCL );
}

void i2cRecover( void ) {

  busDelete();
  gpio_reset_pin( PIN_I2C_SDA );
  gpio_reset_pin( PIN_I2C_SCL );
  gpio_set_direction( PIN_I2C_SDA, GPIO_MODE_INPUT );
  gpio_set_direction( PIN_I2C_SCL, GPIO_MODE_INPUT_OUTPUT_OD );
  for ( int k = 0; k < 9 && 0 == gpio_get_level( PIN_I2C_SDA ); ++k ) {

    gpio_set_level( PIN_I2C_SCL, 0 );
    esp_rom_delay_us( 5 );
    gpio_set_level( PIN_I2C_SCL, 1 );
    esp_rom_delay_us( 5 );
  }
  gpio_set_direction( PIN_I2C_SDA, GPIO_MODE_INPUT_OUTPUT_OD );
  gpio_set_level( PIN_I2C_SDA, 0 );
  esp_rom_delay_us( 5 );
  gpio_set_level( PIN_I2C_SCL, 1 );
  esp_rom_delay_us( 5 );
  gpio_set_level( PIN_I2C_SDA, 1 );
  gpio_reset_pin( PIN_I2C_SDA );
  gpio_reset_pin( PIN_I2C_SCL );
}

uint32_t i2cErrors( void ) { return m_err; }
