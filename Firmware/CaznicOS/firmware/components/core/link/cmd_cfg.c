// cmd_cfg.c – Catalog and stored configurations (PLAN §6.3): catalog.get, cfg.list, cfg.read, cfg.write,
// cfg.activate, cfg.save, cfg.revert, cfg.rename, cfg.delete.
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "graph/catalog.h"
#include "graph/config.h"
#include "graph/runtime.h"
#include "link/cmds.h"
#include "link/configs.h"
#include "link/xfer.h"

enum { kListBudget = 1850 };

static err_t offerErr( proto_req_t * t_req, err_t t_err ) {

  if ( ERR_BUSY == t_err ) {

    return protoFail( t_req, t_err, "Both transfer slots are in use; finish or drop one" );
  }
  return t_err;
}

static err_t cmdCatalog( proto_req_t * t_req ) {

  char    hash[9];
  cJSON * json = catalogJson();
  char *  text = json ? jsonPrint( json ) : NULL;
  cJSON_Delete( json );
  if ( !text ) {

    return ERR_NO_MEMORY;
  }
  snprintf( hash, sizeof hash, "%08lx", (unsigned long)catalogHash() );
  err_t err = xferOfferInto( t_req->r, text, strlen( text ) );
  cJSON_AddStringToObject( t_req->r, "hash", hash );
  return offerErr( t_req, err );
}

static err_t cmdList( proto_req_t * t_req ) {

  protoSetResult( t_req, configsListJson( kListBudget ) );
  return ERR_OK;
}

static bool argId( proto_req_t * t_req, const char ** t_id ) {

  if ( !protoArgStr( t_req, "id", t_id ) ) {

    return false;
  }
  if ( !configIdValid( *t_id ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"id\" must match [a-z0-9-]{1,32}" );
    return false;
  }
  return true;
}

static err_t cmdRead( proto_req_t * t_req ) {

  const char * id;
  char *       text;
  size_t       len;
  if ( !argId( t_req, &id ) ) {

    return ERR_BAD_ARGS;
  }
  err_t err = configsReadText( id, &text, &len );
  if ( ERR_NOT_FOUND == err ) {

    return protoFail( t_req, err, "No configuration \"%s\"", id );
  }
  return ERR_OK == err ? offerErr( t_req, xferOfferInto( t_req->r, text, len ) ) : err;
}

static err_t cmdWrite( proto_req_t * t_req ) {

  char *     text;
  size_t     len;
  bool       activate = false;
  problems_t problems;
  uint32_t   gen = 0;
  if ( !protoOptBool( t_req, "activate", &activate ) ) {

    return ERR_BAD_ARGS;
  }
  err_t err = cmdTakeDocument( t_req, &text, &len );
  if ( ERR_OK != err ) {

    return err;
  }
  cmdProblemsInit( &problems );
  cJSON * dropped = NULL;
  err             = configsWrite( text, len, activate, &problems, &gen, &dropped, t_req->msg, sizeof t_req->msg );
  memFree( text );
  if ( ERR_OK == err && activate ) {

    cJSON_AddNumberToObject( t_req->r, "g", gen );
  }
  if ( dropped ) {

    cJSON_AddItemToObject( t_req->r, "dropped", dropped );  // set values that no longer fit (proposal §5.2)
  }
  return ERR_STORAGE == err ? err : cmdProblems( t_req, &problems, err );
}

static err_t cmdActivate( proto_req_t * t_req ) {

  const char * id;
  problems_t   problems;
  uint32_t     gen = 0;
  if ( !argId( t_req, &id ) ) {

    return ERR_BAD_ARGS;
  }
  cmdProblemsInit( &problems );
  err_t err = configsActivate( id, &problems, &gen );
  if ( ERR_NOT_FOUND == err ) {

    return protoFail( t_req, err, "No configuration \"%s\"", id );
  }
  if ( ERR_OK == err ) {

    cJSON_AddNumberToObject( t_req->r, "g", gen );
  }
  return cmdProblems( t_req, &problems, err );
}

static err_t cmdSave( proto_req_t * t_req ) {

  const char * id   = NULL;
  const char * name = NULL;
  uint32_t     gen  = 0;
  if ( !protoOptStr( t_req, "id", &id ) || !protoOptStr( t_req, "name", &name ) ) {

    return ERR_BAD_ARGS;
  }
  cJSON * dropped = NULL;
  err_t   err     = configsSave( id, name, &gen, &dropped, t_req->msg, sizeof t_req->msg );
  if ( ERR_OK == err ) {

    cJSON_AddStringToObject( t_req->r, "id", configsActive() );
    cJSON_AddNumberToObject( t_req->r, "g", gen );
  }
  if ( dropped ) {

    cJSON_AddItemToObject( t_req->r, "dropped", dropped );  // set values that no longer fit (proposal §5.2)
  }
  return err;
}

static err_t cmdRevert( proto_req_t * t_req ) {

  problems_t problems;
  uint32_t   gen = 0;
  cmdProblemsInit( &problems );
  err_t err = configsRevert( &problems, &gen );
  if ( ERR_NOT_FOUND == err ) {

    return protoFail( t_req, err, "There is no stored active configuration to go back to" );
  }
  if ( ERR_OK == err ) {

    cJSON_AddNumberToObject( t_req->r, "g", gen );
  }
  return cmdProblems( t_req, &problems, err );
}

static err_t cmdRename( proto_req_t * t_req ) {

  const char * id;
  const char * name  = NULL;
  const char * newId = NULL;
  if ( !argId( t_req, &id ) || !protoOptStr( t_req, "name", &name ) || !protoOptStr( t_req, "new_id", &newId ) ) {

    return ERR_BAD_ARGS;
  }
  if ( !name && !newId ) {

    return protoFail( t_req, ERR_BAD_ARGS, "Give \"name\", \"new_id\" or both" );
  }
  err_t err = configsRename( id, name, newId, t_req->msg, sizeof t_req->msg );
  return ERR_NOT_FOUND == err ? protoFail( t_req, err, "No configuration \"%s\"", id ) : err;
}

static err_t cmdDelete( proto_req_t * t_req ) {

  const char * id;
  if ( !argId( t_req, &id ) ) {

    return ERR_BAD_ARGS;
  }
  err_t err = configsDelete( id, t_req->msg, sizeof t_req->msg );
  return ERR_NOT_FOUND == err ? protoFail( t_req, err, "No stored configuration \"%s\"", id ) : err;
}

const proto_cmd_t g_cmdCfg[] = {
  { "catalog.get", cmdCatalog, 0 },
  { "cfg.list", cmdList, 0 },
  { "cfg.read", cmdRead, 0 },
  { "cfg.write", cmdWrite, PROTO_CONTROL },
  { "cfg.activate", cmdActivate, PROTO_CONTROL },
  { "cfg.save", cmdSave, PROTO_CONTROL },
  { "cfg.revert", cmdRevert, PROTO_CONTROL },
  { "cfg.rename", cmdRename, PROTO_CONTROL },
  { "cfg.delete", cmdDelete, PROTO_CONTROL },
};
const size_t g_cmdCfgCount = sizeof g_cmdCfg / sizeof g_cmdCfg[0];
