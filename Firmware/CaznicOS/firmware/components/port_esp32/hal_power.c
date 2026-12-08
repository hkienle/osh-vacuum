// hal_power.c – Rails, power outputs and the fault line PWR_FLT_N (PLAN §3.8 a).
// The fault ISR lives in IRAM and cuts MOT_EN and BRUSH_EN with one register write, even while flash is busy.
#include "board.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "hal/hal.h"
#include "port.h"
#include "soc/gpio_struct.h"

// MOT_EN (IO42), BRUSH_EN (IO45) and PWR_FLT_N (IO39) sit in the second GPIO bank (pins 32..53).
#define KILL_MASK  ( ( 1UL << ( PIN_MOT_EN - 32 ) ) | ( 1UL << ( PIN_BRUSH_EN - 32 ) ) )
#define FAULT_MASK ( 1UL << ( PIN_PWR_FLT_N - 32 ) )

static const int kRailPins[RAIL_COUNT] = { PIN_EN_3V3_EXT, PIN_EN_5V_EXT };

static volatile hal_fault_fn m_faultHandler = NULL;

// Output driven low, input buffer on so the level reads back. No internal pull resistor at any point (gpio_reset_pin
// would enable the pull-up for a moment); the external pull-downs keep the enables low until this runs.
static void outputLow( int t_pin ) {

  gpio_set_level( t_pin, 0 );  // output register first, so enabling the driver cannot glitch high
  gpio_config_t out = {
    .pin_bit_mask = 1ULL << t_pin,
    .mode         = GPIO_MODE_INPUT_OUTPUT,
    .pull_up_en   = GPIO_PULLUP_DISABLE,
    .pull_down_en = GPIO_PULLDOWN_DISABLE,
    .intr_type    = GPIO_INTR_DISABLE,
  };
  ESP_ERROR_CHECK( gpio_config( &out ) );
}

static void IRAM_ATTR faultIsr( void * t_arg ) {

  (void)t_arg;
  bool low = 0 == ( GPIO.in1.data & FAULT_MASK );  // one register read before the cut: the level that interrupted
  halOutputsKill();
  hal_fault_fn handler = m_faultHandler;
  if ( handler ) {

    handler( low );  // placed in IRAM by linker.lf
  }
}

void portPowerInit( void ) {

  outputLow( PIN_MOT_EN );
  outputLow( PIN_BRUSH_EN );  // only now: IO45 was sampled as a strapping pin at reset
  outputLow( PIN_EN_3V3_EXT );
  outputLow( PIN_EN_5V_EXT );
  gpio_config_t fault = {
    .pin_bit_mask = 1ULL << PIN_PWR_FLT_N,
    .mode         = GPIO_MODE_INPUT,
    .intr_type    = GPIO_INTR_NEGEDGE,  // external 47k pull-up
  };
  ESP_ERROR_CHECK( gpio_config( &fault ) );
  ESP_ERROR_CHECK( gpio_install_isr_service( ESP_INTR_FLAG_IRAM ) );
  ESP_ERROR_CHECK( gpio_isr_handler_add( PIN_PWR_FLT_N, faultIsr, NULL ) );
}

// ---------------------------------------------------------------- rails and outputs

void halRailSet( hal_rail_t t_rail, bool t_on ) {

  if ( t_rail < RAIL_COUNT ) {

    gpio_set_level( kRailPins[t_rail], t_on ? 1 : 0 );
  }
}

bool halRailGet( hal_rail_t t_rail ) { return t_rail < RAIL_COUNT && 1 == gpio_get_level( kRailPins[t_rail] ); }

void halMotorEnable( bool t_on ) { gpio_set_level( PIN_MOT_EN, t_on ? 1 : 0 ); }

void halBrushEnable( bool t_on ) { gpio_set_level( PIN_BRUSH_EN, t_on ? 1 : 0 ); }

void IRAM_ATTR halOutputsKill( void ) { GPIO.out1_w1tc.val = KILL_MASK; }

// ---------------------------------------------------------------- fault line

bool halFaultLineLow( void ) { return 0 == gpio_get_level( PIN_PWR_FLT_N ); }

void halFaultSetHandler( hal_fault_fn t_handler ) { m_faultHandler = t_handler; }
