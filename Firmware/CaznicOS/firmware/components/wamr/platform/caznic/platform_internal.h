// platform_internal.h – WAMR's platform header for CaznicOS (M23): the same layer on the ESP32-S3, the host and
// Emscripten. One task runs the VM (drvvm), so locks are no-ops; no threads, files or sockets exist.
#pragma once

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef BH_PLATFORM_CAZNIC
#define BH_PLATFORM_CAZNIC
#endif

// Emscripten's libc declares the WASI types itself (wasi/api.h, through stdio.h), and WAMR's copy of them would clash.
// WASI is off, so only declarations in platform_api_extension.h name them: skip WAMR's copy there.
#ifdef __EMSCRIPTEN__
#define _PLATFORM_WASI_TYPES_H
#endif

#define BH_APPLET_PRESERVED_STACK_SIZE ( 2 * 1024 )
#define BH_THREAD_DEFAULT_PRIORITY     0

// Types the shared headers name; only the mutex is ever used (as a no-op).
typedef uintptr_t korp_tid;
typedef int       korp_mutex;
typedef int       korp_cond;
typedef int       korp_sem;
typedef int       korp_rwlock;
typedef int       os_file_handle;
typedef void *    os_dir_stream;
typedef int       os_raw_file_handle;

#define OS_THREAD_MUTEX_INITIALIZER 0

static inline int os_getpagesize( void ) { return 4096; }

static inline os_file_handle os_get_invalid_handle( void ) { return -1; }
