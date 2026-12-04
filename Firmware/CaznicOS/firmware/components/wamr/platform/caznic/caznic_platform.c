// caznic_platform.c – WAMR's OS layer on the CaznicOS core (M23): memory from memAlloc(MEM_BIG) (PSRAM on the device),
// time from the HAL, WAMR's own log lines into the device log. Everything WAMR allocates for modules and instances goes
// through vm/drvvm.c's allocator instead (Alloc_With_Allocator); these functions only serve WAMR's fallbacks.
#include "platform_api_extension.h"
#include "platform_api_vmcore.h"
#include "runtime_timer.h"
#include "wasm_c_api.h"

#include "base/log.h"
#include "base/mem.h"
#include "hal/hal.h"

// The budget of a code block is counted per fast-interpreter dispatch, and WAMR checks it only in the
// labels-as-values dispatch: without it a `for(;;)` would never end.
#if WASM_ENABLE_INSTRUCTION_METERING == 0 || WASM_ENABLE_LABELS_AS_VALUES == 0 || WASM_ENABLE_FAST_INTERP == 0
#error "CaznicOS needs WAMR's fast interpreter with instruction metering and labels-as-values dispatch"
#endif

// A block from os_malloc starts with its size, so os_realloc can copy it. 8 bytes keep the payload 8-aligned.
typedef union {
  uint32_t size;
  uint64_t align;
} block_head_t;

static char   m_line[kLogLineMax];  // os_printf collects a line here until '\n'
static size_t m_lineLen = 0;

int bh_platform_init( void ) { return 0; }

void bh_platform_destroy( void ) {}

void * os_malloc( unsigned t_size ) {

  block_head_t * h = memAlloc( sizeof *h + t_size, MEM_BIG );
  if ( !h ) {

    return NULL;
  }
  h->size = t_size;
  return h + 1;
}

void os_free( void * t_ptr ) {

  if ( t_ptr ) {

    memFree( (block_head_t *)t_ptr - 1 );
  }
}

void * os_realloc( void * t_ptr, unsigned t_size ) {

  void * p = os_malloc( t_size );
  if ( p && t_ptr ) {

    uint32_t old = ( (block_head_t *)t_ptr - 1 )->size;
    memcpy( p, t_ptr, old < t_size ? old : t_size );
    os_free( t_ptr );
  }
  return p;
}

static void flushLine( void ) {

  if ( m_lineLen ) {

    m_line[m_lineLen] = 0;
    logWrite( HAL_LOG_WARN, "wamr: %s", m_line );
    m_lineLen = 0;
  }
}

int os_vprintf( const char * t_fmt, va_list t_ap ) {

  char text[kLogLineMax];
  int  n = vsnprintf( text, sizeof text, t_fmt, t_ap );
  for ( const char * c = text; *c; ++c ) {

    if ( '\n' == *c || m_lineLen + 1 >= sizeof m_line ) {

      flushLine();
    }
    if ( '\n' != *c ) {

      m_line[m_lineLen++] = *c;
    }
  }
  return n;
}

int os_printf( const char * t_fmt, ... ) {

  va_list ap;
  va_start( ap, t_fmt );
  int n = os_vprintf( t_fmt, ap );
  va_end( ap );
  return n;
}

uint64 os_time_get_boot_us( void ) { return halNowUs(); }

uint64 os_time_thread_cputime_us( void ) { return halNowUs(); }

korp_tid os_self_thread( void ) { return 0; }

// NULL disables WAMR's native stack check; the fast interpreter does not recurse for wasm calls, so the drvvm task's
// stack use is bounded, and the wasm stack has its own limit.
uint8 * os_thread_get_stack_boundary( void ) { return NULL; }

void os_thread_jit_write_protect_np( bool t_enabled ) { (void)t_enabled; }

int os_mutex_init( korp_mutex * t_m ) {

  *t_m = 0;
  return BHT_OK;
}

int os_mutex_destroy( korp_mutex * t_m ) {

  (void)t_m;
  return BHT_OK;
}

int os_mutex_lock( korp_mutex * t_m ) {

  (void)t_m;
  return BHT_OK;
}

int os_mutex_unlock( korp_mutex * t_m ) {

  (void)t_m;
  return BHT_OK;
}

// No virtual memory: a "mapping" is an 8-aligned block; protections do not exist.
void * os_mmap( void * t_hint, size_t t_size, int t_prot, int t_flags, os_file_handle t_file ) {

  (void)t_hint;
  (void)t_prot;
  (void)t_flags;
  (void)t_file;
  if ( t_size > UINT32_MAX - sizeof( block_head_t ) ) {

    return NULL;
  }
  void * p = os_malloc( (unsigned)t_size );
  if ( p ) {

    memset( p, 0, t_size );  // mmap gives zeroed pages
  }
  return p;
}

void os_munmap( void * t_addr, size_t t_size ) {

  (void)t_size;
  os_free( t_addr );
}

int os_mprotect( void * t_addr, size_t t_size, int t_prot ) {

  (void)t_addr;
  (void)t_size;
  (void)t_prot;
  return 0;
}

void * os_mremap( void * t_old, size_t t_oldSize, size_t t_newSize ) {

  return os_mremap_slow( t_old, t_oldSize, t_newSize );
}

void os_dcache_flush( void ) {}

void os_icache_flush( void * t_start, size_t t_len ) {

  (void)t_start;
  (void)t_len;
}

int os_dumps_proc_mem_info( char * t_out, unsigned int t_size ) {

  (void)t_out;
  (void)t_size;
  return -1;
}

// From WAMR's runtime_timer.c, which is not built (it needs threads); bh_log.c uses it.
uint64 bh_get_tick_ms( void ) { return halNowUs() / 1000u; }

// The interpreter keeps a call path for natives of WAMR's C API (wasm_c_api.c, not built), which frees a trap object.
// Every CaznicOS import is a raw native, so this is never reached.
void wasm_trap_delete( wasm_trap_t * t_trap ) { (void)t_trap; }
