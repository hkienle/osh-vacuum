// kvstore.h – The stores of code packages (M23 contract §2.5): one small key/value store per package id, shared by its
// instances, kept in RAM and written to /kv/<id>.json as {key: base64} by the link task, at most every 10 s and before
// sleep or reboot. Vector runs, drv.check and drv.test use scratch stores that start empty and are never written.
//
// Threading: every function may run on any task; one lock guards the table. File reads happen in kvstoreOpen (drvvm
// task, link task, the simulator's io task), file writes in kvstoreStep, kvstoreFlush and kvstoreRemove (link task).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"

enum {
  kKvKeyMax   = 15,     // CZ_KEY_MAX: keys are 1-15 of [a-z0-9_]
  kKvBytesMax = 1024,   // CZ_STORE_MAX: bytes of all values of one store
  kKvKeysMax  = 32,     // keys per store
  kKvStores   = 6,      // 4 packages of the running graph, the test slot and one being retired
  kKvIdMax    = 24,     // package ids
  kKvFlushMs  = 10000,  // kvstoreStep writes at most this often
};

typedef struct kv_store kv_store_t;

// Creates the lock and forgets every store without writing it (boot, the simulator's reboot).
void kvstoreInit( void );

// The store of package t_id, read from /kv/<t_id>.json when it is not in RAM yet; counted, so every open needs a
// kvstoreClose. NULL when every slot is taken or memory ran out.
kv_store_t * kvstoreOpen( const char * t_id );

// An empty store that is never written; freed by kvstoreClose.
kv_store_t * kvstoreOpenScratch( void );

// Ends one use. A store nobody uses stays in RAM until its changes are written.
void kvstoreClose( kv_store_t * t_s );

// The value's full length (at most t_cap bytes are copied), CZ_ERR_NOT_FOUND or CZ_ERR_ARGS (bad key).
int32_t kvstoreGet( kv_store_t * t_s, const char * t_key, uint8_t * t_buf, uint32_t t_cap );

// CZ_OK, CZ_ERR_NOSPACE (kKvBytesMax or kKvKeysMax reached; the old value stays) or CZ_ERR_ARGS (bad key).
int32_t kvstoreSet( kv_store_t * t_s, const char * t_key, const uint8_t * t_buf, uint32_t t_len );

// Bytes of values in the store.
size_t kvstoreUsed( kv_store_t * t_s );

bool kvstoreKeyValid( const char * t_key );

// Link task: writes changed stores when kKvFlushMs passed since the last write.
void kvstoreStep( uint64_t t_nowUs );

// Writes every changed store now (sleep, reboot, tests).
void kvstoreFlush( void );

// Factory reset: from now on nothing is written (the stores stay usable in RAM until the reboot; kvstoreInit ends it).
void kvstoreFreeze( void );

// drv.remove: empties the package's store in RAM and deletes /kv/<t_id>.json.
err_t kvstoreRemove( const char * t_id );

// Stores in RAM (tests).
int kvstoreCount( void );
