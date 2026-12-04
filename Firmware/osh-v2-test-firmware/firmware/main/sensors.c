#include "sensors.h"

#include <string.h>

#include "board.h"
#include "driver/temperature_sensor.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "ina237.h"
#include "nvs.h"
#include "power.h"
#include "settings.h"

static int   m_cells = 6;
static float m_b = 3950, m_r25 = 10000;
static uint32_t m_lastIna = 0, m_lastNtc = 0, m_lastChip = 0;
static bool  m_first = true;
static adc_oneshot_unit_handle_t m_adc;
static adc_cali_handle_t         m_cali = NULL;
static temperature_sensor_handle_t m_tsens = NULL;

// Li-ion open-circuit voltage per cell -> state of charge (rough)
static const float kOcv[][2] = { { 3.0f, 0 },  { 3.3f, 5 },  { 3.5f, 12 }, { 3.6f, 22 }, { 3.7f, 40 },
                                 { 3.8f, 58 }, { 3.9f, 72 }, { 4.0f, 84 }, { 4.1f, 94 }, { 4.2f, 100 } };

// ---------------------------------------------------------------- settings (NVS)
static nvs_handle_t nvsOpen( bool t_rw ) {

  nvs_handle_t h = 0;
  if ( ESP_OK != nvs_open( "osh", t_rw ? NVS_READWRITE : NVS_READONLY, &h ) ) {

    return 0;
  }
  return h;
}

int32_t settingsGetI32( const char * t_key, int32_t t_def ) {

  nvs_handle_t h = nvsOpen( false );
  int32_t      v = t_def;
  if ( h ) {

    nvs_get_i32( h, t_key, &v );
    nvs_close( h );
  }
  return v;
}

void settingsSetI32( const char * t_key, int32_t t_v ) {

  nvs_handle_t h = nvsOpen( true );
  if ( h ) {

    nvs_set_i32( h, t_key, t_v );
    nvs_commit( h );
    nvs_close( h );
  }
}

float settingsGetF( const char * t_key, float t_def ) {

  int32_t raw;
  memcpy( &raw, &t_def, 4 );
  raw = settingsGetI32( t_key, raw );
  float v;
  memcpy( &v, &raw, 4 );
  return v;
}

void settingsSetF( const char * t_key, float t_v ) {

  int32_t raw;
  memcpy( &raw, &t_v, 4 );
  settingsSetI32( t_key, raw );
}

size_t settingsGetStr( const char * t_key, char * t_buf, size_t t_max ) {

  nvs_handle_t h = nvsOpen( false );
  size_t       n = t_max;
  if ( !h || ESP_OK != nvs_get_str( h, t_key, t_buf, &n ) ) {

    n = 0;
  }
  if ( h ) {

    nvs_close( h );
  }
  return n;
}

void settingsSetStr( const char * t_key, const char * t_v ) {

  nvs_handle_t h = nvsOpen( true );
  if ( h ) {

    nvs_set_str( h, t_key, t_v );
    nvs_commit( h );
    nvs_close( h );
  }
}

// ---------------------------------------------------------------- sensors
void sensorsInit( void ) {

  m_cells = settingsGetI32( "cells", 6 );
  m_b     = settingsGetF( "ntc_b", 3950 );
  m_r25   = settingsGetF( "ntc_r25", 10000 );

  adc_oneshot_unit_init_cfg_t uc = { .unit_id = ADC_UNIT_1 };
  ESP_ERROR_CHECK( adc_oneshot_new_unit( &uc, &m_adc ) );
  adc_oneshot_chan_cfg_t cc = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
  ESP_ERROR_CHECK( adc_oneshot_config_channel( m_adc, ADC_CHANNEL_3, &cc ) );  // GPIO4
  adc_cali_curve_fitting_config_t cal = { .unit_id = ADC_UNIT_1, .chan = ADC_CHANNEL_3,
                                          .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
  if ( ESP_OK != adc_cali_create_scheme_curve_fitting( &cal, &m_cali ) ) {

    m_cali = NULL;
  }
  temperature_sensor_config_t tc = TEMPERATURE_SENSOR_CONFIG_DEFAULT( -10, 80 );
  if ( ESP_OK == temperature_sensor_install( &tc, &m_tsens ) ) {

    temperature_sensor_enable( m_tsens );
  }
}

void sensorsSetCells( int t_n ) {

  m_cells = t_n < 3 ? 3 : t_n > 7 ? 7 : t_n;
  settingsSetI32( "cells", m_cells );
}

int   sensorsCells( void ) { return m_cells; }
float sensorsCellV( void ) { return g.ina.valid ? g.ina.v / m_cells : NAN; }

int sensorsSoc( void ) {

  float c = sensorsCellV();
  if ( isnan( c ) || g.usbOnly ) {

    return -1;
  }
  if ( c <= kOcv[0][0] ) {

    return 0;
  }
  for ( int k = 1; k < 10; ++k ) {

    if ( c <= kOcv[k][0] ) {

      float f = ( c - kOcv[k - 1][0] ) / ( kOcv[k][0] - kOcv[k - 1][0] );
      return (int)( kOcv[k - 1][1] + f * ( kOcv[k][1] - kOcv[k - 1][1] ) );
    }
  }
  return 100;
}

void sensorsSetNtc( float t_b, float t_r25 ) {

  if ( t_b > 0 ) {

    m_b = t_b;
  }
  if ( t_r25 > 0 ) {

    m_r25 = t_r25;
  }
  settingsSetF( "ntc_b", m_b );
  settingsSetF( "ntc_r25", m_r25 );
}

float sensorsNtcB( void ) { return m_b; }
float sensorsNtcR25( void ) { return m_r25; }

void sensorsResetAcc( void ) {

  g.ah = g.wh = 0;
  g.vmin = g.vmax = g.ina.valid ? g.ina.v : 0;
  g.imax = 0;
}

static int readMv( void ) {

  int raw = 0, mv = 0;
  if ( ESP_OK != adc_oneshot_read( m_adc, ADC_CHANNEL_3, &raw ) ) {

    return -1;
  }
  if ( m_cali && ESP_OK == adc_cali_raw_to_voltage( m_cali, raw, &mv ) ) {

    return mv;
  }
  return raw * 3100 / 4095;
}

void sensorsPoll( void ) {

  uint32_t now = nowMs();
  if ( now - m_lastIna >= 20 ) {

    uint32_t dt = now - m_lastIna;
    m_lastIna   = now;
    if ( powerIsOn( RAIL_3V3 ) ) {

      if ( !inaPresent() ) {

        static uint32_t lastTry = 0;
        if ( now - lastTry > 1000 ) {

          lastTry = now;
          inaConfigure();
        }
      }
      inaRead( &g.ina );
    }
    else {

      g.ina.valid = false;
    }
    if ( g.ina.valid ) {

      g.usbOnly = g.ina.v < 2.0f;
      if ( m_first ) {

        sensorsResetAcc();
        m_first = false;
      }
      float h = dt / 3600000.0f;
      g.ah += g.ina.i * h;
      g.wh += g.ina.p * h;
      if ( g.ina.v < g.vmin ) g.vmin = g.ina.v;
      if ( g.ina.v > g.vmax ) g.vmax = g.ina.v;
      if ( g.ina.i > g.imax ) g.imax = g.ina.i;
    }
  }
  if ( now - m_lastNtc >= 100 ) {

    m_lastNtc = now;
    if ( !powerIsOn( RAIL_3V3 ) ) {

      g.ntcSt = "off";
      g.ntcC = g.ntcR = NAN;
    }
    else {

      int sum = 0, n = 0;
      for ( int k = 0; k < 8; ++k ) {

        int mv = readMv();
        if ( mv >= 0 ) {

          sum += mv;
          n++;
        }
      }
      float u    = n ? sum / (float)n / 1000.0f : 0;
      const float vref = 3.3f;  // 3V3_EXT; the ADC saturates at ~3.1 V (12 dB), so "open" is anything above 3.0 V
      if ( u > 3.0f ) {

        g.ntcSt = "open";
        g.ntcC = g.ntcR = NAN;
      }
      else if ( u < 0.05f ) {

        g.ntcSt = "short";
        g.ntcC = g.ntcR = NAN;
      }
      else {

        float r = NTC_PULLUP_OHM * u / ( vref - u );
        g.ntcR  = r;
        g.ntcC  = 1.0f / ( 1.0f / 298.15f + logf( r / m_r25 ) / m_b ) - 273.15f;
        g.ntcSt = "ok";
      }
    }
  }
  if ( now - m_lastChip >= 1000 ) {

    m_lastChip = now;
    float c;
    if ( m_tsens && ESP_OK == temperature_sensor_get_celsius( m_tsens, &c ) ) {

      g.chipC = c;
    }
  }
}
