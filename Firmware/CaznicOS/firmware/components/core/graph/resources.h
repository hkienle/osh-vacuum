// resources.h – Resource claims of nodes (PLAN §4.6): templates expanded with parameter values and the conflict rules
// (one motor, one brush, one node per button, disjoint LED ranges, unique I2C addresses).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "graph/node.h"
#include "services/i2cbus.h"

enum { kInaAddr = kI2cInaAddr };  // the on-board INA237 current sensor

typedef struct {
  char         name[kTypeMax + 1];  // expanded: "btn:trig", "led:0+10", "i2c:-1:0x44"
  const char * node;                // id of the claiming node
} resource_t;

// Expands t_template ("led:{first}+{count}") with the node's parameter values: enum strings and addresses as text,
// numbers without trailing zeros, booleans as true/false. False if the result does not fit t_size.
bool resourceExpand( const char * t_template, const node_desc_t * t_d, const param_val_t * t_vals, char * t_out,
                     size_t t_size );

// Checks the claims of a whole configuration: conflicts (rule `resource`), the LED total (`limits`), a multiplexer
// channel without a multiplexer (`i2c_mux`), and the reserved INA237 and multiplexer addresses (`resource`).
// t_mux is the multiplexer address or -1.
void resourcesCheck( const resource_t * t_list, uint16_t t_count, int t_mux, problems_t * t_problems );
