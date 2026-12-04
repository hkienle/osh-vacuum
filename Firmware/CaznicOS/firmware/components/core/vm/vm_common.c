// vm_common.c – The budgets and names of drvvm.h, shared by vm/drvvm.c and vm/vm_stub.c (M23 contract; frozen).
#include "vm/drvvm.h"

const vm_budget_t g_vmBudget[VM_FN_COUNT] = {
  [VM_FN_DETECT] = { 2000000u, 150u }, [VM_FN_INIT] = { 20000000u, 2000u }, [VM_FN_POLL] = { 2000000u, 150u },
  [VM_FN_WRITE]  = { 2000000u, 150u }, [VM_FN_STOP] = { 500000u, 100u },    [VM_FN_SAFE] = { 500000u, 100u },
};

const char * vmFnName( vm_fn_t t_fn ) {

  static const char * const kNames[VM_FN_COUNT] = { "drv_detect", "drv_init", "drv_poll", "drv_write", "drv_stop", "drv_safe" };
  return (unsigned)t_fn < (unsigned)VM_FN_COUNT ? kNames[t_fn] : "?";
}

const char * vmStatusName( vm_status_t t_s ) {

  static const char * const kNames[VM_STATUS_COUNT] = { "ok", "missing", "trap", "budget", "budget", "dead", "no_memory", "invalid", "unavailable" };
  return (unsigned)t_s < (unsigned)VM_STATUS_COUNT ? kNames[t_s] : "?";
}
