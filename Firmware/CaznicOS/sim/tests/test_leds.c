// test_leds.c – LED service and `led_strip` node (PLAN §4.5, §3.8c, §10.1): effects, ranges shared by several
// nodes, dark pixels after a range leaves, the strip current cap on battery and on USB, refresh only on change.
#include <string.h>

#include "graph/runtime.h"
#include "services/leds.h"
#include "services/rails.h"
#include "sim_harness.h"
#include "unity.h"

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

// Pixel t_i as written to the strip, as 0xRRGGBB.
static uint32_t px( int t_i ) {

  const uint8_t * grb = &halHostBoard()->leds[t_i * 3];
  return (uint32_t)grb[1] << 16 | (uint32_t)grb[0] << 8 | grb[2];
}

// One strip node with a constant level.
static void loadStrip( const char * t_params, float t_level ) {

  char json[512];
  snprintf( json, sizeof json,
            "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'lvl','type':'const_num','params':{'value':%g}},"
            "{'id':'s','type':'led_strip','params':%s}],'links':[['lvl.out','s.level']]}",
            (double)t_level, t_params );
  harnessLoad( json );
  harnessRun( 30 );
}

static void test_bar_effect( void ) {

  loadStrip( "{'count':10,'brightness':100,'color':'#FF0000'}", 55 );
  TEST_ASSERT_EQUAL_size_t( 10, halHostBoard()->ledCount );
  for ( int i = 0; i < 5; ++i ) {

    TEST_ASSERT_EQUAL_HEX32( 0xFF0000, px( i ) );
  }
  TEST_ASSERT_EQUAL_HEX32( 0x800000, px( 5 ) );  // half lit
  TEST_ASSERT_EQUAL_HEX32( 0x000000, px( 6 ) );
  loadStrip( "{'count':10,'brightness':100,'color':'#FF0000','reverse':true,'background':'#000010'}", 20 );
  TEST_ASSERT_EQUAL_HEX32( 0xFF0000, px( 9 ) );
  TEST_ASSERT_EQUAL_HEX32( 0xFF0000, px( 8 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x000010, px( 0 ) );
}

static void test_solid_dot_and_brightness( void ) {

  loadStrip( "{'count':4,'effect':'solid','brightness':50,'color':'#FFFFFF'}", 50 );
  TEST_ASSERT_EQUAL_HEX32( 0x404040, px( 0 ) );  // 50 % level × 50 % brightness
  TEST_ASSERT_EQUAL_HEX32( 0x404040, px( 3 ) );
  loadStrip( "{'count':5,'effect':'dot','brightness':100,'color':'#00FF00'}", 50 );
  TEST_ASSERT_EQUAL_HEX32( 0x000000, px( 1 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x00FF00, px( 2 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x000000, px( 3 ) );
}

static void test_off_and_invalid_inputs( void ) {

  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'on','type':'const_bool','params':{'value':true}},"
               "{'id':'s','type':'led_strip','params':{'count':3,'brightness':100,'effect':'solid'}}],"
               "'links':[['on.out','s.on']]}" );
  harnessRun( 30 );
  TEST_ASSERT_EQUAL_HEX32( 0xFF5A00, px( 0 ) );
  cJSON * off = cJSON_CreateFalse();
  runtimeOverrideSet( "s.on", off, 1000 );
  harnessRun( 30 );
  TEST_ASSERT_EQUAL_HEX32( 0, px( 0 ) );
  runtimeOverrideClear( NULL );
  cJSON * none = cJSON_CreateNull();
  runtimeOverrideSet( "s.level", none, 1000 );  // invalid level: this node's pixels go dark
  harnessRun( 30 );
  TEST_ASSERT_EQUAL_HEX32( 0, px( 1 ) );
  cJSON_Delete( off );
  cJSON_Delete( none );
}

static void test_shared_strip_and_release( void ) {

  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':["
               "{'id':'a','type':'led_strip','params':{'first':0,'count':4,'effect':'solid','brightness':100,'color':'#0000FF'}},"
               "{'id':'b','type':'led_strip','params':{'first':6,'count':4,'effect':'solid','brightness':100,'color':'#00FF00'}}],"
               "'links':[]}" );
  harnessRun( 30 );
  TEST_ASSERT_EQUAL_UINT16( 10, ledsLength() );
  TEST_ASSERT_EQUAL_HEX32( 0x0000FF, px( 3 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x000000, px( 4 ) );  // between the ranges
  TEST_ASSERT_EQUAL_HEX32( 0x00FF00, px( 9 ) );
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':["
               "{'id':'a','type':'led_strip','params':{'first':0,'count':4,'effect':'solid','brightness':100,'color':'#0000FF'}}],"
               "'links':[]}" );
  harnessRun( 30 );
  TEST_ASSERT_EQUAL_UINT16( 4, ledsLength() );
  TEST_ASSERT_EQUAL_size_t( 10, halHostBoard()->ledCount );  // written once more so the removed pixels go dark
  TEST_ASSERT_EQUAL_HEX32( 0x000000, px( 9 ) );
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[]}" );
  TEST_ASSERT_FALSE( railsOn( RAIL_5V_EXT ) );
}

static void test_current_cap( void ) {

  loadStrip( "{'count':60,'effect':'solid','brightness':100,'color':'#FFFFFF'}", 100 );
  TEST_ASSERT_TRUE( ledsLimited() );  // 60 × 60 mA = 3.6 A estimated
  TEST_ASSERT_FLOAT_WITHIN( 30, kLedsCapMa, ledsCurrentMa() );
  TEST_ASSERT_UINT32_WITHIN( 2, 0x46, px( 0 ) & 0xFF );  // 255 × 1000 / 3600
  plantCfg()->batteryV = 0;  // battery unplugged: USB only, the frame is scaled again without a change
  harnessRun( 300 );
  TEST_ASSERT_FLOAT_WITHIN( 15, kLedsCapUsbMa, ledsCurrentMa() );
  TEST_ASSERT_UINT32_WITHIN( 2, 0x15, px( 0 ) & 0xFF );  // 255 × 300 / 3600
  loadStrip( "{'count':10,'effect':'solid','brightness':10,'color':'#FFFFFF'}", 100 );
  TEST_ASSERT_FALSE( ledsLimited() );
}

static void test_refresh_only_on_change( void ) {

  loadStrip( "{'count':10}", 40 );
  harnessRun( 100 );
  uint32_t writes = halHostBoard()->ledWrites;
  harnessRun( 500 );
  TEST_ASSERT_EQUAL_UINT32( writes, halHostBoard()->ledWrites );
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'o','type':'oscillator','params':{'period_s':0.5}},"
               "{'id':'s','type':'led_strip','params':{'count':10,'effect':'solid'}}],'links':[['o.out','s.level']]}" );
  writes = halHostBoard()->ledWrites;
  harnessRun( 1000 );
  uint32_t frames = halHostBoard()->ledWrites - writes;
  TEST_ASSERT_TRUE_MESSAGE( frames >= 45 && frames <= 51, "at most 50 frames per second" );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_bar_effect );
  RUN_TEST( test_solid_dot_and_brightness );
  RUN_TEST( test_off_and_invalid_inputs );
  RUN_TEST( test_shared_strip_and_release );
  RUN_TEST( test_current_cap );
  RUN_TEST( test_refresh_only_on_change );
  return UNITY_END();
}
