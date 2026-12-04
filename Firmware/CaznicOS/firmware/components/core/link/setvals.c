// setvals.c – The hardware profile and the set values on the file system, and their commands (setvals.h).
#include "link/setvals.h"

#include <stdio.h>
#include <string.h>

#include "base/events.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "graph/catalog.h"
#include "graph/config.h"
#include "graph/layers.h"
#include "graph/menu.h"
#include "graph/params.h"
#include "graph/runtime.h"
#include "hal/hal.h"
#include "link/cmds.h"
#include "link/configs.h"
#include "services/remember.h"
#include "services/storage.h"

#define kHardwareDir  "/sys"
#define kHardwareName "hardware"
#define kRememberName "remember"

enum { kLayerFileMax = 8192, kWhyMax = 96, kValuesNameMax = kCfgIdMax + 8 };

static char     m_owner[kCfgIdMax + 1];  // configuration whose set values are loaded
static uint32_t m_rememberAtMs;           // when the kept values were last stored
static bool     m_valuesDirty;            // the set values of m_owner changed since they were stored
static bool     m_valuesFailed;           // … and their last write failed (values.set answers `storage`)
static uint32_t m_valuesChangedMs;        // last change
static uint32_t m_valuesSinceMs;          // first change not stored
static bool     m_frozen;                 // factory reset: nothing is written until the reboot

// ---------------------------------------------------------------- files

static void valuesName( char * t_out, const char * t_id ) { snprintf( t_out, kValuesNameMax, "%s.values", t_id ); }

// An object read from <t_dir>/<t_name>.json; NULL when missing or damaged (logged).
static cJSON * readObject( const char * t_dir, const char * t_name ) {

  char * text;
  size_t len;
  err_t  err = storageRead( t_dir, t_name, kLayerFileMax, &text, &len );
  if ( ERR_OK != err ) {

    if ( ERR_NOT_FOUND != err ) {

      logWrite( HAL_LOG_WARN, "%s/%s.json could not be read (%s)", t_dir, t_name, errName( err ) );
    }
    return NULL;
  }
  cJSON * root = jsonParse( text, len );
  memFree( text );
  if ( !cJSON_IsObject( root ) ) {

    logWrite( HAL_LOG_WARN, "%s/%s.json is damaged and was ignored", t_dir, t_name );
    cJSON_Delete( root );
    return NULL;
  }
  return root;
}

// Stores an object; an empty one removes the file.
static err_t writeObject( const char * t_dir, const char * t_name, const cJSON * t_obj ) {

  if ( m_frozen ) {

    return ERR_OK;  // the storage was erased: nothing goes back into it
  }
  if ( !t_obj || !t_obj->child ) {

    err_t err = storageRemove( t_dir, t_name );
    return ERR_NOT_FOUND == err ? ERR_OK : err;
  }
  char * text = jsonPrint( t_obj );
  err_t  err  = text ? storageWrite( t_dir, t_name, text, strlen( text ) ) : ERR_NO_MEMORY;
  memFree( text );
  return err;
}

static err_t writeValues( const char * t_id, const cJSON * t_values ) {

  char name[kValuesNameMax];
  valuesName( name, t_id );
  return writeObject( kStorageCfgDir, name, t_values );
}

static err_t writeHardware( void ) { return writeObject( kHardwareDir, kHardwareName, layersHardware() ); }

// The set values of m_owner changed in RAM: written kValuesWriteMs after the last change (setvalsStep).
static void valuesChanged( void ) {

  uint32_t now      = halNowMs();
  m_valuesSinceMs   = m_valuesDirty ? m_valuesSinceMs : now;
  m_valuesChangedMs = now;
  m_valuesDirty     = true;
}

// Writes the pending set values of m_owner now. A failed write is tried again kValuesWriteMaxMs later.
static void storeValues( void ) {

  if ( !m_valuesDirty ) {

    return;
  }
  m_valuesFailed = m_owner[0] && ERR_OK != writeValues( m_owner, layersValues() );
  m_valuesDirty  = m_valuesFailed;
  if ( m_valuesFailed ) {

    m_valuesChangedMs = m_valuesSinceMs = halNowMs();
    logWrite( HAL_LOG_WARN, "The set values of \"%s\" could not be stored", m_owner );
  }
}

static void stepValues( void ) {

  uint32_t now  = halNowMs();
  uint32_t wait = m_valuesFailed ? kValuesWriteMaxMs : kValuesWriteMs;
  if ( m_valuesDirty && ( now - m_valuesChangedMs >= wait || now - m_valuesSinceMs >= kValuesWriteMaxMs ) ) {

    storeValues();
  }
}

// ---------------------------------------------------------------- loading

void setvalsInit( void ) {

  m_frozen       = false;
  m_valuesDirty  = false;
  m_valuesFailed = false;
  layersInit();
  layersSetHardware( readObject( kHardwareDir, kHardwareName ) );
  m_owner[0]     = 0;
  cJSON * kept   = readObject( kHardwareDir, kRememberName );
  rememberLoad( kept );
  cJSON_Delete( kept );
  m_rememberAtMs = halNowMs();
}

void setvalsUse( const char * t_id ) {

  char name[kValuesNameMax];
  storeValues();  // the previous owner's pending changes go to its own file first
  m_valuesDirty  = false;
  m_valuesFailed = false;
  strCopy( m_owner, sizeof m_owner, t_id ? t_id : "" );
  valuesName( name, m_owner );
  layersSetValues( m_owner[0] ? readObject( kStorageCfgDir, name ) : NULL );
}

const char * setvalsOwner( void ) { return m_owner; }

// ---------------------------------------------------------------- keys

// Splits "<a>.<b>" (at the first dot). False if malformed.
static bool splitKey( const char * t_key, char * t_a, size_t t_aSize, char * t_b, size_t t_bSize ) {

  const char * dot = t_key ? strchr( t_key, '.' ) : NULL;
  size_t       n   = dot ? (size_t)( dot - t_key ) : 0;
  if ( !dot || !n || n >= t_aSize || !dot[1] || strlen( dot + 1 ) >= t_bSize ) {

    return false;
  }
  memcpy( t_a, t_key, n );
  t_a[n] = 0;
  strCopy( t_b, t_bSize, dot + 1 );
  return true;
}

static int paramIndexOf( const node_desc_t * t_d, const char * t_id ) {

  for ( uint8_t k = 0; k < t_d->paramCount; ++k ) {

    if ( 0 == strcmp( t_d->params[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

// True if t_value fits parameter t_d (reason in t_why otherwise).
static bool fits( const param_desc_t * t_d, const cJSON * t_value, char * t_why, size_t t_size ) {

  char        str[kExprTextMax + 1];
  param_val_t v = { .strCap = paramStrCap( t_d ) };
  v.str         = v.strCap ? str : NULL;
  return paramParse( t_d, t_value, &v, t_why, t_size );
}

// The parameter a set value t_key would change in t_cfg, or NULL with a reason. *t_node is the node index.
static const param_desc_t * settableIn( const config_t * t_cfg, const char * t_key, int * t_node, char * t_why,
                                        size_t t_size ) {

  char node[kIdMax + 1];
  char param[33];
  if ( !splitKey( t_key, node, sizeof node, param, sizeof param ) ) {

    snprintf( t_why, t_size, "\"%.40s\" must look like \"module.parameter\"", t_key );
    return NULL;
  }
  *t_node                    = t_cfg ? configFindNode( t_cfg, node ) : -1;
  const catalog_entry_t * e  = *t_node >= 0 ? t_cfg->nodes[*t_node].entry : NULL;
  int                     k  = e ? paramIndexOf( &e->desc, param ) : -1;
  const param_desc_t *    d  = k >= 0 ? &e->desc.params[k] : NULL;
  if ( *t_node < 0 ) {

    snprintf( t_why, t_size, "No module \"%s\" in the running configuration", node );
  }
  else if ( !d ) {

    snprintf( t_why, t_size, "\"%s\" has no parameter \"%s\"", node, param );
  }
  else if ( d->hardware ) {

    snprintf( t_why, t_size, "%s is a fact of the vacuum: change it with hw.set (My vacuum)", t_key );
  }
  else if ( !layersSettable( d ) ) {

    snprintf( t_why, t_size, "%s changes the graph's structure: change it in the configuration", t_key );
  }
  else if ( !layersPinned( t_cfg, node, param ) ) {

    snprintf( t_why, t_size, "%s is not one of the configuration's settings", t_key );
  }
  else {

    return d;
  }
  return NULL;
}

// ---------------------------------------------------------------- migration and Apply

static const param_desc_t * hardwareParam( const char * t_type, const char * t_param ) {

  const catalog_entry_t * e = catalogFind( t_type );
  int                     k = e ? paramIndexOf( &e->desc, t_param ) : -1;
  return k >= 0 && e->desc.params[k].hardware ? &e->desc.params[k] : NULL;
}

bool setvalsMigrate( cJSON * t_root, cJSON ** t_profile ) {

  bool    changed = false;
  cJSON * profile = NULL;  // a copy, created on the first new entry
  cJSON * node;
  cJSON_ArrayForEach( node, cJSON_GetObjectItemCaseSensitive( t_root, "nodes" ) ) {

    const char * type   = jsonStr( node, "type", "" );
    cJSON *      params = cJSON_GetObjectItemCaseSensitive( node, "params" );
    cJSON *      next;
    for ( cJSON * own = cJSON_IsObject( params ) ? params->child : NULL; own; own = next ) {

      next                     = own->next;
      char                 why[kWhyMax];
      char                 key[kLayerKeyMax];
      const param_desc_t * d = hardwareParam( type, own->string );
      if ( !d || !fits( d, own, why, sizeof why ) || !layersKey( key, type, own->string ) ) {

        continue;  // not a hardware fact, or invalid (validation reports it)
      }
      const cJSON * known = cJSON_GetObjectItemCaseSensitive( profile ? profile : layersHardware(), key );
      if ( !known ) {

        profile = profile ? profile : cJSON_Duplicate( layersHardware(), true );
        cJSON_AddItemToObject( profile, key, cJSON_Duplicate( own, true ) );
      }
      else if ( !cJSON_Compare( known, own, true ) ) {

        continue;  // differs: an override of this configuration
      }
      cJSON_DeleteItemFromObjectCaseSensitive( params, own->string );
      changed = true;
    }
  }
  *t_profile = profile;
  return changed;
}

void setvalsCommitHardware( cJSON * t_profile ) {

  if ( !t_profile ) {

    return;
  }
  layersSetHardware( t_profile );
  if ( ERR_OK != writeHardware() ) {

    logWrite( HAL_LOG_WARN, "The hardware profile could not be stored" );
  }
  eventsPost( EVT_CFG_CHANGED, "hardware", "", 0, 0 );
}

cJSON * setvalsKeep( const char * t_text, size_t t_len, const char * t_id, bool t_running, bool t_load ) {

  problem_t  items[4];
  problems_t problems;
  char       name[kValuesNameMax];
  problemsInit( &problems, items, 4 );
  valuesName( name, t_id );
  bool owner = 0 == strcmp( m_owner, t_id );
  if ( !owner ) {

    storeValues();  // the owner's pending changes belong to its own file (save as reads them from RAM)
  }
  bool          running = t_running || owner;
  cJSON *       own     = running ? NULL : readObject( kStorageCfgDir, name );
  const cJSON * from    = running ? layersValues() : own;
  config_t *    cfg     = configParse( t_text, t_len, &problems );
  cJSON *       kept    = cJSON_CreateObject();
  cJSON *       dropped = cJSON_CreateArray();
  cJSON *       value;
  cJSON_ArrayForEach( value, from ) {

    char                 why[kWhyMax];
    int                  node = -1;
    const param_desc_t * d    = settableIn( cfg, value->string, &node, why, sizeof why );
    if ( !d || !fits( d, value, why, sizeof why ) ) {

      cJSON_AddItemToArray( dropped, cJSON_CreateString( value->string ) );
      continue;
    }
    char        str[kExprTextMax + 1];
    char        str2[kExprTextMax + 1];
    param_val_t set = { .strCap = paramStrCap( d ) };
    param_val_t doc = { .strCap = set.strCap };
    set.str         = set.strCap ? str : NULL;
    doc.str         = doc.strCap ? str2 : NULL;
    if ( paramParse( d, value, &set, why, sizeof why ) && layersParam( &cfg->nodes[node], d, false, &doc, why, sizeof why ) &&
         paramEqual( d, &set, &doc ) ) {

      continue;  // the stored value is the same now (Use as default): nothing left to set
    }
    cJSON_AddItemToObject( kept, value->string, cJSON_Duplicate( value, true ) );
  }
  configFree( cfg );
  cJSON_Delete( own );
  if ( ERR_OK != writeValues( t_id, kept ) ) {

    logWrite( HAL_LOG_WARN, "The set values of \"%s\" could not be stored", t_id );
  }
  if ( t_load || owner ) {

    // The loaded ones too, when t_id's values are loaded already: the next change must not store dropped ones again.
    // What was just stored replaces pending changes.
    m_valuesDirty  = false;
    m_valuesFailed = false;
    strCopy( m_owner, sizeof m_owner, t_id );
    layersSetValues( kept );
  }
  else {

    cJSON_Delete( kept );
  }
  if ( !dropped->child ) {

    cJSON_Delete( dropped );
    return NULL;
  }
  return dropped;
}

void setvalsRename( const char * t_from, const char * t_to ) {

  runtimeLock();
  rememberRename( t_from, t_to );
  runtimeUnlock();
  if ( 0 == strcmp( m_owner, t_from ) ) {

    storeValues();  // the file moves below: it must hold the latest values
  }

  char from[kValuesNameMax];
  valuesName( from, t_from );
  cJSON * values = readObject( kStorageCfgDir, from );
  if ( values && ERR_OK == writeValues( t_to, values ) ) {

    storageRemove( kStorageCfgDir, from );
  }
  cJSON_Delete( values );
  if ( 0 == strcmp( m_owner, t_from ) ) {

    strCopy( m_owner, sizeof m_owner, t_to );
  }
}

void setvalsDelete( const char * t_id ) {

  runtimeLock();
  rememberRename( t_id, NULL );
  runtimeUnlock();

  char name[kValuesNameMax];
  valuesName( name, t_id );
  storageRemove( kStorageCfgDir, name );
  if ( 0 == strcmp( m_owner, t_id ) ) {

    m_valuesDirty = false;
  }
}

// ---------------------------------------------------------------- commands

static void postValues( const char * t_what ) { eventsPost( EVT_CFG_CHANGED, t_what, m_owner, 0, 0 ); }

static err_t cmdValuesGet( proto_req_t * t_req ) {

  if ( m_owner[0] ) {

    cJSON_AddStringToObject( t_req->r, "cfg", m_owner );
  }
  else {

    cJSON_AddNullToObject( t_req->r, "cfg" );
  }
  cJSON_AddItemToObject( t_req->r, "values", cJSON_Duplicate( layersValues(), true ) );
  return ERR_OK;
}

// During a preview: the stored configuration (whose set values these are), else NULL. A pin only the preview has would
// leave a set value that runs nowhere after Revert.
static config_t * storedConfig( void ) {

  char *     text;
  size_t     len;
  problems_t none;
  problemsInit( &none, NULL, 0 );
  if ( !configsPreview() || !m_owner[0] || ERR_OK != configsReadText( m_owner, &text, &len ) ) {

    return NULL;
  }
  config_t * cfg = configParse( text, len, &none );
  memFree( text );
  return cfg;
}

// True unless a preview runs and the stored configuration does not pin t_key.
static bool storedPins( const config_t * t_stored, const char * t_key ) {

  char node[kIdMax + 1];
  char param[33];
  return !t_stored || ( splitKey( t_key, node, sizeof node, param, sizeof param ) && layersPinned( t_stored, node, param ) );
}

// Checks every entry of "values" against the running graph (and, in a preview, the stored configuration) before
// anything changes.
static err_t checkValues( proto_req_t * t_req, const cJSON * t_values ) {

  err_t      err    = ERR_OK;
  config_t * stored = storedConfig();
  runtimeLock();
  const graph_t * g = runtimeGraph();
  const cJSON *   value;
  cJSON_ArrayForEach( value, t_values ) {

    char                 why[kWhyMax];
    int                  node;
    const param_desc_t * d = settableIn( g ? g->cfg : NULL, value->string, &node, why, sizeof why );
    if ( !d || !fits( d, value, why, sizeof why ) ) {

      err = d ? protoFail( t_req, ERR_BAD_ARGS, "%s %s", value->string, why ) : protoFail( t_req, ERR_BAD_ARGS, "%s", why );
      break;
    }
    if ( !storedPins( stored, value->string ) ) {

      err = protoFail( t_req, ERR_BAD_ARGS, "%s is a setting only in the unsaved changes: Apply first", value->string );
      break;
    }
  }
  runtimeUnlock();
  configFree( stored );
  return err;
}

// Runs t_value for parameter t_key ("<node>.<param>"); NULL runs the document's value.
static void applyKeyValue( const char * t_key, const cJSON * t_value ) {

  char       node[kIdMax + 1];
  char       param[33];
  problem_t  items[2];
  problems_t problems;
  problemsInit( &problems, items, 2 );
  if ( t_key && splitKey( t_key, node, sizeof node, param, sizeof param ) ) {

    runtimeParamValue( node, param, t_value, &problems );
  }
}

// Runs the layer's value of t_key (or the document's value when the layer has none).
static void applyKey( const char * t_key ) { applyKeyValue( t_key, cJSON_GetObjectItemCaseSensitive( layersValues(), t_key ) ); }

// The reply of values.set and values.reset; the file follows (storeValues). `storage` while the last write failed.
static err_t changed( proto_req_t * t_req ) {

  valuesChanged();
  postValues( "values" );
  cJSON_AddItemToObject( t_req->r, "values", cJSON_Duplicate( layersValues(), true ) );
  return !m_valuesFailed ? ERR_OK : protoFail( t_req, ERR_STORAGE, "The values apply now but could not be stored" );
}

static err_t cmdValuesSet( proto_req_t * t_req ) {

  const cJSON * values = cJSON_GetObjectItemCaseSensitive( t_req->args, "values" );
  if ( !cJSON_IsObject( values ) || !values->child ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"values\" must be an object such as {\"motor.max_speed\": 80}" );
  }
  if ( !m_owner[0] ) {

    return protoFail( t_req, ERR_REFUSED, "No stored configuration runs; set values belong to one" );
  }
  if ( runtimeSwapPending() ) {

    return protoFail( t_req, ERR_BUSY, "A new graph is being started; try again" );
  }
  err_t err = checkValues( t_req, values );
  if ( ERR_OK != err ) {

    return err;
  }
  cJSON *       next = cJSON_Duplicate( layersValues(), true );
  const cJSON * value;
  cJSON_ArrayForEach( value, values ) {

    cJSON_DeleteItemFromObjectCaseSensitive( next, value->string );
    cJSON_AddItemToObject( next, value->string, cJSON_Duplicate( value, true ) );
  }
  layersSetValues( next );
  cJSON_ArrayForEach( value, values ) { applyKey( value->string ); }
  return changed( t_req );
}

static err_t cmdValuesReset( proto_req_t * t_req ) {

  const cJSON * keys = cJSON_GetObjectItemCaseSensitive( t_req->args, "keys" );
  if ( keys && !cJSON_IsArray( keys ) ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"keys\" must be a list such as [\"motor.max_speed\"]" );
  }
  if ( !m_owner[0] ) {

    return protoFail( t_req, ERR_REFUSED, "No stored configuration runs; set values belong to one" );
  }
  if ( runtimeSwapPending() ) {

    return protoFail( t_req, ERR_BUSY, "A new graph is being started; try again" );  // it was compiled with them
  }
  cJSON * removed = cJSON_CreateArray();
  cJSON * next    = cJSON_Duplicate( layersValues(), true );
  cJSON * item;
  if ( keys ) {

    cJSON_ArrayForEach( item, keys ) {

      if ( cJSON_IsString( item ) && cJSON_GetObjectItemCaseSensitive( next, item->valuestring ) ) {

        cJSON_DeleteItemFromObjectCaseSensitive( next, item->valuestring );
        cJSON_AddItemToArray( removed, cJSON_CreateString( item->valuestring ) );
      }
    }
  }
  else {

    cJSON_ArrayForEach( item, next ) { cJSON_AddItemToArray( removed, cJSON_CreateString( item->string ) ); }
    cJSON_Delete( next );
    next = cJSON_CreateObject();
  }
  layersSetValues( next );
  cJSON_ArrayForEach( item, removed ) { applyKey( item->valuestring ); }
  cJSON_Delete( removed );
  return changed( t_req );
}

// ---------------------------------------------------------------- device menu

// One value the device menu confirmed: kept as a set value of the running configuration, as values.set does. With no
// stored configuration running, or a setting only an unsaved preview has, it changes the parameter until the next
// start.
static void menuValue( const menu_set_t * t_set ) {

  cJSON * value = MENU_SET_STR == t_set->kind  ? cJSON_CreateString( t_set->str )
                  : MENU_SET_BOOL == t_set->kind ? cJSON_CreateBool( t_set->num != 0 )
                                                 : cJSON_CreateNumber( t_set->num );
  char                 why[kWhyMax];
  int                  node;
  config_t *           stored = storedConfig();
  bool                 keep   = storedPins( stored, t_set->key );
  configFree( stored );
  runtimeLock();
  const graph_t *      g  = runtimeGraph();
  const param_desc_t * d  = value ? settableIn( g ? g->cfg : NULL, t_set->key, &node, why, sizeof why ) : NULL;
  bool                 ok = d && fits( d, value, why, sizeof why );
  runtimeUnlock();
  if ( !ok ) {

    logWrite( HAL_LOG_WARN, "menu: %s %s", t_set->key, value ? why : "out of memory" );
    cJSON_Delete( value );
    return;
  }
  if ( !m_owner[0] || !keep ) {

    applyKeyValue( t_set->key, value );
    cJSON_Delete( value );
    return;
  }
  cJSON * next = cJSON_Duplicate( layersValues(), true );
  if ( !next ) {

    cJSON_Delete( value );
    return;
  }
  cJSON_DeleteItemFromObjectCaseSensitive( next, t_set->key );
  cJSON_AddItemToObject( next, t_set->key, value );
  layersSetValues( next );
  applyKey( t_set->key );
  valuesChanged();
  postValues( "values" );
}

// Stores the values Remember and Timer keep (services/remember.h): at most every kRememberEveryMs, or now.
static void storeRemembered( bool t_now ) {

  uint32_t now = halNowMs();
  runtimeLock();
  bool    due  = rememberChanged() && ( t_now || now - m_rememberAtMs >= kRememberEveryMs );
  cJSON * kept = due ? rememberTake() : NULL;
  runtimeUnlock();
  if ( !kept ) {

    return;
  }
  m_rememberAtMs = now;
  if ( ERR_OK != writeObject( kHardwareDir, kRememberName, kept ) ) {

    logWrite( HAL_LOG_WARN, "The remembered values could not be stored" );
    runtimeLock();
    rememberUnstored();  // tried again kRememberEveryMs later
    runtimeUnlock();
  }
  cJSON_Delete( kept );
}

void setvalsStep( void ) {

  menu_set_t set;
  // While a new graph waits for its swap the menu's values stay queued: that graph was compiled before them, and
  // they apply to it once it runs (if it still pins them), so the value the person confirmed is the one that runs.
  while ( !runtimeSwapPending() ) {

    runtimeLock();
    bool have = menuTakeSet( &set );
    runtimeUnlock();
    if ( !have ) {

      break;
    }
    menuValue( &set );
  }
  stepValues();
  storeRemembered( false );
}

void setvalsFlush( void ) {

  storeValues();
  storeRemembered( true );
}

void setvalsFreeze( void ) {

  m_frozen      = true;
  m_valuesDirty = false;
  runtimeLock();
  rememberFreeze();
  runtimeUnlock();
}

static err_t cmdHwGet( proto_req_t * t_req ) {

  cJSON_AddItemToObject( t_req->r, "params", cJSON_Duplicate( layersHardware(), true ) );
  return ERR_OK;
}

static err_t cmdHwSet( proto_req_t * t_req ) {

  const cJSON * params = cJSON_GetObjectItemCaseSensitive( t_req->args, "params" );
  if ( !cJSON_IsObject( params ) || !params->child ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"params\" must be an object such as {\"motor.protocol\": \"servo\"}" );
  }
  cJSON *       next = cJSON_Duplicate( layersHardware(), true );
  const cJSON * value;
  cJSON_ArrayForEach( value, params ) {

    char                 type[kTypeMax + 1];
    char                 param[33];
    char                 why[kWhyMax];
    const param_desc_t * d = splitKey( value->string, type, sizeof type, param, sizeof param ) ? hardwareParam( type, param ) : NULL;
    if ( !d || ( !cJSON_IsNull( value ) && !fits( d, value, why, sizeof why ) ) ) {

      cJSON_Delete( next );
      return d ? protoFail( t_req, ERR_BAD_ARGS, "%s %s", value->string, why )
               : protoFail( t_req, ERR_BAD_ARGS, "\"%.40s\" is no hardware parameter (\"<type>.<param>\")", value->string );
    }
    cJSON_DeleteItemFromObjectCaseSensitive( next, value->string );
    if ( !cJSON_IsNull( value ) ) {

      cJSON_AddItemToObject( next, value->string, cJSON_Duplicate( value, true ) );
    }
  }
  cJSON * before = cJSON_Duplicate( layersHardware(), true );
  layersSetHardware( next );
  problems_t problems;
  uint32_t   gen = 0;
  cmdProblemsInit( &problems );
  err_t err = configsReload( "hardware", &problems, &gen );
  if ( ERR_OK != err && ERR_NOT_FOUND != err ) {

    layersSetHardware( before );  // the running configuration does not work with it: nothing changes
    return cmdProblems( t_req, &problems, err );
  }
  cJSON_Delete( before );
  cJSON_AddItemToObject( t_req->r, "params", cJSON_Duplicate( layersHardware(), true ) );
  if ( gen ) {

    cJSON_AddNumberToObject( t_req->r, "g", gen );
  }
  eventsPost( EVT_CFG_CHANGED, "hardware", "", 0, 0 );
  if ( ERR_OK != writeHardware() ) {

    return protoFail( t_req, ERR_STORAGE, "The values apply now but could not be stored" );
  }
  return cmdProblems( t_req, &problems, ERR_OK );
}

const proto_cmd_t g_cmdValues[] = {
  { "values.get", cmdValuesGet, 0 },
  { "values.set", cmdValuesSet, PROTO_CONTROL },
  { "values.reset", cmdValuesReset, PROTO_CONTROL },
  { "hw.get", cmdHwGet, 0 },
  { "hw.set", cmdHwSet, PROTO_CONTROL },
};
const size_t g_cmdValuesCount = sizeof g_cmdValues / sizeof g_cmdValues[0];
