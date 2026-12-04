// sim_cmds.c – sim.* commands on the plant, the fake buses (replay devices answering from a driver's first test vector
// on the Qwiic bus and on J40's SPI chip selects and UART, and modelled chips for native Qwiic types, which have no
// driver file) and injected port values, which are kept as overrides refreshed every 500 ms until cleared.
#include "sim_cmds.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_model.h"
#include "driver/drv_registry.h"
#include "embedded_assets.h"
#include "fake_i2c.h"
#include "fake_j40.h"
#include "fake_is31fl3741.h"
#include "graph/runtime.h"
#include "link/proto.h"
#include "plant.h"
#include "services/storage.h"

enum { kSimDevices = 8, kSimInjects = 8, kInjectRefreshMs = 500, kInjectTtlMs = 1000, kPortMax = 40, kSimMuxAddr = 0x70 };

typedef struct {
  bool          used;
  char          driver[kDrvIdMax + 1];
  uint8_t       bus;    // drv_bus_kind_t (the RGB matrix: I2C)
  uint8_t       cs;     // SPI: 0 = IO10, 1 = IO2
  uint8_t       addr;   // I2C
  int8_t        muxCh;
  cJSON *       doc;                     // the driver file (owns the vector the replays read)
  fake_replay_t replay[1 + kDrvMaxAux];  // main address, then aux addresses
  uint8_t       aux[kDrvMaxAux];
  uint8_t       auxCount;
  fake_is31_t   matrix;                  // the modelled chip of a native "is31fl3741"
} sim_dev_t;

static const char kSimMatrix[] = "is31fl3741";

typedef struct {
  char    port[kPortMax];
  cJSON * value;
} inject_t;

static sim_dev_t m_devs[kSimDevices];
static inject_t  m_injects[kSimInjects];
static double    m_speed = 1.0;
static uint32_t  m_lastRefreshMs;

// Devices behind a channel need the multiplexer: the simulator plugs a PCA9546 in at 0x70 with the first of them
// and takes it away with the last one, as someone testing on the bench would.
static void plugMux( void ) {

  bool behind = false;
  for ( int k = 0; k < kSimDevices; ++k ) {

    behind = behind || ( m_devs[k].used && m_devs[k].muxCh >= 0 );
  }
  if ( behind != ( 0 != fakeI2cMux() ) ) {

    fakeI2cSetMux( behind ? kSimMuxAddr : 0 );
  }
}

static void devFree( sim_dev_t * t_d ) {

  if ( t_d->used && DRV_BUS_SPI == t_d->bus ) {

    fakeJ40SetSpi( t_d->cs, NULL );
  }
  else if ( t_d->used && DRV_BUS_UART == t_d->bus ) {

    fakeJ40SetUart( NULL );
  }
  else if ( t_d->used ) {

    fakeI2cRemove( t_d->muxCh, t_d->addr );
    for ( uint8_t k = 0; k < t_d->auxCount; ++k ) {

      fakeI2cRemove( t_d->muxCh, t_d->aux[k] );
    }
  }
  cJSON_Delete( t_d->doc );
  memset( t_d, 0, sizeof *t_d );
  plugMux();
}

void simCmdsReset( void ) {

  for ( int k = 0; k < kSimDevices; ++k ) {

    cJSON_Delete( m_devs[k].doc );  // the fake bus was reset already
    memset( &m_devs[k], 0, sizeof m_devs[k] );
  }
  for ( int k = 0; k < kSimInjects; ++k ) {

    cJSON_Delete( m_injects[k].value );
    memset( &m_injects[k], 0, sizeof m_injects[k] );
  }
  m_speed = 1.0;
}

void simCmdsStep( void ) {

  uint32_t now = halNowMs();
  if ( now - m_lastRefreshMs < kInjectRefreshMs ) {

    return;
  }
  m_lastRefreshMs = now;
  for ( int k = 0; k < kSimInjects; ++k ) {

    if ( m_injects[k].value ) {

      runtimeOverrideSet( m_injects[k].port, m_injects[k].value, kInjectTtlMs );
    }
  }
}

double simCmdsSpeed( void ) { return m_speed; }

// ---------------------------------------------------------------- sim.get, sim.set, sim.time

static const char * faultName( plant_fault_t t_f ) {

  switch ( t_f ) {

    case PLANT_FAULT_OVERCURRENT: return "overcurrent";
    case PLANT_FAULT_RAIL_3V3: return "rail_3v3";
    case PLANT_FAULT_RAIL_5V: return "rail_5v";
    default: return NULL;
  }
}

// A plant float as the number it was set to (0.4f would print as 0.40000000596046448): six significant digits.
static void addFloat( cJSON * t_obj, const char * t_key, float t_v ) {

  char text[32];
  snprintf( text, sizeof text, "%.6g", (double)t_v );
  cJSON_AddNumberToObject( t_obj, t_key, strtod( text, NULL ) );
}

static err_t cmdGet( proto_req_t * t_req ) {

  const plant_cfg_t * c = plantCfg();
  cJSON *             r = t_req->r;
  addFloat( r, "battery_v", c->batteryV );
  if ( isnan( c->ntcC ) ) cJSON_AddNullToObject( r, "ntc_c" );
  else addFloat( r, "ntc_c", c->ntcC );
  cJSON * motor = cJSON_AddObjectToObject( r, "motor" );
  cJSON_AddBoolToObject( motor, "tacho", c->tacho );
  addFloat( motor, "inertia_s", c->inertiaS );
  addFloat( motor, "rpm", (float)plantRpm() );
  if ( faultName( c->fault ) ) cJSON_AddStringToObject( r, "fault", faultName( c->fault ) );
  else cJSON_AddNullToObject( r, "fault" );
  cJSON * devs = cJSON_AddArrayToObject( r, "devices" );
  for ( int k = 0; k < kSimDevices; ++k ) {

    if ( m_devs[k].used ) {

      char    addr[8];
      cJSON * d = cJSON_CreateObject();
      snprintf( addr, sizeof addr, "0x%02X", m_devs[k].addr );
      cJSON_AddStringToObject( d, "driver", m_devs[k].driver );
      if ( DRV_BUS_SPI == m_devs[k].bus ) {

        cJSON_AddStringToObject( d, "bus", "spi" );
        cJSON_AddStringToObject( d, "cs", m_devs[k].cs ? "io2" : "io10" );
      }
      else if ( DRV_BUS_UART == m_devs[k].bus ) {

        cJSON_AddStringToObject( d, "bus", "uart" );
      }
      else {

        cJSON_AddStringToObject( d, "addr", addr );
        if ( m_devs[k].muxCh >= 0 ) cJSON_AddNumberToObject( d, "mux_ch", m_devs[k].muxCh );
      }
      cJSON_AddItemToArray( devs, d );
    }
  }
  cJSON_AddNumberToObject( r, "speed", m_speed );
  return ERR_OK;
}

static bool setFault( proto_req_t * t_req, plant_cfg_t * t_c ) {

  const cJSON * f = cJSON_GetObjectItemCaseSensitive( t_req->args, "fault" );
  if ( !f ) {

    return true;
  }
  if ( cJSON_IsNull( f ) ) {

    t_c->fault = PLANT_FAULT_NONE;
    return true;
  }
  for ( int k = PLANT_FAULT_OVERCURRENT; k <= PLANT_FAULT_RAIL_5V; ++k ) {

    if ( cJSON_IsString( f ) && 0 == strcmp( f->valuestring, faultName( (plant_fault_t)k ) ) ) {

      t_c->fault = (plant_fault_t)k;
      return true;
    }
  }
  protoFail( t_req, ERR_BAD_ARGS, "\"fault\" must be \"overcurrent\", \"rail_3v3\", \"rail_5v\" or null" );
  return false;
}

static err_t cmdSet( proto_req_t * t_req ) {

  plant_cfg_t   c     = *plantCfg();
  const cJSON * motor = cJSON_GetObjectItemCaseSensitive( t_req->args, "motor" );
  const cJSON * ntc   = cJSON_GetObjectItemCaseSensitive( t_req->args, "ntc_c" );
  double        v     = c.batteryV;
  if ( !protoOptNum( t_req, "battery_v", 0, 36, &v ) || !setFault( t_req, &c ) ) {

    return ERR_BAD_ARGS;
  }
  c.batteryV = (float)v;
  if ( cJSON_IsNull( ntc ) ) c.ntcC = NAN;
  else if ( cJSON_IsNumber( ntc ) && ntc->valuedouble >= -40 && ntc->valuedouble <= 150 ) c.ntcC = (float)ntc->valuedouble;
  else if ( ntc ) return protoFail( t_req, ERR_BAD_ARGS, "\"ntc_c\" must be -40…150 or null" );
  if ( motor && !cJSON_IsObject( motor ) ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"motor\" must be an object" );
  }
  c.tacho    = jsonBool( motor, "tacho", c.tacho );
  c.inertiaS = (float)fmin( fmax( jsonNum( motor, "inertia_s", c.inertiaS ), 0.01 ), 10.0 );
  *plantCfg() = c;
  return cmdGet( t_req );
}

static err_t cmdTime( proto_req_t * t_req ) {

  double speed;
  if ( !protoArgNum( t_req, "speed", 0, 100, &speed ) ) {

    return ERR_BAD_ARGS;
  }
  m_speed = speed;
  cJSON_AddNumberToObject( t_req->r, "speed", m_speed );
  return ERR_OK;
}

// ---------------------------------------------------------------- sim.device.add, sim.device.remove

// The driver file: installed copy, else the bundled one. Parsed; NULL if unknown.
static cJSON * driverDoc( const char * t_id ) {

  const drv_record_t * rec  = drvRegistryFind( t_id );
  char *               text = NULL;
  size_t               len  = 0;
  cJSON *              doc  = NULL;
  if ( rec && DRV_SRC_INSTALLED == rec->source && ERR_OK == storageRead( kStorageDrvDir, t_id, 65536, &text, &len ) ) {

    doc = jsonParse( text, len );
    memFree( text );
  }
  else if ( rec && rec->bundledText ) {

    doc = jsonParse( rec->bundledText, rec->bundledLen );
  }
  return doc;
}

static bool addrArg( proto_req_t * t_req, uint8_t * t_addr, int * t_ch ) {

  const cJSON * a  = cJSON_GetObjectItemCaseSensitive( t_req->args, "addr" );
  unsigned      v  = 0;
  double        ch = -1;
  if ( cJSON_IsNumber( a ) && a->valuedouble >= 0 && a->valuedouble <= 0xFF ) {

    v = (unsigned)a->valuedouble;
  }
  else if ( cJSON_IsString( a ) && 1 != sscanf( a->valuestring, "0x%x", &v ) ) {

    v = 0;
  }
  if ( v < 0x08 || v > 0x77 ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"addr\" must be a 7-bit address (number or \"0x44\")" );
    return false;
  }
  *t_addr = (uint8_t)v;
  if ( !protoOptNum( t_req, "mux_ch", 0, 3, &ch ) ) {

    return false;
  }
  *t_ch = (int)ch;
  return true;
}

static sim_dev_t * findDev( uint8_t t_addr, int t_ch ) {

  for ( int k = 0; k < kSimDevices; ++k ) {

    if ( m_devs[k].used && DRV_BUS_I2C == m_devs[k].bus && m_devs[k].addr == t_addr && m_devs[k].muxCh == t_ch ) {

      return &m_devs[k];
    }
  }
  return NULL;
}

// The device on a J40 chip select (SPI) or on the J40 UART.
static sim_dev_t * findJ40( uint8_t t_bus, uint8_t t_cs ) {

  for ( int k = 0; k < kSimDevices; ++k ) {

    if ( m_devs[k].used && t_bus == m_devs[k].bus && ( DRV_BUS_UART == t_bus || m_devs[k].cs == t_cs ) ) {

      return &m_devs[k];
    }
  }
  return NULL;
}

// "cs": "io10" | "io2" (t_default when absent).
static bool csArg( proto_req_t * t_req, uint8_t t_default, uint8_t * t_cs ) {

  const char * cs = NULL;
  if ( !protoOptStr( t_req, "cs", &cs ) ) {

    return false;
  }
  if ( cs && 0 != strcmp( cs, "io10" ) && 0 != strcmp( cs, "io2" ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"cs\" is \"io10\" or \"io2\"" );
    return false;
  }
  *t_cs = cs ? 0 == strcmp( cs, "io2" ) : t_default;
  return true;
}

static err_t plugIn( proto_req_t * t_req, sim_dev_t * t_d, const cJSON * t_vector ) {

  const drv_model_t * m = drvRegistryModel( t_d->driver );
  fakeReplayInit( &t_d->replay[0], t_vector, -1 );
  if ( DRV_BUS_I2C != t_d->bus ) {

    if ( DRV_BUS_SPI == t_d->bus ) fakeJ40SetSpi( t_d->cs, &t_d->replay[0] );
    else fakeJ40SetUart( &t_d->replay[0] );
    t_d->used = true;
    return ERR_OK;
  }
  if ( !fakeI2cAdd( t_d->muxCh, t_d->addr, fakeReplayXfer, &t_d->replay[0] ) ) {

    return protoFail( t_req, ERR_BUSY, "The simulated bus is full" );
  }
  t_d->used = true;
  for ( uint8_t k = 0; m && k < m->auxCount; ++k ) {

    fakeReplayInit( &t_d->replay[1 + k], t_vector, m->aux[k] );
    if ( fakeI2cAdd( t_d->muxCh, m->aux[k], fakeReplayXfer, &t_d->replay[1 + k] ) ) {

      t_d->aux[t_d->auxCount++] = m->aux[k];
    }
  }
  return ERR_OK;
}

// The RGB matrix: a register model of its chip instead of a replay.
static err_t plugMatrix( proto_req_t * t_req, sim_dev_t * t_d ) {

  t_d->matrix.id = (uint8_t)( t_d->addr << 1 );
  fakeIs31PowerOn( &t_d->matrix );
  if ( !fakeI2cAdd( t_d->muxCh, t_d->addr, fakeIs31Xfer, &t_d->matrix ) ) {

    return protoFail( t_req, ERR_BUSY, "The simulated bus is full" );
  }
  t_d->used = true;
  return ERR_OK;
}

// A driver file's part: replays the first test vector.
static err_t plugDriver( proto_req_t * t_req, sim_dev_t * t_d ) {

  cJSON *       doc    = driverDoc( t_d->driver );
  const cJSON * vector = cJSON_GetArrayItem( cJSON_GetObjectItemCaseSensitive( doc, "tests" ), 0 );
  if ( !cJSON_IsObject( vector ) ) {

    cJSON_Delete( doc );
    return protoFail( t_req, ERR_NOT_FOUND, "No driver \"%.24s\" with a test vector to replay", t_d->driver );
  }
  t_d->doc = doc;
  return plugIn( t_req, t_d, vector );
}

// A part on J40: SPI on its chip select ("cs", default the driver's), or on the UART.
static err_t addJ40( proto_req_t * t_req, const char * t_id, const drv_model_t * t_m ) {

  uint8_t     cs = 0;
  sim_dev_t * d  = NULL;
  if ( DRV_BUS_SPI == t_m->bus && !csArg( t_req, t_m->spi.dc ? 0 : t_m->spi.cs, &cs ) ) {

    return ERR_BAD_ARGS;
  }
  if ( findJ40( t_m->bus, cs ) ) {

    return protoFail( t_req, ERR_EXISTS, "A simulated device sits there already" );
  }
  for ( int k = 0; !d && k < kSimDevices; ++k ) {

    d = m_devs[k].used ? NULL : &m_devs[k];
  }
  if ( !d ) {

    return protoFail( t_req, ERR_BUSY, "Too many simulated devices" );
  }
  strCopy( d->driver, sizeof d->driver, t_id );
  d->bus    = t_m->bus;
  d->cs     = cs;
  d->muxCh  = -1;
  err_t err = plugDriver( t_req, d );
  if ( ERR_OK != err ) {

    devFree( d );
  }
  return err;
}

static err_t cmdDevAdd( proto_req_t * t_req ) {

  const char * id;
  uint8_t      addr;
  int          ch;
  sim_dev_t *  d = NULL;
  if ( !protoArgStr( t_req, "driver", &id ) ) {

    return ERR_BAD_ARGS;
  }
  const drv_model_t * m = drvRegistryModel( id );
  if ( m && DRV_BUS_I2C != m->bus ) {

    return addJ40( t_req, id, m );
  }
  if ( !addrArg( t_req, &addr, &ch ) ) {

    return ERR_BAD_ARGS;
  }
  for ( int k = 0; !d && k < kSimDevices; ++k ) {

    d = m_devs[k].used ? NULL : &m_devs[k];
  }
  if ( findDev( addr, ch ) || !d ) {

    return protoFail( t_req, findDev( addr, ch ) ? ERR_EXISTS : ERR_BUSY, "%s", findDev( addr, ch ) ? "A simulated device sits there already" : "Too many simulated devices" );
  }
  strCopy( d->driver, sizeof d->driver, id );
  d->addr   = addr;
  d->muxCh  = (int8_t)ch;
  err_t err = 0 == strcmp( id, kSimMatrix ) ? plugMatrix( t_req, d ) : plugDriver( t_req, d );
  if ( ERR_OK != err ) {

    devFree( d );
  }
  plugMux();
  return err;
}

static err_t cmdDevRemove( proto_req_t * t_req ) {

  uint8_t addr, cs = 0;
  int     ch;
  bool    uart = false;
  if ( !protoOptBool( t_req, "uart", &uart ) ) {

    return ERR_BAD_ARGS;
  }
  if ( uart || cJSON_GetObjectItemCaseSensitive( t_req->args, "cs" ) ) {

    if ( !uart && !csArg( t_req, 0, &cs ) ) {

      return ERR_BAD_ARGS;
    }
    sim_dev_t * j = findJ40( uart ? DRV_BUS_UART : DRV_BUS_SPI, cs );
    if ( !j ) {

      return protoFail( t_req, ERR_NOT_FOUND, "No simulated device %s", uart ? "on the J40 UART" : "on this chip select" );
    }
    devFree( j );
    return ERR_OK;
  }
  if ( !addrArg( t_req, &addr, &ch ) ) {

    return ERR_BAD_ARGS;
  }
  sim_dev_t * d = findDev( addr, ch );
  if ( !d ) {

    return protoFail( t_req, ERR_NOT_FOUND, "No simulated device at 0x%02X", addr );
  }
  devFree( d );
  return ERR_OK;
}

// ---------------------------------------------------------------- sim.inject

static inject_t * findInject( const char * t_port, bool t_free ) {

  for ( int k = 0; k < kSimInjects; ++k ) {

    if ( m_injects[k].value && 0 == strcmp( m_injects[k].port, t_port ) ) {

      return &m_injects[k];
    }
  }
  for ( int k = 0; t_free && k < kSimInjects; ++k ) {

    if ( !m_injects[k].value ) {

      return &m_injects[k];
    }
  }
  return NULL;
}

static err_t cmdInject( proto_req_t * t_req ) {

  const char *  port;
  const cJSON * value = cJSON_GetObjectItemCaseSensitive( t_req->args, "value" );
  if ( !protoArgStr( t_req, "port", &port ) ) {

    return ERR_BAD_ARGS;
  }
  inject_t * in = findInject( port, !cJSON_IsNull( value ) && value );
  if ( !value || cJSON_IsNull( value ) ) {

    if ( in ) {

      cJSON_Delete( in->value );
      memset( in, 0, sizeof *in );
    }
    runtimeOverrideClear( port );
    return ERR_OK;
  }
  if ( !in || strlen( port ) >= kPortMax ) {

    return protoFail( t_req, ERR_BUSY, "Too many injected ports (%d)", kSimInjects );
  }
  err_t err = runtimeOverrideSet( port, value, kInjectTtlMs );
  if ( ERR_OK != err ) {

    return protoFail( t_req, err, "\"%.40s\" cannot take this value (%s)", port, errName( err ) );
  }
  cJSON_Delete( in->value );
  strCopy( in->port, sizeof in->port, port );
  in->value = cJSON_Duplicate( value, true );
  return ERR_OK;
}

static const proto_cmd_t kSimCmds[] = {
  { "sim.get", cmdGet, 0 },
  { "sim.set", cmdSet, 0 },
  { "sim.time", cmdTime, 0 },
  { "sim.device.add", cmdDevAdd, 0 },
  { "sim.device.remove", cmdDevRemove, 0 },
  { "sim.inject", cmdInject, 0 },
};

void simCmdsRegister( void ) { protoAddCommands( kSimCmds, sizeof kSimCmds / sizeof kSimCmds[0] ); }
