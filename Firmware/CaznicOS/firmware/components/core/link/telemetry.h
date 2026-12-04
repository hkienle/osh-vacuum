// telemetry.h – Unsolicited frames (PLAN §6.2): subscriptions per link with value frames (`val`), system frames
// (`sys`), LED and display mirrors, events (`evt`) from the event queue, and `sub.map` / `graph.changed` after a swap.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "cJSON.h"
#include "hal/hal.h"

enum {
  kTelemetryMapMax  = 256,  // ports in one subscription
  kValHzMaxUsb      = 50,
  kValHzMaxBle      = 20,
  kSysHzMax         = 10,
  kMirrorMinMs      = 100,  // LED and display mirrors at most 10 Hz, only when changed
};

void telemetryInit( void );
void telemetryShutdown( void );

// Link task: forwards events to every session, announces swaps, sends due frames.
void telemetryStep( void );

// sub.set: t_ports is "*" (or NULL) or an array of "node.port". Fills t_r with {g, map}. hz 0 = no value frames.
// ERR_NOT_FOUND (unknown port, t_msg names it), ERR_BAD_ARGS.
err_t telemetrySubscribe( hal_link_t t_link, const cJSON * t_ports, uint32_t t_hz, uint32_t t_sysHz, bool t_leds,
                          bool t_disp, cJSON * t_r, char * t_msg, size_t t_size );

// Ends the subscription of a link.
void telemetryDrop( hal_link_t t_link );

// live.read: one snapshot {g, v: {"node.port": value}} of t_ports ("*" or an array), "truncated" past one line.
err_t telemetryRead( const cJSON * t_ports, cJSON * t_r, char * t_msg, size_t t_size );

// A graph with generation t_gen was queued by t_by ("load", "param", "activate", "revert", "save", …). Once it runs,
// `graph.changed` goes to every session except t_causeLink (-1 = all): the cause already has the generation.
void telemetryNoteLoad( uint32_t t_gen, const char * t_by, int t_causeLink );

// Writes the current sys frame into t_buf; returns its length (0 if it did not fit).
size_t telemetrySysFrame( char * t_buf, size_t t_cap );
