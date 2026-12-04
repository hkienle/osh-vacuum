#include "vac.h"

#include <stdlib.h>
#include <string.h>

#include "buttons.h"
#include "leds.h"
#include "motsig.h"
#include "power.h"
#include "proto.h"
#include "sensors.h"
#include "settings.h"

typedef enum { P_IDLE, P_ARMING, P_RUN, P_STOPPING } phase_t;

static struct {
  bool  toggle;
  char  out[8];
  float stages[8];
  char  xstages[8][6];
  int   n;
  bool  brush;
  float uv;  // 0 = off
  float ot;
  bool  ws;
} c = { true, "pwm", { 30, 60, 100 }, { "eco", "mid", "boost" }, 3, true, 0, 80, true };

static bool     m_on    = false;
static phase_t  m_phase = P_IDLE;
static int      m_stage = 0;
static uint32_t m_t0, m_lastLed;
static bool     m_sawRpm;

static void evt( const char * t_what, const char * t_why ) {

  cJSON * e = cJSON_CreateObject();
  cJSON_AddStringToObject( e, "what", t_what );
  cJSON_AddNumberToObject( e, "stage", m_stage );
  if ( t_why ) {

    cJSON_AddStringToObject( e, "why", t_why );
  }
  emitEvt( "vac", e );
}

static void idleSignal( void ) {

  if ( !strcmp( c.out, "pwm" ) ) motsigPwm( -1, 0, NULL );
  else if ( !strcmp( c.out, "servo" ) ) motsigServo( 1000, -1, NULL );
  else motsigXiaomi( "off", NULL );
}

static void stageSignal( void ) {

  if ( !strcmp( c.out, "pwm" ) ) motsigPwm( -1, c.stages[m_stage], NULL );
  else if ( !strcmp( c.out, "servo" ) ) motsigServo( c.stages[m_stage], -1, NULL );
  else motsigXiaomi( c.xstages[m_stage], NULL );
}

static void showLeds( void ) {

  if ( !c.ws ) {

    return;
  }
  if ( !powerIsOn( RAIL_5V ) ) {

    powerSet( RAIL_5V, true, LINK_LOCAL, NULL );
  }
  bool run = P_RUN == m_phase || P_ARMING == m_phase;
  ledsShowLevel( run ? m_stage + 1 : 0, c.n, sensorsSoc() );
}

static void startRun( void ) {

  if ( !powerIsOn( RAIL_3V3 ) ) {

    powerSet( RAIL_3V3, true, LINK_LOCAL, NULL );
  }
  if ( strcmp( motsigMode(), c.out ) ) {

    motsigSetMode( c.out, LINK_LOCAL, NULL );
  }
  powerSet( RAIL_MOT, true, LINK_LOCAL, NULL );
  idleSignal();
  m_phase = P_ARMING;
  m_t0    = nowMs();
  evt( "start", NULL );
  showLeds();
}

static void beginStop( const char * t_why ) {

  if ( P_IDLE == m_phase ) {

    return;
  }
  idleSignal();
  if ( c.brush ) {

    powerSet( RAIL_BRUSH, false, LINK_LOCAL, NULL );
  }
  m_phase  = P_STOPPING;
  m_t0     = nowMs();
  m_sawRpm = g.rpm > 50;
  evt( "stop", t_why );
  showLeds();
}

static const char * applyCfg( const cJSON * t_j ) {

  if ( jIsStr( t_j, "trig" ) ) {

    c.toggle = !strcmp( jStr( t_j, "trig", "" ), "toggle" );
  }
  if ( jIsStr( t_j, "out" ) ) {

    const char * o = jStr( t_j, "out", "" );
    if ( strcmp( o, "pwm" ) && strcmp( o, "servo" ) && strcmp( o, "xiaomi" ) ) {

      return "out: pwm|servo|xiaomi";
    }
    strcpy( c.out, o );
  }
  const cJSON * st = cJSON_GetObjectItem( t_j, "stages" );
  if ( cJSON_IsArray( st ) ) {

    int n = cJSON_GetArraySize( st );
    if ( n < 1 || n > 8 ) {

      return "1..8 stages";
    }
    c.n = 0;
    const cJSON * v;
    cJSON_ArrayForEach( v, st ) {

      if ( cJSON_IsString( v ) ) {

        strncpy( c.xstages[c.n], v->valuestring, 5 );
        c.xstages[c.n][5] = 0;
      }
      else {

        c.stages[c.n] = (float)v->valuedouble;
      }
      c.n++;
    }
  }
  if ( jIsBool( t_j, "brush" ) ) c.brush = jBool( t_j, "brush", true );
  if ( jIsNum( t_j, "uv" ) ) c.uv = (float)jNum( t_j, "uv", 0 );
  if ( jIsNum( t_j, "ot" ) ) c.ot = (float)jNum( t_j, "ot", 80 );
  if ( jIsBool( t_j, "ws" ) ) c.ws = jBool( t_j, "ws", true );
  return NULL;
}

void vacCfgOut( cJSON * t_o ) {

  cJSON_AddStringToObject( t_o, "trig", c.toggle ? "toggle" : "hold" );
  cJSON_AddStringToObject( t_o, "out", c.out );
  cJSON * a = cJSON_AddArrayToObject( t_o, "stages" );
  for ( int k = 0; k < c.n; ++k ) {

    cJSON_AddItemToArray( a, !strcmp( c.out, "xiaomi" ) ? cJSON_CreateString( c.xstages[k] ) : cJSON_CreateNumber( c.stages[k] ) );
  }
  cJSON_AddBoolToObject( t_o, "brush", c.brush );
  cJSON_AddNumberToObject( t_o, "uv", c.uv );
  cJSON_AddNumberToObject( t_o, "ot", c.ot );
  cJSON_AddBoolToObject( t_o, "ws", c.ws );
}

void vacInit( void ) {

  char buf[400];
  if ( settingsGetStr( "vac", buf, sizeof buf ) ) {

    cJSON * j = cJSON_Parse( buf );
    if ( j ) {

      applyCfg( j );
    }
    cJSON_Delete( j );
  }
}

bool vacConfigure( const cJSON * t_j, ctx_t * t_ctx ) {

  if ( m_on ) {

    return ctxFail( t_ctx, "switch vac off first" );
  }
  const char * e = applyCfg( t_j );
  if ( e ) {

    return ctxFail( t_ctx, "%s", e );
  }
  cJSON * o = cJSON_CreateObject();
  vacCfgOut( o );
  char * s = cJSON_PrintUnformatted( o );
  if ( s ) {

    settingsSetStr( "vac", s );
    free( s );
  }
  cJSON_AddItemToObject( t_ctx->data, "cfg", o );
  return true;
}

bool vacEnable( bool t_on, ctx_t * t_ctx ) {

  if ( t_on == m_on ) {

    return true;
  }
  if ( !t_on ) {

    m_on    = false;
    m_phase = P_IDLE;
    powerSoftStop( "vac off" );  // motor coasts down before MOT_EN drops
    evt( "disabled", NULL );
    return true;
  }
  m_on    = true;
  m_stage = 0;
  m_phase = P_IDLE;
  buttonsPressed( BTN_TRIG );
  buttonsPressed( BTN_PLUS );
  buttonsPressed( BTN_MINUS );
  buttonsReleased( BTN_TRIG );
  if ( !powerIsOn( RAIL_3V3 ) ) {

    powerSet( RAIL_3V3, true, LINK_LOCAL, NULL );
  }
  if ( strcmp( c.out, "pwm" ) ) {

    ctxWarn( t_ctx, "ESC on J20 gets battery when TRIG starts the motor" );
  }
  evt( "enabled", NULL );
  showLeds();
  return true;
}

// Called by power on estop / fault: outputs are handled there, only forget the flow state.
void vacStop( void ) {

  if ( !m_on ) {

    return;
  }
  m_on    = false;
  m_phase = P_IDLE;
  evt( "disabled", "safety" );
}

void vacPoll( void ) {

  if ( !m_on ) {

    return;
  }
  uint32_t now     = nowMs();
  bool     press   = buttonsPressed( BTN_TRIG );
  bool     release = buttonsReleased( BTN_TRIG );
  bool     running = P_ARMING == m_phase || P_RUN == m_phase;
  if ( c.toggle ) {

    if ( press ) {

      running ? beginStop( "trig" ) : startRun();
    }
  }
  else {

    if ( press && !running ) startRun();
    if ( release && running ) beginStop( "trig released" );
  }
  if ( buttonsPressed( BTN_PLUS ) && m_stage < c.n - 1 ) {

    m_stage++;
    if ( P_RUN == m_phase ) stageSignal();
    evt( "stage", NULL );
    showLeds();
  }
  if ( buttonsPressed( BTN_MINUS ) && m_stage > 0 ) {

    m_stage--;
    if ( P_RUN == m_phase ) stageSignal();
    evt( "stage", NULL );
    showLeds();
  }
  if ( P_ARMING == m_phase ) {

    uint32_t arm = !strcmp( c.out, "servo" ) ? 1500 : 300;
    if ( now - m_t0 >= arm ) {

      stageSignal();
      if ( c.brush ) {

        powerSet( RAIL_BRUSH, true, LINK_LOCAL, NULL );
      }
      m_phase = P_RUN;
    }
  }
  else if ( P_STOPPING == m_phase ) {

    // switch the motor path off only once the motor stands (fixed 3 s coast if there is no tacho)
    if ( g.rpm > 50 ) {

      m_sawRpm = true;
    }
    if ( powerCoasted( m_t0, m_sawRpm ) ) {

      powerSet( RAIL_MOT, false, LINK_LOCAL, NULL );
      m_phase = P_IDLE;
      showLeds();
    }
  }
  if ( P_RUN == m_phase || P_ARMING == m_phase ) {

    if ( !powerIsOn( RAIL_MOT ) ) {

      m_phase = P_IDLE;
      evt( "stop", "safety cut" );
      showLeds();
    }
    else if ( c.uv > 0 && g.ina.valid && !g.usbOnly && g.ina.v < c.uv ) {

      beginStop( "undervoltage" );
    }
    else if ( !isnan( g.ntcC ) && g.ntcC > c.ot ) {

      beginStop( "overtemperature" );
    }
  }
  if ( c.ws && now - m_lastLed > 2000 ) {

    m_lastLed = now;
    showLeds();
  }
}

void vacFill( cJSON * t_o ) {

  static const char * names[] = { "idle", "arming", "run", "stopping" };
  cJSON_AddBoolToObject( t_o, "on", m_on );
  cJSON_AddBoolToObject( t_o, "run", P_RUN == m_phase || P_ARMING == m_phase );
  cJSON_AddStringToObject( t_o, "phase", names[m_phase] );
  cJSON_AddNumberToObject( t_o, "stage", m_stage );
  cJSON_AddNumberToObject( t_o, "stages", c.n );
}
