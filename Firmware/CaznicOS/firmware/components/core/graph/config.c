// config.c – Configuration document → in-memory model; checks the `format` and count `limits` rules (PLAN §4.6).
// Unknown keys are ignored (format version 1 is additive, §4.7); the JSON tree is kept for graph.get and saving.
#include "graph/config.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "graph/params.h"
#include "services/i2cbus.h"

enum { kI2cSpeedDefault = 400000, kMuxFirst = 0x70, kMuxLast = 0x77 };

static void problem( problems_t * t_p, const char * t_rule, const char * t_node, const char * t_fmt, ... )
  __attribute__( ( format( printf, 4, 5 ) ) );

static void problem( problems_t * t_p, const char * t_rule, const char * t_node, const char * t_fmt, ... ) {

  va_list ap;
  va_start( ap, t_fmt );
  problem_t * p = problemsAddV( t_p, SEV_ERROR, t_rule, t_fmt, ap );
  va_end( ap );
  problemSetWhere( p, t_node, NULL, NULL );
}

// Characters (code points) of a UTF-8 string; the limits of §4.7 count characters, not bytes.
static size_t utf8Len( const char * t_s ) {

  size_t n = 0;
  for ( ; *t_s; ++t_s ) {

    n += ( (unsigned char)*t_s & 0xC0 ) != 0x80;
  }
  return n;
}

bool configIdValid( const char * t_id ) {

  size_t n = t_id ? strlen( t_id ) : 0;
  if ( n < 1 || n > kCfgIdMax ) {

    return false;
  }
  for ( size_t k = 0; k < n; ++k ) {

    char c = t_id[k];
    if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || '-' == c ) ) {

      return false;
    }
  }
  return true;
}

// ---------------------------------------------------------------- header and I2C

static void parseHeader( config_t * t_c, problems_t * t_p ) {

  const cJSON * version = jsonGet( t_c->root, "caznic" );
  const cJSON * note    = jsonGet( t_c->root, "note" );
  if ( !cJSON_IsNumber( version ) || 1 != version->valuedouble ) {

    problem( t_p, "format", NULL, "Unsupported format version (this firmware reads \"caznic\": 1)" );
  }
  t_c->id   = jsonStr( t_c->root, "id", "" );
  t_c->name = jsonStr( t_c->root, "name", "" );
  if ( !configIdValid( t_c->id ) ) {

    problem( t_p, "format", NULL, "Configuration id \"%.40s\" must match [a-z0-9-]{1,32}", t_c->id );
  }
  if ( !t_c->name[0] || utf8Len( t_c->name ) > kCfgNameMax ) {

    problem( t_p, "format", NULL, "Name must be 1 to %d characters", kCfgNameMax );
  }
  if ( note && ( !cJSON_IsString( note ) || utf8Len( note->valuestring ) > kCfgNoteMax ) ) {

    problem( t_p, "format", NULL, "Note must be text of at most %d characters", kCfgNoteMax );
  }
}

static void parseI2c( config_t * t_c, problems_t * t_p ) {

  const cJSON * i2c = jsonGet( t_c->root, "i2c" );
  const cJSON * mux = jsonGet( i2c, "mux" );
  double        hz  = jsonNum( i2c, "speed", kI2cSpeedDefault );
  unsigned      addr;
  t_c->i2cSpeed = kI2cSpeedDefault;
  t_c->mux      = -1;
  if ( i2c && !cJSON_IsObject( i2c ) ) {

    problem( t_p, "format", NULL, "\"i2c\" must be an object" );
    return;
  }
  if ( hz < kI2cBusMinHz || hz > kI2cBusMaxHz ) {

    problem( t_p, "format", NULL, "I2C speed must be between %d and %d Hz", kI2cBusMinHz, kI2cBusMaxHz );
  }
  t_c->i2cSpeed = (uint32_t)( hz >= kI2cBusMinHz && hz <= kI2cBusMaxHz ? hz : kI2cSpeedDefault );
  if ( mux && !cJSON_IsNull( mux ) ) {

    if ( !paramAddrParse( mux, &addr ) || addr < kMuxFirst || addr > kMuxLast ) {

      problem( t_p, "format", NULL, "The I2C multiplexer must be a PCA9546 address from 0x70 to 0x77, or null" );
    }
    else {

      t_c->mux = (int16_t)addr;
    }
  }
}

// ---------------------------------------------------------------- nodes, links, settings

static void parseNode( config_t * t_c, uint16_t t_k, const cJSON * t_it, problems_t * t_p ) {

  cfg_node_t * n = &t_c->nodes[t_k];
  n->json        = t_it;
  n->id          = jsonStr( t_it, "id", "" );
  n->type        = jsonStr( t_it, "type", "" );
  n->params      = jsonGet( t_it, "params" );
  if ( !cJSON_IsObject( t_it ) || !nodeIdValid( n->id ) ) {

    problem( t_p, "format", NULL, "Invalid module id \"%.20s\" (expected [a-z][a-z0-9_]{0,15})", n->id );
  }
  else if ( 0 == strcmp( n->id, "system" ) ) {

    problem( t_p, "format", NULL, "The id \"system\" is reserved for the board itself" );  // i2c.scan's used_by
  }
  else if ( configFindNode( t_c, n->id ) < t_k ) {

    problem( t_p, "format", n->id, "Duplicate id \"%s\"", n->id );
  }
  if ( !n->type[0] ) {

    problem( t_p, "format", n->id, "Module \"%s\" has no type", n->id );
  }
  if ( n->params && !cJSON_IsObject( n->params ) ) {

    problem( t_p, "format", n->id, "\"params\" of \"%s\" must be an object", n->id );
    n->params = NULL;
  }
  n->entry = catalogFind( n->type );
}

static bool parseNodes( config_t * t_c, problems_t * t_p ) {

  const cJSON * nodes = jsonGet( t_c->root, "nodes" );
  if ( !cJSON_IsArray( nodes ) ) {

    problem( t_p, "format", NULL, "\"nodes\" must be a list" );
    return true;
  }
  int count  = cJSON_GetArraySize( nodes );
  t_c->nodes = memCalloc( ( (size_t)count + 1 ) * sizeof( cfg_node_t ), MEM_BIG );
  if ( !t_c->nodes ) {

    return false;
  }
  const cJSON * it;
  cJSON_ArrayForEach( it, nodes ) {

    t_c->nodeCount++;  // counted first so configFindNode sees earlier nodes only
    parseNode( t_c, t_c->nodeCount - 1, it, t_p );
  }
  if ( count > kMaxNodes ) {

    problem( t_p, "limits", NULL, "More than %d modules (%d)", kMaxNodes, count );
  }
  return true;
}

bool configSplitRef( const char * t_ref, char * t_node, char * t_port ) {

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

static bool splitEnd( const cJSON * t_item, char * t_node, char * t_port ) {

  return configSplitRef( cJSON_IsString( t_item ) ? t_item->valuestring : NULL, t_node, t_port );
}

static bool parseLinks( config_t * t_c, problems_t * t_p ) {

  const cJSON * links = jsonGet( t_c->root, "links" );
  if ( !cJSON_IsArray( links ) ) {

    problem( t_p, "format", NULL, "\"links\" must be a list" );
    return true;
  }
  int count  = cJSON_GetArraySize( links );
  t_c->links = memCalloc( ( (size_t)count + 1 ) * sizeof( cfg_link_t ), MEM_BIG );
  if ( !t_c->links ) {

    return false;
  }
  const cJSON * it;
  cJSON_ArrayForEach( it, links ) {

    cfg_link_t * l = &t_c->links[t_c->linkCount++];
    l->wellFormed  = cJSON_IsArray( it ) && 2 == cJSON_GetArraySize( it ) &&
                    splitEnd( it->child, l->fromNode, l->fromPort ) && splitEnd( it->child->next, l->toNode, l->toPort );
  }
  if ( count > kMaxLinks ) {

    problem( t_p, "limits", NULL, "More than %d links (%d)", kMaxLinks, count );
  }
  return true;
}

static bool parseSettings( config_t * t_c, problems_t * t_p ) {

  const cJSON * settings = jsonGet( t_c->root, "settings" );
  if ( !settings ) {

    return true;
  }
  if ( !cJSON_IsArray( settings ) ) {

    problem( t_p, "format", NULL, "\"settings\" must be a list" );
    return true;
  }
  int count     = cJSON_GetArraySize( settings );
  t_c->settings = memCalloc( ( (size_t)count + 1 ) * sizeof( cfg_setting_t ), MEM_BIG );
  if ( !t_c->settings ) {

    return false;
  }
  const cJSON * it;
  cJSON_ArrayForEach( it, settings ) {

    cfg_setting_t * s = &t_c->settings[t_c->settingCount++];
    s->node           = jsonStr( it, "node", "" );
    s->param          = jsonStr( it, "param", "" );
    s->label          = jsonStr( it, "label", "" );
    if ( !s->node[0] || !s->param[0] ) {

      problem( t_p, "format", NULL, "A setting needs \"node\" and \"param\"" );
    }
  }
  if ( count > kMaxSettings ) {

    problem( t_p, "limits", NULL, "More than %d pinned settings (%d)", kMaxSettings, count );
  }
  return true;
}

// "menu": false turns the device menu off; {"display": "<node>"} names the display it uses (graph/menu.h).
static void parseMenu( config_t * t_c, problems_t * t_p ) {

  const cJSON * m = jsonGet( t_c->root, "menu" );
  t_c->menuOn      = !cJSON_IsFalse( m );
  t_c->menuDisplay = NULL;
  if ( !m || cJSON_IsFalse( m ) ) {

    return;
  }
  const cJSON * d = jsonGet( m, "display" );
  if ( !cJSON_IsObject( m ) || ( d && !cJSON_IsString( d ) ) ) {

    problem( t_p, "format", NULL, "\"menu\" must be false or {\"display\": \"<module>\"}" );
    return;
  }
  t_c->menuDisplay = cJSON_IsString( d ) && d->valuestring[0] ? d->valuestring : NULL;
}

static int16_t portIndex( const port_desc_t * t_ports, uint8_t t_count, const char * t_id ) {

  for ( uint8_t k = 0; k < t_count; ++k ) {

    if ( 0 == strcmp( t_ports[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

// Resolves link endpoints to node and port indices (-1 where a node, its type or the port is unknown).
static void resolveLinks( config_t * t_c ) {

  for ( uint16_t k = 0; k < t_c->linkCount; ++k ) {

    cfg_link_t * l = &t_c->links[k];
    l->from        = (int16_t)( l->wellFormed ? configFindNode( t_c, l->fromNode ) : -1 );
    l->to          = (int16_t)( l->wellFormed ? configFindNode( t_c, l->toNode ) : -1 );
    const catalog_entry_t * src = l->from >= 0 ? t_c->nodes[l->from].entry : NULL;
    const catalog_entry_t * dst = l->to >= 0 ? t_c->nodes[l->to].entry : NULL;
    l->fromOut = src ? portIndex( src->desc.outputs, src->desc.outCount, l->fromPort ) : -1;
    l->toIn    = dst ? portIndex( dst->desc.inputs, dst->desc.inCount, l->toPort ) : -1;
  }
}

// ---------------------------------------------------------------- entry points

config_t * configFromJson( cJSON * t_root, problems_t * t_problems ) {

  config_t * c = memCalloc( sizeof *c, MEM_BIG );
  if ( !c ) {

    cJSON_Delete( t_root );
    return NULL;
  }
  c->root = t_root;
  parseHeader( c, t_problems );
  parseI2c( c, t_problems );
  parseMenu( c, t_problems );
  bool ok = parseNodes( c, t_problems ) && parseLinks( c, t_problems ) && parseSettings( c, t_problems );
  if ( !ok ) {

    problem( t_problems, "format", NULL, "Out of memory while reading the configuration" );
    configFree( c );
    return NULL;
  }
  resolveLinks( c );
  return c;
}

config_t * configParse( const char * t_text, size_t t_len, problems_t * t_problems ) {

  if ( t_len > kMaxConfigBytes ) {

    problem( t_problems, "format", NULL, "Configuration is %u bytes (limit %d)", (unsigned)t_len, kMaxConfigBytes );
    return NULL;
  }
  cJSON * root = jsonParse( t_text, t_len );
  if ( !cJSON_IsObject( root ) ) {

    problem( t_problems, "format", NULL, root ? "A configuration must be a JSON object" : "Not valid JSON" );
    cJSON_Delete( root );
    return NULL;
  }
  return configFromJson( root, t_problems );
}

config_t * configClone( const config_t * t_cfg ) {

  problems_t none;
  problemsInit( &none, NULL, 0 );
  cJSON * copy = cJSON_Duplicate( t_cfg->root, true );
  return copy ? configFromJson( copy, &none ) : NULL;
}

void configFree( config_t * t_cfg ) {

  if ( !t_cfg ) {

    return;
  }
  cJSON_Delete( t_cfg->root );
  memFree( t_cfg->nodes );
  memFree( t_cfg->links );
  memFree( t_cfg->settings );
  memFree( t_cfg );
}

int configFindNode( const config_t * t_cfg, const char * t_id ) {

  for ( uint16_t k = 0; k < t_cfg->nodeCount; ++k ) {

    if ( 0 == strcmp( t_cfg->nodes[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

void configSetParam( config_t * t_cfg, uint16_t t_node, const char * t_param, const cJSON * t_value ) {

  cfg_node_t * n      = &t_cfg->nodes[t_node];
  cJSON *      node   = (cJSON *)n->json;  // the tree is owned by t_cfg
  cJSON *      params = cJSON_GetObjectItemCaseSensitive( node, "params" );
  if ( !cJSON_IsObject( params ) ) {

    cJSON_DeleteItemFromObjectCaseSensitive( node, "params" );
    params = cJSON_AddObjectToObject( node, "params" );
  }
  cJSON * copy = cJSON_Duplicate( t_value, true );
  if ( cJSON_GetObjectItemCaseSensitive( params, t_param ) ) {

    cJSON_ReplaceItemInObjectCaseSensitive( params, t_param, copy );
  }
  else {

    cJSON_AddItemToObject( params, t_param, copy );
  }
  n->params = params;
}

char * configPrint( const config_t * t_cfg ) { return jsonPrint( t_cfg->root ); }
