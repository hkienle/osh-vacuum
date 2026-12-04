// Small NVS helpers (namespace "osh")
#pragma once
#include <stddef.h>
#include <stdint.h>

int32_t settingsGetI32( const char * t_key, int32_t t_def );
void    settingsSetI32( const char * t_key, int32_t t_v );
float   settingsGetF( const char * t_key, float t_def );
void    settingsSetF( const char * t_key, float t_v );
size_t  settingsGetStr( const char * t_key, char * t_buf, size_t t_max );  // 0 if missing
void    settingsSetStr( const char * t_key, const char * t_v );
