#pragma once
#include <stdint.h>
void     tachoInit( void );
void     tachoPoll( void );
void     tachoSetPpr( int t_ppr );
int      tachoPpr( void );
uint32_t tachoTotal( void );   // edges since boot
