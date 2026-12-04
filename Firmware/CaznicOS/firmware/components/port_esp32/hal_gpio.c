// hal_gpio.c – Buttons and the STAT LED. Raw levels only: debouncing and long presses are the core's job.
// All buttons are active low with external 10k pull-ups; the STAT LED is active low.
#include "board.h"
#include "driver/gpio.h"
#include "hal/hal.h"
#include "port.h"

static const int kButtonPins[BTN_COUNT] = { PIN_BTN_TRIG, PIN_BTN_PLUS, PIN_BTN_MINUS, PIN_BOOT };

void portGpioInit( void ) {

  uint64_t mask = 0;
  for ( int k = 0; k < BTN_COUNT; ++k ) {

    mask |= 1ULL << kButtonPins[k];
  }
  gpio_config_t buttons = {
    .pin_bit_mask = mask,
    .mode         = GPIO_MODE_INPUT,
    .pull_up_en   = GPIO_PULLUP_DISABLE,  // external pull-ups
    .pull_down_en = GPIO_PULLDOWN_DISABLE,
    .intr_type    = GPIO_INTR_DISABLE,
  };
  ESP_ERROR_CHECK( gpio_config( &buttons ) );

  gpio_set_level( PIN_STAT_LED, 0 );  // on (boot step 2)
  gpio_config_t led = {
    .pin_bit_mask = 1ULL << PIN_STAT_LED,
    .mode         = GPIO_MODE_OUTPUT,
    .intr_type    = GPIO_INTR_DISABLE,
  };
  ESP_ERROR_CHECK( gpio_config( &led ) );
}

bool halButtonRaw( hal_button_t t_btn ) { return t_btn < BTN_COUNT && 0 == gpio_get_level( kButtonPins[t_btn] ); }

void halStatLed( bool t_on ) { gpio_set_level( PIN_STAT_LED, t_on ? 0 : 1 ); }
