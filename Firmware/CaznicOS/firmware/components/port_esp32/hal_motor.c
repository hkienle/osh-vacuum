// hal_motor.c – Motor connector J61: the signal on IO17 (LEDC PWM or UART2 TX), UART RX on IO18, tacho on IO16.
// LEDC, UART and PCNT are set up as in the V2 test suite (motsig.c, tacho.c); protocols live in the core. The UART
// path has not run an ESC on V2 yet: see PLAN §3.10 for the TX stage (R606) to check on the bench.
#include <math.h>

#include "board.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/pulse_cnt.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "hal/hal.h"
#include "port.h"

#define SIG_UART    UART_NUM_2
#define SIG_TIMER   LEDC_TIMER_0
#define SIG_CHANNEL LEDC_CHANNEL_0

static const char * const kTag = "motor";

enum {
  kLedcClockHz   = 40000000,  // LEDC runs from the 40 MHz crystal
  kUartRxBuffer  = 512,       // larger than the 128-byte hardware FIFO
  kUartTxBuffer  = 256,       // a frame is copied and the call returns
  kTachoLimit    = 30000,     // PCNT counts to here, then adds to its accumulator
  kTachoGlitchNs = 1000,      // NPN stage edges are clean; this only rejects spikes
};

static hal_motsig_t       m_mode     = MOTSIG_OFF;
static bool               m_ledcOn   = false;
static uint32_t           m_pwmHz    = 0;   // frequency the LEDC timer runs at, 0 = not configured
static int                m_pwmBits  = 10;  // duty resolution at that frequency
static bool               m_uartOn   = false;
static uint32_t           m_baud     = 9600;
static char               m_parity   = 'E';
static pcnt_unit_handle_t m_tacho    = NULL;

// ---------------------------------------------------------------- signal pins

// IO17 driven low (no signal), IO18 a plain input; LEDC and UART released.
static void releaseSignal( void ) {

  if ( m_ledcOn ) {

    ledc_stop( LEDC_LOW_SPEED_MODE, SIG_CHANNEL, 0 );
    m_ledcOn = false;
    m_pwmHz  = 0;
  }
  if ( m_uartOn ) {

    uart_driver_delete( SIG_UART );
    m_uartOn = false;
  }
  gpio_set_level( PIN_MOT_TX, 0 );
  gpio_config_t tx = { .pin_bit_mask = 1ULL << PIN_MOT_TX, .mode = GPIO_MODE_OUTPUT };
  gpio_config( &tx );
  gpio_config_t rx = { .pin_bit_mask = 1ULL << PIN_MOT_RX, .mode = GPIO_MODE_INPUT };
  gpio_config( &rx );
}

// Highest duty resolution the 40 MHz clock allows at this frequency (4..13 bits). Not the timer's 14 bits: at its
// maximum resolution LEDC must not be given a duty of 2^bits (the duty counter overflows, IDF ledc.rst), and that is
// the value for a constantly high output.
static int pwmBitsFor( uint32_t t_hz ) {

  int bits = (int)floorf( log2f( (float)kLedcClockHz / (float)t_hz ) );
  return bits < 4 ? 4 : bits > 13 ? 13 : bits;
}

static bool pwmConfigure( uint32_t t_hz ) {

  m_pwmBits              = pwmBitsFor( t_hz );
  ledc_timer_config_t tc = {
    .speed_mode      = LEDC_LOW_SPEED_MODE,
    .duty_resolution = (ledc_timer_bit_t)m_pwmBits,
    .timer_num       = SIG_TIMER,
    .freq_hz         = t_hz,
    .clk_cfg         = LEDC_USE_XTAL_CLK,
  };
  if ( ESP_OK != ledc_timer_config( &tc ) ) {

    return false;
  }
  if ( !m_ledcOn ) {

    ledc_channel_config_t cc = {
      .gpio_num   = PIN_MOT_TX,
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .channel    = SIG_CHANNEL,
      .timer_sel  = SIG_TIMER,
      .duty       = 0,
    };
    m_ledcOn = ESP_OK == ledc_channel_config( &cc );
  }
  m_pwmHz = m_ledcOn ? t_hz : 0;
  return m_ledcOn;
}

static uart_parity_t uartParity( char t_parity ) {

  return 'N' == t_parity ? UART_PARITY_DISABLE : 'O' == t_parity ? UART_PARITY_ODD : UART_PARITY_EVEN;
}

static void uartStart( void ) {

  uart_config_t uc = {
    .baud_rate  = (int)m_baud,
    .data_bits  = UART_DATA_8_BITS,
    .parity     = uartParity( m_parity ),
    .stop_bits  = UART_STOP_BITS_1,
    .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
    .source_clk = UART_SCLK_DEFAULT,
  };
  esp_err_t err = uart_driver_install( SIG_UART, kUartRxBuffer, kUartTxBuffer, 0, NULL, 0 );
  if ( ESP_OK != err ) {

    ESP_LOGE( kTag, "UART for the motor did not start (%s): no frames go out", esp_err_to_name( err ) );
    return;
  }
  m_uartOn = true;
  err      = uart_param_config( SIG_UART, &uc );
  // The NPN stage inverts RX (the TX level shifter does not). Inverted before the pin is attached, so the idle line
  // never reads as a break; whatever came in meanwhile is dropped.
  if ( ESP_OK == err ) {

    err = uart_set_line_inverse( SIG_UART, UART_SIGNAL_RXD_INV );
  }
  if ( ESP_OK == err ) {

    err = uart_set_pin( SIG_UART, PIN_MOT_TX, PIN_MOT_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE );
  }
  if ( ESP_OK != err ) {

    ESP_LOGE( kTag, "UART for the motor misconfigured (%s)", esp_err_to_name( err ) );
  }
  uart_flush_input( SIG_UART );
}

void halMotorSigMode( hal_motsig_t t_mode ) {

  if ( t_mode == m_mode ) {

    return;
  }
  releaseSignal();
  m_mode = t_mode;
  if ( MOTSIG_UART == t_mode ) {

    uartStart();
  }
  // MOTSIG_PWM: the pin stays low until the first halMotorPwm() attaches LEDC.
}

void halMotorPwm( float t_freqHz, float t_duty01 ) {

  if ( MOTSIG_PWM != m_mode || !( t_freqHz >= 1.0f ) ) {

    return;
  }
  uint32_t hz = (uint32_t)lroundf( t_freqHz );
  if ( hz != m_pwmHz && !pwmConfigure( hz ) ) {

    return;
  }
  float    duty = t_duty01 < 0.0f ? 0.0f : t_duty01 > 1.0f ? 1.0f : t_duty01;
  uint32_t full = 1u << m_pwmBits;  // LEDC duty runs 0..2^bits; 2^bits is constantly high
  ledc_set_duty( LEDC_LOW_SPEED_MODE, SIG_CHANNEL, (uint32_t)lroundf( duty * (float)full ) );
  ledc_update_duty( LEDC_LOW_SPEED_MODE, SIG_CHANNEL );
}

void halMotorUartConfig( uint32_t t_baud, char t_parity ) {

  m_baud   = t_baud;
  m_parity = t_parity;
  if ( m_uartOn ) {

    uart_set_baudrate( SIG_UART, m_baud );
    uart_set_parity( SIG_UART, uartParity( m_parity ) );
  }
}

size_t halMotorUartWrite( const uint8_t * t_buf, size_t t_n ) {

  if ( !m_uartOn ) {

    return 0;
  }
  int n = uart_write_bytes( SIG_UART, t_buf, t_n );
  return n > 0 ? (size_t)n : 0;
}

size_t halMotorUartRead( uint8_t * t_buf, size_t t_max ) {

  if ( !m_uartOn ) {

    return 0;
  }
  int n = uart_read_bytes( SIG_UART, t_buf, (uint32_t)t_max, 0 );
  return n > 0 ? (size_t)n : 0;
}

// ---------------------------------------------------------------- tacho

// Counts GPIO falling edges (= rising edges at the connector, the NPN stage inverts). The accumulator keeps the
// count monotonic past the hardware limit; the unsigned result wraps after 2^32 pulses.
static void tachoStart( void ) {

  pcnt_unit_config_t uc = { .low_limit = -1, .high_limit = kTachoLimit, .flags.accum_count = 1 };
  ESP_ERROR_CHECK( pcnt_new_unit( &uc, &m_tacho ) );
  pcnt_glitch_filter_config_t fc = { .max_glitch_ns = kTachoGlitchNs };
  ESP_ERROR_CHECK( pcnt_unit_set_glitch_filter( m_tacho, &fc ) );
  pcnt_chan_config_t    cc = { .edge_gpio_num = PIN_TACHO, .level_gpio_num = -1 };
  pcnt_channel_handle_t ch;
  ESP_ERROR_CHECK( pcnt_new_channel( m_tacho, &cc, &ch ) );
  ESP_ERROR_CHECK( pcnt_channel_set_edge_action( ch, PCNT_CHANNEL_EDGE_ACTION_HOLD, PCNT_CHANNEL_EDGE_ACTION_INCREASE ) );
  ESP_ERROR_CHECK( pcnt_unit_add_watch_point( m_tacho, kTachoLimit ) );
  ESP_ERROR_CHECK( pcnt_unit_enable( m_tacho ) );
  ESP_ERROR_CHECK( pcnt_unit_clear_count( m_tacho ) );
  ESP_ERROR_CHECK( pcnt_unit_start( m_tacho ) );
}

uint32_t halTachoCount( void ) {

  int count = 0;
  if ( m_tacho ) {

    pcnt_unit_get_count( m_tacho, &count );
  }
  return (uint32_t)count;
}

void portMotorInit( void ) {

  releaseSignal();
  tachoStart();
}
