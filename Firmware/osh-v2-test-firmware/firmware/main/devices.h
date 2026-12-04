// Qwiic devices: selection (persisted), conflict check, drivers, polling
#pragma once
#include "app.h"

void devicesInit( void );
void devicesPoll( void );
void devicesReinit( void );
void devicesTypes( cJSON * t_out );
void devicesList( cJSON * t_out );
bool devicesSet( const cJSON * t_devs, ctx_t * t_ctx );
bool devicesCmd( const char * t_id, const char * t_action, const cJSON * t_args, ctx_t * t_ctx );
bool devicesTest( const char * t_id, ctx_t * t_ctx );
