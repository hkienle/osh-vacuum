// tasks.c – The FreeRTOS tasks of PLAN §3.4 and the control watchdog timer.
// Priorities: safety above control above sense above io above link. Graph and I/O run on core 1, the link and NimBLE on core 0.
// drvvm (code blocks, M23) shares io's priority on core 1: a long VM call is time-sliced with io, so a hold's safe
// bytes never wait for it longer than one tick (M23 contract §5 item 9).
#include "tasks.h"

#include "caznic/core.h"
#include "caznic/limits.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum { kWatchdogPeriodUs = 100 * 1000 };  // safetyWatchdog() cuts the outputs once control is silent for 300 ms

#if !configUSE_TIME_SLICING
#error "drvvm and io share a priority and rely on FreeRTOS time slicing (M23 contract §5 item 9)"
#endif

typedef struct {
  const char * name;
  void ( *step )( void );
  uint32_t    periodMs;
  UBaseType_t priority;
  BaseType_t  core;
  uint32_t    stackBytes;
} task_spec_t;

static const task_spec_t kTasks[] = {
  { "safety", safetyStep, kSafetyStepMs, 22, 1, 4096 },
  { "control", controlStep, kTickMs, 20, 1, 6144 },
  { "sense", senseStep, kSenseStepMs, 15, 1, 3072 },  // above io: module inits there can take a second
  { "io", ioStep, kIoStepMs, 10, 1, 8192 },
  { "link", linkStep, kLinkStepMs, 8, 0, 16384 },
  { "drvvm", drvvmStep, 2, 10, 1, 24576 },  // runs the queued VM jobs (core_platform_t.vmTask)
};

// Calls the step at a fixed rate; a step that overran is followed by the next one without a pause.
static void runPeriodic( void * t_spec ) {

  const task_spec_t * spec   = t_spec;
  const TickType_t    period = pdMS_TO_TICKS( spec->periodMs );
  TickType_t          last   = xTaskGetTickCount();
  for ( ;; ) {

    spec->step();
    xTaskDelayUntil( &last, period );
  }
}

static void onWatchdogTimer( void * t_arg ) {

  (void)t_arg;
  safetyWatchdog();
}

static void watchdogStart( void ) {

  const esp_timer_create_args_t args = { .callback = onWatchdogTimer, .name = "control_wd" };
  esp_timer_handle_t            timer;
  ESP_ERROR_CHECK( esp_timer_create( &args, &timer ) );
  ESP_ERROR_CHECK( esp_timer_start_periodic( timer, kWatchdogPeriodUs ) );
}

void tasksStart( void ) {

  for ( size_t k = 0; k < sizeof kTasks / sizeof kTasks[0]; ++k ) {

    const task_spec_t * t  = &kTasks[k];
    BaseType_t          ok = xTaskCreatePinnedToCore( runPeriodic, t->name, t->stackBytes, (void *)t, t->priority,
                                                      NULL, t->core );
    ESP_ERROR_CHECK( pdPASS == ok ? ESP_OK : ESP_ERR_NO_MEM );
  }
  watchdogStart();
}
