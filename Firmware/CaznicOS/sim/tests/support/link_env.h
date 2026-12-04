// link_env.h – A test client on a link of the simulated device (sim_harness): request lines in through linkRxBytes,
// everything the device sends captured line by line. Requests may use single quotes; "req" is added automatically.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"
#include "hal/hal.h"

// Connects the link and captures its output (forgets earlier lines).
void linkEnvOpen( hal_link_t t_link );

// Disconnects the link (the device sees the transport go away).
void linkEnvClose( hal_link_t t_link );

// Disconnects every link and frees the captured lines (harness teardown).
void linkEnvResetAll( void );

// Raw bytes into the device (no newline added).
void linkEnvSendRaw( hal_link_t t_link, const char * t_bytes, size_t t_n );

// Sends one request and runs the device until its response arrives (at most t_maxMs of virtual time, 0 = 2000).
// Returns the whole response object (free with cJSON_Delete), or NULL on timeout.
cJSON * linkEnvRequestFor( hal_link_t t_link, const char * t_json, uint32_t t_maxMs );
cJSON * linkEnvRequest( hal_link_t t_link, const char * t_json );

// Sends a request that must succeed; returns its detached result "r" (free with cJSON_Delete). Fails the test
// otherwise, naming the error.
cJSON * linkEnvOk( hal_link_t t_link, const char * t_json );

// Sends a request that must fail; returns the error code ("bad_args"). The message of the last error is kept.
const char * linkEnvErr( hal_link_t t_link, const char * t_json );
const char * linkEnvLastMsg( void );

// Captured lines (responses and unsolicited frames), oldest first, and the ones containing t_text.
size_t       linkEnvLineCount( hal_link_t t_link );
const char * linkEnvLine( hal_link_t t_link, size_t t_index );
int          linkEnvCount( hal_link_t t_link, const char * t_text );
const char * linkEnvFind( hal_link_t t_link, const char * t_text );  // last line containing it, NULL if none
void         linkEnvClear( hal_link_t t_link );

// Longest captured line (bytes, without the newline).
size_t linkEnvLongest( hal_link_t t_link );

// Uploads a document through xfer.put / xfer.data; returns the handle. Fails the test on errors.
unsigned linkEnvUpload( hal_link_t t_link, const char * t_text, size_t t_len );

// Downloads an offered document ({x, size, crc} result) through xfer.read; returns a malloc'd terminated text.
char * linkEnvDownload( hal_link_t t_link, const cJSON * t_offer );
