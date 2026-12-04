// bno085.c – CEVA BNO085 (also BNO080 and BNO086) on I2C: the orientation that the chip's own sensor fusion computes,
// as heading, pitch and roll. It talks through a small SHTP/SH-2 client of its own instead of CEVA's SH-2 library:
// no vendored code, no state outside s_hub (drv_detect and drv_init set it up afresh, so the native build that keeps
// its statics across starts behaves like a fresh VM instance), and only the commands this block needs.
//
// SHTP frames every transfer with a 4-byte header: the length (LE16, header included; bit 15 marks a continuation),
// the channel, and a sequence number that each side counts per channel. On I2C every read starts with a header, and
// reading only the header leaves the packet pending. So a packet is read in steps: the header alone (it tells the
// length), then the packet, and when it is longer than one transfer, continuations that each start with a header of
// their own.
//
// Angles follow the axes printed on the board and the icm20948 driver: roll turns about X (positive when the Y side
// rises), pitch about Y (positive when the X arrow tips down). SH-2 reports the rotation from the board to an
// east-north-up frame, so the heading of the X arrow, clockwise from north, is 90° minus the yaw about Z.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "caznic_driver.h"
#include "cz_ports.h"

// No fused multiply-add in the angle arithmetic, so the host's native build rounds like wasm and both back ends pass
// the same vectors. GCC (the ESP32 build) has no such pragma; on the device a fused rounding is far below the noise.
#if defined( __clang__ )
#pragma STDC FP_CONTRACT OFF
#endif

// SHTP channels as the BNO08x firmware assigns them (its advertisement lists the same).
enum { kChanCommand = 0, kChanExec = 1, kChanControl = 2, kChanInput = 3, kChanWake = 4, kChans = 6 };

enum {
  kHeader    = 4,
  kMaxPacket = 1024,  // longer is a bad header: the longest packet the hub sends here is its advertisement (~280)
  kFeature   = 17,    // cargo bytes of Set Feature, the longest command sent here
};

// SH-2 report ids (the first cargo byte).
enum {
  kRepRotation     = 0x05,  // rotation vector: gyroscope, accelerometer and magnetometer
  kRepGameRotation = 0x08,  // game rotation vector: without the magnetometer
  kRepProductResp  = 0xF8,
  kRepProductReq   = 0xF9,
  kRepTimeRebase   = 0xFA,
  kRepTimeBase     = 0xFB,
  kRepSetFeature   = 0xFD,
  kExecReset       = 0x01,  // executable channel: "reset" to the hub, "reset complete" from it
};

enum {
  kBootMs       = 1000,   // after a soft reset the hub restarts and says so within this time
  kBootStepUs   = 10000,  // pause between looks while it boots
  kAnswerMs     = 100,    // drv_detect waits this long for the product ID (its budget is 150 ms of bus time)
  kAnswerStepUs = 5000,
  kAnswerTries  = 64,     // packets drv_detect reads at most while it waits
  kPackets      = 16,     // packets one poll reads at most (each about 1 ms of bus time)
  kQuietPolls   = 1000 / CZ_PERIOD_MS,  // a second without a report: enable it again
  kDeadPolls    = 3 * kQuietPolls,      // three seconds: fail the polls, so the node restarts the hub
};

typedef struct {
  uint8_t  seq[kChans];  // the sequence number of our next transfer, per channel
  uint8_t  report;       // the report enabled: kRepRotation or kRepGameRotation
  uint16_t quiet;        // polls in a row without a report
  bool     reset;        // the hub said it restarted
  bool     fresh;        // a report arrived in this poll
  bool     hasStart;     // game rotation vector: the yaw at start is known
  float    startYaw;     // degrees
  float    q[4];         // w, x, y, z of the newest report
  float    accuracy;     // radians; NAN for the game rotation vector, which has no estimate
  uint8_t  status;       // 0 unreliable … 3 high
  uint8_t  chan;         // the packet just read: its channel,
  uint16_t kept;         // the cargo bytes of its first transfer (all of it up to 252 bytes),
  uint8_t  rx[CZ_XFER_MAX];  // and that transfer, header first
} hub_t;

static hub_t s_hub;

static uint16_t u16( const uint8_t * t_p ) { return (uint16_t)( t_p[0] | t_p[1] << 8 ); }

static int16_t s16( const uint8_t * t_p ) { return (int16_t)u16( t_p ); }

static uint32_t u32( const uint8_t * t_p ) { return u16( t_p ) | (uint32_t)u16( t_p + 2 ) << 16; }

static unsigned lengthOf( const uint8_t * t_h ) { return u16( t_h ) & 0x7FFFu; }

static bool headerOk( const uint8_t * t_h ) {

  unsigned len = lengthOf( t_h );
  return 0 == len || ( len >= kHeader && len <= kMaxPacket && t_h[2] < kChans );
}

// A header that cannot be the hub's: the call fails rather than read on at the wrong place.
static int badHeader( const uint8_t * t_h ) {

  cz_logf( "bad SHTP header %02X %02X %02X %02X", t_h[0], t_h[1], t_h[2], t_h[3] );
  return CZ_ERR_CHECK;
}

// One transfer to the hub; t_n is at most kFeature.
static int send( uint8_t t_chan, const uint8_t * t_cargo, size_t t_n ) {

  uint8_t b[kHeader + kFeature];
  size_t  len = kHeader + t_n;
  b[0]        = (uint8_t)len;
  b[1]        = (uint8_t)( len >> 8 );
  b[2]        = t_chan;
  b[3]        = s_hub.seq[t_chan]++;
  memcpy( b + kHeader, t_cargo, t_n );
  return cz_i2c_write( b, len );
}

// Reads the next packet into s_hub: 1 with a packet, 0 when the hub has nothing to send, or a negative code.
static int receive( void ) {

  uint8_t h[kHeader];
  int     rc = cz_i2c_read( h, sizeof h );
  if ( rc < 0 ) return rc;
  if ( !headerOk( h ) ) return badHeader( h );
  unsigned len = lengthOf( h );
  if ( 0 == len ) return 0;
  // The packet: its header again (bit 15 may be set), then as much cargo as one transfer holds.
  unsigned n = len < CZ_XFER_MAX ? len : CZ_XFER_MAX;
  if ( ( rc = cz_i2c_read( s_hub.rx, n ) ) < 0 ) return rc;
  if ( lengthOf( s_hub.rx ) != len || s_hub.rx[2] != h[2] ) return badHeader( s_hub.rx );
  s_hub.chan = h[2];
  s_hub.kept = (uint16_t)( n - kHeader );
  // The rest comes in continuations with a header each. Only the advertisement is this long; its end is dropped.
  for ( unsigned left = len - n; left > 0; ) {

    uint8_t  part[CZ_XFER_MAX];
    unsigned m = left + kHeader < CZ_XFER_MAX ? left + kHeader : CZ_XFER_MAX;
    if ( ( rc = cz_i2c_read( part, m ) ) < 0 ) return rc;
    if ( 0 == lengthOf( part ) || part[2] != h[2] ) return badHeader( part );
    left -= m - kHeader;
  }
  return 1;
}

// Bytes of the input records this block meets; 0 for any other, which ends the parse of its packet.
static unsigned recordLen( uint8_t t_id ) {

  switch ( t_id ) {

    case kRepTimeBase:
    case kRepTimeRebase:   return 5;  // id, delta in 100 µs (LE32)
    case kRepRotation:     return 14;
    case kRepGameRotation: return 12;
    default:               return 0;
  }
}

// A rotation report: id, sequence, status (accuracy in bits 0-1), delay, then i, j, k, real (Q14) and, for the
// rotation vector only, the estimated heading accuracy (Q12, radians).
static void takeRotation( const uint8_t * t_r ) {

  float x = s16( t_r + 4 ) / 16384.0f;
  float y = s16( t_r + 6 ) / 16384.0f;
  float z = s16( t_r + 8 ) / 16384.0f;
  float w = s16( t_r + 10 ) / 16384.0f;
  float n = sqrtf( w * w + x * x + y * y + z * z );
  if ( n < 0.5f ) return;  // far from a unit quaternion: not a rotation
  s_hub.q[0]     = w / n;
  s_hub.q[1]     = x / n;
  s_hub.q[2]     = y / n;
  s_hub.q[3]     = z / n;
  s_hub.status   = t_r[2] & 3;
  s_hub.accuracy = kRepRotation == t_r[0] ? s16( t_r + 12 ) / 4096.0f : NAN;
  s_hub.fresh    = true;
}

// What the packet just read means: the hub's reset message, or input reports (a base timestamp first, then one or
// more reports, with a rebase record between batched ones). The newest report wins.
static void handle( void ) {

  const uint8_t * d = s_hub.rx + kHeader;
  if ( kChanExec == s_hub.chan && s_hub.kept >= 1 && kExecReset == d[0] ) {

    s_hub.reset = true;
  }
  if ( kChanInput != s_hub.chan && kChanWake != s_hub.chan ) {

    return;
  }
  unsigned at = 0;
  while ( at < s_hub.kept ) {

    unsigned n = recordLen( d[at] );
    if ( !n || at + n > s_hub.kept ) return;  // unknown, or cut off where a long packet was dropped
    if ( s_hub.report == d[at] ) takeRotation( d + at );
    at += n;
  }
}

// Reads and handles packets until the hub has nothing more or t_max were read; the count or a negative code.
static int drain( int t_max ) {

  int k = 0;
  for ( ; k < t_max; ++k ) {

    int rc = receive();
    if ( rc <= 0 ) return rc < 0 ? rc : k;
    handle();
  }
  return k;
}

// Set Feature: the chosen report every t_us microseconds (0 turns it off), without batching or a change threshold.
static int enable( uint32_t t_us ) {

  uint8_t c[kFeature] = { kRepSetFeature, s_hub.report };
  c[5]                = (uint8_t)t_us;
  c[6]                = (uint8_t)( t_us >> 8 );
  c[7]                = (uint8_t)( t_us >> 16 );
  c[8]                = (uint8_t)( t_us >> 24 );
  return send( kChanControl, c, sizeof c );
}

static float deg( float t_rad ) { return t_rad * 57.2957795f; }

// Degrees into [0, 360).
static float wrap360( float t_deg ) {

  float d = fmodf( t_deg, 360.0f );
  d       = d < 0 ? d + 360.0f : d;
  return d >= 360.0f ? 0 : d;
}

static void publish( void ) {

  float w = s_hub.q[0], x = s_hub.q[1], y = s_hub.q[2], z = s_hub.q[3];
  float roll = atan2f( 2 * ( w * x + y * z ), 1 - 2 * ( x * x + y * y ) );
  float sinp = 2 * ( w * y - z * x );
  float pitch = asinf( sinp > 1 ? 1 : sinp < -1 ? -1 : sinp );
  float yaw = deg( atan2f( 2 * ( w * z + x * y ), 1 - 2 * ( y * y + z * z ) ) );  // counter-clockwise from east
  if ( kRepGameRotation == s_hub.report && !s_hub.hasStart ) {

    s_hub.startYaw = yaw;
    s_hub.hasStart = true;
  }
  cz_out( CZ_OUT_HEADING, wrap360( kRepGameRotation == s_hub.report ? s_hub.startYaw - yaw : 90 - yaw ) );
  cz_out( CZ_OUT_PITCH, deg( pitch ) );
  cz_out( CZ_OUT_ROLL, deg( roll ) );
  cz_out( CZ_OUT_ACCURACY, deg( s_hub.accuracy ) );  // NaN makes it invalid
  cz_out( CZ_OUT_CALIBRATION, s_hub.status );
  cz_out( CZ_OUT_QW, w );
  cz_out( CZ_OUT_QX, x );
  cz_out( CZ_OUT_QY, y );
  cz_out( CZ_OUT_QZ, z );
}

int drv_detect( void ) {

  static const uint8_t kRequest[] = { kRepProductReq, 0 };
  uint8_t              h[kHeader];
  memset( &s_hub, 0, sizeof s_hub );
  // A read first: a chip that is no SHTP hub usually shows it here, before anything is written to it.
  int rc = cz_i2c_read( h, sizeof h );
  if ( rc < 0 ) return rc;
  if ( !headerOk( h ) ) return badHeader( h );
  if ( ( rc = send( kChanControl, kRequest, sizeof kRequest ) ) < 0 ) return rc;
  // The answer comes after whatever the hub had queued (after power-up: its advertisement and reset message).
  uint32_t start = cz_millis();
  for ( int k = 0; k < kAnswerTries && (uint32_t)( cz_millis() - start ) < kAnswerMs; ++k ) {

    if ( ( rc = receive() ) < 0 ) return rc;
    const uint8_t * p = s_hub.rx + kHeader;
    if ( rc > 0 && kChanControl == s_hub.chan && s_hub.kept >= 16 && kRepProductResp == p[0] ) {

      cz_logf( "SH-2 part %u, version %u.%u.%u, build %u", (unsigned)u32( p + 4 ), (unsigned)p[2], (unsigned)p[3],
               (unsigned)u16( p + 12 ), (unsigned)u32( p + 8 ) );
      return CZ_OK;
    }
    if ( 0 == rc ) cz_delay_us( kAnswerStepUs );
  }
  cz_log( "no product ID from the hub" );
  return CZ_ERR_CHECK;
}

int drv_init( void ) {

  static const uint8_t kReset[] = { kExecReset };
  int                  rc       = CZ_ERR_NACK;
  memset( &s_hub, 0, sizeof s_hub );
  s_hub.report = 1 == (int)cz_param( CZ_PARAM_MODE ) ? kRepGameRotation : kRepRotation;
  // A soft reset leaves no feature of an earlier start behind. A busy hub does not acknowledge, so try a few times.
  for ( int k = 0; k < 5 && rc < 0; ++k ) {

    if ( k ) cz_delay_us( 20000 );
    rc = send( kChanExec, kReset, sizeof kReset );
  }
  if ( rc < 0 ) return rc;
  // The hub restarts: its advertisement, its reset message, an unsolicited initialize response. While it boots it
  // may not acknowledge, so errors only count when it never comes back.
  uint32_t start = cz_millis();
  while ( !s_hub.reset ) {

    if ( (uint32_t)( cz_millis() - start ) >= kBootMs ) {

      cz_log( "the hub did not restart" );
      return rc < 0 ? rc : CZ_ERR_TIMEOUT;
    }
    cz_delay_us( kBootStepUs );
    rc = drain( kPackets );
  }
  return enable( CZ_PERIOD_MS * 1000u );
}

int drv_poll( void ) {

  s_hub.fresh = false;
  s_hub.reset = false;
  int rc      = drain( kPackets );
  if ( rc < 0 ) return rc;
  if ( s_hub.fresh ) {

    publish();
    s_hub.quiet = 0;
  }
  if ( s_hub.reset ) {

    // It restarted on its own (a brown-out, its watchdog) and forgot the report. The game rotation vector starts
    // its yaw anew, so the start direction is taken again.
    cz_log( "the hub restarted: report enabled again" );
    s_hub.hasStart = false;
    s_hub.quiet    = 0;
    return enable( CZ_PERIOD_MS * 1000u );
  }
  if ( s_hub.fresh ) return CZ_OK;
  // No new report: the outputs keep their values for a while.
  if ( s_hub.quiet < kDeadPolls ) s_hub.quiet++;
  if ( s_hub.quiet >= kDeadPolls ) {

    return CZ_ERR_TIMEOUT;
  }
  if ( 0 == s_hub.quiet % kQuietPolls ) {

    cz_log( "no report for a second: enabling it again" );
    return enable( CZ_PERIOD_MS * 1000u );
  }
  return CZ_OK;
}

// The node leaves the graph: the hub stops the report, which saves power and keeps the bus quiet.
void drv_stop( void ) { enable( 0 ); }
