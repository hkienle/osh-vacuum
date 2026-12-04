// endian.h – The byte order macros libm.h needs (CaznicOS SDK, not from musl). Like musl's own endian.h it pulls in
// features.h, which is where libm.h gets "hidden" from.
#pragma once

#include <features.h>

#define __LITTLE_ENDIAN __ORDER_LITTLE_ENDIAN__
#define __BIG_ENDIAN    __ORDER_BIG_ENDIAN__
#define __BYTE_ORDER    __BYTE_ORDER__
