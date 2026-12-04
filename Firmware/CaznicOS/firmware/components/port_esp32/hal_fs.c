// hal_fs.c – Device files on the LittleFS partition "storage" (PLAN §3.6), mounted at /fs through the VFS.
// Core paths ("/cfg/default.json") map below the mount point. Writes are atomic: temp file, fsync, rename.
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_littlefs.h"
#include "hal/hal.h"
#include "port_esp32.h"

#define MOUNT_POINT "/fs"
#define PARTITION   "storage"
#define TEMP_SUFFIX ".tmp"

enum { kPathMax = 96 };

static const char * const kDirs[] = { "/cfg", "/drv", "/kv", "/sys" };

// Maps a core path to the VFS path; refuses relative paths and "..".
static bool mapPath( const char * t_path, char * t_out, size_t t_size ) {

  if ( !t_path || '/' != t_path[0] || strstr( t_path, ".." ) ) {

    return false;
  }
  int n = snprintf( t_out, t_size, MOUNT_POINT "%s", t_path );
  return n > 0 && (size_t)n < t_size;
}

static void makeDirs( void ) {

  for ( size_t k = 0; k < sizeof kDirs / sizeof kDirs[0]; ++k ) {

    char path[kPathMax];
    if ( mapPath( kDirs[k], path, sizeof path ) ) {

      mkdir( path, 0755 );  // EEXIST is fine
    }
  }
}

err_t halFsMount( void ) {

  esp_vfs_littlefs_conf_t conf = {
    .base_path              = MOUNT_POINT,
    .partition_label        = PARTITION,
    .format_if_mount_failed = true,  // first boot: the partition is erased flash
  };
  if ( ESP_OK != esp_vfs_littlefs_register( &conf ) ) {

    return ERR_STORAGE;
  }
  makeDirs();
  return ERR_OK;
}

err_t halFsRead( const char * t_path, void * t_buf, size_t t_max, size_t * t_n ) {

  char path[kPathMax];
  if ( !mapPath( t_path, path, sizeof path ) ) {

    return ERR_BAD_ARGS;
  }
  FILE * f = fopen( path, "rb" );
  if ( !f ) {

    return ENOENT == errno ? ERR_NOT_FOUND : ERR_STORAGE;
  }
  size_t n    = fread( t_buf, 1, t_max, f );
  bool   more = EOF != fgetc( f );
  fclose( f );
  *t_n = n;
  return more ? ERR_TOO_LARGE : ERR_OK;
}

static bool writeFile( const char * t_path, const void * t_buf, size_t t_n ) {

  FILE * f = fopen( t_path, "wb" );
  if ( !f ) {

    return false;
  }
  bool ok = fwrite( t_buf, 1, t_n, f ) == t_n;
  ok      = ok && 0 == fflush( f ) && 0 == fsync( fileno( f ) );
  return 0 == fclose( f ) && ok;
}

err_t halFsWrite( const char * t_path, const void * t_buf, size_t t_n ) {

  char path[kPathMax], temp[kPathMax + sizeof TEMP_SUFFIX];
  if ( !mapPath( t_path, path, sizeof path ) ) {

    return ERR_BAD_ARGS;
  }
  snprintf( temp, sizeof temp, "%s" TEMP_SUFFIX, path );
  if ( !writeFile( temp, t_buf, t_n ) || 0 != rename( temp, path ) ) {  // LittleFS replaces the target atomically

    unlink( temp );
    return ERR_STORAGE;
  }
  return ERR_OK;
}

err_t halFsRemove( const char * t_path ) {

  char path[kPathMax];
  if ( !mapPath( t_path, path, sizeof path ) ) {

    return ERR_BAD_ARGS;
  }
  if ( 0 != unlink( path ) ) {

    return ENOENT == errno ? ERR_NOT_FOUND : ERR_STORAGE;
  }
  return ERR_OK;
}

static bool isTemp( const char * t_name ) {

  size_t n = strlen( t_name ), s = strlen( TEMP_SUFFIX );
  return n >= s && 0 == strcmp( t_name + n - s, TEMP_SUFFIX );
}

// Regular files only, without leftovers of an interrupted write.
err_t halFsList( const char * t_dir, hal_fs_list_fn t_fn, void * t_ctx ) {

  char dir[kPathMax];
  if ( !mapPath( t_dir, dir, sizeof dir ) ) {

    return ERR_BAD_ARGS;
  }
  DIR * d = opendir( dir );
  if ( !d ) {

    return ERR_OK;  // a missing directory is an empty one
  }
  struct dirent * e;
  while ( ( e = readdir( d ) ) ) {

    char        full[kPathMax + 1 + sizeof e->d_name];  // directory, "/", the longest name readdir can return
    struct stat st;
    snprintf( full, sizeof full, "%s/%s", dir, e->d_name );
    if ( !isTemp( e->d_name ) && 0 == stat( full, &st ) && S_ISREG( st.st_mode ) ) {

      t_fn( t_ctx, e->d_name, (size_t)st.st_size );
    }
  }
  closedir( d );
  return ERR_OK;
}

err_t halFsFree( size_t * t_total, size_t * t_used ) {

  return ESP_OK == esp_littlefs_info( PARTITION, t_total, t_used ) ? ERR_OK : ERR_STORAGE;
}

// Factory reset: the whole partition, then the empty directories again.
err_t halFsFormat( void ) {

  if ( ESP_OK != esp_littlefs_format( PARTITION ) ) {

    return ERR_STORAGE;
  }
  makeDirs();
  return ERR_OK;
}
