// vm_stub.c – drvvm.h for builds without WAMR (CAZNIC_HAVE_WAMR undefined): no code VM; hello.caps lacks "code".
#include "vm/drvvm.h"

#ifndef CAZNIC_HAVE_WAMR

#include <stdio.h>
#include <string.h>

static void unavailable( vm_result_t * t_res ) {

  if ( t_res ) {

    memset( t_res, 0, sizeof *t_res );
    t_res->status = VM_UNAVAILABLE;
    snprintf( t_res->msg, sizeof t_res->msg, "this build has no code VM" );
  }
}

bool   vmAvailable( void ) { return false; }
err_t  vmInit( void ) { return ERR_OK; }
void   vmShutdown( void ) {}
size_t vmHeapUsed( void ) { return 0; }

vm_module_t * vmModuleLoad( const uint8_t * t_bytes, size_t t_len, vm_result_t * t_res ) {

  (void)t_bytes;
  (void)t_len;
  unavailable( t_res );
  return NULL;
}

void vmModuleFree( vm_module_t * t_m ) { (void)t_m; }

bool vmModuleHas( const vm_module_t * t_m, vm_fn_t t_fn ) {

  (void)t_m;
  (void)t_fn;
  return false;
}

vm_inst_t * vmInstNew( vm_module_t * t_m, const vm_host_t * t_host, void * t_ctx, vm_result_t * t_res ) {

  (void)t_m;
  (void)t_host;
  (void)t_ctx;
  unavailable( t_res );
  return NULL;
}

void vmInstFree( vm_inst_t * t_i ) { (void)t_i; }

vm_status_t vmCall( vm_inst_t * t_i, vm_fn_t t_fn, vm_result_t * t_res ) {

  (void)t_i;
  (void)t_fn;
  unavailable( t_res );
  return VM_UNAVAILABLE;
}

#endif
