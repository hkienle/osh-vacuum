// cz_abi.c – cz_abi, the export that names the ABI a wasm module was built for (M23 contract §2.4). The VM runs it once
// at load and refuses a module that does not return the ABI it implements. Not part of native builds.
#include "caznic_driver.h"

#ifdef __wasm__

int cz_abi( void );

int cz_abi( void ) { return CZ_ABI; }

#endif
