#include "ina237.h"

#include <stdlib.h>

#include "board.h"
#include "i2cbus.h"

#define R_CONFIG 0x00
#define R_ADC    0x01
#define R_CAL    0x02
#define R_VSHUNT 0x04
#define R_VBUS   0x05
#define R_TEMP   0x06
#define R_DIAG   0x0B
#define R_SOVL   0x0C
#define R_MFR    0x3E

static int   m_range   = 1;  // ADCRANGE 1: +-40.96 mV, 1.25 uV/LSB -> 1.25 mA/LSB at 1 mOhm
static int   m_avg     = 16;
static int   m_ct      = 1052;
static float m_ocp     = 20.0f;
static bool  m_present = false;

static const int kCt[]  = { 50, 84, 150, 280, 540, 1052, 2074, 4120 };
static const int kAvg[] = { 1, 4, 16, 64, 128, 256, 512, 1024 };

bool inaWriteReg( uint8_t t_reg, uint16_t t_v ) {

  uint8_t b[3] = { t_reg, (uint8_t)( t_v >> 8 ), (uint8_t)t_v };
  return i2cWrite( INA237_ADDR, b, 3, -1 );
}

bool inaReadReg( uint8_t t_reg, uint16_t * t_v ) {

  uint8_t b[2];
  if ( !i2cReadReg( INA237_ADDR, t_reg, b, 2, -1 ) ) {

    return false;
  }
  *t_v = (uint16_t)( ( b[0] << 8 ) | b[1] );
  return true;
}

static int code( const int * t_tab, int t_n, int t_val ) {

  int best = 0;
  for ( int k = 0; k < t_n; ++k ) {

    if ( abs( t_tab[k] - t_val ) < abs( t_tab[best] - t_val ) ) {

      best = k;
    }
  }
  return best;
}

static float shuntLsb( void ) { return m_range ? 1.25e-6f : 5e-6f; }

bool inaConfigure( void ) {

  uint16_t mfr = 0;
  m_present = inaReadReg( R_MFR, &mfr ) && 0x5449 == mfr;
  if ( !m_present ) {

    return false;
  }
  inaWriteReg( R_CONFIG, 0x8000 );  // RST: all registers (incl. BUVL/BOVL limits) to defaults
  delayMs( 2 );
  inaWriteReg( R_CONFIG, (uint16_t)( m_range ? ( 1 << 4 ) : 0 ) );
  int ct = code( kCt, 8, m_ct ), av = code( kAvg, 8, m_avg );
  inaWriteReg( R_ADC, (uint16_t)( ( 0xF << 12 ) | ( ct << 9 ) | ( ct << 6 ) | ( ct << 3 ) | av ) );
  // CURRENT_LSB 1.25 mA: SHUNT_CAL = 819.2e6 * 1.25e-3 * 0.001 = 1024 (x4 with ADCRANGE=1)
  inaWriteReg( R_CAL, (uint16_t)( 1024 * ( m_range ? 4 : 1 ) ) );
  inaWriteReg( R_DIAG, 0x8000 );  // ALATCH: alert stays until DIAG_ALRT is read (power.c reports and clears it)
  inaSetOcp( m_ocp );
  return true;
}

bool inaPresent( void ) { return m_present; }

bool inaRead( ina_reading_t * t_r ) {

  t_r->valid = false;
  if ( !m_present ) {

    return false;
  }
  uint16_t vs, vb, t;
  if ( !inaReadReg( R_VSHUNT, &vs ) || !inaReadReg( R_VBUS, &vb ) || !inaReadReg( R_TEMP, &t ) ) {

    m_present = false;
    return false;
  }
  t_r->i     = (int16_t)vs * shuntLsb() / SHUNT_OHM;
  t_r->v     = vb * 3.125e-3f;
  t_r->p     = t_r->v * t_r->i;
  t_r->dieT  = ( (int16_t)t >> 4 ) * 0.125f;
  t_r->valid = true;
  return true;
}

bool inaSetOcp( float t_amps ) {

  m_ocp = t_amps;
  if ( !m_present ) {

    return false;
  }
  int32_t raw = t_amps > 0 ? (int32_t)( t_amps * SHUNT_OHM / shuntLsb() ) : 0x7FFF;
  if ( raw > 0x7FFF ) {

    raw = 0x7FFF;
  }
  return inaWriteReg( R_SOVL, (uint16_t)raw );
}

float inaOcpAmps( void ) { return m_ocp; }

bool inaSetAdc( int t_adcrange, int t_avg, int t_ctUs ) {

  if ( t_adcrange >= 0 ) {

    m_range = t_adcrange ? 1 : 0;
  }
  if ( t_avg > 0 ) {

    m_avg = t_avg;
  }
  if ( t_ctUs > 0 ) {

    m_ct = t_ctUs;
  }
  return inaConfigure();
}

int inaAdcRange( void ) { return m_range; }

uint16_t inaReadDiag( void ) {

  uint16_t d = 0;
  inaReadReg( R_DIAG, &d );
  return d;
}
