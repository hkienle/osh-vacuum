// cmd_i2c.c – The Qwiic bus from the app (PLAN §6.3 "I2C and drivers"): i2c.scan with driver suggestions, raw
// i2c.xfer to addresses no running node owns (no writes while STOP or a fault is latched), i2c.recover. Also the
// address and owner helpers of cmd_drv.c.
#include <stdio.h>
#include <string.h>

#include "base/hexbytes.h"
#include "caznic/limits.h"
#include "driver/drv_bench.h"
#include "driver/drv_registry.h"
#include "graph/catalog.h"
#include "graph/runtime.h"
#include "link/cmds.h"
#include "services/i2cbus.h"

enum { kScanMax = 64, kScanBudget = 1800 };

bool cmdArgAddr( proto_req_t * t_req, uint8_t * t_addr ) {

  const cJSON * a = cJSON_GetObjectItemCaseSensitive( t_req->args, "addr" );
  unsigned      v = 0x100;
  if ( cJSON_IsNumber( a ) && a->valuedouble >= 0 && a->valuedouble <= 0xFF && a->valuedouble == (int)a->valuedouble ) {

    v = (unsigned)a->valuedouble;
  }
  else if ( cJSON_IsString( a ) ) {

    char tail = 0;
    if ( 1 != sscanf( a->valuestring, "0x%x%c", &v, &tail ) && 1 != sscanf( a->valuestring, "0X%x%c", &v, &tail ) ) {

      v = 0x100;
    }
  }
  if ( v < kI2cAddrMin || v > kI2cAddrMax ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"addr\" must be a 7-bit address 0x08–0x77 (number or \"0x44\")" );
    return false;
  }
  *t_addr = (uint8_t)v;
  return true;
}

bool cmdArgMuxCh( proto_req_t * t_req, int * t_ch ) {

  double ch = -1;
  if ( !protoOptNum( t_req, "mux_ch", 0, kI2cMuxChans - 1, &ch ) ) {

    return false;
  }
  if ( ch >= 0 && i2cbusMux() < 0 ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"mux_ch\" needs a multiplexer in the running configuration" );
    return false;
  }
  *t_ch = (int)ch;
  return true;
}

static bool claims( const char * t_res, int t_ch, uint8_t t_addr ) {

  int      ch;
  unsigned addr;
  return 2 == sscanf( t_res, "i2c:%d:%x", &ch, &addr ) && addr == t_addr && ( ch == t_ch || ch < 0 || t_ch < 0 );
}

bool cmdI2cOwner( int t_muxCh, uint8_t t_addr, char * t_out, size_t t_size ) {

  bool found = i2cbusProtected( t_addr );
  strCopy( t_out, t_size, found ? "system" : "" );
  runtimeLock();
  const graph_t * g = runtimeGraph();
  for ( uint16_t k = 0; g && !found && k < g->count; ++k ) {

    for ( uint8_t r = 0; !found && r < g->nodes[k].resCount; ++r ) {

      found = claims( g->nodes[k].res[r], t_muxCh, t_addr );
      if ( found ) {

        strCopy( t_out, t_size, g->nodes[k].id );
      }
    }
  }
  runtimeUnlock();
  return found;
}

// ---------------------------------------------------------------- i2c.scan

typedef struct {
  int8_t  ch[kScanMax];
  uint8_t addr[kScanMax];
  int     n;
} scan_t;

static void onFound( void * t_ctx, int t_muxCh, uint8_t t_addr ) {

  scan_t * s = t_ctx;
  if ( s->n < kScanMax ) {

    s->ch[s->n]   = (int8_t)t_muxCh;
    s->addr[s->n] = t_addr;
    s->n++;
  }
}

// The driver's detect sequence at this address (true without one: it cannot be ruled out).
static bool detectRuns( const drv_model_t * t_m, int t_ch, uint8_t t_addr ) {

  drv_bench_t b;
  drv_bus_t   bus;
  node_err_t  ne;
  if ( !t_m->hasSeq[DRV_SEQ_DETECT] ) {

    return true;
  }
  bool ok = drvBenchOpen( &b, t_m );
  if ( ok ) {

    drvInstReset( &b.inst );
    b.inst.addr = t_addr;
    drvBusI2c( &bus, t_ch );
    ok = drvBenchParams( &b, NULL, ne.msg, sizeof ne.msg ) && ERR_OK == drvExecRun( &b.inst, DRV_SEQ_DETECT, &bus, &ne );
  }
  drvBenchClose( &b );
  return ok;
}

static cJSON * matchesOf( int t_ch, uint8_t t_addr, bool t_detect ) {

  cJSON * list = cJSON_CreateArray();
  for ( size_t k = 0; k < drvRegistryCount(); ++k ) {

    const drv_record_t * rec = drvRegistryAt( k );
    const drv_model_t *  m   = drvRegistryModel( rec->id );
    bool                 hit = false;
    for ( uint8_t a = 0; m && a < m->addrCount; ++a ) {

      hit = hit || m->addrs[a] == t_addr;
    }
    if ( hit && ( !t_detect || detectRuns( m, t_ch, t_addr ) ) ) {

      cJSON_AddItemToArray( list, cJSON_CreateString( rec->id ) );
    }
  }
  // native types for a Qwiic device: their descriptor names the addresses, their detect hook (if any) confirms
  for ( uint16_t k = 0; k < catalogCount(); ++k ) {

    const catalog_entry_t * e = catalogAt( k );
    if ( !e->isDriver && catalogHasI2cAddr( e, t_addr ) && ( !t_detect || !e->vt->detect || e->vt->detect( t_ch, t_addr ) ) ) {

      cJSON_AddItemToArray( list, cJSON_CreateString( e->type ) );
    }
  }
  return list;
}

static cJSON * foundEntry( int t_ch, uint8_t t_addr, bool t_detect ) {

  char    owner[kIdMax + 1];
  char    addr[8];
  cJSON * e    = cJSON_CreateObject();
  bool    used = cmdI2cOwner( t_ch, t_addr, owner, sizeof owner );
  snprintf( addr, sizeof addr, "0x%02X", t_addr );
  cJSON_AddStringToObject( e, "addr", addr );
  if ( t_ch >= 0 ) cJSON_AddNumberToObject( e, "mux_ch", t_ch );
  else cJSON_AddNullToObject( e, "mux_ch" );
  if ( used ) cJSON_AddStringToObject( e, "used_by", owner );
  else cJSON_AddNullToObject( e, "used_by" );
  // a running node's device is left alone: its sequence could be interrupted
  cJSON_AddItemToObject( e, "matches", 0 == strcmp( owner, "system" ) ? cJSON_CreateArray() : matchesOf( t_ch, t_addr, t_detect && !used ) );
  return e;
}

// The scan may write to an address to find out whether it is a multiplexer unless a running module owns it.
static bool mayTestMux( uint8_t t_addr ) {

  char owner[kIdMax + 1];
  return !cmdI2cOwner( -1, t_addr, owner, sizeof owner );
}

// `mux`: the multiplexer the scan looked behind, and whether the running configuration declares it (if not, a
// configuration that uses its channels must add `i2c.mux`).
static void addMux( cJSON * t_r, int t_mux ) {

  char addr[12];  // "0x" and up to 8 hex digits, so GCC sees room for any value
  if ( t_mux < 0 ) {

    cJSON_AddNullToObject( t_r, "mux" );
    return;
  }
  snprintf( addr, sizeof addr, "0x%02X", (unsigned)t_mux );
  cJSON * m = cJSON_AddObjectToObject( t_r, "mux" );
  cJSON_AddStringToObject( m, "addr", addr );
  cJSON_AddBoolToObject( m, "configured", t_mux == i2cbusMux() );
}

static err_t cmdScan( proto_req_t * t_req ) {

  static scan_t s;  // link task only
  bool          detect = false, sda, scl;
  size_t        used   = 0;
  if ( !protoOptBool( t_req, "detect", &detect ) ) {

    return ERR_BAD_ARGS;
  }
  s.n     = 0;
  int mux = i2cbusScan( mayTestMux, onFound, &s );
  i2cbusLines( &sda, &scl );
  cJSON * bus = cJSON_AddObjectToObject( t_req->r, "bus" );
  cJSON_AddBoolToObject( bus, "sda", sda );
  cJSON_AddBoolToObject( bus, "scl", scl );
  addMux( t_req->r, mux );
  cJSON * found = cJSON_AddArrayToObject( t_req->r, "found" );
  for ( int k = 0; k < s.n; ++k ) {

    if ( !protoBudgetAdd( found, foundEntry( s.ch[k], s.addr[k], detect ), kScanBudget, &used ) ) {

      cJSON_AddTrueToObject( t_req->r, "truncated" );
      break;
    }
  }
  i2cbusScanDone();  // detect sequences behind a found multiplexer are over
  return ERR_OK;
}

// ---------------------------------------------------------------- i2c.xfer, i2c.recover

err_t cmdI2cError( proto_req_t * t_req, err_t t_err, uint8_t t_addr ) {

  char    addr[8];
  cJSON * d = cJSON_CreateObject();
  snprintf( addr, sizeof addr, "0x%02X", t_addr );
  cJSON_AddStringToObject( d, "code", errName( t_err ) );
  cJSON_AddStringToObject( d, "addr", addr );
  protoSetDetails( t_req, d );
  return protoFail( t_req, ERR_I2C, "%s at %s", ERR_NACK == t_err ? "No acknowledge" : ERR_TIMEOUT == t_err ? "Timeout" : "Bus error", addr );
}

static bool xferArgs( proto_req_t * t_req, uint8_t * t_w, size_t * t_wn, double * t_rn ) {

  const char * w = NULL;
  *t_wn          = 0;
  if ( !protoOptStr( t_req, "w", &w ) || !protoOptNum( t_req, "r", 0, kI2cXferMax, t_rn ) ) {

    return false;
  }
  if ( w && !hexParse( w, t_w, NULL, kI2cXferMax, t_wn ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"w\" must be up to %d hex bytes (\"00 E3\")", kI2cXferMax );
    return false;
  }
  return true;
}

static err_t cmdXfer( proto_req_t * t_req ) {

  uint8_t addr, w[kI2cXferMax], r[kI2cXferMax];
  int     ch = -1;
  size_t  wn = 0;
  double  rn = 0;
  char    owner[kIdMax + 1], hex[3 * kI2cXferMax + 1];
  if ( !cmdArgAddr( t_req, &addr ) || !cmdArgMuxCh( t_req, &ch ) || !xferArgs( t_req, w, &wn, &rn ) ) {

    return ERR_BAD_ARGS;
  }
  if ( wn && i2cbusProtected( addr ) ) {

    return protoFail( t_req, ERR_REFUSED, "0x%02X is the on-board current sensor or the multiplexer; it cannot be written", addr );
  }
  err_t err = cmdRawMaySend( t_req, wn > ( rn > 0 ? 1u : 0u ) );  // a register pointer before a read is a read
  if ( ERR_OK != err ) {

    return err;
  }
  if ( cmdI2cOwner( ch, addr, owner, sizeof owner ) && 0 != strcmp( owner, "system" ) ) {

    return protoFail( t_req, ERR_IN_USE, "0x%02X belongs to node \"%s\" of the running graph", addr, owner );
  }
  uint64_t t0 = i2cbusNowUs();
  err         = i2cbusXfer( ch, addr, w, wn, r, (size_t)rn );
  if ( ERR_OK != err ) {

    return cmdI2cError( t_req, err, addr );
  }
  hexFormat( r, (size_t)rn, hex, sizeof hex );
  cJSON_AddStringToObject( t_req->r, "r", hex );
  cJSON_AddNumberToObject( t_req->r, "ms", (double)( i2cbusNowUs() - t0 ) / 1000.0 );
  return ERR_OK;
}

static err_t cmdRecover( proto_req_t * t_req ) {

  bool sda, scl;
  i2cbusRecover();
  i2cbusLines( &sda, &scl );
  cJSON_AddBoolToObject( t_req->r, "sda", sda );
  cJSON_AddBoolToObject( t_req->r, "scl", scl );
  return ERR_OK;
}

const proto_cmd_t g_cmdI2c[] = {
  { "i2c.scan", cmdScan, 0 },
  { "i2c.xfer", cmdXfer, PROTO_CONTROL },
  { "i2c.recover", cmdRecover, PROTO_CONTROL },
};
const size_t g_cmdI2cCount = sizeof g_cmdI2c / sizeof g_cmdI2c[0];
