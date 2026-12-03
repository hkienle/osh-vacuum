// validate.h – Every validation rule of PLAN §4.6 over a parsed configuration. The device's check is authoritative;
// the app runs a mirror with the same rule ids (app/src/model/validate.ts, parity corpus in sim/tests/corpus).
#pragma once

#include <stdbool.h>

#include "base/err.h"
#include "graph/config.h"

// Rule ids: format, limits, unknown_type, param, port, type, fan_in, cycle, resource, i2c_mux, expr, setting (errors);
// unused_output, no_motor, motor_always_on, rail_budget (warnings). Adds every finding to t_problems (the `format`
// and count findings of configParse are already there). Returns true if no error was added.
bool validateConfig( const config_t * t_cfg, problems_t * t_problems );

// Unit delays (types with a `post` hook) are ordered as sources; true if node t_k of t_cfg is one.
bool validateIsDelay( const config_t * t_cfg, uint16_t t_k );

// Evaluation order of a configuration whose links are resolved (see topoOrder). Returns the number of nodes ordered.
uint16_t validateOrder( const config_t * t_cfg, uint16_t * t_order );

enum { kRailBudgetMa = 250 };  // estimated 3V3_EXT budget for Qwiic devices (PLAN §4.6 `rail_budget`)
