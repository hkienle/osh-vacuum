// "Sauger-Bedienung": buttons drive the motor like the finished vacuum
#pragma once
#include "app.h"

void vacInit( void );
void vacPoll( void );
bool vacConfigure( const cJSON * t_cfg, ctx_t * t_ctx );
bool vacEnable( bool t_on, ctx_t * t_ctx );
void vacStop( void );
void vacFill( cJSON * t_o );
void vacCfgOut( cJSON * t_o );
