// core_state.h – Boot state shared inside the system and link layers: the platform description, the boot note shown
// by `hello`, and the fallback load used at boot and after a lost preview.
#pragma once

#include "base/err.h"
#include "caznic/core.h"

enum { kBootNoteMax = 160 };

// What the platform passed to coreInit.
const core_platform_t * corePlatform( void );

// Why the device did not start the stored configuration ("" when it did).
const char * coreBootNote( void );
void         coreSetBootNote( const char * t_note );

// Loads the embedded default configuration, or an empty graph if that fails. t_why (may be NULL) becomes the boot
// note. Returns ERR_OK if the default configuration loaded.
err_t coreLoadFallback( const char * t_why );
