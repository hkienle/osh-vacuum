// frame.h – Line framing of the link protocol (PLAN §6.1): RX bytes of each transport reassembled into lines, and
// per-link TX queues with priorities responses > events > sys frames > value frames. Value frames are dropped, never
// queued, when the previous one has not left yet.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hal/hal.h"

typedef enum { FRAME_RESP = 0, FRAME_EVT, FRAME_SYS, FRAME_VAL, FRAME_PRIO_COUNT } frame_prio_t;

// Allocates the buffers (PSRAM) and empties every queue. ERR-free: returns false if memory is short.
bool frameInit( void );
void frameShutdown( void );

// Next complete request line of a link (a line that starts with '{'), terminated, without the newline. Returns its
// length, or 0 when no complete line is waiting. *t_overlong is set when a line longer than kLineMax was discarded.
size_t frameRxLine( hal_link_t t_link, char * t_out, size_t t_cap, bool * t_overlong );

// Queues one line (the newline is added). False when it was dropped: a value frame while the previous one is still
// waiting, or any other line when its queue is full (counted in frameDropped).
bool frameSend( hal_link_t t_link, frame_prio_t t_prio, const char * t_line, size_t t_len );

// Hands queued bytes to the transports, highest priority first, as much as they accept. Output of a link that is not
// connected is discarded.
void frameFlush( void );

// True when no connected link has output waiting.
bool frameIdle( void );

// True while a value frame of the link waits (the next one would be dropped).
bool frameValBusy( hal_link_t t_link );

// Discards queued input and output of a link (session ended).
void frameReset( hal_link_t t_link );

// Lines dropped because a queue was full, and RX bytes lost because the RX buffer was full, since boot.
uint32_t frameDropped( void );
uint32_t frameRxLost( void );
