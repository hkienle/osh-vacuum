// fs_host.c – halFs* on a host directory (native) or on Emscripten's MEMFS/IDBFS (WASM), through POSIX calls.
// Device paths ("/cfg/default.json") are mapped below the root set with halHostSetFsRoot; writes are atomic.
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "hal_host.h"

enum { kPathMax = 512, kCapacity = 4 * 1024 * 1024 };  // the storage partition is 4 MB (PLAN §3.6)

static char     m_root[kPathMax] = "";
static uint32_t m_changes;  // successful writes and removes, for halHostFsChanges

uint32_t halHostFsChanges( void ) { return m_changes; }

static void makeDirs( const char * t_path ) {

  char tmp[kPathMax];
  snprintf( tmp, sizeof tmp, "%s", t_path );
  for ( char * p = tmp + 1; *p; ++p ) {

    if ( '/' == *p ) {

      *p = 0;
      mkdir( tmp, 0755 );
      *p = '/';
    }
  }
  mkdir( tmp, 0755 );
}

void halHostSetFsRoot( const char * t_dir ) {

  snprintf( m_root, sizeof m_root, "%s", t_dir );
  makeDirs( m_root );
}

static bool mapPath( const char * t_path, char * t_out ) {

  if ( !m_root[0] || !t_path || '/' != t_path[0] || strstr( t_path, ".." ) ) {

    return false;
  }
  return snprintf( t_out, kPathMax, "%s%s", m_root, t_path ) < kPathMax;
}

err_t halFsRead( const char * t_path, void * t_buf, size_t t_max, size_t * t_n ) {

  char path[kPathMax];
  if ( !mapPath( t_path, path ) ) {

    return ERR_BAD_ARGS;
  }
  FILE * f = fopen( path, "rb" );
  if ( !f ) {

    return ERR_NOT_FOUND;
  }
  size_t n    = fread( t_buf, 1, t_max, f );
  bool   more = fgetc( f ) != EOF;
  fclose( f );
  *t_n = n;
  return more ? ERR_TOO_LARGE : ERR_OK;
}

err_t halFsWrite( const char * t_path, const void * t_buf, size_t t_n ) {

  char path[kPathMax], tmp[kPathMax + 8];
  if ( !mapPath( t_path, path ) ) {

    return ERR_BAD_ARGS;
  }
  char dir[kPathMax];
  snprintf( dir, sizeof dir, "%s", path );
  char * slash = strrchr( dir, '/' );
  if ( slash ) {

    *slash = 0;
    makeDirs( dir );
  }
  snprintf( tmp, sizeof tmp, "%s.tmp", path );
  FILE * f = fopen( tmp, "wb" );
  if ( !f ) {

    return ERR_STORAGE;
  }
  bool ok = fwrite( t_buf, 1, t_n, f ) == t_n;
  ok      = ( 0 == fclose( f ) ) && ok;
  if ( !ok || 0 != rename( tmp, path ) ) {

    remove( tmp );
    return ERR_STORAGE;
  }
  m_changes++;
  return ERR_OK;
}

err_t halFsRemove( const char * t_path ) {

  char path[kPathMax];
  if ( !mapPath( t_path, path ) ) {

    return ERR_BAD_ARGS;
  }
  if ( 0 != remove( path ) ) {

    return ENOENT == errno ? ERR_NOT_FOUND : ERR_STORAGE;
  }
  m_changes++;
  return ERR_OK;
}

err_t halFsList( const char * t_dir, hal_fs_list_fn t_fn, void * t_ctx ) {

  char path[kPathMax];
  if ( !mapPath( t_dir, path ) ) {

    return ERR_BAD_ARGS;
  }
  DIR * d = opendir( path );
  if ( !d ) {

    return ERR_OK;  // a missing directory is an empty one
  }
  struct dirent * e;
  while ( ( e = readdir( d ) ) ) {

    char        full[kPathMax * 2];
    struct stat st;
    snprintf( full, sizeof full, "%s/%s", path, e->d_name );
    if ( '.' != e->d_name[0] && 0 == stat( full, &st ) && S_ISREG( st.st_mode ) && !strstr( e->d_name, ".tmp" ) ) {

      t_fn( t_ctx, e->d_name, (size_t)st.st_size );
    }
  }
  closedir( d );
  return ERR_OK;
}

static void addSize( void * t_ctx, const char * t_name, size_t t_size ) {

  (void)t_name;
  *(size_t *)t_ctx += t_size;
}

err_t halFsFree( size_t * t_total, size_t * t_used ) {

  size_t used = 0;
  halFsList( "/cfg", addSize, &used );
  halFsList( "/drv", addSize, &used );
  halFsList( "/kv", addSize, &used );
  halFsList( "/sys", addSize, &used );
  *t_total = kCapacity;
  *t_used  = used;
  return ERR_OK;
}

static void removeIn( void * t_ctx, const char * t_name, size_t t_size ) {

  (void)t_size;
  char path[kPathMax];
  snprintf( path, sizeof path, "%s/%s", (const char *)t_ctx, t_name );
  halFsRemove( path );
}

err_t halFsFormat( void ) {

  static const char * const kDirs[] = { "/cfg", "/drv", "/kv", "/sys" };
  for ( size_t k = 0; k < sizeof kDirs / sizeof kDirs[0]; ++k ) {

    halFsList( kDirs[k], removeIn, (void *)kDirs[k] );
  }
  return ERR_OK;
}

void halHostDropFs( void ) {

  static const char * const kDirs[] = { "/cfg", "/drv", "/kv", "/sys" };
  char                      path[kPathMax];
  if ( !m_root[0] ) {

    return;
  }
  halFsFormat();
  for ( size_t k = 0; k < sizeof kDirs / sizeof kDirs[0]; ++k ) {

    if ( mapPath( kDirs[k], path ) ) {

      rmdir( path );
    }
  }
  rmdir( m_root );
  m_root[0] = 0;
}
