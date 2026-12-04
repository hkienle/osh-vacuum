// cmd_graph.c – The running graph (PLAN §6.3 "Running graph (preview)"): graph.get, graph.load, graph.param,
// graph.status. A load or a parameter change makes the running graph an unsaved preview.
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_code.h"
#include "graph/runtime.h"
#include "link/cmds.h"
#include "link/configs.h"
#include "link/telemetry.h"
#include "link/xfer.h"

enum { kProblemsMax = 32, kStatusBudget = 1850 };

// The problem list of the command being handled. Link task only, one command at a time: 32 problems are 7.4 kB, too
// much for the link task's stack next to a configuration or driver being compiled.
static problem_t m_cmdItems[kProblemsMax];

void cmdProblemsInit( problems_t * t_list ) { problemsInit( t_list, m_cmdItems, kProblemsMax ); }

err_t cmdProblems( proto_req_t * t_req, const problems_t * t_problems, err_t t_err ) {

  cJSON * list = jsonFromProblems( t_problems );
  if ( ERR_OK == t_err ) {

    cJSON_AddItemToObject( t_req->r, "problems", list );
    return ERR_OK;
  }
  if ( ERR_INVALID_GRAPH == t_err ) {

    protoFail( t_req, t_err, "%u problem%s", t_problems->errors, 1 == t_problems->errors ? "" : "s" );
    if ( t_problems->count ) {

      protoFail( t_req, t_err, "%s", t_problems->items[0].msg );
    }
  }
  protoSetDetails( t_req, list );
  return t_err;
}

static err_t cmdGet( proto_req_t * t_req ) {

  uint32_t gen  = 0;
  char *   text = runtimePrintLatest( &gen );
  if ( !text ) {

    return protoFail( t_req, ERR_NOT_FOUND, "No graph is running" );
  }
  err_t err = xferOfferInto( t_req->r, text, strlen( text ) );
  cJSON_AddNumberToObject( t_req->r, "g", gen );
  cJSON_AddBoolToObject( t_req->r, "preview", configsPreview() );
  return ERR_BUSY == err ? protoFail( t_req, err, "Both transfer slots are in use" ) : err;
}

static err_t cmdLoad( proto_req_t * t_req ) {

  char *     text;
  size_t     len;
  bool       dry = false;
  problems_t problems;
  uint32_t   gen = 0;
  if ( !protoOptBool( t_req, "dry", &dry ) ) {

    return ERR_BAD_ARGS;
  }
  err_t err = cmdTakeDocument( t_req, &text, &len );
  if ( ERR_OK != err ) {

    return err;
  }
  cmdProblemsInit( &problems );
  if ( dry ) {

    configsCheck( text, len, &problems );
    memFree( text );
    return cmdProblems( t_req, &problems, ERR_OK );  // a dry run reports, it does not fail
  }
  err = runtimeLoadText( text, len, &problems, &gen );
  memFree( text );
  if ( ERR_OK == err ) {

    configsSetPreview( true );
    telemetryNoteLoad( gen, "load", t_req->link );
    cJSON_AddNumberToObject( t_req->r, "g", gen );
  }
  return cmdProblems( t_req, &problems, err );
}

static err_t cmdParam( proto_req_t * t_req ) {

  const char * node;
  const char * param;
  problem_t    items[8];
  problems_t   problems;
  uint32_t     gen   = 0;
  const cJSON * value = cJSON_GetObjectItemCaseSensitive( t_req->args, "value" );
  if ( !protoArgStr( t_req, "node", &node ) || !protoArgStr( t_req, "param", &param ) ) {

    return ERR_BAD_ARGS;
  }
  if ( !value ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"value\" is missing" );
  }
  problemsInit( &problems, items, 8 );
  err_t err = runtimeParam( node, param, value, &problems, &gen );
  if ( ERR_OK == err ) {

    configsSetPreview( true );
    telemetryNoteLoad( gen, "param", t_req->link );
    cJSON_AddNumberToObject( t_req->r, "g", gen );
    return ERR_OK;
  }
  if ( ERR_BUSY == err ) {

    return protoFail( t_req, err, "A new graph is being started; try again" );
  }
  if ( ERR_NOT_FOUND == err ) {

    return protoFail( t_req, err, "No parameter \"%.20s\" on a node \"%.20s\" in the running graph", param, node );
  }
  return cmdProblems( t_req, &problems, err );
}

static cJSON * nodeStatus( const node_ctx_t * t_n ) {

  cJSON * item = cJSON_CreateObject();
  cJSON_AddStringToObject( item, "id", t_n->id );
  cJSON_AddStringToObject( item, "state", nodeStateName( (node_state_t)t_n->status ) );
  if ( t_n->hasErr ) {

    cJSON * err = cJSON_AddObjectToObject( item, "err" );
    cJSON_AddStringToObject( err, "seq", t_n->err.seq );
    cJSON_AddStringToObject( err, "op", t_n->err.op );
    cJSON_AddStringToObject( err, "code", t_n->err.code );
    cJSON_AddStringToObject( err, "msg", t_n->err.msg );
  }
  if ( t_n->periodMs ) {

    cJSON_AddNumberToObject( item, "period_ms", t_n->periodMs );
  }
  drv_code_stats_t st;
  if ( drvCodeStats( t_n, &st ) ) {  // a code block: what its polls and writes cost over the last 10 s (M23)

    cJSON * code = cJSON_AddObjectToObject( item, "code" );
    cJSON_AddNumberToObject( code, "insns", st.insns );
    cJSON_AddNumberToObject( code, "host_ms", st.hostMs );
    cJSON_AddStringToObject( code, "backend", DRV_CODE_NATIVE == st.backend ? "native" : "wasm" );
  }
  cJSON * res = cJSON_AddArrayToObject( item, "resources" );
  for ( uint8_t k = 0; k < t_n->resCount; ++k ) {

    cJSON_AddItemToArray( res, cJSON_CreateString( t_n->res[k] ) );
  }
  return item;
}

static err_t cmdStatus( proto_req_t * t_req ) {

  size_t  used  = 0;
  cJSON * nodes = cJSON_CreateArray();
  runtimeLock();
  const graph_t * g = runtimeGraph();
  cJSON_AddNumberToObject( t_req->r, "g", g ? g->gen : 0 );
  for ( uint16_t k = 0; g && k < g->count; ++k ) {

    if ( !protoBudgetAdd( nodes, nodeStatus( &g->nodes[k] ), kStatusBudget, &used ) ) {

      cJSON_AddTrueToObject( t_req->r, "truncated" );
      break;
    }
  }
  runtimeUnlock();
  cJSON_AddItemToObject( t_req->r, "nodes", nodes );
  return ERR_OK;
}

const proto_cmd_t g_cmdGraph[] = {
  { "graph.get", cmdGet, 0 },
  { "graph.load", cmdLoad, PROTO_CONTROL },
  { "graph.param", cmdParam, PROTO_CONTROL },
  { "graph.status", cmdStatus, 0 },
};
const size_t g_cmdGraphCount = sizeof g_cmdGraph / sizeof g_cmdGraph[0];
