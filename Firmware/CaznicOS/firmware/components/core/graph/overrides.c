// overrides.c – Forced port values: at most kMaxOverrides entries, session state only (never stored).
// Entries are found by "node.port" text so they survive a hot swap when the port still exists.
#include "graph/overrides.h"

#include <string.h>

#include "base/json.h"

typedef struct {
  bool     used;
  bool     output;
  char     node[kIdMax + 1];
  char     port[kIdMax + 1];
  int16_t  nodeIndex;  // in the bound graph
  int16_t  portIndex;
  uint8_t  type;       // val_type_t of the port when the value was set
  value_t  value;
  char     text[kTextMax + 1];
  uint32_t untilTick;
} override_t;

static override_t m_ovr[kMaxOverrides];

void overridesReset( void ) { memset( m_ovr, 0, sizeof m_ovr ); }

// Splits "node.port"; false if malformed.
static bool split( const char * t_ref, char * t_node, char * t_port ) {

  const char * dot = t_ref ? strchr( t_ref, '.' ) : NULL;
  size_t       n   = dot ? (size_t)( dot - t_ref ) : 0;
  if ( !dot || n < 1 || n > kIdMax || !dot[1] || strlen( dot + 1 ) > kIdMax ) {

    return false;
  }
  memcpy( t_node, t_ref, n );
  t_node[n] = 0;
  strCopy( t_port, kIdMax + 1, dot + 1 );
  return true;
}

// Resolves an entry's node and port in t_g; false if they do not exist or the type changed.
static bool locate( const graph_t * t_g, override_t * t_o ) {

  int k = graphFindNode( t_g, t_o->node );
  if ( k < 0 ) {

    return false;
  }
  const node_ctx_t * n   = &t_g->nodes[k];
  int                out = graphOutputIndex( n, t_o->port );
  int                in  = out < 0 ? graphInputIndex( n, t_o->port ) : -1;
  t_o->nodeIndex         = (int16_t)k;
  t_o->output            = out >= 0;
  t_o->portIndex         = (int16_t)( out >= 0 ? out : in );
  return t_o->portIndex >= 0;
}

static uint8_t portType( const graph_t * t_g, const override_t * t_o ) {

  const node_desc_t * d = t_g->nodes[t_o->nodeIndex].desc;
  return t_o->output ? d->outputs[t_o->portIndex].type : d->inputs[t_o->portIndex].type;
}

// Recomputes the node's "has overridden outputs" flag.
static void refreshFlag( graph_t * t_g, int16_t t_node ) {

  bool any = false;
  for ( int k = 0; k < kMaxOverrides; ++k ) {

    any |= m_ovr[k].used && m_ovr[k].output && m_ovr[k].nodeIndex == t_node;
  }
  t_g->nodes[t_node].ovrOut = any;
}

static void bind( graph_t * t_g, override_t * t_o ) {

  if ( t_o->output ) {

    t_g->nodes[t_o->nodeIndex].ovrOut = true;
  }
  else {

    t_g->nodes[t_o->nodeIndex].in[t_o->portIndex].ovr = &t_o->value;
  }
}

static void drop( graph_t * t_g, override_t * t_o ) {

  t_o->used = false;
  if ( !t_g ) {

    return;
  }
  if ( t_o->output ) {

    refreshFlag( t_g, t_o->nodeIndex );
  }
  else {

    t_g->nodes[t_o->nodeIndex].in[t_o->portIndex].ovr = NULL;
  }
}

static override_t * find( const char * t_node, const char * t_port ) {

  for ( int k = 0; k < kMaxOverrides; ++k ) {

    if ( m_ovr[k].used && 0 == strcmp( m_ovr[k].node, t_node ) && 0 == strcmp( m_ovr[k].port, t_port ) ) {

      return &m_ovr[k];
    }
  }
  return NULL;
}

static override_t * freeSlot( void ) {

  for ( int k = 0; k < kMaxOverrides; ++k ) {

    if ( !m_ovr[k].used ) {

      return &m_ovr[k];
    }
  }
  return NULL;
}

err_t overridesSet( graph_t * t_g, const char * t_port, const cJSON * t_value, uint32_t t_untilTick ) {

  override_t o;
  memset( &o, 0, sizeof o );
  if ( !t_g || !split( t_port, o.node, o.port ) || !locate( t_g, &o ) ) {

    return ERR_NOT_FOUND;
  }
  o.type = portType( t_g, &o );
  if ( !t_value || !jsonToValue( t_value, (val_type_t)o.type, &o.value, o.text ) ) {

    return ERR_BAD_ARGS;
  }
  override_t * slot = find( o.node, o.port );
  slot              = slot ? slot : freeSlot();
  if ( !slot ) {

    return ERR_BUSY;
  }
  o.used      = true;
  o.untilTick = t_untilTick;
  *slot       = o;
  if ( VAL_TEXT == o.type ) {

    slot->value.text = slot->text;  // the copy must point at its own buffer
  }
  bind( t_g, slot );
  return ERR_OK;
}

bool overridesClear( graph_t * t_g, const char * t_port ) {

  char node[kIdMax + 1], port[kIdMax + 1];
  bool cleared = false;
  bool all     = NULL == t_port;
  if ( !all && !split( t_port, node, port ) ) {

    return false;
  }
  for ( int k = 0; k < kMaxOverrides; ++k ) {

    if ( m_ovr[k].used && ( all || ( 0 == strcmp( m_ovr[k].node, node ) && 0 == strcmp( m_ovr[k].port, port ) ) ) ) {

      drop( t_g, &m_ovr[k] );
      cleared = true;
    }
  }
  return cleared;
}

void overridesExpire( graph_t * t_g, uint32_t t_tick ) {

  for ( int k = 0; k < kMaxOverrides; ++k ) {

    if ( m_ovr[k].used && (int32_t)( t_tick - m_ovr[k].untilTick ) >= 0 ) {

      drop( t_g, &m_ovr[k] );
    }
  }
}

void overridesBind( graph_t * t_g ) {

  for ( int k = 0; k < kMaxOverrides; ++k ) {

    override_t * o    = &m_ovr[k];
    uint8_t      type = o->type;
    if ( o->used && ( !t_g || !locate( t_g, o ) || portType( t_g, o ) != type ) ) {

      o->used = false;
    }
    else if ( o->used ) {

      bind( t_g, o );
    }
  }
}

void overridesApplyOutputs( node_ctx_t * t_n ) {

  for ( int k = 0; k < kMaxOverrides; ++k ) {

    const override_t * o = &m_ovr[k];
    if ( o->used && o->output && o->nodeIndex == (int16_t)t_n->index ) {

      outValue( t_n, (uint8_t)o->portIndex, &o->value );
    }
  }
}
