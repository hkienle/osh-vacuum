// hal_adc.c – The NTC divider on IO4 (ADC1 channel 3) and the ESP32-S3 internal temperature sensor.
// Millivolts are calibrated by the eFuse curve-fitting scheme when the chip carries one; conversion to °C is the core's.
#include "driver/temperature_sensor.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "hal/hal.h"
#include "port.h"

#define NTC_UNIT    ADC_UNIT_1
#define NTC_CHANNEL ADC_CHANNEL_3  // GPIO4
#define NTC_ATTEN   ADC_ATTEN_DB_12  // full scale about 3.1 V

enum { kUncalibratedFullScaleMv = 3100, kRawMax = 4095 };

static adc_oneshot_unit_handle_t   m_adc   = NULL;
static adc_cali_handle_t           m_cali  = NULL;
static temperature_sensor_handle_t m_tsens = NULL;

static void ntcStart( void ) {

  adc_oneshot_unit_init_cfg_t uc = { .unit_id = NTC_UNIT };
  if ( ESP_OK != adc_oneshot_new_unit( &uc, &m_adc ) ) {

    m_adc = NULL;
    return;
  }
  adc_oneshot_chan_cfg_t cc = { .atten = NTC_ATTEN, .bitwidth = ADC_BITWIDTH_DEFAULT };
  adc_oneshot_config_channel( m_adc, NTC_CHANNEL, &cc );
  adc_cali_curve_fitting_config_t cal = {
    .unit_id  = NTC_UNIT,
    .chan     = NTC_CHANNEL,
    .atten    = NTC_ATTEN,
    .bitwidth = ADC_BITWIDTH_DEFAULT,
  };
  if ( ESP_OK != adc_cali_create_scheme_curve_fitting( &cal, &m_cali ) ) {

    m_cali = NULL;
  }
}

// The safety limit for the chip is 95 °C (PLAN §3.8), so the 20..100 °C range of the sensor is the one that matters.
static void chipSensorStart( void ) {

  temperature_sensor_config_t tc = TEMPERATURE_SENSOR_CONFIG_DEFAULT( 20, 100 );
  if ( ESP_OK != temperature_sensor_install( &tc, &m_tsens ) || ESP_OK != temperature_sensor_enable( m_tsens ) ) {

    m_tsens = NULL;
  }
}

void portAdcInit( void ) {

  ntcStart();
  chipSensorStart();
}

bool halNtcMillivolts( uint32_t * t_mv ) {

  int raw = 0, mv = 0;
  if ( !m_adc || ESP_OK != adc_oneshot_read( m_adc, NTC_CHANNEL, &raw ) ) {

    return false;
  }
  if ( m_cali && ESP_OK == adc_cali_raw_to_voltage( m_cali, raw, &mv ) ) {

    *t_mv = (uint32_t)( mv < 0 ? 0 : mv );
  }
  else {

    *t_mv = (uint32_t)raw * kUncalibratedFullScaleMv / kRawMax;
  }
  return true;
}

bool halChipTempC( float * t_c ) { return m_tsens && ESP_OK == temperature_sensor_get_celsius( m_tsens, t_c ); }
