// xfer.h – Staged documents for chunked transfers (PLAN §6.3 "Transfer"): uploads the app sends with xfer.put /
// xfer.data before a consuming command, and downloads the device offers (catalog, configurations, drivers, the running
// graph) that the app reads with xfer.read. Two slots in PSRAM; a slot expires 30 s after its last access.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "cJSON.h"

void xferInit( void );

// Frees every slot.
void xferShutdown( void );

// Starts an upload of t_size bytes with CRC-32 t_crc. ERR_TOO_LARGE, ERR_BUSY (both slots hold unfinished
// transfers), ERR_NO_MEMORY.
err_t xferPut( size_t t_size, uint32_t t_crc, uint32_t * t_x );

// Appends a Base64 chunk at offset t_off (must equal the bytes received so far). ERR_NOT_FOUND / ERR_EXPIRED,
// ERR_BAD_ARGS (offset, Base64, more than kXferChunk bytes), ERR_TOO_LARGE (beyond the announced size).
err_t xferData( uint32_t t_x, size_t t_off, const char * t_b64, size_t * t_next );

// Takes a finished upload for a consuming command: checks size and CRC and frees the slot. *t_text is a terminated
// memAlloc block the caller frees. ERR_NOT_FOUND / ERR_EXPIRED, ERR_BAD_ARGS (incomplete or a download), ERR_CRC.
err_t xferTake( uint32_t t_x, char ** t_text, size_t * t_len );

// Offers a document for download; takes ownership of t_text (memAlloc) in every case. ERR_TOO_LARGE, ERR_BUSY.
err_t xferOffer( char * t_text, size_t t_len, uint32_t * t_x, uint32_t * t_crc );

// Base64 of up to kXferChunk bytes at t_off into t_out (codecBase64Len(kXferChunk) + 1 bytes).
err_t xferRead( uint32_t t_x, size_t t_off, char * t_out, size_t * t_next, bool * t_done );

err_t xferDrop( uint32_t t_x );

// Frees slots not accessed for kXferTtlMs (link task).
void xferStep( void );

// Reads the handle argument "x" (number or decimal string). False when missing or malformed.
bool xferHandleArg( const cJSON * t_args, uint32_t * t_x );

// Adds {x, size, crc} for an offered document to t_obj (the result of catalog.get, cfg.read, graph.get, drv.read).
// Takes ownership of t_text. Returns the error of xferOffer.
err_t xferOfferInto( cJSON * t_obj, char * t_text, size_t t_len );
