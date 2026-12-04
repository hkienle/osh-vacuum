// params.h – Parameter values: parse and check JSON against a parameter descriptor, defaults, equality, JSON output.
// One implementation serves descriptor checks, configuration validation, compilation and live changes (graph.param).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "base/expr.h"
#include "graph/node.h"

// "num" | "bool" | "enum" | "color" | "text" | "num_list" | "addr" | "expr" ↔ param_type_t.
const char * paramTypeName( param_type_t t_type );
bool         paramTypeParse( const char * t_name, param_type_t * t_out );

// Bytes a value of this parameter needs for its string (0 when it has none). Callers give param_val_t.str this
// capacity so live updates always fit.
uint16_t paramStrCap( const param_desc_t * t_d );

// Parses t_json into t_out (t_out->str must provide paramStrCap bytes, or be NULL when that is 0). Checks type,
// range, options and lengths. On failure returns false and writes a reason ("must be between 0 and 100").
bool paramParse( const param_desc_t * t_d, const cJSON * t_json, param_val_t * t_out, char * t_why, size_t t_whyLen );

// The descriptor default (or the type's natural default when none is given).
bool paramDefault( const param_desc_t * t_d, param_val_t * t_out );

// Value of parameter t_d from a configuration node's "params" object (default when absent). False if invalid.
bool paramFromConfig( const param_desc_t * t_d, const cJSON * t_params, param_val_t * t_out, char * t_why, size_t t_whyLen );

// Exact equality of two values of the same parameter.
bool paramEqual( const param_desc_t * t_d, const param_val_t * t_a, const param_val_t * t_b );

// Copies a value (string contents into t_dst->str, which must have the same capacity).
void paramCopy( param_val_t * t_dst, const param_val_t * t_src );

// JSON form of a value, as stored in configurations.
cJSON * paramToJson( const param_desc_t * t_d, const param_val_t * t_v );

// I2C address from "0x44", "68" or 68 (0..0x7F). False if malformed.
bool paramAddrParse( const cJSON * t_json, unsigned * t_out );

// A parameter as the default of an input port of type t_type.
value_t paramAsValue( const param_val_t * t_v, val_type_t t_type );

// True if a parameter type can supply the default of a port type.
bool paramFitsPort( const param_desc_t * t_d, val_type_t t_port );

// Storage for all parameter values of one node while validating or compiling.
typedef struct {
  param_val_t v[kMaxParamsPerNode];
  char        str[kMaxParamsPerNode][kExprTextMax + 1];
} param_set_t;

// Points each value's string at its slot with the capacity its parameter needs.
void paramSetInit( param_set_t * t_set, const node_desc_t * t_d );

// Compiles an `expr` parameter against the node's num and bool inputs (identifier = input id, slot = input index).
err_t paramCheckExpr( const node_desc_t * t_d, const char * t_src, uint8_t * t_code, size_t t_cap, size_t * t_used,
                      expr_error_t * t_err );
