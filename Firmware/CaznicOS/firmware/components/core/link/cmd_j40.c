// cmd_j40.c – SPI and the UART on J40 from the app (proposal §2.4): raw spi.xfer and uart.xfer to what no running
// node owns, the ownership check drv.test uses for SPI and UART drivers, and the hold rule of every raw transfer.
#include <stdio.h>
#include <string.h>

#include "base/hexbytes.h"
#include "driver/drv_model.h"
#include "graph/resources.h"
#include "hal/hal.h"
#include "graph/runtime.h"
#include "link/cmds.h"
#include "services/safety.h"
#include "services/spibus.h"
#include "services/uartport.h"

enum { kRawMax = 128 };  // bytes one raw transfer sends or receives

// The running node whose claim excludes t_res, into t_out. False and "" when nobody's does.
static bool owner( const char * t_res, char * t_out, size_t t_size ) {

  bool found = false;
  t_out[0]   = 0;
  runtimeLock();
  const graph_t * g = runtimeGraph();
  for ( uint16_t k = 0; g && !found && k < g->count; ++k ) {

    for ( uint8_t r = 0; !found && r < g->nodes[k].resCount; ++r ) {

      found = resourceConflict( g->nodes[k].res[r], t_res );
      if ( found ) {

        strCopy( t_out, t_size, g->nodes[k].id );
      }
    }
  }
  runtimeUnlock();
  return found;
}

static err_t freeOrFail( proto_req_t * t_req, const char * t_res, const char * t_what ) {

  char id[kIdMax + 1];
  if ( owner( t_res, id, sizeof id ) ) {

    return protoFail( t_req, ERR_IN_USE, "%s belongs to node \"%s\" of the running graph", t_what, id );
  }
  return ERR_OK;
}

err_t cmdJ40Free( proto_req_t * t_req, const drv_model_t * t_m, uint8_t t_cs ) {

  err_t err = ERR_OK;
  if ( DRV_BUS_SPI == t_m->bus ) {

    bool io2 = t_m->spi.dc || t_cs;
    err      = freeOrFail( t_req, io2 && !t_m->spi.dc ? "spi:cs:io2" : "spi:cs:io10", io2 && !t_m->spi.dc ? "IO2" : "The chip select IO10" );
    if ( ERR_OK == err && t_m->spi.dc ) err = freeOrFail( t_req, "pin:io2", "IO2 (D/C)" );
  }
  if ( DRV_BUS_UART == t_m->bus ) {

    err = freeOrFail( t_req, "uart:j40", "The J40 UART" );
    if ( ERR_OK == err && t_m->uart.rs485 ) err = freeOrFail( t_req, "pin:io2", "IO2 (RS-485 direction)" );
  }
  return err;
}

err_t cmdRawMaySend( proto_req_t * t_req, bool t_sends ) {

  if ( t_sends && safetyBlocked() ) {

    return protoFail( t_req, ERR_REFUSED, "Actuators are held (%s): arm the outputs or reset STOP first",
                      safetyStateName() );  // drv.test's words
  }
  return ERR_OK;
}

bool cmdArgCs( proto_req_t * t_req, uint8_t t_default, uint8_t * t_cs ) {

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

static bool hexArg( proto_req_t * t_req, const char * t_key, uint8_t * t_out, size_t * t_n ) {

  const char * s = NULL;
  *t_n           = 0;
  if ( !protoOptStr( t_req, t_key, &s ) ) {

    return false;
  }
  if ( s && !hexParse( s, t_out, NULL, kRawMax, t_n ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"%s\" must be up to %d hex bytes (\"9F 00\")", t_key, kRawMax );
    return false;
  }
  return true;
}

static void addHex( proto_req_t * t_req, const char * t_key, const uint8_t * t_b, size_t t_n ) {

  char hex[3 * kRawMax + 1];
  hexFormat( t_b, t_n, hex, sizeof hex );
  cJSON_AddStringToObject( t_req->r, t_key, hex );
}

// ---------------------------------------------------------------- spi.xfer

// {cs?, hz?, mode?, dc?, w?, r?, duplex?} → {r, ms}: w goes out, then r bytes are read (zeros go out); with duplex the
// bytes clocked in while w goes out are returned instead.
static err_t cmdSpi( proto_req_t * t_req ) {

  uint8_t      cs = 0, w[kRawMax], rd[2 * kRawMax], tx[2 * kRawMax] = { 0 };
  size_t       wn = 0;
  double       hz = 1000000, mode = 0, dc = -1, rn = 0;
  bool         duplex = false;
  spibus_dev_t dev;
  if ( !cmdArgCs( t_req, 0, &cs ) || !protoOptNum( t_req, "hz", kSpiMinHz, kSpiMaxHz, &hz ) ||
       !protoOptNum( t_req, "mode", 0, 3, &mode ) || !protoOptNum( t_req, "dc", 0, 1, &dc ) ||
       !protoOptNum( t_req, "r", 0, kRawMax, &rn ) || !protoOptBool( t_req, "duplex", &duplex ) || !hexArg( t_req, "w", w, &wn ) ) {

    return ERR_BAD_ARGS;
  }
  if ( dc >= 0 && cs ) {

    return protoFail( t_req, ERR_BAD_ARGS, "IO2 cannot be both the chip select and D/C" );
  }
  if ( duplex && rn ) {

    return protoFail( t_req, ERR_BAD_ARGS, "with \"duplex\" the reply is as long as \"w\": leave \"r\" out" );
  }
  err_t err = cmdRawMaySend( t_req, wn > 0 );  // a read clocks out zeros only
  if ( ERR_OK == err ) err = freeOrFail( t_req, cs ? "spi:cs:io2" : "spi:cs:io10", cs ? "IO2" : "The chip select IO10" );
  if ( ERR_OK == err && dc >= 0 ) err = freeOrFail( t_req, "pin:io2", "IO2 (D/C)" );
  if ( ERR_OK != err ) {

    return err;
  }
  dev = ( spibus_dev_t ){ .hz = (uint32_t)hz, .mode = (uint8_t)mode, .cs = cs, .dc = (int8_t)dc };
  memcpy( tx, w, wn );
  size_t   n  = wn + ( duplex ? 0 : (size_t)rn );
  uint64_t t0 = halNowUs();
  err         = spibusXfer( &dev, tx, rd, n );
  if ( ERR_OK != err ) {

    return protoFail( t_req, err, "SPI transfer failed (%s)", errName( err ) );
  }
  addHex( t_req, "r", duplex ? rd : rd + wn, duplex ? wn : (size_t)rn );
  cJSON_AddNumberToObject( t_req->r, "ms", (double)( halNowUs() - t0 ) / 1000.0 );
  return ERR_OK;
}

// ---------------------------------------------------------------- uart.xfer

// {baud, format?, rs485?, flush?, tx?, rx?, until?, timeout_ms?} → {rx, got, timeout}: drops stale bytes (unless
// flush is false), sends tx, then receives up to rx bytes (or up to the end byte until) within timeout_ms. The port
// is closed again afterwards, so the console comes back.
static err_t cmdUart( proto_req_t * t_req ) {

  uint8_t        tx[kRawMax], rx[kRawMax], end = 0;
  size_t         txn = 0, ends = 0, got = 0;
  double         baud = 0, rn = 0, timeoutMs = 100;
  bool           flush = true, rs485 = false;
  const char *   format = "8N1", * until = NULL;
  uartport_cfg_t cfg    = { 0 };
  if ( !protoArgNum( t_req, "baud", kUartMinBaud, kUartMaxBaud, &baud ) || !protoOptStr( t_req, "format", &format ) ||
       !protoOptBool( t_req, "rs485", &rs485 ) || !protoOptBool( t_req, "flush", &flush ) || !hexArg( t_req, "tx", tx, &txn ) ||
       !protoOptNum( t_req, "rx", 0, kRawMax, &rn ) || !protoOptStr( t_req, "until", &until ) ||
       !protoOptNum( t_req, "timeout_ms", 1, 2000, &timeoutMs ) ) {

    return ERR_BAD_ARGS;
  }
  if ( !uartportParseFormat( format ? format : "8N1", &cfg ) ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"format\" is data bits, parity, stop bits: \"8N1\", \"8E1\", \"7E1\" …" );
  }
  if ( until && !( hexParse( until, &end, NULL, 1, &ends ) && 1 == ends ) ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"until\" is one hex byte such as \"0A\"" );
  }
  if ( until && 0 == rn ) {

    rn = kRawMax;
  }
  err_t err = cmdRawMaySend( t_req, txn > 0 );
  if ( ERR_OK == err ) err = freeOrFail( t_req, "uart:j40", "The J40 UART" );
  if ( ERR_OK == err && rs485 ) err = freeOrFail( t_req, "pin:io2", "IO2 (RS-485 direction)" );
  if ( ERR_OK != err ) {

    return err;
  }
  cfg.baud    = (uint32_t)baud;
  cfg.rs485   = rs485;
  bool wasOpen = uartportIsOpen();
  err          = uartportOpen( &cfg );
  if ( ERR_OK == err && flush ) uartportFlush();
  if ( ERR_OK == err && txn ) err = uartportWrite( tx, txn );
  err_t rxErr = ERR_OK;
  if ( ERR_OK == err && rn > 0 ) rxErr = uartportRead( rx, (size_t)rn, until ? end : -1, (uint32_t)( timeoutMs * 1000 ), &got );
  if ( !wasOpen ) {

    uartportClose();
  }
  if ( ERR_OK != err || ( ERR_OK != rxErr && ERR_TIMEOUT != rxErr ) ) {

    return protoFail( t_req, ERR_BUS, "The J40 UART failed (%s)", errName( ERR_OK != err ? err : rxErr ) );
  }
  addHex( t_req, "rx", rx, got );
  cJSON_AddNumberToObject( t_req->r, "got", (double)got );
  cJSON_AddBoolToObject( t_req->r, "timeout", ERR_TIMEOUT == rxErr );
  return ERR_OK;
}

const proto_cmd_t g_cmdJ40[] = {
  { "spi.xfer", cmdSpi, PROTO_CONTROL },
  { "uart.xfer", cmdUart, PROTO_CONTROL },
};
const size_t g_cmdJ40Count = sizeof g_cmdJ40 / sizeof g_cmdJ40[0];
