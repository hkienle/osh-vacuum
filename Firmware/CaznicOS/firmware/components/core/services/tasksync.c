// tasksync.c – Thin wrappers of the HAL's mutex and delay.
#include "services/tasksync.h"

#include "hal/hal.h"

tasksync_lock_t tasksyncLockCreate( void ) { return halMutexCreate(); }

void tasksyncLock( tasksync_lock_t t_l ) {

  if ( t_l ) {

    halMutexLock( t_l );
  }
}

void tasksyncUnlock( tasksync_lock_t t_l ) {

  if ( t_l ) {

    halMutexUnlock( t_l );
  }
}

void tasksyncSleepMs( uint32_t t_ms ) { halDelayMs( t_ms ); }
