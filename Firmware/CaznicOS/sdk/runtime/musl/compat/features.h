// features.h – The macros musl's src/include/features.h gives its own sources (CaznicOS SDK, not from musl).
#pragma once

#define weak   __attribute__( ( __weak__ ) )
#define hidden __attribute__( ( __visibility__( "hidden" ) ) )
#define weak_alias( old, new ) extern __typeof( old ) new __attribute__( ( __weak__, __alias__( #old ) ) )
