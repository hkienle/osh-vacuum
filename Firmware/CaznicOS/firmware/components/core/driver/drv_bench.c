// drv_bench.c – Instance memory of a driver outside a graph, parameters and inputs from JSON objects (anything but an
// object is refused, so array members without a name never reach the lookups), outputs to JSON.
#include "driver/drv_bench.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/mem.h"
#include "driver/drv_display.h"
#include "graph/catalog.h"

// The catalog entry's descriptor when t_m is the registered model of its driver.
static const node_desc_t * registeredDesc( const drv_model_t * t_m ) {

  char type[kTypeMax + 1];
  snprintf( type, sizeof type, "drv:%s", t_m->id );
  const catalog_entry_t * e = catalogFind( type );
  return e && e->model == t_m ? &e->desc : NULL;
}

bool drvBenchOpen( drv_bench_t * t_b, const drv_model_t * t_m ) {

  memset( t_b, 0, sizeof *t_b );
  t_b->m            = t_m;
  t_b->inst.m       = t_m;
  t_b->inst.addr    = t_m->addrs[0];
  t_b->inst.nums    = memCalloc( ( t_m->slotCount + 1u ) * sizeof( double ), MEM_BIG );
  t_b->inst.bufs    = memCalloc( t_m->bufBytes + 1u, MEM_BIG );
  t_b->inst.bufLens = memCalloc( ( t_m->bufCount + 1u ) * sizeof( uint16_t ), MEM_BIG );
  t_b->inst.fb      = t_m->isDisplay ? memCalloc( drvDisplayBytes( t_m ), MEM_BIG ) : NULL;
  t_b->params       = memCalloc( sizeof *t_b->params, MEM_BIG );
  t_b->desc         = registeredDesc( t_m );
  if ( !t_b->desc && t_m->descriptor ) {

    t_b->haveDesc = descriptorParse( t_m->descriptor, &t_b->ownDesc, NULL );
    t_b->desc     = t_b->haveDesc ? &t_b->ownDesc : NULL;
  }
  return t_b->inst.nums && t_b->inst.bufs && t_b->inst.bufLens && t_b->params && t_b->desc &&
         ( !t_m->isDisplay || t_b->inst.fb );
}

void drvBenchClose( drv_bench_t * t_b ) {

  memFree( t_b->inst.nums );
  memFree( t_b->inst.bufs );
  memFree( t_b->inst.bufLens );
  memFree( t_b->inst.fb );
  memFree( t_b->params );
  if ( t_b->haveDesc ) {

    descriptorFree( &t_b->ownDesc );
  }
  memset( t_b, 0, sizeof *t_b );
}

static bool objectOrNull( const cJSON * t_values, const char * t_what, char * t_msg, size_t t_size ) {

  if ( t_values && !cJSON_IsObject( t_values ) ) {

    snprintf( t_msg, t_size, "%s: must be an object of id → value", t_what );
    return false;
  }
  return true;
}

bool drvBenchParams( drv_bench_t * t_b, const cJSON * t_values, char * t_msg, size_t t_size ) {

  const cJSON * it;
  if ( !objectOrNull( t_values, "params", t_msg, t_size ) ) {

    return false;
  }
  cJSON_ArrayForEach( it, t_values ) {

    int k = paramIndex( t_b->desc, it->string );
    if ( k < 0 || k >= t_b->m->paramCount ) {

      snprintf( t_msg, t_size, "params: \"%.20s\" is not a parameter of this driver", it->string );
      return false;
    }
  }
  paramSetInit( t_b->params, t_b->desc );
  for ( uint8_t k = 0; k < t_b->m->paramCount; ++k ) {

    const param_desc_t * d = &t_b->desc->params[k];
    char                 why[64];
    if ( !paramFromConfig( d, t_values, &t_b->params->v[k], why, sizeof why ) ) {

      snprintf( t_msg, t_size, "params: %s %s", d->id, why );
      return false;
    }
    t_b->inst.nums[k] = t_b->params->v[k].num;
  }
  return true;
}

static int inputIndex( const drv_model_t * t_m, const char * t_id ) {

  for ( uint8_t j = 0; j < t_m->inCount; ++j ) {

    if ( 0 == strcmp( t_m->inputs[j].id, t_id ) ) {

      return j;
    }
  }
  return -1;
}

bool drvBenchInputs( drv_bench_t * t_b, const cJSON * t_values, char * t_msg, size_t t_size ) {

  const cJSON * it;
  if ( !objectOrNull( t_values, "inputs", t_msg, t_size ) ) {

    return false;
  }
  cJSON_ArrayForEach( it, t_values ) {

    int      k    = inputIndex( t_b->m, it->string );
    uint32_t rgb  = 0;
    double * slot = k >= 0 ? &t_b->inst.nums[t_b->m->inBase + k] : NULL;
    if ( slot && cJSON_IsNumber( it ) ) *slot = it->valuedouble;
    else if ( slot && cJSON_IsBool( it ) ) *slot = cJSON_IsTrue( it );
    else if ( slot && cJSON_IsString( it ) && valueColorParse( it->valuestring, &rgb ) ) *slot = rgb;
    else {

      snprintf( t_msg, t_size, "inputs: \"%.20s\" is not an input of this driver or has a wrong value", it->string );
      return false;
    }
  }
  return true;
}

cJSON * drvBenchOutputs( const drv_bench_t * t_b ) {

  cJSON * out = cJSON_CreateObject();
  for ( uint8_t k = 0; k < t_b->m->outCount; ++k ) {

    const drv_port_t * p = &t_b->m->outputs[k];
    double             v = t_b->inst.nums[t_b->m->outBase + k];
    char               rgb[8];
    if ( isnan( v ) ) cJSON_AddNullToObject( out, p->id );
    else if ( VAL_BOOL == p->type ) cJSON_AddBoolToObject( out, p->id, 0 != v );
    else if ( VAL_COLOR == p->type ) {

      valueColorFormat( (uint32_t)fmin( fmax( v, 0 ), 0xFFFFFF ), rgb );
      cJSON_AddStringToObject( out, p->id, rgb );
    }
    else cJSON_AddNumberToObject( out, p->id, isfinite( v ) ? v : 0 );
  }
  return out;
}
