// drv_code.h – A code package as a node type `drv:<id>` (M23 contract §2.10): the node adapter g_drvCodeNodeType,
// its pool of instances, the jobs that run them, hold and stop. The io task's hooks post jobs and pick up their
// results later (ERR_PENDING); jobs work on the pool entry only, never on the node, so an entry outlives a retired
// graph until its STOP job has run.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/drv_model.h"
#include "graph/node.h"

enum { kDrvCodeSlots = 7 };  // kVmMaxInstances: 6 code nodes and one being retired or tested

// The adapter every code package uses (catalog_driver_t.vt).
extern const node_type_t g_drvCodeNodeType;

// Bytes of per-node state of a code package.
uint16_t drvCodeStateSize( const drv_model_t * t_m );

// Boot (link or boot task): allocates the pool. Idempotent; the node init also calls it.
void drvCodeInit( void );

// Frees every instance, module, store and the pool without running anything (coreShutdown, tests). The work queue
// must be empty.
void drvCodeReset( void );

// graph.status: the maxima of polls and writes over the last 10 s and the back end. False for other nodes.
typedef struct {
  uint32_t insns;
  float    hostMs;   // import time
  uint8_t  backend;  // drv_backend_t
} drv_code_stats_t;
bool drvCodeStats( const node_ctx_t * t_n, drv_code_stats_t * t_out );

// True while a retired actuator's STOP job has not run yet: the scheduler no longer sees it, so sleep and resets wait
// for this as they wait for the held ones (its drv_stop may not send then; the safe bytes follow it).
bool drvCodeActuatorStopping( void );

// Pool entries in use (tests).
int drvCodeSlotsUsed( void );
