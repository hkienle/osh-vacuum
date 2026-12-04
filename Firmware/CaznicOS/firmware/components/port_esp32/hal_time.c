// hal_time.c – Time, locks, memory and logging of hal.h on FreeRTOS and ESP-IDF.
// Critical sections use one spinlock shared by all tasks; the fault ISR never takes it (PLAN §3.8 a).
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hal/hal.h"

static const char * const kTag = "core";

static portMUX_TYPE m_critical = portMUX_INITIALIZER_UNLOCKED;

// ---------------------------------------------------------------- time

uint32_t halNowMs( void ) { return (uint32_t)( esp_timer_get_time() / 1000 ); }

uint64_t halNowUs( void ) { return (uint64_t)esp_timer_get_time(); }

// At least t_ms: vTaskDelay( n ) returns at the n-th tick interrupt from now, which can come up to a tick early (a wait
// of 1 ms would take anything from 0 to 1 ms), so the rest up to t_ms is busy-waited. 0 ms yields.
void halDelayMs( uint32_t t_ms ) {

  int64_t end = esp_timer_get_time() + (int64_t)t_ms * 1000;
  vTaskDelay( pdMS_TO_TICKS( t_ms ) );
  int64_t left = end - esp_timer_get_time();
  if ( left > 0 ) {

    esp_rom_delay_us( (uint32_t)left );
  }
}

void halDelayUs( uint32_t t_us ) { esp_rom_delay_us( t_us ); }

// ---------------------------------------------------------------- locks

// Recursive, so a service may call another function of its own that takes the same lock.
hal_mutex_t halMutexCreate( void ) { return xSemaphoreCreateRecursiveMutex(); }

void halMutexLock( hal_mutex_t t_m ) { xSemaphoreTakeRecursive( (SemaphoreHandle_t)t_m, portMAX_DELAY ); }

void halMutexUnlock( hal_mutex_t t_m ) { xSemaphoreGiveRecursive( (SemaphoreHandle_t)t_m ); }

void halCriticalEnter( void ) { taskENTER_CRITICAL( &m_critical ); }

void halCriticalExit( void ) { taskEXIT_CRITICAL( &m_critical ); }

// ---------------------------------------------------------------- memory (PLAN §3.5)

// HAL_MEM_BIG prefers PSRAM, HAL_MEM_FAST insists on internal RAM; either falls back to the general heap.
void * halMemAlloc( size_t t_size, uint32_t t_caps ) {

  void * p = NULL;
  if ( t_caps & HAL_MEM_FAST ) {

    p = heap_caps_malloc( t_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT );
  }
  else if ( t_caps & HAL_MEM_BIG ) {

    p = heap_caps_malloc( t_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT );
  }
  return p ? p : malloc( t_size );
}

void halMemFree( void * t_ptr ) { free( t_ptr ); }

// ---------------------------------------------------------------- log (UART0 console; USB carries only the protocol)

void halLog( hal_log_level_t t_level, const char * t_text ) {

  switch ( t_level ) {

  case HAL_LOG_ERROR: ESP_LOGE( kTag, "%s", t_text ); break;
  case HAL_LOG_WARN:  ESP_LOGW( kTag, "%s", t_text ); break;
  case HAL_LOG_INFO:  ESP_LOGI( kTag, "%s", t_text ); break;
  default:            ESP_LOGD( kTag, "%s", t_text ); break;
  }
}
