// drv_test.h – A trial run of a driver against a real device (drv.test, PLAN §5.6): detect, init, write and a few polls
// from RAM on a bench instance, with the outputs of every poll and a bus trace. Nothing is registered.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "cJSON.h"
#include "driver/drv_model.h"

enum {
  kDrvTestPollsMax = 20,
  kDrvTestTraceMax = 160,  // trace entries kept (the caller trims them to one protocol line)
  kDrvTestGapMaxMs = 500,  // longest wait between polls (the driver's poll period, capped)
};

typedef struct {
  uint8_t       addr;    // I2C
  int           muxCh;   // I2C: -1 = main segment
  uint8_t       cs;      // SPI: 0 = IO10, 1 = IO2
  const cJSON * params;  // object or NULL
  const cJSON * inputs;  // object or NULL
  int           polls;   // 1…kDrvTestPollsMax
  bool          trace;
} drv_test_args_t;

// Runs the test and fills t_r with {detect, init: {ok, err?}, polls: [{outputs, ms}], trace: [...]}. detect is null
// without a detect sequence, else {ok, err?}; trace entries are {phase, poll?, at?, w?, r?, ms, err?} (I2C), with dc?
// and x? on SPI, tx?, rx? or flush on UART, and bytes when the data is longer than the 64 bytes shown. The deinit
// sequence runs at the end (not traced). A UART driver opens the J40 UART for the run and closes it after. ERR_BAD_ARGS (t_msg: params or inputs) or ERR_NO_MEMORY; a failing device is
// a result, not an error. Blocks the calling task for the duration (io-style waits).
err_t drvTestRun( const drv_model_t * t_m, const drv_test_args_t * t_args, cJSON * t_r, char * t_msg, size_t t_size );
