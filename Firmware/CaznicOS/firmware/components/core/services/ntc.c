// ntc.c – NTC conversion: R = R_pullup · U / (U_ref − U), T = 1 / (1/T25 + ln(R/R25)/β). The divider is fed from
// 3V3_EXT, so the probe reads "off" while that rail is down. Same thresholds as the V2 test firmware.
#include "services/ntc.h"

#include <math.h>

#include "hal/hal.h"
#include "services/rails.h"

static const float kPullupOhm = 10000.0f;
static const float kRefMv     = 3300.0f;
static const float kT25K      = 298.15f;

static float        m_r25;
static float        m_beta;
static float        m_tempC;
static ntc_status_t m_status;
static uint32_t     m_sampleMs;
static bool         m_sampled;
static uint32_t     m_nextNtcMs;
static uint32_t     m_nextChipMs;
static float        m_chipC;
static bool         m_chipOk;

static bool due( uint32_t t_now, uint32_t t_at ) { return (int32_t)( t_now - t_at ) >= 0; }

void ntcInit( void ) {

  m_r25        = 10000.0f;
  m_beta       = 3950.0f;
  m_tempC      = NAN;
  m_status     = NTC_OFF;
  m_sampled    = false;
  m_nextNtcMs  = 0;
  m_nextChipMs = 0;
  m_chipOk     = false;
}

void ntcSetModel( float t_r25Ohm, float t_beta ) {

  if ( t_r25Ohm > 0 && t_beta > 0 ) {

    m_r25  = t_r25Ohm;
    m_beta = t_beta;
  }
}

static void sampleNtc( uint32_t t_now ) {

  uint32_t     mv     = 0;
  ntc_status_t status = NTC_OFF;
  float        c      = NAN;
  if ( railsOn( RAIL_3V3_EXT ) && halNtcMillivolts( &mv ) ) {

    status = mv > kNtcOpenMv ? NTC_OPEN : mv < kNtcShortMv ? NTC_SHORT : NTC_OK;
  }
  if ( NTC_OK == status ) {

    float ohm = kPullupOhm * (float)mv / ( kRefMv - (float)mv );
    c         = 1.0f / ( 1.0f / kT25K + logf( ohm / m_r25 ) / m_beta ) - 273.15f;
  }
  halCriticalEnter();
  m_status   = status;
  m_tempC    = c;
  m_sampleMs = t_now;
  m_sampled  = true;
  halCriticalExit();
}

void ntcStep( void ) {

  uint32_t now = halNowMs();
  if ( due( now, m_nextNtcMs ) ) {

    m_nextNtcMs = now + kNtcPeriodMs;
    sampleNtc( now );
  }
  if ( due( now, m_nextChipMs ) ) {

    float c;
    m_nextChipMs = now + kChipPeriodMs;
    if ( halChipTempC( &c ) ) {

      m_chipC  = c;
      m_chipOk = true;
    }
  }
}

bool ntcTempC( float * t_c ) {

  halCriticalEnter();
  bool  ok = m_sampled && NTC_OK == m_status && halNowMs() - m_sampleMs <= kNtcStaleMs;
  float c  = m_tempC;
  halCriticalExit();
  *t_c = ok ? c : NAN;
  return ok;
}

ntc_status_t ntcStatus( void ) { return m_status; }

const char * ntcStatusName( ntc_status_t t_status ) {

  static const char * const kNames[] = { "ok", "open", "short", "off" };
  return t_status <= NTC_OFF ? kNames[t_status] : "off";
}

bool ntcChipC( float * t_c ) {

  *t_c = m_chipOk ? m_chipC : NAN;
  return m_chipOk;
}
