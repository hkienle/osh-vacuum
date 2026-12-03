// events.h – Queue of device events (node state, safety, motor, buttons, graph, configurations, log) from any layer
// to the link layer, which formats them as {"t":"evt",…} frames (PLAN §6.2). Fixed-size, never allocates.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
  EVT_NODE = 0,         // a = node id, b = state, err* = last error
  EVT_SAFETY,           // a = what (fault, cleared, stop, reset, inhibit, armed), b = fault name
  EVT_MOTOR,            // a = state
  EVT_BUTTON,           // a = button name, n1 = down, n2 = virtual
  EVT_GRAPH_CHANGED,    // n1 = generation, a = by (load, param, revert, activate, boot)
  EVT_CFG_CHANGED,      // a = what (list, active, reverted), b = configuration id
  EVT_CATALOG_CHANGED,  // n1 = catalog hash
  EVT_SESSION,          // a = what (control_lost), b = link that took control
  EVT_LOG,              // a = level, msg = text
  EVT_WARNING,          // a = what (tick_overrun), n1 = value
  EVT_KIND_COUNT
} event_kind_t;

typedef struct {
  uint8_t  kind;  // event_kind_t
  char     a[24];
  char     b[24];
  int32_t  n1;
  int32_t  n2;
  char     errSeq[12];
  char     errOp[24];
  char     errCode[12];
  char     msg[96];
} event_t;

// Empties the queue.
void eventsInit( void );

// Appends an event (thread-safe, short critical section). When the queue is full the oldest event is dropped and
// counted. Strings may be NULL.
void eventsPost( event_kind_t t_kind, const char * t_a, const char * t_b, int32_t t_n1, int32_t t_n2 );

// Appends a fully prepared event.
void eventsPostFull( const event_t * t_evt );

// Takes the oldest event. False if the queue is empty.
bool eventsTake( event_t * t_out );

// Events dropped because the queue was full, since boot.
uint32_t eventsDropped( void );
