// validate.c – Every validation rule of PLAN §4.6 over a parsed configuration (rule ids shared with the app).
// Runs in the link context only (graph.load, cfg.* and caznic-tool); allocates one scratch block per call.
#include "graph/validate.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "graph/layers.h"
#include "graph/params.h"
#include "graph/resources.h"
#include "graph/topo.h"

enum { kMaxResources = kMaxNodes * 4 };

typedef struct {
  const config_t * cfg;
  problems_t *     p;
  param_set_t      params;  // values of the node being checked
  resource_t       res[kMaxResources];
  uint16_t         resCount;
  uint16_t         drivers;
} validator_t;

static problem_t * report( validator_t * t_v, severity_t t_sev, const char * t_rule, const char * t_node,
                           const char * t_fmt, ... ) __attribute__( ( format( printf, 5, 6 ) ) );

static problem_t * report( validator_t * t_v, severity_t t_sev, const char * t_rule, const char * t_node,
                           const char * t_fmt, ... ) {

  va_list ap;
  va_start( ap, t_fmt );
  problem_t * p = problemsAddV( t_v->p, t_sev, t_rule, t_fmt, ap );
  va_end( ap );
  problemSetWhere( p, t_node, NULL, NULL );
  return p;
}

static const char * paramName( const param_desc_t * t_d ) { return jsonStr( t_d->json, "name", t_d->id ); }

// ---------------------------------------------------------------- nodes: types, parameters, expressions, resources

static void checkUnknownParams( validator_t * t_v, const cfg_node_t * t_n ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_n->params ) {

    if ( paramIndex( &t_n->entry->desc, it->string ) < 0 ) {

      problem_t * p = report( t_v, SEV_ERROR, "param", t_n->id, "Unknown parameter \"%.20s\"", it->string );
      problemSetWhere( p, t_n->id, NULL, it->string );
    }
  }
}

// Parses every parameter into t_v->params; returns false if one is invalid (reported as `param`).
static bool checkParams( validator_t * t_v, const cfg_node_t * t_n ) {

  const node_desc_t * d  = &t_n->entry->desc;
  bool                ok = true;
  paramSetInit( &t_v->params, d );
  checkUnknownParams( t_v, t_n );
  for ( uint8_t k = 0; k < d->paramCount; ++k ) {

    char why[64];
    if ( !layersParam( t_n, &d->params[k], false, &t_v->params.v[k], why, sizeof why ) ) {

      problem_t * p = report( t_v, SEV_ERROR, "param", t_n->id, "%s %s", paramName( &d->params[k] ), why );
      problemSetWhere( p, t_n->id, NULL, d->params[k].id );
      ok = false;
    }
  }
  return ok;
}

static void checkExprs( validator_t * t_v, const cfg_node_t * t_n ) {

  const node_desc_t * d = &t_n->entry->desc;
  for ( uint8_t k = 0; k < d->paramCount; ++k ) {

    uint8_t      code[kExprMaxCode];
    size_t       used = 0;
    expr_error_t err;
    if ( PT_EXPR == d->params[k].type && ERR_OK != paramCheckExpr( d, t_v->params.v[k].str, code, sizeof code, &used, &err ) ) {

      problem_t * p = report( t_v, SEV_ERROR, "expr", t_n->id, "%s: %s (column %u)", paramName( &d->params[k] ), err.msg,
                              (unsigned)err.col );
      problemSetWhere( p, t_n->id, NULL, d->params[k].id );
      problemSetPath( p, NULL, err.col );
    }
  }
}

static void claimResources( validator_t * t_v, const cfg_node_t * t_n ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_n->entry->desc.resources ) {

    resource_t * r = &t_v->res[t_v->resCount];
    if ( t_v->resCount < kMaxResources &&
         resourceExpand( it->valuestring, &t_n->entry->desc, t_v->params.v, r->name, sizeof r->name ) ) {

      r->node = t_n->id;
      t_v->resCount++;
    }
  }
}

static void checkNodes( validator_t * t_v ) {

  for ( uint16_t k = 0; k < t_v->cfg->nodeCount; ++k ) {

    const cfg_node_t * n = &t_v->cfg->nodes[k];
    if ( !n->entry ) {

      bool drv = 0 == strncmp( n->type, "drv:", 4 );
      report( t_v, SEV_ERROR, "unknown_type", n->id,
              drv ? "Driver \"%.24s\" is not installed" : "Unknown module type \"%.24s\"", drv ? n->type + 4 : n->type );
      continue;
    }
    t_v->drivers += n->entry->isDriver;
    if ( checkParams( t_v, n ) ) {

      checkExprs( t_v, n );
      claimResources( t_v, n );
    }
  }
  if ( t_v->drivers > kMaxDriverNodes ) {

    report( t_v, SEV_ERROR, "limits", NULL, "More than %d devices on Qwiic and J40 (%u)", kMaxDriverNodes, t_v->drivers );
  }
}

// ---------------------------------------------------------------- code blocks

// "wasm" or "native" for a code package's node type (its descriptor's driver.code), NULL for any other type. The
// graph layer reads the descriptor, not the driver model, which belongs to a higher layer.
static const char * codeBackend( const catalog_entry_t * t_e ) {

  const cJSON * code = t_e && t_e->isDriver ? jsonGet( jsonGet( t_e->json, "driver" ), "code" ) : NULL;
  return code ? jsonStr( code, "backend", "" ) : NULL;
}

// M23 contract §2.8: at most kMaxCodeNodes code blocks of at most kMaxCodePackages packages (the VM's instance and
// module limits), and a package that runs natively once (its globals are its one instance).
static void checkCode( validator_t * t_v ) {

  const catalog_entry_t * pkgs[kMaxNodes];
  bool                    told[kMaxNodes] = { false };
  uint16_t                count = 0, nodes = 0;
  for ( uint16_t k = 0; k < t_v->cfg->nodeCount; ++k ) {

    const cfg_node_t * n       = &t_v->cfg->nodes[k];
    const char *       backend = codeBackend( n->entry );
    uint16_t           j       = 0;
    if ( !backend ) {

      continue;
    }
    nodes++;
    while ( j < count && pkgs[j] != n->entry ) {

      j++;
    }
    if ( j == count ) {

      pkgs[count++] = n->entry;
    }
    else if ( 0 == strcmp( backend, "native" ) && !told[j] ) {

      told[j] = true;
      report( t_v, SEV_ERROR, "limits", n->id, "%.31s runs natively and can be used once", n->type );
    }
  }
  if ( nodes > kMaxCodeNodes ) {

    report( t_v, SEV_ERROR, "limits", NULL, "More than %d code blocks (%u)", kMaxCodeNodes, nodes );
  }
  if ( count > kMaxCodePackages ) {

    report( t_v, SEV_ERROR, "limits", NULL, "More than %d code packages (%u)", kMaxCodePackages, count );
  }
}

// ---------------------------------------------------------------- links

static const port_desc_t * linkOutput( const config_t * t_c, const cfg_link_t * t_l ) {

  return t_l->fromOut >= 0 ? &t_c->nodes[t_l->from].entry->desc.outputs[t_l->fromOut] : NULL;
}

static const port_desc_t * linkInput( const config_t * t_c, const cfg_link_t * t_l ) {

  return t_l->toIn >= 0 ? &t_c->nodes[t_l->to].entry->desc.inputs[t_l->toIn] : NULL;
}

// Reports an unresolved end unless its node's type is unknown (already reported as unknown_type).
static void checkEnd( validator_t * t_v, int16_t t_node, int16_t t_port, const char * t_id, const char * t_portId,
                      const char * t_what ) {

  if ( t_port >= 0 || ( t_node >= 0 && !t_v->cfg->nodes[t_node].entry ) ) {

    return;
  }
  problem_t * p = report( t_v, SEV_ERROR, "port", t_id, "No %s \"%s.%s\"", t_what, t_id, t_portId );
  problemSetWhere( p, t_node >= 0 ? t_id : NULL, t_portId, NULL );
}

static bool sameTarget( const cfg_link_t * t_a, const cfg_link_t * t_b ) {

  return t_a->toIn >= 0 && t_a->to == t_b->to && t_a->toIn == t_b->toIn;
}

static void checkFanIn( validator_t * t_v, uint16_t t_k ) {

  const cfg_link_t * l     = &t_v->cfg->links[t_k];
  uint16_t           count = 0;
  for ( uint16_t k = 0; k < t_v->cfg->linkCount; ++k ) {

    if ( sameTarget( &t_v->cfg->links[k], l ) ) {

      if ( k < t_k ) {

        return;  // reported once, at the first link into the input
      }
      count++;
    }
  }
  if ( count > 1 ) {

    problem_t * p = report( t_v, SEV_ERROR, "fan_in", l->toNode, "%s.%s has %u links (only one allowed)", l->toNode, l->toPort,
                            count );
    problemSetWhere( p, l->toNode, l->toPort, NULL );
  }
}

static void checkLinks( validator_t * t_v ) {

  for ( uint16_t k = 0; k < t_v->cfg->linkCount; ++k ) {

    const cfg_link_t * l = &t_v->cfg->links[k];
    if ( !l->wellFormed ) {

      report( t_v, SEV_ERROR, "port", NULL, "Link %u is not of the form [\"node.output\", \"node.input\"]", k + 1 );
      continue;
    }
    checkEnd( t_v, l->from, l->fromOut, l->fromNode, l->fromPort, "output" );
    checkEnd( t_v, l->to, l->toIn, l->toNode, l->toPort, "input" );
    const port_desc_t * out = linkOutput( t_v->cfg, l );
    const port_desc_t * in  = linkInput( t_v->cfg, l );
    if ( out && in && !valueConvertible( (val_type_t)out->type, (val_type_t)in->type ) ) {

      problem_t * p = report( t_v, SEV_ERROR, "type", l->toNode, "%s cannot feed %s (%s.%s to %s.%s)",
                              valueTypeName( (val_type_t)out->type ), valueTypeName( (val_type_t)in->type ), l->fromNode,
                              l->fromPort, l->toNode, l->toPort );
      problemSetWhere( p, l->toNode, l->toPort, NULL );
    }
    checkFanIn( t_v, k );
  }
}

// ---------------------------------------------------------------- cycles

bool validateIsDelay( const config_t * t_cfg, uint16_t t_k ) {

  const catalog_entry_t * e = t_cfg->nodes[t_k].entry;
  return e && e->vt && e->vt->post;
}

// Resolved links as ordering edges; returns the count.
static uint16_t edges( const config_t * t_c, topo_edge_t * t_out ) {

  uint16_t n = 0;
  for ( uint16_t k = 0; k < t_c->linkCount; ++k ) {

    const cfg_link_t * l = &t_c->links[k];
    if ( l->fromOut >= 0 && l->toIn >= 0 ) {

      t_out[n++] = ( topo_edge_t ){ (uint16_t)l->from, (uint16_t)l->to };
    }
  }
  return n;
}

uint16_t validateOrder( const config_t * t_cfg, uint16_t * t_order ) {

  topo_edge_t  e[kMaxLinks];
  bool         delay[kMaxNodes];
  const char * ids[kMaxNodes];
  if ( t_cfg->nodeCount > kMaxNodes || t_cfg->linkCount > kMaxLinks ) {

    return 0;
  }
  for ( uint16_t k = 0; k < t_cfg->nodeCount; ++k ) {

    delay[k] = validateIsDelay( t_cfg, k );
    ids[k]   = t_cfg->nodes[k].id;
  }
  return topoOrder( t_cfg->nodeCount, e, edges( t_cfg, e ), delay, ids, t_order );
}

// A node on a cycle: of the nodes Kahn could not place, repeatedly drop those without a counted edge to another
// unplaced node (they only hang below a cycle); the first remaining node lies on a cycle.
static int cycleNode( const config_t * t_c, const uint16_t * t_order, uint16_t t_placed ) {

  bool        left[kMaxNodes];
  topo_edge_t e[kMaxLinks];
  uint16_t    ne = edges( t_c, e );
  for ( uint16_t k = 0; k < t_c->nodeCount; ++k ) {

    left[k] = true;
  }
  for ( uint16_t k = 0; k < t_placed; ++k ) {

    left[t_order[k]] = false;
  }
  for ( bool changed = true; changed; ) {

    changed = false;
    for ( uint16_t k = 0; k < t_c->nodeCount; ++k ) {

      bool feeds = false;
      for ( uint16_t j = 0; j < ne && left[k] && !feeds; ++j ) {

        feeds = e[j].from == k && left[e[j].to] && !validateIsDelay( t_c, e[j].to );
      }
      changed |= left[k] && !feeds;
      left[k] = left[k] && feeds;
    }
  }
  for ( uint16_t k = 0; k < t_c->nodeCount; ++k ) {

    if ( left[k] ) {

      return k;
    }
  }
  return -1;
}

static void checkCycles( validator_t * t_v ) {

  uint16_t order[kMaxNodes];
  if ( t_v->cfg->nodeCount > kMaxNodes || t_v->cfg->linkCount > kMaxLinks ) {

    return;  // already a `limits` error; the order would not fit
  }
  uint16_t placed = validateOrder( t_v->cfg, order );
  if ( placed < t_v->cfg->nodeCount ) {

    int k = cycleNode( t_v->cfg, order, placed );
    report( t_v, SEV_ERROR, "cycle", k >= 0 ? t_v->cfg->nodes[k].id : NULL,
            "Feedback loop without a \"Previous value\" or \"Remember\" module" );
  }
}

// ---------------------------------------------------------------- settings and warnings

static void checkSettings( validator_t * t_v ) {

  for ( uint16_t k = 0; k < t_v->cfg->settingCount; ++k ) {

    const cfg_setting_t * s = &t_v->cfg->settings[k];
    int                   n = configFindNode( t_v->cfg, s->node );
    const catalog_entry_t * e = n >= 0 ? t_v->cfg->nodes[n].entry : NULL;
    if ( s->node[0] && ( n < 0 || ( e && paramIndex( &e->desc, s->param ) < 0 ) ) ) {

      problem_t * p = report( t_v, SEV_ERROR, "setting", s->node, "Setting %.16s.%.16s does not exist", s->node, s->param );
      problemSetWhere( p, n >= 0 ? s->node : NULL, NULL, s->param );
    }
  }
}

static bool hasOutgoing( const config_t * t_c, uint16_t t_k ) {

  for ( uint16_t j = 0; j < t_c->linkCount; ++j ) {

    if ( t_c->links[j].from == t_k ) {

      return true;
    }
  }
  return false;
}

// The link into input t_port of node t_k, or NULL.
static const cfg_link_t * linkInto( const config_t * t_c, uint16_t t_k, const char * t_port ) {

  for ( uint16_t j = 0; j < t_c->linkCount; ++j ) {

    if ( t_c->links[j].to == t_k && 0 == strcmp( t_c->links[j].toPort, t_port ) ) {

      return &t_c->links[j];
    }
  }
  return NULL;
}

static void warnMotor( validator_t * t_v ) {

  const config_t * c     = t_v->cfg;
  int              motor = -1;
  for ( uint16_t k = 0; k < c->nodeCount && motor < 0; ++k ) {

    motor = 0 == strcmp( c->nodes[k].type, "motor" ) ? k : -1;
  }
  if ( motor < 0 ) {

    report( t_v, SEV_WARNING, "no_motor", NULL, "No motor module: the vacuum will not run" );
    return;
  }
  const cfg_link_t * speed = linkInto( c, (uint16_t)motor, "speed" );
  const catalog_entry_t * src = speed && speed->from >= 0 ? c->nodes[speed->from].entry : NULL;
  if ( !linkInto( c, (uint16_t)motor, "enable" ) && src && 0 == strcmp( src->desc.category, "constant" ) ) {

    report( t_v, SEV_WARNING, "motor_always_on", c->nodes[motor].id,
            "The motor runs whenever the device is armed: \"enable\" is not connected and the speed is a constant" );
  }
}

// The bus runs at the configured clock, lowered to the slowest device of the graph (as iosched applies it). A driver
// whose sequences only fit their time budgets at a faster clock would overrun them.
static void warnBusSpeed( validator_t * t_v ) {

  const config_t * c  = t_v->cfg;
  uint32_t         hz = c->i2cSpeed;
  for ( uint16_t k = 0; k < c->nodeCount; ++k ) {

    const catalog_entry_t * e = c->nodes[k].entry;
    hz                        = e && e->busMaxHz && e->busMaxHz < hz ? e->busMaxHz : hz;
  }
  for ( uint16_t k = 0; k < c->nodeCount; ++k ) {

    const catalog_entry_t * e = c->nodes[k].entry;
    if ( e && e->isDriver && e->busMinHz > hz ) {

      report( t_v, SEV_WARNING, "i2c_speed", c->nodes[k].id,
              "\"%s\" needs the I2C bus at %u kHz or faster to keep its timing; it runs at %u kHz", c->nodes[k].id,
              (unsigned)( e->busMinHz / 1000 ), (unsigned)( hz / 1000 ) );
    }
  }
}

static bool isDisplay( const cfg_node_t * t_n ) {

  return t_n->entry && jsonGet( jsonGet( t_n->entry->json, "driver" ), "display" );
}

// The device menu (graph/menu.h): its display must be a display; with a display, PLUS + MINUS held for 2 s open the
// menu. `pressed` and `down` of PLUS or MINUS react as soon as the buttons go down, so a step wired to them also runs
// for the chord; `click` and `long` do not (the Button node holds them back for the menu).
static void warnMenu( validator_t * t_v ) {

  const config_t * c        = t_v->cfg;
  bool             displays = false;
  for ( uint16_t k = 0; k < c->nodeCount; ++k ) {

    displays = displays || isDisplay( &c->nodes[k] );
  }
  if ( c->menuDisplay ) {

    int k = configFindNode( c, c->menuDisplay );
    if ( k < 0 || !isDisplay( &c->nodes[k] ) ) {

      report( t_v, SEV_WARNING, "menu_display", NULL, "The device menu's display \"%s\" is no display module of this configuration",
              c->menuDisplay );
    }
  }
  if ( !c->menuOn || !displays ) {

    return;
  }
  for ( uint16_t j = 0; j < c->linkCount; ++j ) {

    const cfg_link_t * l = &c->links[j];
    const cfg_node_t * n = l->from >= 0 ? &c->nodes[l->from] : NULL;
    if ( !n || 0 != strcmp( n->type, "button" ) ||
         ( 0 != strcmp( l->fromPort, "pressed" ) && 0 != strcmp( l->fromPort, "down" ) ) ) {

      continue;
    }
    const char * which = jsonStr( n->params, "button", "trig" );
    if ( 0 == strcmp( which, "plus" ) || 0 == strcmp( which, "minus" ) ) {

      report( t_v, SEV_WARNING, "menu_buttons", n->id,
              "\"%s.%s\" also reacts to PLUS + MINUS held for the device menu: use \"click\" or \"long\"", n->id,
              l->fromPort );
    }
  }
}

static void addWarnings( validator_t * t_v ) {

  const config_t * c      = t_v->cfg;
  double           railMa = 0;
  for ( uint16_t k = 0; k < c->nodeCount; ++k ) {

    const catalog_entry_t * e = c->nodes[k].entry;
    if ( e && e->desc.outCount > 0 && !e->desc.sideEffect && !hasOutgoing( c, k ) ) {

      report( t_v, SEV_WARNING, "unused_output", c->nodes[k].id, "\"%s\" has no outgoing links", c->nodes[k].id );
    }
    if ( e ) {  // every type with a module on Qwiic or J40: drivers and native Qwiic types (their "driver" block)

      static const char * const kBuses[] = { "i2c", "spi", "uart" };
      const cJSON *             drv       = cJSON_GetObjectItemCaseSensitive( e->json, "driver" );
      for ( size_t b = 0; b < sizeof kBuses / sizeof kBuses[0]; ++b ) {

        railMa += jsonNum( cJSON_GetObjectItemCaseSensitive( drv, kBuses[b] ), "current_ma", 0 );
      }
    }
  }
  warnMotor( t_v );
  warnBusSpeed( t_v );
  warnMenu( t_v );
  if ( railMa > kRailBudgetMa ) {

    report( t_v, SEV_WARNING, "rail_budget", NULL, "Modules on Qwiic and J40 draw about %.0f mA (3V3_EXT budget %d mA)", railMa,
            kRailBudgetMa );
  }
}

// ---------------------------------------------------------------- entry point

bool validateConfig( const config_t * t_cfg, problems_t * t_problems ) {

  uint16_t      errors = t_problems->errors;
  validator_t * v      = memCalloc( sizeof *v, MEM_BIG );
  if ( !v ) {

    problemsAdd( t_problems, SEV_ERROR, "format", "Out of memory while validating" );
    return false;
  }
  v->cfg = t_cfg;
  v->p   = t_problems;
  checkNodes( v );
  checkCode( v );
  checkLinks( v );
  checkCycles( v );
  resourcesCheck( v->res, v->resCount, t_cfg->mux, t_problems );
  checkSettings( v );
  addWarnings( v );
  memFree( v );
  return t_problems->errors == errors;
}
