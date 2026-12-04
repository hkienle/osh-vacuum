// drv_work.c – A FIFO ring of job pointers under a mutex. The worker takes one job at a time out of the ring and runs
// it without the lock, so posting never waits for a running VM call.
#include "driver/drv_work.h"

#include <string.h>

#include "services/tasksync.h"

static drv_job_t *     m_ring[kDrvWorkQueue];
static size_t          m_head;   // next job to run
static size_t          m_count;
static bool            m_queued;
static bool            m_task;
static tasksync_lock_t m_lock;

static void lock( void ) { tasksyncLock( m_lock ); }

static void unlock( void ) { tasksyncUnlock( m_lock ); }

void drvWorkInit( bool t_queued, bool t_task ) {

  if ( !m_lock ) {

    m_lock = tasksyncLockCreate();
  }
  lock();
  memset( m_ring, 0, sizeof m_ring );
  m_head   = 0;
  m_count  = 0;
  m_queued = t_queued;
  m_task   = t_task;
  unlock();
}

void drvWorkSetQueued( bool t_queued ) { m_queued = t_queued; }

bool drvWorkIsQueued( void ) { return m_queued; }

static void runJob( drv_job_t * t_job ) {

  t_job->fn( t_job );
  t_job->queued = false;
  t_job->done   = true;  // last: the poster may reuse the record from now on
}

bool drvWorkPost( drv_job_t * t_job ) {

  t_job->done = false;
  if ( !m_queued ) {

    runJob( t_job );
    return true;
  }
  lock();
  bool ok = m_count < kDrvWorkQueue;
  if ( ok ) {

    t_job->queued                                = true;
    m_ring[( m_head + m_count ) % kDrvWorkQueue] = t_job;
    m_count++;
  }
  unlock();
  return ok;
}

// The oldest queued job, taken out of the ring; NULL when there is none.
static drv_job_t * take( void ) {

  lock();
  drv_job_t * job = NULL;
  if ( m_count ) {

    job            = m_ring[m_head];
    m_ring[m_head] = NULL;
    m_head         = ( m_head + 1 ) % kDrvWorkQueue;
    m_count--;
  }
  unlock();
  return job;
}

void drvWorkStep( void ) {

  // Only the jobs queued when the step began: a job that posts another one does not starve the caller.
  for ( size_t n = drvWorkPending(); n; --n ) {

    drv_job_t * job = take();
    if ( !job ) {

      return;
    }
    runJob( job );
  }
}

void drvWorkRun( drv_job_t * t_job ) {

  while ( !drvWorkPost( t_job ) ) {

    if ( m_task ) tasksyncSleepMs( 1 );
    else drvWorkStep();
  }
  while ( !t_job->done ) {

    if ( m_task ) tasksyncSleepMs( 1 );
    else drvWorkStep();
  }
}

size_t drvWorkPending( void ) {

  lock();
  size_t n = m_count;
  unlock();
  return n;
}
