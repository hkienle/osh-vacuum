// embedded_assets.h – Bundled drivers and the default configuration compiled into host builds.
// The arrays are generated from drivers/*.json and configs/default.json by sim/embed_assets.cmake.
#pragma once

#include <stddef.h>

#include "caznic/core.h"

extern const core_file_t g_embeddedDrivers[];       // g_embeddedDriverCount entries, then a NULL entry
extern const size_t      g_embeddedDriverCount;
extern const core_file_t g_embeddedDefaultConfig;   // len 0 if the file was missing at build time
