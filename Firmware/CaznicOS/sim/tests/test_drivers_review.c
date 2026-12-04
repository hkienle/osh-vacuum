// test_drivers_review.c – Fixes of the M25 review in bundled drivers. The ICM-20948 fusion runs against a simulated
// ICM-20948 and AK09916 (poses, a disturbed field, gyroscope offsets, turns) on the native back end and, with the VM,
// as its wasm module: a compass that disagrees moves only the heading, never roll and pitch; the gyroscope's offset is
// learned while the board lies still, kept across starts and written to the store rarely. A MAX31855 pulled out while
// running stops showing values, and the MH-Z19 (5 V) does not count against the 3V3_EXT budget.
#include <math.h>
#include <string.h>

#include "base/mem.h"
#include "caznic_driver.h"
#include "driver/drv_native.h"
#include "fake_j40.h"
#include "graph/runtime.h"
#include "link_env.h"
#include "sim_harness.h"
#include "test_env.h"
#include "unity.h"
#include "vm/drvvm.h"

#define USB LINK_USB
#define CFG( nodes ) "{'caznic':1,'id':'t','name':'T','nodes':[" nodes "],'links':[]}"

static const double kPi = 3.14159265358979323846;

// Outputs and parameters of drivers/icm20948_fusion in manifest order (its cz_ports.h).
enum { kOutRoll = 0, kOutPitch = 1, kOutHeading = 2, kOutCompass = 3, kOutGz = 13, kOutCount = 18 };
enum { kParBeta = 0, kParAccelRange, kParGyroRange, kParMagX, kParMagY, kParMagZ, kParCount };

// ---------------------------------------------------------------- the simulated chip and the host

typedef struct {
  double   a[3], g[3], m[3];  // what the chip measures, body frame: g, °/s (offset included), µT
  bool     overflow;          // the compass reports a magnetic overflow (no reading)
  uint64_t us;                // virtual clock
  float    out[kOutCount];
  bool     valid[kOutCount];
  float    params[kParCount];
  uint8_t  stored[64];  // the package's store: one key
  char     storedKey[16];
  int      storedLen;  // -1 = empty
  int      writes;     // cz_store_set calls
  uint64_t writeUs[8];
} chip_t;

static chip_t s_chip;

static int16_t raw( double t_v ) { return (int16_t)lround( t_v > 32767 ? 32767 : t_v < -32768 ? -32768 : t_v ); }

static int32_t hostIo( void * t_ctx, vm_io_t * t_io ) {

  chip_t * c = t_ctx;
  if ( VM_IO_I2C_WRITE_READ == t_io->kind && 1 == t_io->wn && 0x2D == t_io->w[0] && 14 == t_io->rn ) {

    int16_t v[7] = { raw( c->a[0] * 16384 ), raw( c->a[1] * 16384 ), raw( c->a[2] * 16384 ), raw( c->g[0] * 65.5 ),
                     raw( c->g[1] * 65.5 ),  raw( c->g[2] * 65.5 ),  334 };
    for ( int k = 0; k < 7; ++k ) {

      t_io->r[2 * k]     = (uint8_t)( (uint16_t)v[k] >> 8 );
      t_io->r[2 * k + 1] = (uint8_t)v[k];
    }
    return CZ_OK;
  }
  if ( VM_IO_I2C_AUX == t_io->kind && 1 == t_io->wn && 0x10 == t_io->w[0] && 9 == t_io->rn ) {

    // The AK09916's Y and Z point opposite to the accelerometer's; 0.15 µT per LSB, little-endian.
    int16_t v[3] = { raw( c->m[0] / 0.15 ), raw( -c->m[1] / 0.15 ), raw( -c->m[2] / 0.15 ) };
    t_io->r[0]   = 0x01;  // a new reading
    for ( int k = 0; k < 3; ++k ) {

      t_io->r[1 + 2 * k] = (uint8_t)v[k];
      t_io->r[2 + 2 * k] = (uint8_t)( (uint16_t)v[k] >> 8 );
    }
    t_io->r[7] = 0;
    t_io->r[8] = c->overflow ? 0x08 : 0x00;
    return CZ_OK;
  }
  if ( t_io->r && t_io->rn ) {

    memset( t_io->r, 0, t_io->rn );
  }
  return CZ_OK;
}

static int32_t hostIn( void * t_ctx, uint32_t t_port, vm_in_t * t_v ) {

  (void)t_ctx;
  (void)t_port;
  (void)t_v;
  return VM_HOST_TRAP;  // the package has no inputs
}

static int32_t hostOut( void * t_ctx, uint32_t t_port, const vm_out_t * t_v ) {

  chip_t * c = t_ctx;
  if ( t_port >= kOutCount ) {

    return VM_HOST_TRAP;
  }
  c->valid[t_port] = VM_OUT_INVALID != t_v->kind && ( VM_OUT_NUM != t_v->kind || isfinite( t_v->num ) );
  c->out[t_port]   = VM_OUT_BOOL == t_v->kind ? (float)t_v->bits : t_v->num;
  return 0;
}

static int32_t hostParam( void * t_ctx, uint32_t t_index, float * t_num, char * t_text, uint32_t t_cap ) {

  chip_t * c = t_ctx;
  (void)t_cap;
  if ( t_index >= kParCount || t_text ) {

    return VM_HOST_TRAP;
  }
  *t_num = c->params[t_index];
  return 0;
}

static bool hostArmed( void * t_ctx ) {

  (void)t_ctx;
  return true;
}

static void hostLog( void * t_ctx, const char * t_line ) {

  (void)t_ctx;
  (void)t_line;
}

static int32_t hostStoreGet( void * t_ctx, const char * t_key, uint8_t * t_buf, uint32_t t_cap ) {

  chip_t * c = t_ctx;
  if ( c->storedLen < 0 || 0 != strcmp( c->storedKey, t_key ) ) {

    return CZ_ERR_NOT_FOUND;
  }
  memcpy( t_buf, c->stored, (size_t)c->storedLen < t_cap ? (size_t)c->storedLen : t_cap );
  return c->storedLen;
}

static int32_t hostStoreSet( void * t_ctx, const char * t_key, const uint8_t * t_buf, uint32_t t_len ) {

  chip_t * c = t_ctx;
  if ( t_len > sizeof c->stored || strlen( t_key ) >= sizeof c->storedKey ) {

    return CZ_ERR_NOSPACE;
  }
  strcpy( c->storedKey, t_key );
  memcpy( c->stored, t_buf, t_len );
  c->storedLen = (int)t_len;
  if ( c->writes < 8 ) {

    c->writeUs[c->writes] = c->us;
  }
  c->writes++;
  return CZ_OK;
}

static uint64_t hostNow( void * t_ctx ) { return ( (chip_t *)t_ctx )->us; }

static void hostDelay( void * t_ctx, uint32_t t_us ) { ( (chip_t *)t_ctx )->us += t_us; }

static const vm_host_t kHost = {
  .io = hostIo, .in = hostIn, .out = hostOut, .param = hostParam, .armed = hostArmed, .log = hostLog,
  .storeGet = hostStoreGet, .storeSet = hostStoreSet, .nowUs = hostNow, .delayUs = hostDelay,
};

// The chip lying in a pose: yaw counter-clockwise from north seen from above, pitch and roll (Z-Y-X), in degrees.
// Earth frame north, west, up; the field of central Europe: 20 µT north, 44 µT down. The rates stay as they are.
static void pose( double t_yaw, double t_pitch, double t_roll ) {

  double y = t_yaw * kPi / 180, p = t_pitch * kPi / 180, r = t_roll * kPi / 180;
  double cy = cos( y ), sy = sin( y ), cp = cos( p ), sp = sin( p ), cr = cos( r ), sr = sin( r );
  double R[3][3] = { { cy * cp, cy * sp * sr - sy * cr, cy * sp * cr + sy * sr },
                     { sy * cp, sy * sp * sr + cy * cr, sy * sp * cr - cy * sr },
                     { -sp, cp * sr, cp * cr } };
  static const double kUp[3] = { 0, 0, 1 }, kField[3] = { 20, 0, -44 };
  for ( int i = 0; i < 3; ++i ) {

    s_chip.a[i] = s_chip.m[i] = 0;
    for ( int k = 0; k < 3; ++k ) {

      s_chip.a[i] += R[k][i] * kUp[k];  // body = R^T earth
      s_chip.m[i] += R[k][i] * kField[k];
    }
  }
}

// Turns the field at the chip by t_deg about the body's Z axis (a motor starts, steel nearby).
static void turnField( double t_deg ) {

  double c = cos( t_deg * kPi / 180 ), s = sin( t_deg * kPi / 180 ), x = s_chip.m[0], y = s_chip.m[1];
  s_chip.m[0] = c * x - s * y;
  s_chip.m[1] = s * x + c * y;
}

// ---------------------------------------------------------------- the package on one back end

typedef struct {
  bool                wasm;
  char *              bytes;
  vm_module_t *       mod;
  vm_inst_t *         vm;
  drv_native_inst_t * native;
} runner_t;

static runner_t s_run;

static vm_status_t call( vm_fn_t t_fn ) {

  vm_result_t r;
  vm_status_t st = s_run.wasm ? vmCall( s_run.vm, t_fn, &r ) : drvNativeCall( s_run.native, t_fn, &r );
  TEST_ASSERT_EQUAL_STRING_MESSAGE( "ok", vmStatusName( st ), r.msg );
  return VM_OK == st && r.ret < 0 ? VM_TRAP : st;
}

static void stopChip( void ) {

  if ( s_run.vm || s_run.native ) {

    call( VM_FN_STOP );
  }
  vmInstFree( s_run.vm );
  drvNativeInstFree( s_run.native );
  s_run.vm     = NULL;
  s_run.native = NULL;
}

// A fresh instance (a start), then drv_init; the store is kept.
static void startChip( void ) {

  vm_result_t r;
  stopChip();
  if ( s_run.wasm ) {

    if ( !s_run.mod ) {

      size_t len;
      s_run.bytes = testReadFile( "drivers/icm20948_fusion/icm20948_fusion.wasm", &len );
      s_run.mod   = vmModuleLoad( (const uint8_t *)s_run.bytes, len, &r );
      TEST_ASSERT_NOT_NULL_MESSAGE( s_run.mod, r.msg );
    }
    s_run.vm = vmInstNew( s_run.mod, &kHost, &s_chip, &r );
    TEST_ASSERT_NOT_NULL_MESSAGE( s_run.vm, r.msg );
  }
  else {

    const drv_native_pkg_t * pkg = drvNativeFind( "icm20948_fusion" );
    TEST_ASSERT_NOT_NULL_MESSAGE( pkg, "icm20948_fusion is not compiled in" );
    s_run.native = drvNativeInstNew( pkg, &kHost, &s_chip, &r );
    TEST_ASSERT_NOT_NULL_MESSAGE( s_run.native, r.msg );
  }
  TEST_ASSERT_EQUAL( VM_OK, call( VM_FN_INIT ) );
}

// Polls every 10 ms for t_ms.
static void runMs( uint32_t t_ms ) {

  for ( uint32_t t = 0; t < t_ms; t += 10 ) {

    s_chip.us += 10000;
    TEST_ASSERT_EQUAL( VM_OK, call( VM_FN_POLL ) );
  }
}

static double tilt( void ) {

  double r = fabs( s_chip.out[kOutRoll] ), p = fabs( s_chip.out[kOutPitch] );
  return r > p ? r : p;
}

// t_a - t_b in degrees, wrapped to -180…180.
static double angleDiff( double t_a, double t_b ) { return fmod( fmod( t_a - t_b, 360 ) + 540, 360 ) - 180; }

// The wasm back end needs the VM: without it testCodeReady ends the test (ignored, or failed under
// CAZNIC_REQUIRE_CODE=1).
static void useBackend( bool t_wasm ) {

  s_run.wasm = t_wasm;
  if ( t_wasm ) {

    testCodeReady( "drivers/icm20948_fusion/icm20948_fusion.wasm" );
  }
}

static bool s_harness;

void setUp( void ) {

  testEnvBase();
  memset( &s_chip, 0, sizeof s_chip );
  memset( &s_run, 0, sizeof s_run );
  s_chip.storedLen             = -1;
  s_chip.params[kParBeta]      = 0.1f;  // the manifest's defaults
  s_chip.params[kParGyroRange] = 1;
  s_harness                    = false;
}

void tearDown( void ) {

  vmInstFree( s_run.vm );
  drvNativeInstFree( s_run.native );
  vmModuleFree( s_run.mod );
  memFree( s_run.bytes );
  vmShutdown();
  if ( s_harness ) {

    harnessTearDown();
  }
}

// ---------------------------------------------------------------- the compass moves the heading only

// Level and still at heading 45°; after a second the field turns by t_deg (a motor starts). Roll and pitch must stay
// level (the joint Madgwick step tilted them by up to 15°) while the heading follows the compass.
static void compassTurns( double t_deg ) {

  char msg[96];
  memset( s_chip.out, 0, sizeof s_chip.out );
  s_chip.storedLen = -1;
  pose( -45, 0, 0 );
  startChip();
  runMs( 1000 );
  TEST_ASSERT_NUM( 45, s_chip.out[kOutHeading], 0.2 );
  turnField( t_deg );
  for ( int k = 0; k < 3000; ++k ) {

    runMs( 10 );
    snprintf( msg, sizeof msg, "field turned %.0f°: tilt %.3f° after %d ms", t_deg, tilt(), 10 * ( k + 1 ) );
    TEST_ASSERT_TRUE_MESSAGE( tilt() < 0.5, msg );
    if ( 50 == k ) {

      snprintf( msg, sizeof msg, "field turned %.0f°: the heading follows within 0.5 s", t_deg );
      TEST_ASSERT_TRUE_MESSAGE( angleDiff( s_chip.out[kOutHeading], 45 ) * ( t_deg > 0 ? 1 : -1 ) > 4, msg );
    }
  }
  snprintf( msg, sizeof msg, "field turned %.0f°: heading %.3f°", t_deg, s_chip.out[kOutHeading] );
  TEST_ASSERT_TRUE_MESSAGE( fabs( angleDiff( s_chip.out[kOutHeading], 45 + t_deg ) ) < 0.5, msg );
  TEST_ASSERT_EQUAL_FLOAT( 1, s_chip.out[kOutCompass] );
  stopChip();
}

static void compassTurnsOn( bool t_wasm ) {

  useBackend( t_wasm );
  compassTurns( 30 );
  compassTurns( 90 );
  compassTurns( 150 );
  compassTurns( -120 );
}

static void test_compass_moves_only_the_heading_native( void ) { compassTurnsOn( false ); }

static void test_compass_moves_only_the_heading_wasm( void ) { compassTurnsOn( true ); }

// Tilted and turning, the heading still follows the compass and the tilt stays: roll 20°, pitch -15°, 60°/s about Z.
static void test_tilted_turn_keeps_tilt( void ) {

  useBackend( false );
  double yaw = 30;
  pose( yaw, -15, 20 );
  startChip();
  for ( int k = 0; k < 500; ++k ) {

    // The body rate of a turn about the earth's vertical, seen in the tilted body: R^T (0, 0, rate).
    yaw += 0.6;
    pose( yaw, -15, 20 );
    s_chip.g[0] = 60 * s_chip.a[0];
    s_chip.g[1] = 60 * s_chip.a[1];
    s_chip.g[2] = 60 * s_chip.a[2];
    runMs( 10 );
    TEST_ASSERT_NUM( 20, s_chip.out[kOutRoll], 0.5 );
    TEST_ASSERT_NUM( -15, s_chip.out[kOutPitch], 0.5 );
  }
  TEST_ASSERT_TRUE( fabs( angleDiff( s_chip.out[kOutHeading], -yaw ) ) < 1 );
}

// ---------------------------------------------------------------- the gyroscope's offset

// Without a compass the heading follows the gyroscope alone: an offset of 1 °/s about Z drifted 60° a minute. It is
// learned within the first second still and subtracted; the store gets it once.
static void offsetLearnedOn( bool t_wasm ) {

  useBackend( t_wasm );
  pose( -45, 0, 0 );
  s_chip.overflow = true;
  s_chip.g[0]     = 0.5;
  s_chip.g[2]     = 1.0;
  startChip();
  TEST_ASSERT_EQUAL_FLOAT( 0, s_chip.out[kOutCompass] );
  runMs( 2000 );
  double at2s = s_chip.out[kOutHeading];
  runMs( 58000 );
  char msg[80];
  snprintf( msg, sizeof msg, "heading %.3f° after 2 s, %.3f° after 60 s", at2s, s_chip.out[kOutHeading] );
  TEST_ASSERT_TRUE_MESSAGE( fabs( angleDiff( s_chip.out[kOutHeading], at2s ) ) < 0.2, msg );
  TEST_ASSERT_TRUE_MESSAGE( fabs( angleDiff( at2s, 0 ) ) < 1.5, msg );  // at most the first second's drift
  TEST_ASSERT_TRUE( tilt() < 0.2 );
  TEST_ASSERT_NUM( 0, s_chip.out[kOutGz], 0.01 );  // the published rate has the offset subtracted
  TEST_ASSERT_EQUAL_INT( 1, s_chip.writes );
  TEST_ASSERT_EQUAL_STRING( "gyro_offset", s_chip.storedKey );
  TEST_ASSERT_EQUAL_INT( 12, s_chip.storedLen );
  float kept[3];
  memcpy( kept, s_chip.stored, sizeof kept );
  TEST_ASSERT_NUM( 33 / 65.5, kept[0], 1e-4 );  // what the chip reports: 0.5 °/s as 33 LSB
  TEST_ASSERT_NUM( 0, kept[1], 1e-4 );
  TEST_ASSERT_NUM( 66 / 65.5, kept[2], 1e-4 );
  stopChip();
}

static void test_offset_learned_while_still_native( void ) { offsetLearnedOn( false ); }

static void test_offset_learned_while_still_wasm( void ) { offsetLearnedOn( true ); }

// The next start begins with the stored offset: no drift in its first second either.
static void test_offset_kept_across_starts( void ) {

  useBackend( false );
  pose( -45, 0, 0 );
  s_chip.overflow = true;
  s_chip.g[2]     = 2.0;
  startChip();
  runMs( 1500 );
  TEST_ASSERT_EQUAL_INT( 1, s_chip.writes );
  startChip();
  double start = s_chip.out[kOutHeading];
  runMs( 10 );
  TEST_ASSERT_NUM( 0, s_chip.out[kOutGz], 0.01 );
  runMs( 990 );
  TEST_ASSERT_NUM( 0, angleDiff( s_chip.out[kOutHeading], start ), 0.02 );
  TEST_ASSERT_EQUAL_INT( 1, s_chip.writes );  // it did not move
  // A stored value out of range is not taken.
  float bad[3] = { 0, 0, 50 };
  memcpy( s_chip.stored, bad, sizeof bad );
  startChip();
  runMs( 10 );
  TEST_ASSERT_NUM( 2, s_chip.out[kOutGz], 0.05 );
}

// The store lives in flash: a new offset is written only when it moved by more than 0.1 °/s, and at most every
// 10 minutes.
static void test_offset_written_rarely( void ) {

  useBackend( false );
  pose( -45, 0, 0 );
  s_chip.overflow = true;
  s_chip.g[2]     = 1.0;
  startChip();
  runMs( 2000 );
  TEST_ASSERT_EQUAL_INT( 1, s_chip.writes );
  uint64_t first = s_chip.writeUs[0];
  runMs( 118000 );
  s_chip.g[2] = 1.06;  // moves by 4 LSB, 0.06 °/s
  runMs( 120000 );
  TEST_ASSERT_EQUAL_INT( 1, s_chip.writes );
  s_chip.g[2] = 1.4;  // 4 minutes after the first write
  runMs( 60000 );
  TEST_ASSERT_NUM( 0, s_chip.out[kOutGz], 0.01 );  // used at once …
  TEST_ASSERT_EQUAL_INT( 1, s_chip.writes );       // … stored only 10 minutes after the last write
  runMs( 420000 );
  TEST_ASSERT_EQUAL_INT( 2, s_chip.writes );
  TEST_ASSERT_TRUE( s_chip.writeUs[1] - first >= 600000000u && s_chip.writeUs[1] - first < 602000000u );
  float kept[3];
  memcpy( kept, s_chip.stored, sizeof kept );
  TEST_ASSERT_NUM( 92 / 65.5, kept[2], 1e-4 );
  runMs( 600000 );
  TEST_ASSERT_EQUAL_INT( 2, s_chip.writes );
}

// A turn is not an offset: 10 °/s for 10 s without a compass, the heading follows and nothing is learned.
static void test_turn_is_not_an_offset( void ) {

  useBackend( false );
  double yaw = 0;
  pose( yaw, 0, 0 );
  s_chip.overflow = true;
  startChip();
  s_chip.g[2] = -10;
  for ( int k = 0; k < 1000; ++k ) {

    yaw -= 0.1;
    pose( yaw, 0, 0 );
    runMs( 10 );
  }
  TEST_ASSERT_NUM( 0, angleDiff( s_chip.out[kOutHeading], -yaw ), 0.1 );
  TEST_ASSERT_EQUAL_INT( 0, s_chip.writes );
  TEST_ASSERT_NUM( -10, s_chip.out[kOutGz], 0.02 );
  // Shaken (2 °/s up and down) at rest: not still either.
  s_chip.g[2] = 0;
  for ( int k = 0; k < 300; ++k ) {

    s_chip.g[0] = k % 2 ? 1 : -1;
    runMs( 10 );
  }
  TEST_ASSERT_EQUAL_INT( 0, s_chip.writes );
}

// ---------------------------------------------------------------- J40 modules on the simulated device

static void harness( void ) {

  harnessSetUp();
  s_harness = true;
  linkEnvOpen( USB );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'hello','control':true}" ) );
}

static const node_ctx_t * node( const char * t_id ) {

  const graph_t * g = runtimeGraph();
  int             k = graphFindNode( g, t_id );
  TEST_ASSERT_TRUE_MESSAGE( k >= 0, t_id );
  return &g->nodes[k];
}

// A MAX31855 pulled out while running: MISO is pulled up, every frame reads FF. That passed the poll as a probe fault
// with a board temperature of −0.06 °C; now the poll checks the frame as detect does and the node stops showing values.
static void test_max31855_pulled_out( void ) {

  harness();
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.device.add','driver':'max31855'}" ) );
  harnessLoad( CFG( "{'id':'tc','type':'drv:max31855'}" ) );
  harnessRun( 1000 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "tc" ) );
  GRAPH_EXPECT( "tc.temperature", "25" );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.device.remove','cs':'io10'}" ) );
  harnessRun( 2000 );
  TEST_ASSERT_NOT_EQUAL( NODE_OK, harnessNodeState( "tc" ) );
  TEST_ASSERT_EQUAL_STRING( "check", node( "tc" )->ioErr.code );
  TEST_ASSERT_EQUAL_STRING( "no MAX31855 answers", node( "tc" )->ioErr.msg );
  GRAPH_EXPECT( "tc.temperature", "null" );
  GRAPH_EXPECT( "tc.cold_junction", "null" );
  GRAPH_EXPECT( "tc.fault", "null" );
  // Plugged in again: values return.
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.device.add','driver':'max31855'}" ) );
  harnessRun( 6000 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "tc" ) );
  GRAPH_EXPECT( "tc.temperature", "25" );
}

// The MH-Z19 runs from 5 V: it does not count against the 3V3_EXT budget (250 mA). With it, these modules draw
// 210 mA from 3V3_EXT (the matrix 100, the TFT 50, the distance sensor 25, the OLED 20, the encoder 15).
static void test_mhz19_not_on_3v3( void ) {

  harness();
  const problems_t * p = graphEnvValidate( CFG( "{'id':'air','type':'drv:mhz19'},{'id':'mx','type':'is31fl3741'},"
                                                "{'id':'tft','type':'drv:st7735_160x128'},{'id':'d','type':'drv:vl6180x'},"
                                                "{'id':'o','type':'drv:sh1107_128x128'},{'id':'e','type':'drv:seesaw_encoder'}" ) );
  TEST_ASSERT_EQUAL_UINT16( 0, p->errors );
  for ( uint16_t k = 0; k < p->count; ++k ) {

    TEST_ASSERT_TRUE_MESSAGE( 0 != strcmp( "rail_budget", p->items[k].rule ), p->items[k].msg );
  }
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_compass_moves_only_the_heading_native );
  RUN_TEST( test_compass_moves_only_the_heading_wasm );
  RUN_TEST( test_tilted_turn_keeps_tilt );
  RUN_TEST( test_offset_learned_while_still_native );
  RUN_TEST( test_offset_learned_while_still_wasm );
  RUN_TEST( test_offset_kept_across_starts );
  RUN_TEST( test_offset_written_rarely );
  RUN_TEST( test_turn_is_not_an_offset );
  RUN_TEST( test_max31855_pulled_out );
  RUN_TEST( test_mhz19_not_on_3v3 );
  return UNITY_END();
}
