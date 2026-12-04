// Line-based JSON protocol over USB-Serial-JTAG and BLE (see ../../PROTOCOL.md)
#pragma once
#include <stddef.h>
#include "app.h"

typedef bool ( *handler_t )( const cJSON * t_req, ctx_t * t_ctx );

void        protoInit( void );
void        protoRegister( const char * t_cmd, handler_t t_h );
void        protoFeed( link_t t_link, const uint8_t * t_data, size_t t_len );  // thread-safe
void        protoPoll( void );

void        emit( cJSON * t_msg );                    // to all connected links, does not free
void        emitTo( link_t t_link, cJSON * t_msg );   // does not free
void        emitEvt( const char * t_src, cJSON * t_extra );  // {"t":"evt","src":..} + fields of t_extra (freed)
void        logMsg( char t_lvl, const char * t_fmt, ... );
uint32_t    linkLastRx( link_t t_link );
bool        linkConnected( link_t t_link );
const char* linkName( link_t t_link );
