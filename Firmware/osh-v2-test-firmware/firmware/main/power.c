#include "power.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "devices.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_attr.h"
#include "esp_rom_gpio.h"
#include "esp_timer.h"
#include "i2cbus.h"
#include "ina237.h"
#include "motsig.h"
#include "proto.h"
#include "soc/gpio_sig_map.h"
#include "soc/gpio_struct.h"
#include "tacho.h"
#include "vac.h"

#define BRUSH_TIMER   LEDC_TIMER_1
#define BRUSH_CHANNEL LEDC_CHANNEL_1

static const int     kPins[RAIL_COUNT] = { PIN_EN_3V3_EXT, PIN_EN_5V_EXT, PIN_MOT_EN, PIN_BRUSH_EN, PIN_STAT_LED };
static bool          m_on[RAIL_COUNT];
static const char *  m_statMode = "off";
static float         m_blinkHz  = 2;
static float         m_brushHz = 0, m_brushDuty = 0;
static volatile bool m_brushPwm = false;
static link_t        m_owner    = LINK_NONE;
static volatile bool m_ocp = true;
static bool          m_link = true;
static volatile bool m_fltIsr   = false;
static volatile uint32_t m_fltCount = 0;
static bool          m_flt      = false;
static volatile uint32_t m_loopTick = 0;   // set by powerPoll, checked by the watchdog timer
static esp_timer_handle_t m_wdTimer;
static volatile bool m_wdCut = false;      // watchdog cut the outputs; powerPoll does the bookkeeping
static uint32_t      m_lastDiag = 0;

// soft stop: signal idle, brush off, MOT_EN only after the motor has coasted down
static struct {
  bool     active;
  uint32_t t0;
  bool     sawRpm;
  char     why[48];
} m_soft;

static void IRAM_ATTR fltIsr( void * t_arg ) {

  (void)t_arg;
  m_fltCount = m_fltCount + 1;
  m_fltIsr   = true;
  if ( m_ocp ) {

    // hand BRUSH_EN back to plain GPIO (in case LEDC drives it), then MOT_EN and BRUSH_EN low
    esp_rom_gpio_connect_out_signal( PIN_BRUSH_EN, SIG_GPIO_OUT_IDX, false, false );
    GPIO.out1_w1tc.val = ( 1UL << ( PIN_MOT_EN - 32 ) ) | ( 1UL << ( PIN_BRUSH_EN - 32 ) );
  }
}

// If the main loop stalls for more than 1 s, nothing would switch MOT/BRUSH off any more: cut them here.
static void loopWatchdog( void * t_arg ) {

  (void)t_arg;
  // 3 s: longer than any legitimate blocking handler (SHT40 heater 1.1 s, I2C scan of a stuck bus ~2 s)
  if ( nowMs() - m_loopTick > 3000 && ( gpio_get_level( PIN_MOT_EN ) || gpio_get_level( PIN_BRUSH_EN ) ) ) {

    esp_rom_gpio_connect_out_signal( PIN_BRUSH_EN, SIG_GPIO_OUT_IDX, false, false );
    GPIO.out1_w1tc.val = ( 1UL << ( PIN_MOT_EN - 32 ) ) | ( 1UL << ( PIN_BRUSH_EN - 32 ) );
    m_wdCut = true;
  }
}

static void writePin( rail_t t_r, bool t_on ) {

  int level = t_on ? 1 : 0;
  if ( RAIL_STAT == t_r ) {

    level = t_on ? 0 : 1;  // active low
  }
  gpio_set_level( kPins[t_r], level );
}

void powerInit( void ) {

  for ( int r = 0; r < RAIL_COUNT; ++r ) {

    gpio_reset_pin( kPins[r] );
    gpio_set_pull_mode( kPins[r], GPIO_FLOATING );  // gpio_reset_pin enables the pull-up; EN pins have external pull-downs
    gpio_set_direction( kPins[r], GPIO_MODE_INPUT_OUTPUT );  // readable back
    writePin( (rail_t)r, false );
  }
  gpio_config_t fc = {
    .pin_bit_mask = 1ULL << PIN_PWR_FLT_N,
    .mode         = GPIO_MODE_INPUT,
    .intr_type    = GPIO_INTR_NEGEDGE,  // external 47k pull-up
  };
  gpio_config( &fc );
  gpio_install_isr_service( ESP_INTR_FLAG_IRAM );
  gpio_isr_handler_add( PIN_PWR_FLT_N, fltIsr, NULL );
  const esp_timer_create_args_t ta = { .callback = loopWatchdog, .name = "out_wd" };
  esp_timer_create( &ta, &m_wdTimer );
  esp_timer_start_periodic( m_wdTimer, 100 * 1000 );
}

bool powerIsOn( rail_t t_r ) { return m_on[t_r]; }

void powerClaim( link_t t_by ) {

  if ( LINK_USB == t_by || LINK_BLE == t_by || LINK_LOCAL == t_by ) {

    m_owner = t_by;
  }
}

bool powerSet( rail_t t_r, bool t_on, link_t t_by, ctx_t * t_ctx ) {

  if ( RAIL_BRUSH == t_r && m_brushPwm ) {

    powerBrushPwmOff();
  }
  if ( t_ctx ) {

    if ( RAIL_MOT == t_r && t_on ) {

      if ( !m_on[RAIL_3V3] && !m_on[RAIL_5V] ) {

        ctxWarn( t_ctx, "V_MOT source rail off (3V3_EXT/5V_EXT per JP60)" );
      }
      if ( g.usbOnly ) {

        ctxWarn( t_ctx, "no battery: J20 stays unpowered, V_MOT only" );
      }
    }
    if ( ( RAIL_MOT == t_r || RAIL_BRUSH == t_r ) && t_on ) {

      if ( !m_on[RAIL_3V3] || !inaPresent() ) {

        ctxWarn( t_ctx, "overcurrent alert not armed (INA237 not reachable)" );
      }
      if ( !m_ocp ) {

        ctxWarn( t_ctx, "safety ocp is off" );
      }
      if ( m_flt ) {

        ctxWarn( t_ctx, "PWR_FLT_N is already low: an INA237 alert would not give a new edge (software limit still active)" );
      }
    }
    if ( RAIL_MOT == t_r && !t_on && g.rpm > 50 ) {

      ctxWarn( t_ctx, "MOT off while tacho %d rpm", (int)g.rpm );
    }
    if ( RAIL_3V3 == t_r && !t_on ) {

      ctxWarn( t_ctx, "I2C pull-ups, INA237 access and NTC unpowered" );
    }
    if ( RAIL_5V == t_r && !t_on && m_on[RAIL_MOT] ) {

      ctxWarn( t_ctx, "V_MOT may lose its source (JP60 2-3)" );
    }
  }
  if ( RAIL_STAT == t_r ) {

    m_statMode = t_on ? "on" : "off";
  }
  m_on[t_r] = t_on;
  writePin( t_r, t_on );
  if ( t_on && ( RAIL_MOT == t_r || RAIL_BRUSH == t_r ) ) {

    powerClaim( t_by );
  }
  if ( RAIL_3V3 == t_r ) {

    i2cBusReset();
    if ( t_on ) {

      delayMs( 5 );
      inaConfigure();
      devicesReinit();
    }
  }
  return true;
}

void powerStat( const char * t_mode, float t_hz ) {

  if ( 0 == strcmp( t_mode, "blink" ) ) {

    m_statMode = "blink";
    if ( t_hz > 0 ) {

      m_blinkHz = t_hz;
    }
  }
  else {

    powerSet( RAIL_STAT, 0 == strcmp( t_mode, "on" ), LINK_NONE, NULL );
  }
}

const char * powerStatMode( void ) { return m_statMode; }

bool powerBrushPwm( float t_hz, float t_duty, link_t t_by, ctx_t * t_ctx ) {

  if ( t_hz < 5 || t_hz > 200 ) {

    return ctxFail( t_ctx, "hz must be 5..200" );
  }
  if ( t_duty < 0 ) t_duty = 0;
  if ( t_duty > 100 ) t_duty = 100;
  ledc_timer_config_t tc = {
    .speed_mode      = LEDC_LOW_SPEED_MODE,
    .duty_resolution = LEDC_TIMER_14_BIT,
    .timer_num       = BRUSH_TIMER,
    .freq_hz         = (uint32_t)t_hz,
    .clk_cfg         = LEDC_USE_XTAL_CLK,
  };
  if ( ESP_OK != ledc_timer_config( &tc ) ) {

    return ctxFail( t_ctx, "ledc timer" );
  }
  uint32_t duty = (uint32_t)( t_duty / 100.0f * 16383 );
  if ( !m_brushPwm ) {

    ledc_channel_config_t cc = {
      .gpio_num   = PIN_BRUSH_EN,
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .channel    = BRUSH_CHANNEL,
      .timer_sel  = BRUSH_TIMER,
      .duty       = duty,
    };
    if ( ESP_OK != ledc_channel_config( &cc ) ) {

      return ctxFail( t_ctx, "ledc channel" );
    }
    m_brushPwm = true;
  }
  else {

    ledc_set_duty( LEDC_LOW_SPEED_MODE, BRUSH_CHANNEL, duty );
    ledc_update_duty( LEDC_LOW_SPEED_MODE, BRUSH_CHANNEL );
  }
  m_brushHz          = t_hz;
  m_brushDuty        = t_duty;
  m_on[RAIL_BRUSH]   = t_duty > 0;
  ctxWarn( t_ctx, "slow P-FET turn-off: check Q24 temperature" );
  powerClaim( t_by );
  return true;
}

void powerBrushPwmOff( void ) {

  if ( !m_brushPwm ) {

    return;
  }
  ledc_stop( LEDC_LOW_SPEED_MODE, BRUSH_CHANNEL, 0 );
  gpio_reset_pin( PIN_BRUSH_EN );
  gpio_set_pull_mode( PIN_BRUSH_EN, GPIO_FLOATING );
  gpio_set_direction( PIN_BRUSH_EN, GPIO_MODE_INPUT_OUTPUT );
  gpio_set_level( PIN_BRUSH_EN, 0 );
  m_brushPwm       = false;
  m_brushHz        = 0;
  m_brushDuty      = 0;
  m_on[RAIL_BRUSH] = false;
}

float powerBrushHz( void ) { return m_brushPwm ? m_brushHz : 0; }
float powerBrushDuty( void ) { return m_brushPwm ? m_brushDuty : 0; }

void powerSoftStop( const char * t_why ) {

  if ( !m_on[RAIL_MOT] && !m_on[RAIL_BRUSH] && !motsigActive() ) {

    return;
  }
  motsigIdle();
  powerBrushPwmOff();
  powerSet( RAIL_BRUSH, false, LINK_NONE, NULL );
  if ( !m_on[RAIL_MOT] ) {

    motsigStop();
    return;
  }
  if ( !m_soft.active ) {

    m_soft.active = true;
    m_soft.t0     = nowMs();
    m_soft.sawRpm = g.rpm > 50;
  }
  strncpy( m_soft.why, t_why, sizeof m_soft.why - 1 );
}

bool powerSoftStopping( void ) { return m_soft.active; }

// A new explicit motor command from a client ends a pending soft stop (the client takes over again).
void powerCancelSoftStop( void ) { m_soft.active = false; }

bool powerCoasted( uint32_t t_since, bool t_sawRpm ) {

  uint32_t el = nowMs() - t_since;
  if ( el < 500 ) {

    return false;  // let the 250 ms tacho window refresh
  }
  if ( t_sawRpm ) {

    return g.rpm < 50 || el > 8000;
  }
  return el > 3000;  // no tacho seen: fixed coast time
}

static void softStopPoll( void ) {

  if ( !m_soft.active ) {

    return;
  }
  if ( g.rpm > 50 ) {

    m_soft.sawRpm = true;
  }
  if ( !m_on[RAIL_MOT] || powerCoasted( m_soft.t0, m_soft.sawRpm ) ) {

    motsigStop();
    powerSet( RAIL_MOT, false, LINK_NONE, NULL );
    m_soft.active = false;
    cJSON * e = cJSON_CreateObject();
    cJSON_AddStringToObject( e, "msg", m_soft.why );
    cJSON_AddStringToObject( e, "what", "soft stop done" );
    emitEvt( "safety", e );
  }
}

void powerSoftStopBlocking( const char * t_why ) {

  powerSoftStop( t_why );
  while ( m_soft.active ) {

    m_loopTick = nowMs();
    tachoPoll();
    softStopPoll();
    delayMs( 10 );
  }
}

void powerEstop( const char * t_reason ) {

  m_soft.active = false;
  vacStop();
  motsigStop();
  powerBrushPwmOff();
  powerSet( RAIL_MOT, false, LINK_NONE, NULL );
  powerSet( RAIL_BRUSH, false, LINK_NONE, NULL );
  m_owner   = LINK_NONE;
  cJSON * e = cJSON_CreateObject();
  cJSON_AddStringToObject( e, "msg", t_reason );
  emitEvt( "safety", e );
}

bool     powerFault( void ) { return m_flt; }
uint32_t powerFaultCount( void ) { return m_fltCount; }

bool powerSafety( const char * t_name ) {

  return 0 == strcmp( t_name, "ocp" ) ? m_ocp : m_link;
}

void powerSetSafety( const char * t_name, bool t_on ) {

  if ( 0 == strcmp( t_name, "ocp" ) ) {

    m_ocp = t_on;
  }
  else if ( 0 == strcmp( t_name, "link" ) ) {

    m_link = t_on;
  }
}

static void reportFault( bool t_wasMot, bool t_wasBrush ) {

  char src[96] = "";
  if ( m_on[RAIL_3V3] && inaPresent() ) {

    uint16_t d = inaReadDiag();
    if ( d & ( 1 << 6 ) ) strcat( src, "ina:overcurrent " );
    if ( d & ( 1 << 4 ) ) strcat( src, "ina:bus-overvoltage " );
    if ( d & ( 1 << 3 ) ) strcat( src, "ina:bus-undervoltage " );
    if ( d & ( 1 << 7 ) ) strcat( src, "ina:overtemp " );
  }
  if ( !src[0] ) {

    snprintf( src, sizeof src, "load switch (%s%s%s)", m_on[RAIL_3V3] ? "3V3_EXT " : "", m_on[RAIL_5V] ? "5V_EXT " : "",
              t_wasMot ? "V_MOT" : "" );
  }
  cJSON * e = cJSON_CreateObject();
  cJSON_AddBoolToObject( e, "down", true );
  cJSON_AddNumberToObject( e, "n", m_fltCount );
  cJSON_AddStringToObject( e, "source", src );
  cJSON_AddBoolToObject( e, "cut", m_ocp && ( t_wasMot || t_wasBrush ) );
  emitEvt( "flt", e );
}

void powerPoll( void ) {

  uint32_t now = nowMs();
  m_loopTick   = now;
  if ( m_wdCut ) {

    m_wdCut = false;
    powerEstop( "main loop stalled > 3 s: MOT/BRUSH cut" );
  }
  softStopPoll();
  // an INA alert that latches while PWR_FLT_N is already low gives no edge: read (and clear) DIAG periodically
  if ( m_flt && m_on[RAIL_3V3] && inaPresent() && now - m_lastDiag > 500 ) {

    m_lastDiag  = now;
    uint16_t d  = inaReadDiag();
    if ( d & ( ( 1 << 6 ) | ( 1 << 4 ) | ( 1 << 3 ) | ( 1 << 7 ) ) ) {

      cJSON * e = cJSON_CreateObject();
      cJSON_AddNumberToObject( e, "diag", d );
      cJSON_AddStringToObject( e, "source", d & ( 1 << 6 ) ? "ina:overcurrent (line already low)" : "ina alert (line already low)" );
      emitEvt( "flt", e );
    }
  }
  // software overcurrent limit: also works while PWR_FLT_N is already held low by a load switch
  if ( m_ocp && g.ina.valid && g.ina.i > inaOcpAmps() && ( m_on[RAIL_MOT] || m_on[RAIL_BRUSH] ) ) {

    char msg[64];
    snprintf( msg, sizeof msg, "overcurrent %.1f A > %.1f A (software)", g.ina.i, inaOcpAmps() );
    powerEstop( msg );
  }
  if ( 0 == strcmp( m_statMode, "blink" ) ) {

    bool lit = ( (uint32_t)( now * 2 * m_blinkHz / 1000.0f ) ) % 2 == 0;
    gpio_set_level( PIN_STAT_LED, lit ? 0 : 1 );
  }
  bool low = 0 == gpio_get_level( PIN_PWR_FLT_N );
  if ( m_fltIsr || ( low && !m_flt ) ) {

    m_fltIsr        = false;
    bool wasMot     = m_on[RAIL_MOT];
    bool wasBrush   = m_on[RAIL_BRUSH];
    if ( m_ocp ) {

      powerBrushPwmOff();  // pin may have been detached from LEDC by the ISR
    }
    if ( m_ocp && ( wasMot || wasBrush ) ) {

      m_soft.active = false;
      vacStop();
      motsigStop();
      powerBrushPwmOff();
      powerSet( RAIL_MOT, false, LINK_NONE, NULL );
      powerSet( RAIL_BRUSH, false, LINK_NONE, NULL );
    }
    reportFault( wasMot, wasBrush );
  }
  if ( m_flt != low ) {

    m_flt = low;
    if ( !low ) {

      cJSON * e = cJSON_CreateObject();
      cJSON_AddBoolToObject( e, "down", false );
      emitEvt( "flt", e );
    }
  }
  if ( m_link && ( LINK_USB == m_owner || LINK_BLE == m_owner ) ) {

    bool active = m_on[RAIL_MOT] || m_on[RAIL_BRUSH] || motsigActive();
    if ( active ) {

      bool gone = !linkConnected( m_owner ) || ( now - linkLastRx( m_owner ) ) > LINK_TIMEOUT_MS;
      if ( gone ) {

        char msg[64];
        snprintf( msg, sizeof msg, "link lost (%s): soft stop", linkName( m_owner ) );
        m_owner = LINK_NONE;
        vacStop();
        powerSoftStop( msg );
      }
    }
    else {

      m_owner = LINK_NONE;
    }
  }
}
