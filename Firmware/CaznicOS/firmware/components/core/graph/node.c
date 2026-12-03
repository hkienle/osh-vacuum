// node.c – Helpers a node uses inside its tick: inputs with conversion and defaults, outputs, parameters, time,
// state reporting. None of them allocates or blocks.
#include "graph/node.h"

#include <math.h>
#include <string.h>

#include "base/events.h"
#include "graph/params.h"

static const char * const kStateNames[NODE_STATE_COUNT] = { "ok", "init", "missing", "error", "overrun", "disarmed" };

const char * nodeStateName( node_state_t t_state ) { return t_state < NODE_STATE_COUNT ? kStateNames[t_state] : "error"; }

bool nodeIdValid( const char * t_id ) {

  size_t n = t_id ? strlen( t_id ) : 0;
  if ( n < 1 || n > kIdMax || t_id[0] < 'a' || t_id[0] > 'z' ) {

    return false;
  }
  for ( size_t k = 1; k < n; ++k ) {

    char c = t_id[k];
    if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || '_' == c ) ) {

      return false;
    }
  }
  return true;
}

// ---------------------------------------------------------------- inputs

const value_t * nodeIn( node_ctx_t * t_n, uint8_t t_i ) {

  in_bind_t *         b    = &t_n->in[t_i];
  const port_desc_t * port = &t_n->desc->inputs[t_i];
  const value_t *     v    = b->ovr ? b->ovr : b->src;
  if ( !v ) {

    if ( !b->defParam ) {

      return &port->def;
    }
    b->conv = paramAsValue( b->defParam, (val_type_t)port->type );
    return &b->conv;
  }
  if ( v->type == port->type ) {

    return v;
  }
  value_fmt_t fmt = { 0, NULL };
  if ( b->srcPort ) {

    fmt.decimals = b->srcPort->decimals;
    fmt.unit     = b->srcPort->unit;
  }
  b->conv = valueConvert( v, (val_type_t)port->type, &fmt, b->textBuf );
  return &b->conv;
}

float inNum( node_ctx_t * t_n, uint8_t t_i ) {

  const value_t * v = nodeIn( t_n, t_i );
  return v->valid ? v->num : NAN;
}

bool inBool( node_ctx_t * t_n, uint8_t t_i ) {

  const value_t * v = nodeIn( t_n, t_i );
  return v->valid && v->b;
}

uint32_t inColor( node_ctx_t * t_n, uint8_t t_i ) {

  const value_t * v = nodeIn( t_n, t_i );
  return v->valid ? v->color : 0;
}

const char * inText( node_ctx_t * t_n, uint8_t t_i ) {

  const value_t * v = nodeIn( t_n, t_i );
  return v->valid ? v->text : "--";
}

bool inValid( node_ctx_t * t_n, uint8_t t_i ) { return nodeIn( t_n, t_i )->valid; }

bool inConnected( const node_ctx_t * t_n, uint8_t t_i ) { return t_n->in[t_i].src || t_n->in[t_i].ovr; }

// ---------------------------------------------------------------- outputs

void outNum( node_ctx_t * t_n, uint8_t t_i, float t_v ) { t_n->out[t_i] = valueNum( isfinite( t_v ) ? t_v : NAN ); }

void outBool( node_ctx_t * t_n, uint8_t t_i, bool t_v ) { t_n->out[t_i] = valueBool( t_v ); }

void outColor( node_ctx_t * t_n, uint8_t t_i, uint32_t t_rgb ) { t_n->out[t_i] = valueColor( t_rgb ); }

void outText( node_ctx_t * t_n, uint8_t t_i, const char * t_s ) {

  char * buf = t_n->outText[t_i];
  if ( !buf ) {

    return;
  }
  if ( buf != t_s ) {

    strCopy( buf, kTextMax + 1, t_s ? t_s : "" );
  }
  t_n->out[t_i] = valueText( buf );
}

void outInvalid( node_ctx_t * t_n, uint8_t t_i ) {

  value_t v = valueInvalid( (val_type_t)t_n->desc->outputs[t_i].type );
  if ( VAL_TEXT == v.type && t_n->outText[t_i] ) {

    t_n->outText[t_i][0] = 0;
    v.text               = t_n->outText[t_i];
  }
  t_n->out[t_i] = v;
}

void outValue( node_ctx_t * t_n, uint8_t t_i, const value_t * t_v ) {

  if ( VAL_TEXT == t_v->type ) {

    outText( t_n, t_i, t_v->text );
    t_n->out[t_i].valid = t_v->valid;
    return;
  }
  t_n->out[t_i] = *t_v;
}

// ---------------------------------------------------------------- parameters and time

int paramIndex( const node_desc_t * t_d, const char * t_id ) {

  for ( int k = 0; k < t_d->paramCount; ++k ) {

    if ( 0 == strcmp( t_d->params[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

const param_val_t * paramGet( const node_ctx_t * t_n, const char * t_id ) {

  int k = paramIndex( t_n->desc, t_id );
  return k < 0 ? NULL : &t_n->params[k];
}

float paramNum( const node_ctx_t * t_n, const char * t_id ) {

  const param_val_t * p = paramGet( t_n, t_id );
  return p ? p->num : NAN;
}

bool paramBool( const node_ctx_t * t_n, const char * t_id ) {

  const param_val_t * p = paramGet( t_n, t_id );
  return p && 0.0f != p->num;
}

uint32_t paramColor( const node_ctx_t * t_n, const char * t_id ) {

  const param_val_t * p = paramGet( t_n, t_id );
  return p ? (uint32_t)p->num : 0;
}

const char * paramStr( const node_ctx_t * t_n, const char * t_id ) {

  const param_val_t * p = paramGet( t_n, t_id );
  return p && p->str ? p->str : "";
}

bool paramIs( const node_ctx_t * t_n, const char * t_id, const char * t_value ) {

  return 0 == strcmp( paramStr( t_n, t_id ), t_value );
}

uint32_t tickMs( const node_ctx_t * t_n ) { return t_n->tick * kTickMs; }

// ---------------------------------------------------------------- state

void nodeSetState( node_ctx_t * t_n, node_state_t t_state, const node_err_t * t_err ) {

  bool changed = t_n->status != t_state;
  t_n->status  = (uint8_t)t_state;
  if ( t_err ) {

    t_n->err    = *t_err;
    t_n->hasErr = true;
  }
  else if ( NODE_OK == t_state ) {

    t_n->hasErr = false;
  }
  if ( !changed ) {

    return;
  }
  event_t e;
  memset( &e, 0, sizeof e );
  e.kind = EVT_NODE;
  strCopy( e.a, sizeof e.a, t_n->id );
  strCopy( e.b, sizeof e.b, nodeStateName( t_state ) );
  if ( t_n->hasErr && NODE_OK != t_state ) {

    strCopy( e.errSeq, sizeof e.errSeq, t_n->err.seq );
    strCopy( e.errOp, sizeof e.errOp, t_n->err.op );
    strCopy( e.errCode, sizeof e.errCode, t_n->err.code );
    strCopy( e.msg, sizeof e.msg, t_n->err.msg );
  }
  eventsPostFull( &e );
}

void nodeFail( node_ctx_t * t_n, const char * t_code, const char * t_msg ) {

  node_err_t err;
  memset( &err, 0, sizeof err );
  strCopy( err.seq, sizeof err.seq, "node" );
  strCopy( err.code, sizeof err.code, t_code );
  strCopy( err.msg, sizeof err.msg, t_msg );
  nodeSetState( t_n, NODE_ERROR, &err );
}
