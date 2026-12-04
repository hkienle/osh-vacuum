// drv_work.h – The work queue of code blocks (M23 contract §2.10): every VM and native call runs inside a job. On the
// device the drvvm task runs the queued jobs in FIFO order (drvvmStep); in the simulator, the tests and caznic-tool a
// job runs inline, at the moment it is posted. A test can switch to queued mode and step the queue by hand.
//
// Threading: drvWorkPost from the io and link tasks, drvWorkStep from the drvvm task. A job record belongs to its
// poster; it must stay valid until `done` is set and must not be posted again before that.
#pragma once

#include <stdbool.h>
#include <stddef.h>

enum { kDrvWorkQueue = 32 };  // queued jobs: 7 instances × (hook, safe, stop) and the link task's one, with room

typedef struct drv_job drv_job_t;

struct drv_job {
  void ( *fn )( drv_job_t * t_job );  // runs on the worker; the job's data is in the struct that contains it
  void *        ctx;
  volatile bool done;                 // set after fn returned (the poster reads the results then)
  volatile bool queued;               // posted and not run yet
};

// Inline (false) or queued (true) mode; t_task: a task steps the queue (the device), else drvWorkWait steps it itself.
// Forgets queued jobs without running them.
void drvWorkInit( bool t_queued, bool t_task );

// Tests: switch the mode (the queue must be empty).
void drvWorkSetQueued( bool t_queued );
bool drvWorkIsQueued( void );

// Posts a job: inline mode runs it now. False when the queue is full (the job is not posted).
bool drvWorkPost( drv_job_t * t_job );

// Runs every job queued so far, oldest first (the drvvm task; tests in queued mode).
void drvWorkStep( void );

// Posts a job and waits for it (link task: drv.check, drv.test, drv.install). Polls every 1 ms; without a task it
// steps the queue itself, so jobs queued before run first.
void drvWorkRun( drv_job_t * t_job );

// Jobs queued and not run yet.
size_t drvWorkPending( void );
