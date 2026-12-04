// drv_node.c – Driver node adapter. The control task captures inputs and shows published outputs; the io task runs
// the driver's sequences on its own copy (number slots, buffers, framebuffer). Hand-over in both directions happens
// under the runtime lock, so neither side sees half-written values. State contains no pointers (it may be carried
// to a new graph by memcpy).
#include "driver/drv_node.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "driver/drv_display.h"
#include "graph/catalog.h"
#include "graph/runtime.h"
#include "services/i2cbus.h"

typedef struct {
  uint8_t       addr;
  int8_t        muxCh;
  volatile bool inputsDirty;  // control → io: an input changed (write sequence, or new display content)
  volatile bool paramsDirty;  // link → io: a live parameter changed (write sequence)
  float         in[kDrvMaxPorts];   // captured inputs (NaN = invalid); text inputs live in panel
  float         pub[kDrvMaxPorts];  // outputs published by the io task (NaN = invalid)
  uint16_t      bufLens[kDrvMaxBufs];
  drv_panel_t   panel;              // display: captured content (control)
  drv_panel_t   shown;              // display: content of the framebuffer last flushed (io)
  bool          shownValid;
} drv_state_t;

enum { kAlign = 8 };

static size_t headerSize( void ) { return ( sizeof( drv_state_t ) + kAlign - 1 ) / kAlign * kAlign; }

uint16_t drvNodeStateSize( const drv_model_t * t_m ) {

  size_t n = headerSize() + (size_t)t_m->slotCount * sizeof( double ) + t_m->bufBytes + drvDisplayBytes( t_m );
  return (uint16_t)( n > 0xFFFF ? 0xFFFF : n );
}

const drv_model_t * drvNodeModel( const node_ctx_t * t_n ) { return t_n->entry->model; }

void drvNodeInst( node_ctx_t * t_n, drv_inst_t * t_out ) {

  const drv_model_t * m    = drvNodeModel( t_n );
  drv_state_t *       s    = t_n->state;
  uint8_t *           base = (uint8_t *)t_n->state + headerSize();
  t_out->m                 = m;
  t_out->nums              = (double *)base;
  t_out->bufs              = base + (size_t)m->slotCount * sizeof( double );
  t_out->bufLens           = s->bufLens;
  t_out->fb                = m->isDisplay ? t_out->bufs + m->bufBytes : NULL;
  t_out->addr              = s->addr;
}

// ---------------------------------------------------------------- control task

static float inputValue( node_ctx_t * t_n, const drv_port_t * t_p, uint8_t t_k, float t_last ) {

  const value_t * v = nodeIn( t_n, t_k );
  if ( !v->valid ) {

    return t_p->hasSafe ? (float)t_p->safe : t_last;
  }
  switch ( t_p->type ) {

    case VAL_BOOL: return v->b ? 1.0f : 0.0f;
    case VAL_COLOR: return (float)v->color;
    default: return v->num;
  }
}

static bool sameFloat( float t_a, float t_b ) { return t_a == t_b || ( isnan( t_a ) && isnan( t_b ) ); }

static void capturePanel( node_ctx_t * t_n, drv_state_t * t_s ) {

  drv_panel_t p = t_s->panel;
  for ( uint8_t k = 0; k < kGfxLines; ++k ) {

    strCopy( p.lines[k], sizeof p.lines[k], inValid( t_n, k ) ? inText( t_n, k ) : "" );
  }
  p.bar = inConnected( t_n, 4 ) ? inNum( t_n, 4 ) : NAN;
  p.on  = inValid( t_n, 5 ) ? inBool( t_n, 5 ) : true;
  if ( !drvDisplaySame( &p, &t_s->panel ) ) {

    t_s->panel         = p;
    t_s->inputsDirty   = true;
    t_n->ioWritePending = true;
  }
}

static void captureInputs( node_ctx_t * t_n, drv_state_t * t_s, const drv_model_t * t_m ) {

  if ( t_m->isDisplay ) {

    capturePanel( t_n, t_s );
    return;
  }
  bool changed = false;
  for ( uint8_t k = 0; k < t_m->inCount; ++k ) {

    float v = inputValue( t_n, &t_m->inputs[k], k, t_s->in[k] );
    changed |= !sameFloat( v, t_s->in[k] );
    t_s->in[k] = v;
  }
  if ( changed && t_m->hasSeq[DRV_SEQ_WRITE] ) {

    t_s->inputsDirty    = true;
    t_n->ioWritePending = true;
  }
}

static void showOutputs( node_ctx_t * t_n, const drv_state_t * t_s, const drv_model_t * t_m ) {

  bool ok = NODE_OK == t_n->status;
  for ( uint8_t k = 0; k < t_m->outCount; ++k ) {

    float v = ok ? t_s->pub[k] : NAN;
    if ( isnan( v ) ) {

      outInvalid( t_n, k );
    }
    else if ( VAL_BOOL == t_m->outputs[k].type ) {

      outBool( t_n, k, 0.0f != v );
    }
    else if ( VAL_COLOR == t_m->outputs[k].type && ( v < 0.0f || v > (float)0xFFFFFF ) ) {

      outInvalid( t_n, k );  // not a 24-bit colour (and a cast would be undefined beyond the integer range)
    }
    else if ( VAL_COLOR == t_m->outputs[k].type ) {

      outColor( t_n, k, (uint32_t)v );
    }
    else {

      outNum( t_n, k, v );
    }
  }
}

static void tick( node_ctx_t * t_n ) {

  const drv_model_t * m = drvNodeModel( t_n );
  captureInputs( t_n, t_n->state, m );
  showOutputs( t_n, t_n->state, m );
}

static err_t init( node_ctx_t * t_n ) {

  const drv_model_t * m = drvNodeModel( t_n );
  drv_state_t *       s = t_n->state;
  drv_inst_t          inst;
  s->addr  = (uint8_t)paramNum( t_n, "addr" );
  s->muxCh = (int8_t)paramNum( t_n, "mux_ch" );
  for ( uint8_t k = 0; k < kDrvMaxPorts; ++k ) {

    s->in[k]  = k < m->inCount ? (float)m->inputs[k].def : NAN;
    s->pub[k] = NAN;
  }
  s->panel = ( drv_panel_t ){ .bar = NAN, .on = true, .scale = m->isDisplay ? (uint8_t)paramNum( t_n, "text_size" ) : 1 };
  drvNodeInst( t_n, &inst );
  drvInstReset( &inst );
  t_n->ioEveryMs    = m->pollEveryMs;
  t_n->ioWriteMinMs = m->isDisplay ? 1000u / m->display.maxFps : m->writeMinMs;
  nodeSetState( t_n, NODE_INIT, NULL );
  return ERR_OK;
}

// Link task (graph.param), under the runtime lock.
static err_t param( node_ctx_t * t_n, const char * t_id ) {

  const drv_model_t * m = drvNodeModel( t_n );
  drv_state_t *       s = t_n->state;
  int                 k = paramIndex( t_n->desc, t_id );
  if ( m->isDisplay && 0 == strcmp( t_id, "text_size" ) ) {

    s->panel.scale      = (uint8_t)paramNum( t_n, "text_size" );
    s->inputsDirty      = true;
    t_n->ioWritePending = true;
  }
  else if ( k >= 0 && k < m->paramCount && m->paramLive[k] && m->hasSeq[DRV_SEQ_WRITE] ) {

    s->paramsDirty      = true;
    t_n->ioWritePending = true;
  }
  else if ( k >= 0 && k < m->paramCount ) {

    t_n->ioRestart = true;  // init runs again with the new value
  }
  return ERR_OK;
}

// ---------------------------------------------------------------- io task

typedef struct {
  bool        inputs;
  bool        params;
  drv_panel_t panel;
} sync_t;

// Copies parameters and captured inputs into the number slots; t_take also takes the dirty flags (start and write
// runs, not polls, so a poll never swallows a pending write).
static sync_t sync( node_ctx_t * t_n, const drv_inst_t * t_inst, bool t_take ) {

  const drv_model_t * m = t_inst->m;
  drv_state_t *       s = t_n->state;
  sync_t              out;
  runtimeLock();
  for ( uint8_t k = 0; k < m->paramCount; ++k ) {

    t_inst->nums[k] = t_n->params[k].num;
  }
  for ( uint8_t k = 0; k < m->inCount; ++k ) {

    t_inst->nums[m->inBase + k] = VAL_TEXT == m->inputs[k].type ? 0 : s->in[k];
  }
  out = ( sync_t ){ .inputs = s->inputsDirty, .params = s->paramsDirty, .panel = s->panel };
  if ( t_take ) {

    s->inputsDirty = false;
    s->paramsDirty = false;
  }
  runtimeUnlock();
  return out;
}

static void publish( node_ctx_t * t_n, const drv_inst_t * t_inst ) {

  const drv_model_t * m = t_inst->m;
  drv_state_t *       s = t_n->state;
  runtimeLock();
  for ( uint8_t k = 0; k < m->outCount; ++k ) {

    s->pub[k] = (float)t_inst->nums[m->outBase + k];
  }
  runtimeUnlock();
}

static err_t run( node_ctx_t * t_n, const drv_inst_t * t_inst, uint16_t t_seq ) {

  drv_bus_t bus;
  drvBusI2c( &bus, ( (drv_state_t *)t_n->state )->muxCh );
  err_t err = drvExecRun( t_inst, t_seq, &bus, &t_n->ioErr );
  if ( ERR_OK == err ) {

    publish( t_n, t_inst );
  }
  return err;
}

static err_t flush( node_ctx_t * t_n, const drv_inst_t * t_inst, const drv_panel_t * t_panel ) {

  drv_state_t * s = t_n->state;
  if ( s->shownValid && drvDisplaySame( t_panel, &s->shown ) ) {

    return ERR_OK;
  }
  drvDisplayRender( t_inst->m, t_inst->fb, t_panel );
  err_t err     = run( t_n, t_inst, DRV_SEQ_FLUSH );
  s->shown      = *t_panel;
  s->shownValid = ERR_OK == err;
  return err;
}

// Hands unfinished work back to the next write run (retried by the scheduler).
static void requeue( node_ctx_t * t_n, const sync_t * t_in ) {

  drv_state_t * s = t_n->state;
  runtimeLock();
  s->inputsDirty |= t_in->inputs;
  s->paramsDirty |= t_in->params;
  t_n->ioWritePending = true;
  runtimeUnlock();
}

static err_t ioStart( node_ctx_t * t_n ) {

  drv_inst_t inst;
  drvNodeInst( t_n, &inst );
  drvInstReset( &inst );
  sync_t in  = sync( t_n, &inst, true );
  err_t  err = run( t_n, &inst, DRV_SEQ_INIT );
  ( (drv_state_t *)t_n->state )->shownValid = false;
  if ( ERR_OK == err && inst.m->isDisplay ) {

    err = flush( t_n, &inst, &in.panel );
  }
  if ( ERR_OK == err && inst.m->hasSeq[DRV_SEQ_WRITE] && !inst.m->isDisplay ) {

    in.inputs = true;  // the device starts from the current inputs and parameters
    requeue( t_n, &in );
  }
  return err;
}

static err_t ioPoll( node_ctx_t * t_n ) {

  drv_inst_t inst;
  drvNodeInst( t_n, &inst );
  sync( t_n, &inst, false );
  return run( t_n, &inst, DRV_SEQ_POLL );
}

static err_t ioWrite( node_ctx_t * t_n ) {

  drv_inst_t inst;
  drvNodeInst( t_n, &inst );
  sync_t in  = sync( t_n, &inst, true );
  err_t  err = ERR_OK;
  if ( inst.m->isDisplay ) {

    err = flush( t_n, &inst, &in.panel );
  }
  if ( ERR_OK == err && ( in.params || ( in.inputs && !inst.m->isDisplay ) ) ) {

    err = run( t_n, &inst, DRV_SEQ_WRITE );
  }
  if ( ERR_OK != err ) {

    requeue( t_n, &in );
  }
  return err;
}

static void ioStop( node_ctx_t * t_n ) {

  drv_inst_t inst;
  drvNodeInst( t_n, &inst );
  sync( t_n, &inst, false );
  run( t_n, &inst, DRV_SEQ_DEINIT );
}

// Presence check between polls (hot plug): the address alone, on the node's segment, no data.
static err_t ioProbe( node_ctx_t * t_n ) {

  const drv_state_t * s   = t_n->state;
  err_t               err = i2cbusXfer( s->muxCh, s->addr, NULL, 0, NULL, 0 );
  if ( ERR_OK != err ) {

    node_err_t * e = &t_n->ioErr;
    strCopy( e->seq, sizeof e->seq, "probe" );
    strCopy( e->code, sizeof e->code, errName( err ) );
    snprintf( e->msg, sizeof e->msg, "%s 0x%02X", ERR_NACK == err ? "no answer from" : "bus error at", s->addr );
  }
  return err;
}

static const node_io_t kIo = {
  .start = ioStart, .poll = ioPoll, .write = ioWrite, .stop = ioStop, .probe = ioProbe,
};

const node_type_t g_drvNodeType = {
  .type = "drv", .rev = 1, .descriptor = "{}", .init = init, .tick = tick, .param = param, .io = &kIo,
};
