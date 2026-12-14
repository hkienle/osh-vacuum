// configs.c – The configuration store on top of storage.c and the runtime. A cache of the stored files (id, name,
// note, size, CRC) answers cfg.list without reading every file; the built-in default is listed unless a stored
// `default` overrides it.
#include "link/configs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/codec.h"
#include "base/events.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "graph/config.h"
#include "graph/runtime.h"
#include "graph/validate.h"
#include "link/device.h"
#include "link/proto.h"
#include "link/setvals.h"
#include "link/telemetry.h"
#include "nodes/nodes.h"
#include "services/remember.h"
#include "services/safety.h"
#include "services/storage.h"

enum { kNoteListMax = 80, kProblemsMax = 8 };

typedef struct {
  char     id[kCfgIdMax + 1];
  char     name[kCfgNameMax + 1];
  char     note[kNoteListMax + 1];
  uint32_t size;
  uint32_t crc;
} entry_t;

static const char kEmptyConfig[] = "{\"caznic\":1,\"id\":\"empty\",\"name\":\"Empty\",\"nodes\":[],\"links\":[]}";

static entry_t  m_entries[kMaxConfigs];
static uint8_t  m_entryCount;
static char     m_active[kCfgIdMax + 1];
static bool     m_preview;
static bool     m_revertArmed;
static uint32_t m_revertAtMs;
static bool     m_prunePending;              // kept values to prune once generation m_pruneGen runs
static uint32_t m_pruneGen;
static char     m_pruneId[kCfgIdMax + 1];    // … against this configuration's stored document ("": stale ids only)

// ---------------------------------------------------------------- cache

static int findEntry( const char * t_id ) {

  for ( int k = 0; k < m_entryCount; ++k ) {

    if ( 0 == strcmp( m_entries[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

static void fillEntry( entry_t * t_e, const char * t_id, const char * t_text, size_t t_len ) {

  cJSON * root = jsonParse( t_text, t_len );
  memset( t_e, 0, sizeof *t_e );
  strCopy( t_e->id, sizeof t_e->id, t_id );
  strCopy( t_e->name, sizeof t_e->name, jsonStr( root, "name", t_id ) );
  strCopy( t_e->note, sizeof t_e->note, jsonStr( root, "note", "" ) );
  t_e->size = (uint32_t)t_len;
  t_e->crc  = codecCrc32( 0, t_text, t_len );
  cJSON_Delete( root );
}

static int cmpEntries( const void * t_a, const void * t_b ) {

  return strcmp( ( (const entry_t *)t_a )->id, ( (const entry_t *)t_b )->id );
}

static void cacheStore( const char * t_id, const char * t_text, size_t t_len ) {

  int k = findEntry( t_id );
  if ( k < 0 && m_entryCount < kMaxConfigs ) {

    k = m_entryCount++;
  }
  if ( k >= 0 ) {

    fillEntry( &m_entries[k], t_id, t_text, t_len );
    qsort( m_entries, m_entryCount, sizeof m_entries[0], cmpEntries );
  }
}

static void cacheRemove( const char * t_id ) {

  int k = findEntry( t_id );
  if ( k >= 0 ) {

    memmove( &m_entries[k], &m_entries[k + 1], ( m_entryCount - k - 1u ) * sizeof m_entries[0] );
    m_entryCount--;
  }
}

static void cacheOne( void * t_ctx, const char * t_id, size_t t_size ) {

  (void)t_ctx;
  (void)t_size;
  char * text;
  size_t len;
  if ( configIdValid( t_id ) && ERR_OK == storageRead( kStorageCfgDir, t_id, kMaxConfigBytes, &text, &len ) ) {

    cacheStore( t_id, text, len );
    memFree( text );
  }
}

void configsInit( void ) {

  m_entryCount  = 0;
  m_active[0]   = 0;
  m_preview      = false;
  m_revertArmed  = false;
  m_prunePending = false;
  storageList( kStorageCfgDir, cacheOne, NULL );
}

static void setActive( const char * t_id, bool t_store ) {

  strCopy( m_active, sizeof m_active, t_id );
  if ( t_store && ERR_OK != storageActiveSet( t_id ) ) {

    logWrite( HAL_LOG_WARN, "The active configuration could not be stored" );
  }
}

void configsSetPreview( bool t_on ) {

  m_preview = t_on;
  safetySetPreview( t_on );  // ending it also ends the arm and the hold of an unattended preview
  if ( !t_on ) {

    m_revertArmed = false;
  }
}
// ---------------------------------------------------------------- kept values

// True if configuration t_id is stored (or is the built-in default).
static bool storedId( const char * t_id ) {

  const core_file_t * def = devicePlatform()->defaultConfig;
  return findEntry( t_id ) >= 0 || ( 0 == strcmp( t_id, kBuiltinConfigId ) && def && def->len );
}

typedef struct {
  const char *    id;       // the configuration pruned against its document
  const cJSON *   nodes;    // … its "nodes" (NULL: not readable, its entries stay)
  const graph_t * running;  // the running graph (its nodes still keep values)
} prune_t;

static bool keeps( const cJSON * t_nodes, const char * t_node ) {

  const cJSON * n;
  cJSON_ArrayForEach( n, t_nodes ) {

    if ( 0 == strcmp( jsonStr( n, "id", "" ), t_node ) ) {

      return nodeKeepsValue( jsonStr( n, "type", "" ), jsonGet( n, "params" ) );
    }
  }
  return false;
}

// An entry stays while its configuration is stored or runs, and, for the pruned configuration, while its node keeps
// a value in the stored document or in the running graph.
static bool keepEntry( const char * t_cfg, const char * t_node, void * t_ctx ) {

  const prune_t * p       = t_ctx;
  const char *    running = p->running && p->running->cfg->id ? p->running->cfg->id : "";
  bool            runs    = 0 == strcmp( t_cfg, running );
  if ( !runs && !storedId( t_cfg ) ) {

    return false;  // a preview that was never stored
  }
  if ( !p->nodes || 0 != strcmp( t_cfg, p->id ) || keeps( p->nodes, t_node ) ) {

    return true;
  }
  return runs && keeps( jsonGet( p->running->cfg->root, "nodes" ), t_node );
}

// Drops the kept values of nodes that left configuration m_pruneId and of previews that were never stored.
static void prune( void ) {

  char *  text = NULL;
  size_t  len  = 0;
  cJSON * root = m_pruneId[0] && ERR_OK == configsReadText( m_pruneId, &text, &len ) ? jsonParse( text, len ) : NULL;
  memFree( text );
  runtimeLock();
  prune_t p = { .id = m_pruneId, .nodes = jsonGet( root, "nodes" ), .running = runtimeGraph() };
  rememberPrune( keepEntry, &p );
  runtimeUnlock();
  cJSON_Delete( root );
  m_prunePending = false;
}

// Prunes once the graph of generation t_gen runs (0: the running one): the nodes that left are stopped then (a Timer
// keeps its total as it stops) and write no more.
static void schedulePrune( const char * t_id, uint32_t t_gen ) {

  if ( m_prunePending && 0 != strcmp( m_pruneId, t_id ) ) {

    prune();  // an earlier one still waits: done now, as well as it can be
  }
  m_prunePending = true;
  m_pruneGen     = t_gen ? t_gen : runtimeGeneration();
  strCopy( m_pruneId, sizeof m_pruneId, t_id );
}

// ---------------------------------------------------------------- running a document

static err_t runText( const char * t_text, size_t t_len, problems_t * t_problems, uint32_t * t_gen, const char * t_by,
                      runtime_start_t t_start ) {

  uint32_t gen = 0;
  err_t    err = runtimeLoadTextAs( t_text, t_len, t_start, t_problems, &gen );
  if ( ERR_OK == err ) {

    telemetryNoteLoad( gen, t_by, -1 );
  }
  if ( t_gen ) {

    *t_gen = gen;
  }
  return err;
}

err_t configsReload( const char * t_by, problems_t * t_problems, uint32_t * t_gen ) {

  uint32_t gen  = 0;
  char *   text = runtimePrintLatest( &gen );
  if ( !text ) {

    return ERR_NOT_FOUND;
  }
  err_t err = runText( text, strlen( text ), t_problems, t_gen, t_by, RUNTIME_CARRY );
  memFree( text );
  return err;
}

err_t configsReadText( const char * t_id, char ** t_text, size_t * t_len ) {

  err_t err = storageRead( kStorageCfgDir, t_id, kMaxConfigBytes, t_text, t_len );
  const core_file_t * def = devicePlatform()->defaultConfig;
  if ( ERR_NOT_FOUND == err && 0 == strcmp( t_id, kBuiltinConfigId ) && def && def->len ) {

    *t_text = memAlloc( def->len + 1, MEM_BIG );
    if ( !*t_text ) {

      return ERR_NO_MEMORY;
    }
    memcpy( *t_text, def->text, def->len );
    ( *t_text )[def->len] = 0;
    *t_len                = def->len;
    return ERR_OK;
  }
  return err;
}

err_t configsLoadFallback( const char * t_why ) {

  problem_t  items[kProblemsMax];
  problems_t problems;
  problemsInit( &problems, items, kProblemsMax );
  const core_file_t * def = devicePlatform()->defaultConfig;
  setvalsUse( kBuiltinConfigId );
  err_t err = def && def->len ? runText( def->text, def->len, &problems, NULL, "boot", RUNTIME_FRESH ) : ERR_NOT_FOUND;
  if ( ERR_OK != err ) {

    char note[kBootNoteMax];
    snprintf( note, sizeof note, "%s%sthe built-in default configuration did not load (%s)", t_why ? t_why : "",
              t_why ? "; " : "", problems.count ? items[0].msg : errName( err ) );
    deviceSetBootNote( note );
    logWrite( HAL_LOG_ERROR, "%s", note );
    setvalsUse( "" );
    runText( kEmptyConfig, sizeof kEmptyConfig - 1, &problems, NULL, "boot", RUNTIME_FRESH );
    setActive( "", false );
  }
  else {

    setActive( kBuiltinConfigId, false );
    if ( t_why ) {

      deviceSetBootNote( t_why );
      logWrite( HAL_LOG_WARN, "%s", t_why );
    }
  }
  configsSetPreview( false );
  schedulePrune( "", 0 );
  return err;
}

void configsBoot( bool t_safeMode ) {

  problem_t  items[kProblemsMax];
  problems_t problems;
  char       id[kCfgIdMax + 1] = kBuiltinConfigId;
  uint32_t   gen;
  if ( t_safeMode ) {

    problemsInit( &problems, items, kProblemsMax );
    setvalsUse( "" );
    runText( kEmptyConfig, sizeof kEmptyConfig - 1, &problems, NULL, "boot", RUNTIME_FRESH );
    setActive( "", false );
    configsSetPreview( false );
    return;
  }
  if ( ERR_OK != storageActiveGet( id, sizeof id ) || !configIdValid( id ) ) {

    strCopy( id, sizeof id, kBuiltinConfigId );
  }
  problemsInit( &problems, items, kProblemsMax );
  if ( ERR_OK == configsActivate( id, &problems, &gen ) ) {

    return;
  }
  char why[kBootNoteMax];
  // A long problem text is cut to fit; checking the length tells GCC the cut is expected.
  if ( snprintf( why, sizeof why, "The stored configuration \"%s\" did not start (%s); the built-in default runs instead",
                 id, problems.count ? items[0].msg : "it could not be read" ) >= (int)sizeof why ) {

    why[sizeof why - 1] = '\0';
  }
  configsLoadFallback( why );
}

// ---------------------------------------------------------------- queries

const char * configsActive( void ) { return m_active; }

bool configsPreview( void ) { return m_preview; }

static cJSON * itemJson( const entry_t * t_e, bool t_builtin, bool t_note ) {

  char    hex[9];
  cJSON * item = cJSON_CreateObject();
  codecCrc32Hex( t_e->crc, hex );
  cJSON_AddStringToObject( item, "id", t_e->id );
  cJSON_AddStringToObject( item, "name", t_e->name );
  if ( t_note && t_e->note[0] ) {

    cJSON_AddStringToObject( item, "note", t_e->note );
  }
  cJSON_AddNumberToObject( item, "size", t_e->size );
  cJSON_AddStringToObject( item, "crc", hex );
  cJSON_AddBoolToObject( item, "builtin", t_builtin );
  return item;
}

// The items with or without notes; false if not all fit.
static bool listItems( cJSON * t_items, size_t t_budget, bool t_notes ) {

  size_t  used = 0;
  entry_t def;
  const core_file_t * file = devicePlatform()->defaultConfig;
  if ( findEntry( kBuiltinConfigId ) < 0 && file && file->len ) {

    fillEntry( &def, kBuiltinConfigId, file->text, file->len );
    protoBudgetAdd( t_items, itemJson( &def, true, t_notes ), t_budget, &used );
  }
  for ( uint8_t k = 0; k < m_entryCount; ++k ) {

    bool builtin = 0 == strcmp( m_entries[k].id, kBuiltinConfigId );
    if ( !protoBudgetAdd( t_items, itemJson( &m_entries[k], builtin, t_notes ), t_budget, &used ) ) {

      return false;
    }
  }
  return true;
}

cJSON * configsListJson( size_t t_budget ) {

  cJSON * r = cJSON_CreateObject();
  if ( m_active[0] ) {

    cJSON_AddStringToObject( r, "active", m_active );
  }
  else {

    cJSON_AddNullToObject( r, "active" );
  }
  cJSON * items = cJSON_AddArrayToObject( r, "items" );
  if ( !listItems( items, t_budget, true ) ) {

    cJSON_DeleteItemFromObjectCaseSensitive( r, "items" );
    items = cJSON_AddArrayToObject( r, "items" );
    if ( !listItems( items, t_budget, false ) ) {

      cJSON_AddTrueToObject( r, "truncated" );
    }
  }
  return r;
}

// ---------------------------------------------------------------- changes

err_t configsCheck( const char * t_text, size_t t_len, problems_t * t_problems ) {

  config_t * cfg = configParse( t_text, t_len, t_problems );
  if ( cfg ) {

    validateConfig( cfg, t_problems );
    configFree( cfg );
  }
  return cfg && !t_problems->errors ? ERR_OK : ERR_INVALID_GRAPH;
}

static void postCfg( const char * t_what, const char * t_id ) { eventsPost( EVT_CFG_CHANGED, t_what, t_id, 0, 0 ); }

// t_text with its hardware values moved into the profile (setvals.h) as a new memAlloc block; NULL when that changes
// nothing (or the text is no JSON object: validation reports it). The profile changes at once: the document runs
// migrated whether or not it can be stored again.
static char * migrated( const char * t_text, size_t t_len ) {

  cJSON * profile = NULL;
  cJSON * root    = jsonParse( t_text, t_len );
  char *  out     = cJSON_IsObject( root ) && setvalsMigrate( root, &profile ) ? jsonPrint( root ) : NULL;
  cJSON_Delete( root );
  setvalsCommitHardware( profile );
  return out;
}

// Runs a document with the set values of configuration t_id; the previous set values come back if it does not start.
static err_t runAs( const char * t_id, const char * t_text, size_t t_len, problems_t * t_problems, uint32_t * t_gen,
                    const char * t_by, runtime_start_t t_start ) {

  char prev[kCfgIdMax + 1];
  strCopy( prev, sizeof prev, setvalsOwner() );
  setvalsUse( t_id );
  err_t err = runText( t_text, t_len, t_problems, t_gen, t_by, t_start );
  if ( ERR_OK != err ) {

    setvalsUse( prev );
  }
  return err;
}

// Refuses a new id when the store is full.
static err_t roomFor( const char * t_id, char * t_msg, size_t t_size ) {

  if ( findEntry( t_id ) < 0 && m_entryCount >= kMaxConfigs ) {

    snprintf( t_msg, t_size, "Up to %d configurations can be stored; delete one first", kMaxConfigs );
    return ERR_STORAGE;
  }
  return ERR_OK;
}

static err_t storeText( const char * t_id, const char * t_text, size_t t_len, char * t_msg, size_t t_size ) {

  err_t err = roomFor( t_id, t_msg, t_size );
  err       = ERR_OK == err ? storageWrite( kStorageCfgDir, t_id, t_text, t_len ) : err;
  if ( ERR_OK != err ) {

    if ( !t_msg[0] ) {

      snprintf( t_msg, t_size, "The configuration could not be stored (%s)", errName( err ) );
    }
    return ERR_STORAGE;
  }
  cacheStore( t_id, t_text, t_len );
  return ERR_OK;
}

err_t configsWrite( const char * t_text, size_t t_len, bool t_activate, problems_t * t_problems, uint32_t * t_gen,
                    cJSON ** t_dropped, char * t_msg, size_t t_size ) {

  *t_gen     = 0;
  *t_dropped = NULL;
  err_t   err  = configsCheck( t_text, t_len, t_problems );
  cJSON * root = ERR_OK == err ? jsonParse( t_text, t_len ) : NULL;
  char    id[kCfgIdMax + 1];
  strCopy( id, sizeof id, jsonStr( root, "id", "" ) );
  // A new configuration that starts at once was saved from what runs ("save as"): it starts with its set values.
  bool copy = t_activate && findEntry( id ) < 0 && setvalsOwner()[0];
  // Room first; the hardware values move into the profile only once the document is stored: a refused document
  // changes nothing.
  err             = ERR_OK == err ? roomFor( id, t_msg, t_size ) : err;
  cJSON * profile = NULL;
  char *  moved   = ERR_OK == err && root && setvalsMigrate( root, &profile ) ? jsonPrint( root ) : NULL;
  cJSON_Delete( root );
  if ( moved ) {

    t_text = moved;
    t_len  = strlen( moved );
  }
  // Stored first, started second: a graph never runs from text that a failed write left only in RAM.
  err = ERR_OK == err ? storeText( id, t_text, t_len, t_msg, t_size ) : err;
  setvalsCommitHardware( ERR_OK == err ? profile : NULL );
  if ( ERR_OK != err ) {

    cJSON_Delete( profile );
  }
  if ( ERR_OK == err ) {

    postCfg( "list", id );
    *t_dropped = setvalsKeep( t_text, t_len, id, copy, false );  // runAs loads them
  }
  if ( ERR_OK == err && t_activate ) {

    problemsClear( t_problems );  // runText validates again and reports the same warnings
    // Apply: state carries within the configuration (the latch of motor and brush keeps them off until their run
    // request was off once, services/motor.c); another id starts fresh (graph/runtime.h).
    err = runAs( id, t_text, t_len, t_problems, t_gen, "activate", RUNTIME_CARRY );
  }
  if ( ERR_OK == err && t_activate ) {

    setActive( id, true );
    configsSetPreview( false );
    postCfg( "active", id );
  }
  if ( ERR_OK == err ) {

    schedulePrune( id, *t_gen );
  }
  memFree( moved );
  return err;
}

err_t configsActivate( const char * t_id, problems_t * t_problems, uint32_t * t_gen ) {

  char * text;
  size_t len;
  err_t  err = configIdValid( t_id ) ? configsReadText( t_id, &text, &len ) : ERR_NOT_FOUND;
  if ( ERR_OK != err ) {

    return err;
  }
  char * moved = migrated( text, len );
  if ( moved ) {

    memFree( text );
    text = moved;
    len  = strlen( moved );
    char msg[80] = "";
    if ( findEntry( t_id ) >= 0 && ERR_OK != storeText( t_id, text, len, msg, sizeof msg ) ) {

      logWrite( HAL_LOG_WARN, "%s", msg );  // runs migrated all the same; the built-in default stays as shipped
    }
  }
  // Every node starts anew: nothing of a dropped preview (or of another configuration) carries into it.
  err = runAs( t_id, text, len, t_problems, t_gen, "activate", RUNTIME_FRESH );
  memFree( text );
  if ( ERR_OK == err ) {

    setActive( t_id, true );
    configsSetPreview( false );
    postCfg( "active", t_id );
    schedulePrune( t_id, *t_gen );
  }
  return err;
}

err_t configsRevert( problems_t * t_problems, uint32_t * t_gen ) {

  if ( !m_active[0] ) {

    return ERR_NOT_FOUND;
  }
  char id[kCfgIdMax + 1];
  strCopy( id, sizeof id, m_active );
  err_t err = configsActivate( id, t_problems, t_gen );
  if ( ERR_OK == err ) {

    telemetryNoteLoad( *t_gen, "revert", -1 );
  }
  return err;
}

void configsSessionLost( bool t_revertSoon ) {

  if ( t_revertSoon && m_preview && !m_revertArmed ) {

    m_revertArmed = true;
    m_revertAtMs  = halNowMs() + kPreviewGraceMs;
  }
  if ( t_revertSoon && m_preview ) {

    safetySetUnattended( true );  // held and disarmed at once, even if other (viewing) sessions stay
  }
}

void configsSessionBack( void ) {

  m_revertArmed = false;
  safetySetUnattended( false );
}

void configsStep( void ) {

  if ( m_prunePending && (int32_t)( runtimeGeneration() - m_pruneGen ) >= 0 ) {

    prune();
  }
  if ( !m_revertArmed || (int32_t)( halNowMs() - m_revertAtMs ) < 0 ) {

    return;
  }
  m_revertArmed = false;
  problem_t  items[kProblemsMax];
  problems_t problems;
  uint32_t   gen = 0;
  problemsInit( &problems, items, kProblemsMax );
  if ( ERR_OK != configsRevert( &problems, &gen ) ) {

    configsLoadFallback( "The unsaved preview ended and the stored configuration did not start" );
  }
  logWrite( HAL_LOG_INFO, "The app is gone: the unsaved preview was dropped" );
  postCfg( "reverted", m_active );
}

// ---------------------------------------------------------------- save, rename, delete

// The running document with id and name replaced, as text (memAlloc). *t_changed when id or name differ. *t_profile
// as setvalsMigrate.
static char * runningAs( const char * t_id, const char * t_name, bool * t_changed, cJSON ** t_profile ) {

  runtimeLock();
  const graph_t * g    = runtimeGraph();
  char *          text = g ? configPrint( g->cfg ) : NULL;
  runtimeUnlock();
  cJSON * root = text ? jsonParse( text, strlen( text ) ) : NULL;
  memFree( text );
  if ( !root ) {

    return NULL;
  }
  const char * name  = t_name ? t_name : jsonStr( root, "name", t_id );
  bool         moved = setvalsMigrate( root, t_profile );
  *t_changed = moved || 0 != strcmp( jsonStr( root, "id", "" ), t_id ) || 0 != strcmp( jsonStr( root, "name", "" ), name );
  cJSON_ReplaceItemInObjectCaseSensitive( root, "name", cJSON_CreateString( name ) );
  cJSON_ReplaceItemInObjectCaseSensitive( root, "id", cJSON_CreateString( t_id ) );
  text = jsonPrint( root );
  cJSON_Delete( root );
  return text;
}

static bool nameValid( const char * t_name ) { return !t_name || ( t_name[0] && strlen( t_name ) <= kCfgNameMax ); }

err_t configsSave( const char * t_id, const char * t_name, uint32_t * t_gen, cJSON ** t_dropped, char * t_msg,
                   size_t t_size ) {

  const char * id = t_id ? t_id : m_active[0] ? m_active : NULL;
  bool         changed = false;
  *t_gen               = runtimeGeneration();
  *t_dropped           = NULL;
  if ( !nameValid( t_name ) ) {

    snprintf( t_msg, t_size, "\"name\" must have 1 to %d characters", kCfgNameMax );
    return ERR_BAD_ARGS;
  }
  if ( !id || !configIdValid( id ) ) {

    snprintf( t_msg, t_size, "\"id\" must match [a-z0-9-]{1,32}" );
    return ERR_BAD_ARGS;
  }
  char    saveId[kCfgIdMax + 1];
  cJSON * profile = NULL;
  strCopy( saveId, sizeof saveId, id );
  char * text = runningAs( saveId, t_name, &changed, &profile );
  err_t  err  = text ? storeText( saveId, text, strlen( text ), t_msg, t_size ) : ERR_NO_MEMORY;
  setvalsCommitHardware( ERR_OK == err ? profile : NULL );  // only once stored: a refused Apply changes nothing
  if ( ERR_OK != err ) {

    cJSON_Delete( profile );
  }
  if ( ERR_OK == err ) {

    // Set values follow to the stored id; those that no longer fit go, and their parameters run the stored value.
    *t_dropped = setvalsKeep( text, strlen( text ), saveId, true, true );
    changed    = changed || *t_dropped;
  }
  if ( ERR_OK == err && changed ) {

    problem_t  items[kProblemsMax];
    problems_t problems;
    problemsInit( &problems, items, kProblemsMax );
    // graph.get must return what was stored. Apply carries state (under another id it starts fresh).
    err = runText( text, strlen( text ), &problems, t_gen, "save", RUNTIME_CARRY );
  }
  memFree( text );
  if ( ERR_OK == err ) {

    setActive( saveId, true );
    configsSetPreview( false );
    postCfg( "active", saveId );
    postCfg( "list", saveId );
    schedulePrune( saveId, *t_gen );
  }
  return err;
}

static err_t renamedText( const char * t_id, const char * t_name, const char * t_newId, char ** t_out ) {

  char * text;
  size_t len;
  err_t  err = configsReadText( t_id, &text, &len );
  if ( ERR_OK != err ) {

    return err;
  }
  cJSON * root = jsonParse( text, len );
  memFree( text );
  if ( !root ) {

    return ERR_STORAGE;
  }
  if ( t_name ) {

    cJSON_ReplaceItemInObjectCaseSensitive( root, "name", cJSON_CreateString( t_name ) );
  }
  cJSON_ReplaceItemInObjectCaseSensitive( root, "id", cJSON_CreateString( t_newId ) );
  *t_out = jsonPrint( root );
  cJSON_Delete( root );
  return *t_out ? ERR_OK : ERR_NO_MEMORY;
}

static err_t checkRename( const char * t_id, const char * t_name, const char * t_newId, char * t_msg, size_t t_size ) {

  if ( !nameValid( t_name ) || !configIdValid( t_newId ) ) {

    snprintf( t_msg, t_size, "%s", !nameValid( t_name ) ? "\"name\" is empty or too long" : "\"new_id\" must match [a-z0-9-]{1,32}" );
    return ERR_BAD_ARGS;
  }
  if ( 0 != strcmp( t_id, t_newId ) && 0 == strcmp( t_id, kBuiltinConfigId ) ) {

    snprintf( t_msg, t_size, "The default configuration keeps its id" );
    return ERR_REFUSED;
  }
  if ( 0 != strcmp( t_id, t_newId ) && ( findEntry( t_newId ) >= 0 || 0 == strcmp( t_newId, kBuiltinConfigId ) ) ) {

    snprintf( t_msg, t_size, "A configuration \"%s\" exists already", t_newId );
    return ERR_EXISTS;
  }
  return ERR_OK;
}

err_t configsRename( const char * t_id, const char * t_name, const char * t_newId, char * t_msg, size_t t_size ) {

  const char * newId = t_newId ? t_newId : t_id;
  char *       text  = NULL;
  err_t        err   = checkRename( t_id, t_name, newId, t_msg, t_size );
  err                = ERR_OK == err ? renamedText( t_id, t_name, newId, &text ) : err;
  err                = ERR_OK == err ? storeText( newId, text, strlen( text ), t_msg, t_size ) : err;
  bool wasActive     = 0 == strcmp( m_active, t_id );
  if ( ERR_OK == err && 0 != strcmp( t_id, newId ) ) {

    storageRemove( kStorageCfgDir, t_id );
    cacheRemove( t_id );
    setvalsRename( t_id, newId );
  }
  if ( ERR_OK == err && wasActive ) {

    setActive( newId, true );
    if ( !m_preview ) {

      problem_t  items[kProblemsMax];
      problems_t problems;
      problemsInit( &problems, items, kProblemsMax );
      runtimeRenamed( t_id, newId );  // the same configuration: nodes carry on under the new id
      runText( text, strlen( text ), &problems, NULL, "rename", RUNTIME_CARRY );
    }
  }
  memFree( text );
  if ( ERR_OK == err ) {

    postCfg( "list", newId );
  }
  return err;
}

err_t configsDelete( const char * t_id, char * t_msg, size_t t_size ) {

  if ( 0 == strcmp( t_id, kBuiltinConfigId ) ) {

    snprintf( t_msg, t_size, "The default configuration can be overwritten but not deleted" );
    return ERR_REFUSED;
  }
  if ( 0 == strcmp( t_id, m_active ) ) {

    snprintf( t_msg, t_size, "\"%s\" is the active configuration; activate another one first", t_id );
    return ERR_IN_USE;
  }
  if ( findEntry( t_id ) < 0 ) {

    return ERR_NOT_FOUND;
  }
  err_t err = storageRemove( kStorageCfgDir, t_id );
  if ( ERR_OK != err && ERR_NOT_FOUND != err ) {

    return ERR_STORAGE;
  }
  cacheRemove( t_id );
  setvalsDelete( t_id );
  postCfg( "list", t_id );
  return ERR_OK;
}
