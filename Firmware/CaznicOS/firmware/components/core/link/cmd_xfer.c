// cmd_xfer.c – Chunked transfer commands (PLAN §6.3 "Transfer"): xfer.put, xfer.data, xfer.read, xfer.drop. xfer.put
// takes an optional SHA-256 and answers have: true when the device already holds those bytes (M23 contract §2.8).
#include <string.h>

#include "base/codec.h"
#include "caznic/limits.h"
#include "link/cmds.h"
#include "link/xfer.h"

static err_t handleErr( proto_req_t * t_req, err_t t_err ) {

  switch ( t_err ) {

    case ERR_OK: return ERR_OK;
    case ERR_EXPIRED: return protoFail( t_req, t_err, "The transfer expired after 30 s without access, or was used" );
    case ERR_NOT_FOUND: return protoFail( t_req, t_err, "No transfer with this handle" );
    case ERR_BUSY: return protoFail( t_req, t_err, "Both transfer slots are in use; finish or drop one" );
    case ERR_TOO_LARGE: return protoFail( t_req, t_err, "Larger than the transfer allows (%d bytes)", kXferUploadMax );
    default: return t_err;
  }
}

static err_t cmdPut( proto_req_t * t_req ) {

  double       size;
  const char * crcText;
  const char * sha = NULL;
  uint32_t     crc, x;
  bool         have = false;
  if ( !protoArgNum( t_req, "size", 0, kXferUploadMax, &size ) || !protoArgStr( t_req, "crc", &crcText ) ||
       !protoOptStr( t_req, "sha256", &sha ) ) {

    return ERR_BAD_ARGS;
  }
  if ( !codecHexU32( crcText, &crc ) ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"crc\" must be the CRC-32 as 8 hex digits" );
  }
  if ( sha && !codecSha256HexValid( sha ) ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"sha256\" must be the SHA-256 as 64 lower-case hex digits" );
  }
  err_t err = xferPutHave( (size_t)size, crc, sha, &x, &have );
  if ( ERR_OK == err ) {

    cJSON_AddNumberToObject( t_req->r, "x", x );
    cJSON_AddNumberToObject( t_req->r, "chunk", kXferChunk );
    if ( have ) {

      cJSON_AddBoolToObject( t_req->r, "have", true );
    }
  }
  return handleErr( t_req, err );
}

static err_t cmdData( proto_req_t * t_req ) {

  uint32_t     x;
  double       off;
  const char * data;
  size_t       next = 0;
  if ( !protoArgX( t_req, &x ) || !protoArgNum( t_req, "o", 0, kXferUploadMax, &off ) || !protoArgStr( t_req, "d", &data ) ) {

    return ERR_BAD_ARGS;
  }
  err_t err = xferData( x, (size_t)off, data, &next );
  if ( ERR_BAD_ARGS == err ) {

    return protoFail( t_req, err, "Bad chunk: the offset must continue the upload and \"d\" must be Base64 of up to %d bytes",
                      kXferChunk );
  }
  if ( ERR_TOO_LARGE == err ) {

    return protoFail( t_req, err, "The chunk goes beyond the announced size" );
  }
  cJSON_AddNumberToObject( t_req->r, "o", (double)next );
  return handleErr( t_req, err );
}

static err_t cmdRead( proto_req_t * t_req ) {

  uint32_t x;
  double   off = 0;
  char     out[( kXferChunk + 2 ) / 3 * 4 + 1];
  size_t   next = 0;
  bool     done = false;
  if ( !protoArgX( t_req, &x ) || !protoOptNum( t_req, "o", 0, kXferDownloadMax, &off ) ) {

    return ERR_BAD_ARGS;
  }
  err_t err = xferRead( x, (size_t)off, out, &next, &done );
  if ( ERR_BAD_ARGS == err ) {

    return protoFail( t_req, err, "Not a download, or the offset is beyond its end" );
  }
  if ( ERR_OK == err ) {

    cJSON_AddStringToObject( t_req->r, "d", out );
    cJSON_AddNumberToObject( t_req->r, "o", (double)next );
    cJSON_AddBoolToObject( t_req->r, "done", done );
  }
  return handleErr( t_req, err );
}

static err_t cmdDrop( proto_req_t * t_req ) {

  uint32_t x;
  if ( !protoArgX( t_req, &x ) ) {

    return ERR_BAD_ARGS;
  }
  return handleErr( t_req, xferDrop( x ) );
}

err_t cmdTakeUpload( proto_req_t * t_req, uint32_t t_x, size_t t_max, char ** t_text, size_t * t_len ) {

  err_t err = xferTakeMax( t_x, t_max, t_text, t_len );
  if ( ERR_BAD_ARGS == err ) {

    return protoFail( t_req, err, "The transfer is not complete, or it is a download" );
  }
  if ( ERR_CRC == err ) {

    return protoFail( t_req, err, "The staged document does not match its CRC; send it again" );
  }
  if ( ERR_TOO_LARGE == err ) {

    return protoFail( t_req, err, "Larger than this command takes (%u bytes)", (unsigned)t_max );
  }
  return handleErr( t_req, err );
}

err_t cmdTakeDocumentMax( proto_req_t * t_req, size_t t_max, char ** t_text, size_t * t_len ) {

  uint32_t x;
  if ( !protoArgX( t_req, &x ) ) {

    return ERR_BAD_ARGS;
  }
  return cmdTakeUpload( t_req, x, t_max, t_text, t_len );
}

err_t cmdTakeDocument( proto_req_t * t_req, char ** t_text, size_t * t_len ) {

  return cmdTakeDocumentMax( t_req, kMaxConfigBytes, t_text, t_len );
}

const proto_cmd_t g_cmdXfer[] = {
  { "xfer.put", cmdPut, 0 },
  { "xfer.data", cmdData, 0 },
  { "xfer.read", cmdRead, 0 },
  { "xfer.drop", cmdDrop, 0 },
};
const size_t g_cmdXferCount = sizeof g_cmdXfer / sizeof g_cmdXfer[0];
