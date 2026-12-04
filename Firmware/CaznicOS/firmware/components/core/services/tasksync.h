// tasksync.h – A lock and a sleep for the layers above services, which never call the HAL themselves (PLAN §3.1). The
// work queue of code blocks (M23) is shared by the io, link and drvvm tasks and waited on by the link task.
#pragma once

#include <stdint.h>

typedef void * tasksync_lock_t;

// NULL on failure (the host build may return a dummy handle); lock and unlock accept NULL and do nothing then.
tasksync_lock_t tasksyncLockCreate( void );
void            tasksyncLock( tasksync_lock_t t_l );
void            tasksyncUnlock( tasksync_lock_t t_l );

// Gives the processor to other tasks for at least t_ms.
void tasksyncSleepMs( uint32_t t_ms );
