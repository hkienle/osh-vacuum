#include "motsig.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/uart.h"
#include "power.h"
#include "proto.h"
#include "tacho.h"

#define MS_UART    UART_NUM_2
#define MS_TIMER   LEDC_TIMER_0
#define MS_CHANNEL LEDC_CHANNEL_0

typedef enum { M_OFF, M_PWM, M_SERVO, M_UART, M_XIAOMI } mode_t_;

static mode_t_  m_mode = M_OFF;
static float    m_freq = 1000, m_duty = 0, m_us = 1000, m_hz = 50;
static uint32_t m_baud = 9600;
static char     m_fmt[4] = "8E1";
static uint32_t m_rx, m_tx, m_err;
static bool     m_ledc, m_uart;
static uint8_t  m_buf[128];
static size_t   m_bufN;
static uint32_t m_lastByte;
static QueueHandle_t m_uartQ;
static int      m_ledcRes = 10;

// Xiaomi G ESC (from Firmware/v1): CTRL + SETP every 50 ms, 9600 8E1
static char     m_level[8] = "off";
static uint32_t m_xgT;
static int      m_xgPhase, m_xgStop;
static bool     m_xgWoke;

static uint8_t xgSum( const uint8_t * t_f, size_t t_n ) {

  uint8_t s = 0;
  for ( size_t i = 1; i < t_n - 1; ++i ) {

    s += t_f[i];
  }
  return s;
}

static uint8_t  xgMode( void ) { return !strcmp( m_level, "mid" ) ? 2 : !strcmp( m_level, "boost" ) ? 3 : 1; }
static uint16_t xgSpeed( void ) { return !strcmp( m_level, "mid" ) ? 300 : !strcmp( m_level, "boost" ) ? 550 : 150; }

static void uartWrite( const uint8_t * t_b, size_t t_n ) {

  uart_write_bytes( MS_UART, t_b, t_n );
  m_tx += t_n;
}

static void xgCtrl( bool t_en ) {

  uint8_t f[12] = { 0xAC, 0x03, 0x07, xgMode(), 0x55, (uint8_t)( t_en ? 2 : 0 ), 0, 2, 0, 0, 0, 0 };
  f[11]         = xgSum( f, 12 );
  uartWrite( f, 12 );
}

static void xgSetp( bool t_run ) {

  uint16_t sp  = t_run ? xgSpeed() : 0;
  uint8_t  f[8] = { 0xAC, 0x01, 0x03, (uint8_t)( t_run ? xgMode() : 0 ), (uint8_t)( sp >> 8 ), (uint8_t)sp, 0, 0 };
  f[7]          = xgSum( f, 8 );
  uartWrite( f, 8 );
}

static void detachAll( void ) {

  if ( m_ledc ) {

    ledc_stop( LEDC_LOW_SPEED_MODE, MS_CHANNEL, 0 );
    m_ledc = false;
  }
  if ( m_uart ) {

    uart_driver_delete( MS_UART );
    m_uart = false;
  }
  gpio_reset_pin( PIN_MOT_TX );
  gpio_set_direction( PIN_MOT_TX, GPIO_MODE_OUTPUT );
  gpio_set_level( PIN_MOT_TX, 0 );
  gpio_reset_pin( PIN_MOT_RX );
  gpio_set_direction( PIN_MOT_RX, GPIO_MODE_INPUT );
}

static int resFor( float t_f ) {

  int r = (int)floorf( log2f( 40e6f / t_f ) );
  return r < 4 ? 4 : r > 14 ? 14 : r;
}

static bool startLedc( float t_f, ctx_t * t_ctx ) {

  if ( m_ledc ) {

    ledc_set_duty( LEDC_LOW_SPEED_MODE, MS_CHANNEL, 0 );
    ledc_update_duty( LEDC_LOW_SPEED_MODE, MS_CHANNEL );
  }
  m_ledcRes             = resFor( t_f );
  ledc_timer_config_t tc = {
    .speed_mode      = LEDC_LOW_SPEED_MODE,
    .duty_resolution = (ledc_timer_bit_t)m_ledcRes,
    .timer_num       = MS_TIMER,
    .freq_hz         = (uint32_t)t_f,
    .clk_cfg         = LEDC_USE_XTAL_CLK,
  };
  if ( ESP_OK != ledc_timer_config( &tc ) ) {

    return ctxFail( t_ctx, "ledc timer" );
  }
  if ( !m_ledc ) {

    detachAll();
    ledc_channel_config_t cc = { .gpio_num = PIN_MOT_TX, .speed_mode = LEDC_LOW_SPEED_MODE,
                                 .channel = MS_CHANNEL, .timer_sel = MS_TIMER, .duty = 0 };
    if ( ESP_OK != ledc_channel_config( &cc ) ) {

      return ctxFail( t_ctx, "ledc channel" );
    }
    m_ledc = true;
  }
  return true;
}

static void dutyPct( float t_pct ) {

  uint32_t max = ( 1u << m_ledcRes ) - 1;
  ledc_set_duty( LEDC_LOW_SPEED_MODE, MS_CHANNEL, (uint32_t)( t_pct / 100.0f * max ) );
  ledc_update_duty( LEDC_LOW_SPEED_MODE, MS_CHANNEL );
}

static bool startUart( void ) {

  detachAll();
  uart_config_t uc = {
    .baud_rate = (int)m_baud,
    .data_bits = UART_DATA_8_BITS,
    .parity    = !strcmp( m_fmt, "8N1" ) ? UART_PARITY_DISABLE : !strcmp( m_fmt, "8O1" ) ? UART_PARITY_ODD : UART_PARITY_EVEN,
    .stop_bits = UART_STOP_BITS_1,
    .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
    .source_clk = UART_SCLK_DEFAULT,
  };
  if ( ESP_OK != uart_driver_install( MS_UART, 1024, 0, 16, &m_uartQ, 0 ) ) {

    return false;
  }
  uart_param_config( MS_UART, &uc );
  uart_set_pin( MS_UART, PIN_MOT_TX, PIN_MOT_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE );
  uart_set_line_inverse( MS_UART, UART_SIGNAL_RXD_INV );  // NPN stage inverts RX; TX shifter is not inverting
  m_uart = true;
  m_bufN = 0;
  return true;
}

static void flushRx( void ) {

  if ( !m_bufN ) {

    return;
  }
  cJSON * e = cJSON_CreateObject();
  cJSON_AddStringToObject( e, "dir", "rx" );
  char hex[2 * sizeof m_buf + 1];
  for ( size_t i = 0; i < m_bufN; ++i ) {

    sprintf( hex + 2 * i, "%02X", m_buf[i] );
  }
  hex[2 * m_bufN] = 0;
  cJSON_AddStringToObject( e, "hex", hex );
  if ( m_bufN >= 4 && 0xAC == m_buf[0] ) {

    cJSON * dec = cJSON_AddObjectToObject( e, "dec" );
    cJSON_AddStringToObject( dec, "proto", "xiaomi" );
    cJSON_AddNumberToObject( dec, "len", m_bufN );
    cJSON_AddBoolToObject( dec, "sum_ok", xgSum( m_buf, m_bufN ) == m_buf[m_bufN - 1] );
  }
  emitEvt( "uart", e );
  m_bufN = 0;
}

static void vmotWarn( ctx_t * t_ctx ) {

  if ( !powerIsOn( RAIL_MOT ) ) {

    ctxWarn( t_ctx, "MOT off: no V_MOT, J61 pin 2 stays low and RX/TACHO have no pull-up" );
  }
}

void motsigInit( void ) { detachAll(); }

const char * motsigMode( void ) {

  switch ( m_mode ) {

  case M_PWM:    return "pwm";
  case M_SERVO:  return "servo";
  case M_UART:   return "uart";
  case M_XIAOMI: return "xiaomi";
  default:       return "off";
  }
}

bool motsigSetMode( const char * t_mode, link_t t_by, ctx_t * t_ctx ) {

  if ( M_XIAOMI == m_mode && strcmp( t_mode, "xiaomi" ) && m_uart ) {

    xgCtrl( false );
    xgSetp( false );
    uart_wait_tx_done( MS_UART, pdMS_TO_TICKS( 50 ) );
  }
  if ( 0 == strcmp( t_mode, "off" ) ) {

    detachAll();
    m_mode = M_OFF;
    strcpy( m_level, "off" );
    m_duty = 0;
    return true;
  }
  if ( t_ctx ) {

    vmotWarn( t_ctx );
  }
  if ( 0 == strcmp( t_mode, "pwm" ) ) {

    m_mode = M_PWM;
    m_duty = 0;
    if ( !startLedc( m_freq, t_ctx ) ) {

      return false;
    }
    dutyPct( 0 );
  }
  else if ( 0 == strcmp( t_mode, "servo" ) ) {

    m_mode = M_SERVO;
    m_us   = 1000;
    if ( !startLedc( m_hz, t_ctx ) ) {

      return false;
    }
    dutyPct( m_us * m_hz / 1e4f );
  }
  else if ( 0 == strcmp( t_mode, "uart" ) ) {

    m_mode = M_UART;
    if ( !startUart() ) {

      return ctxFail( t_ctx, "uart install" );
    }
  }
  else if ( 0 == strcmp( t_mode, "xiaomi" ) ) {

    m_baud = 9600;
    strcpy( m_fmt, "8E1" );
    m_mode = M_XIAOMI;
    strcpy( m_level, "off" );
    m_xgWoke = false;
    if ( !startUart() ) {

      return ctxFail( t_ctx, "uart install" );
    }
  }
  else {

    return ctxFail( t_ctx, "mode: off|pwm|servo|uart|xiaomi" );
  }
  powerClaim( t_by );
  return true;
}

bool motsigPwm( float t_freq, float t_duty, ctx_t * t_ctx ) {

  if ( M_PWM != m_mode ) {

    return ctxFail( t_ctx, "mode is not pwm" );
  }
  if ( t_freq > 0 ) {

    if ( t_freq < 50 || t_freq > 20000 ) {

      return ctxFail( t_ctx, "freq 50..20000" );
    }
    m_freq = t_freq;
    if ( !startLedc( m_freq, t_ctx ) ) {

      return false;
    }
  }
  if ( t_duty >= 0 ) {

    m_duty = t_duty > 100 ? 100 : t_duty;
  }
  dutyPct( m_duty );
  return true;
}

bool motsigServo( float t_us, float t_hz, ctx_t * t_ctx ) {

  if ( M_SERVO != m_mode ) {

    return ctxFail( t_ctx, "mode is not servo" );
  }
  if ( t_hz > 0 ) {

    if ( t_hz < 50 || t_hz > 400 ) {

      return ctxFail( t_ctx, "hz 50..400" );
    }
    m_hz = t_hz;
    if ( !startLedc( m_hz, t_ctx ) ) {

      return false;
    }
  }
  if ( t_us > 0 ) {

    m_us = t_us < 500 ? 500 : t_us > 2500 ? 2500 : t_us;
  }
  if ( m_us * m_hz > 0.95e6f ) {

    return ctxFail( t_ctx, "pulse longer than period" );
  }
  dutyPct( m_us * m_hz / 1e4f );
  return true;
}

bool motsigUart( uint32_t t_baud, const char * t_fmt, ctx_t * t_ctx ) {

  if ( t_baud ) {

    if ( t_baud < 1200 || t_baud > 115200 ) {

      return ctxFail( t_ctx, "baud 1200..115200" );
    }
    m_baud = t_baud;
  }
  if ( t_fmt && *t_fmt ) {

    if ( strcmp( t_fmt, "8N1" ) && strcmp( t_fmt, "8E1" ) && strcmp( t_fmt, "8O1" ) ) {

      return ctxFail( t_ctx, "fmt: 8N1|8E1|8O1" );
    }
    strcpy( m_fmt, t_fmt );
  }
  if ( M_UART == m_mode && !startUart() ) {

    return ctxFail( t_ctx, "uart install" );
  }
  return true;
}

bool motsigTx( const uint8_t * t_b, size_t t_n, ctx_t * t_ctx ) {

  if ( M_UART != m_mode && M_XIAOMI != m_mode ) {

    return ctxFail( t_ctx, "mode is not uart" );
  }
  vmotWarn( t_ctx );
  uartWrite( t_b, t_n );
  return true;
}

bool motsigXiaomi( const char * t_level, ctx_t * t_ctx ) {

  if ( M_XIAOMI != m_mode ) {

    return ctxFail( t_ctx, "mode is not xiaomi" );
  }
  if ( strcmp( t_level, "off" ) && strcmp( t_level, "eco" ) && strcmp( t_level, "mid" ) && strcmp( t_level, "boost" ) ) {

    return ctxFail( t_ctx, "level: off|eco|mid|boost" );
  }
  if ( !strcmp( t_level, "off" ) && strcmp( m_level, "off" ) ) {

    m_xgStop = 3;
  }
  if ( strcmp( t_level, "off" ) && !m_xgWoke ) {

    uint8_t wake = 0xFE;
    uartWrite( &wake, 1 );
    m_xgWoke = true;
    m_xgT    = nowMs();
  }
  strncpy( m_level, t_level, sizeof m_level - 1 );
  return true;
}

void motsigStop( void ) {

  if ( M_XIAOMI == m_mode && m_uart ) {

    xgCtrl( false );
    xgSetp( false );
    uart_wait_tx_done( MS_UART, pdMS_TO_TICKS( 50 ) );
  }
  detachAll();
  m_mode = M_OFF;
  strcpy( m_level, "off" );
  m_duty = 0;
}

bool motsigActive( void ) {

  switch ( m_mode ) {

  case M_PWM:    return m_duty > 0;
  case M_SERVO:  return true;
  case M_XIAOMI: return 0 != strcmp( m_level, "off" );
  default:       return false;
  }
}

void motsigPoll( void ) {

  uint32_t now = nowMs();
  if ( m_uart ) {

    uart_event_t ev;
    while ( xQueueReceive( m_uartQ, &ev, 0 ) ) {

      if ( UART_PARITY_ERR == ev.type || UART_FRAME_ERR == ev.type || UART_FIFO_OVF == ev.type || UART_BUFFER_FULL == ev.type ) {

        m_err++;
      }
    }
    uint8_t tmp[64];
    int     n;
    while ( ( n = uart_read_bytes( MS_UART, tmp, sizeof tmp, 0 ) ) > 0 ) {

      m_rx += n;
      for ( int k = 0; k < n; ++k ) {

        if ( m_bufN >= sizeof m_buf ) {

          flushRx();
        }
        m_buf[m_bufN++] = tmp[k];
      }
      m_lastByte = now;
    }
    if ( m_bufN && now - m_lastByte > 20 ) {

      flushRx();
    }
  }
  if ( M_XIAOMI == m_mode && m_uart ) {

    if ( m_xgStop > 0 && now - m_xgT >= 75 ) {

      xgCtrl( false );
      xgSetp( false );
      m_xgStop--;
      m_xgT = now;
    }
    else if ( strcmp( m_level, "off" ) ) {

      if ( 0 == m_xgPhase && now - m_xgT >= 50 ) {

        xgCtrl( true );
        m_xgPhase = 1;
        m_xgT     = now;
      }
      else if ( 1 == m_xgPhase && now - m_xgT >= 25 ) {

        xgSetp( true );
        m_xgPhase = 0;
      }
    }
  }
}

// J61 inputs as raw levels. RX (IO18) and TACHO (IO16) are inverted by the NPN stages:
// connector pin pulled up via V_MOT -> GPIO low; connector pin shorted to pin 1 (GND) -> GPIO high.
// A bridge from pin 2 (10k series) to pin 3/4 does not reach a valid low (see review), so there is no loopback.
void motsigLevels( cJSON * t_o ) {

  cJSON_AddNumberToObject( t_o, "rx_gpio", gpio_get_level( PIN_MOT_RX ) );
  cJSON_AddNumberToObject( t_o, "tacho_gpio", gpio_get_level( PIN_TACHO ) );
  cJSON_AddBoolToObject( t_o, "rx_pin_low", 1 == gpio_get_level( PIN_MOT_RX ) );
  cJSON_AddBoolToObject( t_o, "tacho_pin_low", 1 == gpio_get_level( PIN_TACHO ) );
  cJSON_AddNumberToObject( t_o, "tacho_edges", tachoTotal() );
}

// Output a fixed test signal on J61 pin 2 for a multimeter/scope check: 1 kHz, 50 %.
bool motsigTestSignal( bool t_force, ctx_t * t_ctx ) {

  if ( g.ina.valid && !g.usbOnly && !t_force ) {

    return ctxFail( t_ctx, "battery present: MOT also powers J20; repeat with force=true if no ESC is connected" );
  }
  if ( !g.ina.valid ) {

    ctxWarn( t_ctx, "INA237 not readable: cannot tell whether a battery is connected" );
  }
  if ( !motsigSetMode( "pwm", t_ctx->link, t_ctx ) ) {

    return false;
  }
  return motsigPwm( 1000, 50, t_ctx );
}

void motsigIdle( void ) {

  switch ( m_mode ) {

  case M_PWM:    m_duty = 0; dutyPct( 0 ); break;
  case M_SERVO:  m_us = 1000; dutyPct( m_us * m_hz / 1e4f ); break;
  case M_XIAOMI: motsigXiaomi( "off", NULL ); break;
  default:       break;
  }
}

void motsigFill( cJSON * t_o ) {

  cJSON_AddStringToObject( t_o, "mode", motsigMode() );
  cJSON_AddNumberToObject( t_o, "freq", m_freq );
  cJSON_AddNumberToObject( t_o, "duty", m_duty );
  cJSON_AddNumberToObject( t_o, "us", m_us );
  cJSON_AddNumberToObject( t_o, "hz", m_hz );
  cJSON_AddNumberToObject( t_o, "baud", m_baud );
  cJSON_AddStringToObject( t_o, "fmt", m_fmt );
  cJSON_AddStringToObject( t_o, "level", m_level );
  cJSON_AddNumberToObject( t_o, "rx", m_rx );
  cJSON_AddNumberToObject( t_o, "tx", m_tx );
  cJSON_AddNumberToObject( t_o, "err", m_err );
}
