// ntc.h – Board temperatures: the external NTC probe on J53 (10 kΩ pull-up to 3V3_EXT at IO4, open / short
// detection, beta model) and the ESP32's internal sensor. Sampled by the io task, read by nodes and safety.
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
  kNtcPeriodMs  = 100,   // NTC sampling period (10 Hz)
  kChipPeriodMs = 1000,  // chip sensor period
  kNtcStaleMs   = 300,   // older samples are invalid
  kNtcOpenMv    = 3000,  // above: nothing connected (the ADC saturates near 3.1 V)
  kNtcShortMv   = 50,    // below: shorted probe
};

typedef enum { NTC_OK = 0, NTC_OPEN, NTC_SHORT, NTC_OFF } ntc_status_t;

// Default model (10 kΩ at 25 °C, beta 3950), no samples.
void ntcInit( void );

// io task, every slot: samples the probe and the chip sensor when due.
void ntcStep( void );

// Probe model set by the `ntc` node: resistance at 25 °C in Ω and beta in K.
void ntcSetModel( float t_r25Ohm, float t_beta );

// Probe temperature in °C; false when open, shorted, unpowered or stale.
bool         ntcTempC( float * t_c );
ntc_status_t ntcStatus( void );
const char * ntcStatusName( ntc_status_t t_status );  // "ok" | "open" | "short" | "off"

// ESP32 internal temperature in °C; false before the first sample.
bool ntcChipC( float * t_c );
