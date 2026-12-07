// drv_node.c – Driver node adapter. The control task captures inputs and shows published outputs; the io task runs
// the driver's sequences on its own copy (number slots, buffers, framebuffer). Hand-over in both directions happens
// under the runtime lock, so neither side sees half-written values. State contains no pointers (it may be carried
// to a new graph by memcpy).
#include "driver/drv_node.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <stdlib.h>

#include "base/codec.h"
#include "driver/drv_display.h"
#include "graph/catalog.h"
#include "graph/menu.h"
#include "graph/runtime.h"
#include "services/i2cbus.h"

// Trend samples: kScrTrend of them cover the last 30 s.
enum { kTrendTicks = ( 30000 / kScrTrend + kTickMs / 2 ) / kTickMs };

typedef struct {
  uint8_t       addr;
  int8_t        muxCh;
  uint8_t       cs;           // SPI: 0 = IO10, 1 = IO2
  volatile bool inputsDirty;  // control → io: an input changed (write sequence, or new display content)
  volatile bool paramsDirty;  // link → io: a live parameter changed (write sequence)
  float         in[kDrvMaxPorts];   // captured inputs (NaN = invalid); a display's texts live in view
  float         pub[kDrvMaxPorts];  // outputs published by the io task (NaN = invalid)
  uint16_t      bufLens[kDrvMaxBufs];
  scr_view_t    view;               // display: what it shows (control; a canonical copy, compared with memcmp)
  uint32_t      shownCrc;           // display: CRC of the framebuffer last flushed (io)
  bool          shownValid;
  uint8_t       trendCount[kScrMax];        // display: samples of the Trend screens, oldest first
  float         trend[kScrMax][kScrTrend];
} drv_state_t;

static scr_view_t m_ctlView;  // control task: the view being captured
static scr_view_t m_ioView;   // io task: the view being rendered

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

// ---------------------------------------------------------------- display

static uint8_t screenType( node_ctx_t * t_n, uint8_t t_screen ) {

  char id[12];
  snprintf( id, sizeof id, "screen%u", (unsigned)t_screen + 1 );
  int type = scrTypeById( paramStr( t_n, id ) );
  return (uint8_t)( type > SCR_NONE ? type : 0 == t_screen ? SCR_LINES : SCR_NONE );
}

static uint8_t slotInput( uint8_t t_screen, uint8_t t_slot ) { return (uint8_t)( t_screen * kDrvDispSlots + t_slot ); }

// The number at the start of a text (a slot showing "23.5 °C"), rounded to 0.01 as the mirror sends it; NaN if none,
// and for a number the rounding takes beyond the float range (above about 3.4e36): a Trend cannot scale infinity.
static float textNumber( const char * t_text ) {

  char * end = NULL;
  double v   = strtod( t_text, &end );
  if ( end == t_text || !( fabs( v ) <= FLT_MAX ) ) {

    return NAN;
  }
  float r = roundf( (float)v * 100.0f ) / 100.0f;
  return isfinite( r ) ? r : NAN;
}

// Every kTrendTicks: one sample of the number shown by each Trend screen.
static void sampleTrends( node_ctx_t * t_n, drv_state_t * t_s ) {

  for ( uint8_t k = 0; k < kScrMax; ++k ) {

    if ( SCR_TREND != screenType( t_n, k ) ) {

      t_s->trendCount[k] = 0;
      continue;
    }
    if ( t_n->tick % kTrendTicks ) {

      continue;
    }
    uint8_t in = slotInput( k, 0 );
    float   v  = inValid( t_n, in ) ? textNumber( inText( t_n, in ) ) : NAN;
    if ( t_s->trendCount[k] == kScrTrend ) {

      memmove( t_s->trend[k], t_s->trend[k] + 1, ( kScrTrend - 1 ) * sizeof t_s->trend[k][0] );
      t_s->trendCount[k]--;
    }
    t_s->trend[k][t_s->trendCount[k]++] = v;
  }
}

// The screen chosen by Show screen (1–4); Screen 1 when it is not wired, out of range or not used.
static uint8_t shownScreen( node_ctx_t * t_n ) {

  if ( !inValid( t_n, kDrvDispShow ) ) {

    return 0;
  }
  float   v = roundf( inNum( t_n, kDrvDispShow ) );
  uint8_t k = (uint8_t)( v >= 1 && v <= kScrMax ? v - 1 : 0 );
  return SCR_NONE == screenType( t_n, k ) ? 0 : k;
}

static void captureScreen( node_ctx_t * t_n, const drv_state_t * t_s, scr_screen_t * t_out ) {

  char    id[12];
  uint8_t k        = shownScreen( t_n );
  t_out->type      = screenType( t_n, k );
  float decimals   = paramNum( t_n, "decimals" );
  t_out->decimals  = (int8_t)( decimals >= 0 && decimals <= 6 ? decimals : -1 );
  snprintf( id, sizeof id, "icon%u", (unsigned)k + 1 );
  int icon         = scrIconById( paramStr( t_n, id ) );
  t_out->icon      = (uint8_t)( icon >= 0 ? icon : 0 );
  snprintf( id, sizeof id, "labels%u", (unsigned)k + 1 );
  strCopy( t_out->labels, sizeof t_out->labels, paramStr( t_n, id ) );
  const scr_info_t * info = scrInfo( t_out->type );
  for ( uint8_t j = 0; j < info->slotCount; ++j ) {

    uint8_t in = slotInput( k, j );
    strCopy( t_out->slots[j], sizeof t_out->slots[j], inValid( t_n, in ) ? inText( t_n, in ) : "" );
  }
  uint8_t bar = slotInput( k, kScrSlots );
  t_out->bar  = info->bar && inConnected( t_n, bar ) && inValid( t_n, bar ) ? inNum( t_n, bar ) : NAN;
  if ( SCR_TREND == t_out->type ) {

    t_out->trendCount = t_s->trendCount[k];
    memcpy( t_out->trend, t_s->trend[k], t_s->trendCount[k] * sizeof t_out->trend[0] );
  }
}

// What the display shows now: the menu or its note while the menu uses this display, else the chosen screen.
static void captureView( node_ctx_t * t_n, drv_state_t * t_s ) {

  scr_view_t * v = &m_ctlView;
  memset( v, 0, sizeof *v );
  v->screen.bar = NAN;
  float scale   = paramNum( t_n, "text_size" );
  v->scale      = (uint8_t)( scale >= 2 ? 2 : 1 );
  sampleTrends( t_n, t_s );
  if ( menuShows( t_n->id, v ) ) {

    v->on = true;
  } else {

    v->on   = inValid( t_n, kDrvDispOn ) ? inBool( t_n, kDrvDispOn ) : true;
    v->mode = SCR_VIEW_SCREEN;
    captureScreen( t_n, t_s, &v->screen );
  }
  if ( 0 != memcmp( v, &t_s->view, sizeof *v ) ) {

    memcpy( &t_s->view, v, sizeof *v );
    t_s->inputsDirty    = true;
    t_n->ioWritePending = true;
  }
}

bool drvNodeView( const node_ctx_t * t_n, scr_view_t * t_out ) {

  const drv_model_t * m = t_n->entry && t_n->entry->isDriver ? t_n->entry->model : NULL;
  if ( !m || !m->isDisplay ) {

    return false;
  }
  memcpy( t_out, &( (const drv_state_t *)t_n->state )->view, sizeof *t_out );
  return true;
}

// ---------------------------------------------------------------- control task (all drivers)

static void captureInputs( node_ctx_t * t_n, drv_state_t * t_s, const drv_model_t * t_m ) {

  if ( t_m->isDisplay ) {

    captureView( t_n, t_s );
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

  bool ok = NODE_OK == t_n->status || NODE_DISARMED == t_n->status;  // a held actuator's reads stay live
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
  s->addr  = DRV_BUS_I2C == m->bus ? (uint8_t)paramNum( t_n, "addr" ) : 0;
  s->muxCh = DRV_BUS_I2C == m->bus ? (int8_t)paramNum( t_n, "mux_ch" ) : -1;
  s->cs    = DRV_BUS_SPI == m->bus && !m->spi.dc && 0 == strcmp( paramStr( t_n, "cs" ), "io2" );
  for ( uint8_t k = 0; k < kDrvMaxPorts; ++k ) {

    s->in[k]  = k < m->inCount ? (float)m->inputs[k].def : NAN;
    s->pub[k] = NAN;
  }
  memset( &s->view, 0, sizeof s->view );
  memset( s->trendCount, 0, sizeof s->trendCount );
  s->view.screen.bar = NAN;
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
  // The screens' parameters (after the driver's own, addr and mux_ch) are read by the next tick.
  if ( k >= 0 && k < m->paramCount && m->paramLive[k] && m->hasSeq[DRV_SEQ_WRITE] ) {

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
  bool inputs;
  bool params;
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
  out = ( sync_t ){ .inputs = s->inputsDirty, .params = s->paramsDirty };
  if ( m->isDisplay ) {

    memcpy( &m_ioView, &s->view, sizeof m_ioView );
  }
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

// A held actuator's bus refuses every op that sends (proposal §2.5), and a hold that begins during the run ends it
// (drvBusFor watches it); a run refused either way leaves no outputs, since the values from before the hold are no
// longer true. Only a hold refuses.
static err_t run( node_ctx_t * t_n, const drv_inst_t * t_inst, uint16_t t_seq ) {

  const drv_state_t * s = t_n->state;
  drv_bus_t           bus;
  drvBusFor( &bus, t_inst->m, s->muxCh, s->cs );
  bus.held  = t_n->ioHeld;
  err_t err = drvExecRun( t_inst, t_seq, &bus, &t_n->ioErr );
  if ( ERR_REFUSED == err ) {

    drvInstReset( t_inst );  // outputs invalid (vars restart too: the node starts again after the hold)
  }
  if ( ERR_OK == err || ERR_REFUSED == err ) {

    publish( t_n, t_inst );
  }
  return err;
}

// Renders the view taken by sync and sends it, unless the pixels are those last sent.
static err_t flush( node_ctx_t * t_n, const drv_inst_t * t_inst ) {

  drv_state_t * s = t_n->state;
  drvDisplayRender( t_inst->m, t_inst->fb, &m_ioView );
  uint32_t crc = codecCrc32( 0, t_inst->fb, drvDisplayBytes( t_inst->m ) );
  if ( s->shownValid && crc == s->shownCrc ) {

    return ERR_OK;
  }
  err_t err     = run( t_n, t_inst, DRV_SEQ_FLUSH );
  s->shownCrc   = crc;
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
  err_t  err = drvUartOpen( inst.m );  // the J40 UART stays open while the configuration uses it (iosched closes it)
  if ( ERR_OK != err ) {

    node_err_t * e = &t_n->ioErr;
    memset( e, 0, sizeof *e );
    strCopy( e->seq, sizeof e->seq, "init" );
    strCopy( e->code, sizeof e->code, errName( err ) );
    strCopy( e->msg, sizeof e->msg, "the J40 UART could not be opened" );
    return err;
  }
  // SPI and UART have no acknowledge, so init alone does not show that the module is there: its detect sequence
  // runs first and its first poll belongs to the start. A module that is not plugged in stays `missing`.
  bool confirm = DRV_BUS_I2C != inst.m->bus;
  if ( confirm && inst.m->hasSeq[DRV_SEQ_DETECT] ) {

    err = run( t_n, &inst, DRV_SEQ_DETECT );
  }
  if ( ERR_OK == err ) {

    err = run( t_n, &inst, DRV_SEQ_INIT );
  }
  ( (drv_state_t *)t_n->state )->shownValid = false;
  if ( ERR_OK == err && confirm && inst.m->hasSeq[DRV_SEQ_POLL] ) {

    err = run( t_n, &inst, DRV_SEQ_POLL );
  }
  if ( ERR_OK == err && inst.m->isDisplay ) {

    err = flush( t_n, &inst );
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

    err = flush( t_n, &inst );
  }
  if ( ERR_OK == err && ( in.params || ( in.inputs && !inst.m->isDisplay ) ) ) {

    err = run( t_n, &inst, DRV_SEQ_WRITE );
  }
  if ( ERR_OK != err ) {

    requeue( t_n, &in );
  }
  return err;
}

// An actuator's safe bytes (proposal §2.5), best effort: a device that does not answer cannot be held either.
static void ioSafe( node_ctx_t * t_n ) {

  const drv_state_t * s = t_n->state;
  drv_inst_t          inst;
  drv_bus_t           bus;
  node_err_t          err;
  drvNodeInst( t_n, &inst );
  sync( t_n, &inst, false );
  drvBusFor( &bus, inst.m, s->muxCh, s->cs );
  drvExecSafe( &inst, &bus, &err );
}

static bool ioActuator( const node_ctx_t * t_n ) { return drvNodeModel( t_n )->actuator; }

// A held actuator sends nothing but its safe bytes, so its deinit is skipped.
static void ioStop( node_ctx_t * t_n ) {

  drv_inst_t inst;
  drvNodeInst( t_n, &inst );
  sync( t_n, &inst, false );
  if ( !t_n->ioHeld ) {

    run( t_n, &inst, DRV_SEQ_DEINIT );
  }
  if ( inst.m->actuator ) {

    ioSafe( t_n );
  }
}

// Presence check between polls (hot plug): the address alone, on the node's segment, no data. SPI and UART have
// no acknowledge to probe: a missing module shows as failing polls (a check, a timeout).
static err_t ioProbe( node_ctx_t * t_n ) {

  const drv_state_t * s = t_n->state;
  if ( DRV_BUS_I2C != drvNodeModel( t_n )->bus ) {

    return ERR_OK;
  }
  err_t err = i2cbusXfer( s->muxCh, s->addr, NULL, 0, NULL, 0 );
  if ( ERR_OK != err ) {

    node_err_t * e = &t_n->ioErr;
    strCopy( e->seq, sizeof e->seq, "probe" );
    strCopy( e->code, sizeof e->code, errName( err ) );
    snprintf( e->msg, sizeof e->msg, "%s 0x%02X", ERR_NACK == err ? "no answer from" : "bus error at", s->addr );
  }
  return err;
}

static const node_io_t kIo = {
  .start = ioStart, .poll = ioPoll, .write = ioWrite, .stop = ioStop, .probe = ioProbe, .actuator = ioActuator,
  .safe = ioSafe,
};

const node_type_t g_drvNodeType = {
  .type = "drv", .rev = 1, .descriptor = "{}", .init = init, .tick = tick, .param = param, .io = &kIo,
};
