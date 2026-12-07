// test_swap_values.c – What crosses a graph swap and what stays with a configuration (M25 review): node state only
// within one configuration, motor and brush waiting for a fresh run request after a block, the arm and what ends it,
// set values only where the configuration pins them and written once after a burst, kept values that are pruned,
// retried and not written back after a factory reset.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "caznic/limits.h"
#include "graph/runtime.h"
#include "link/configs.h"
#include "link_env.h"
#include "plant.h"
#include "services/motor.h"
#include "services/remember.h"
#include "services/safety.h"
#include "sim_harness.h"
#include "unity.h"

#define USB LINK_USB
#define BLE LINK_BLE

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

// Alpha: TRIG toggles the status LED. Beta: TRIG toggles the motor (60 %).
static const char kAlpha[] =
  "{'caznic':1,'id':'alpha','name':'Alpha','nodes':[{'id':'trig','type':'button'},{'id':'toggle','type':'toggle'},"
  "{'id':'stat','type':'status_led'}],'links':[['trig.click','toggle.trigger'],['toggle.state','stat.on']]}";
static const char kBeta[] =
  "{'caznic':1,'id':'beta','name':'Beta','nodes':[{'id':'trig','type':'button'},{'id':'toggle','type':'toggle'},"
  "{'id':'speed','type':'const_num','params':{'value':60}},{'id':'motor','type':'motor','params':{'ramp_up_s':0}}],"
  "'links':[['trig.click','toggle.trigger'],['toggle.state','motor.enable'],['speed.out','motor.speed']]}";

// m.out = k.value × m.b; kSmallK pins k.value, kSmallKB pins m.b as well.
static const char kSmallK[] = "{'caznic':1,'id':'small','name':'Small','nodes':["
                              "{'id':'k','type':'const_num','params':{'value':42}},"
                              "{'id':'m','type':'math','params':{'op':'multiply','b':2}}],"
                              "'links':[['k.out','m.a']],'settings':[{'node':'k','param':'value'}]}";
static const char kSmallKB[] = "{'caznic':1,'id':'small','name':'Small','nodes':["
                               "{'id':'k','type':'const_num','params':{'value':42}},"
                               "{'id':'m','type':'math','params':{'op':'multiply','b':2}}],"
                               "'links':[['k.out','m.a']],'settings':[{'node':'k','param':'value'},{'node':'m','param':'b'}]}";

// ---------------------------------------------------------------- helpers

static char * quoted( const char * t_singleQuoted ) {

  size_t n   = strlen( t_singleQuoted );
  char * out = malloc( n + 1 );
  for ( size_t k = 0; k <= n; ++k ) {

    out[k] = '\'' == t_singleQuoted[k] ? '"' : t_singleQuoted[k];
  }
  return out;
}

static void hello( hal_link_t t_link, bool t_control ) {

  linkEnvOpen( t_link );
  cJSON_Delete( linkEnvOk( t_link, t_control ? "{'cmd':'hello','control':true}" : "{'cmd':'hello'}" ) );
}

static void control( void ) { hello( USB, true ); }

static void ok( const char * t_req ) { cJSON_Delete( linkEnvOk( USB, t_req ) ); }

// The request t_fmt ("{'cmd':'cfg.write','x':%u…}") with t_doc uploaded first: the full reply.
static cJSON * requestDoc( const char * t_fmt, const char * t_doc ) {

  char *   text = quoted( t_doc );
  unsigned x    = linkEnvUpload( USB, text, strlen( text ) );
  free( text );
  char req[160];
  snprintf( req, sizeof req, t_fmt, x );
  return linkEnvRequest( USB, req );
}

static void withDoc( const char * t_fmt, const char * t_doc ) {

  cJSON * res = requestDoc( t_fmt, t_doc );
  TEST_ASSERT_NOT_NULL( res );
  char * text = cJSON_PrintUnformatted( res );
  char   what[200];
  snprintf( what, sizeof what, "%.190s", text );
  cJSON_free( text );
  bool done = cJSON_IsTrue( cJSON_GetObjectItem( res, "ok" ) );
  cJSON_Delete( res );
  TEST_ASSERT_TRUE_MESSAGE( done, what );
}

static void activate( const char * t_doc ) { withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}", t_doc ); }

static void preview( const char * t_doc ) { withDoc( "{'cmd':'graph.load','x':%u}", t_doc ); }

static const char * errCode( const cJSON * t_res ) {

  return cJSON_GetStringValue( cJSON_GetObjectItem( cJSON_GetObjectItem( t_res, "err" ), "code" ) );
}

static char * values( void ) {

  cJSON * r    = linkEnvOk( USB, "{'cmd':'values.get'}" );
  char *  text = cJSON_PrintUnformatted( cJSON_GetObjectItem( r, "values" ) );
  cJSON_Delete( r );
  return text;
}

static void expectValues( const char * t_json ) {

  char * want = quoted( t_json );
  char * got  = values();
  TEST_ASSERT_EQUAL_STRING( want, got );
  free( want );
  cJSON_free( got );
}

static void expectHardware( const char * t_json ) {

  cJSON * r    = linkEnvOk( USB, "{'cmd':'hw.get'}" );
  char *  got  = cJSON_PrintUnformatted( cJSON_GetObjectItem( r, "params" ) );
  char *  want = quoted( t_json );
  TEST_ASSERT_EQUAL_STRING( want, got );
  free( want );
  cJSON_free( got );
  cJSON_Delete( r );
}

static void click( void ) {

  harnessButton( BTN_TRIG, true );
  harnessRun( 100 );
  harnessButton( BTN_TRIG, false );
  harnessRun( 100 );
}

static bool isRunning( void ) { return MOTOR_RUNNING == motorState(); }
static bool notRunning( void ) { return MOTOR_RUNNING != motorState(); }

// The last `armed` event on t_link said off.
static void expectDisarmEvent( hal_link_t t_link ) {

  const char * line = linkEnvFind( t_link, "\"what\":\"armed\"" );
  TEST_ASSERT_NOT_NULL_MESSAGE( line, "no armed event" );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( line, "\"on\":false" ), line );
}

static void arm( void ) {

  cJSON * r = linkEnvOk( USB, "{'cmd':'safety.arm','armed':true}" );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "armed" ) ) );
  cJSON_Delete( r );
}

static bool kept( const char * t_cfg, const char * t_node ) {

  float v = 0;
  return rememberGet( t_cfg, t_node, &v );
}

static err_t readFile( const char * t_path, char * t_buf, size_t t_size ) {

  size_t n   = 0;
  err_t  err = halFsRead( t_path, t_buf, t_size - 1, &n );
  t_buf[ERR_OK == err ? n : 0] = 0;
  return err;
}

// ---------------------------------------------------------------- node state across swaps

// Another configuration starts fresh: B's toggle does not inherit A's state under the same node id.
static void test_activating_another_configuration_starts_fresh( void ) {

  control();
  withDoc( "{'cmd':'cfg.write','x':%u}", kBeta );
  activate( kAlpha );
  harnessRun( 100 );
  click();
  GRAPH_EXPECT( "toggle.state", "true" );
  ok( "{'cmd':'cfg.activate','id':'beta'}" );
  harnessRun( 600 );
  GRAPH_EXPECT( "toggle.state", "false" );
  TEST_ASSERT_EQUAL( MOTOR_OFF, motorState() );
}

// A preview that was never applied leaves nothing behind: the revert after the app is gone starts B fresh.
static void test_revert_starts_the_stored_configuration_fresh( void ) {

  control();
  activate( kBeta );
  harnessRun( 100 );
  preview( kBeta );
  harnessRun( 100 );
  click();  // on in the preview, which holds the motor (not armed)
  harnessRun( 400 );
  GRAPH_EXPECT( "toggle.state", "true" );
  TEST_ASSERT_EQUAL( MOTOR_OFF, motorState() );
  linkEnvClose( USB );
  harnessRun( 11000 );
  TEST_ASSERT_FALSE( configsPreview() );
  GRAPH_EXPECT( "toggle.state", "false" );
  TEST_ASSERT_EQUAL( MOTOR_OFF, motorState() );
}

// Apply carries state within the configuration, but a run request that was on during the inhibit waits until it was
// off once, like after a fault: nothing starts by itself when the preview ends.
static void test_apply_with_the_request_on_waits_for_it_to_go_off( void ) {

  control();
  activate( kBeta );
  harnessRun( 100 );
  preview( kBeta );
  harnessRun( 100 );
  click();
  GRAPH_EXPECT( "toggle.state", "true" );
  activate( kBeta );  // Apply
  harnessRun( 600 );
  TEST_ASSERT_FALSE( configsPreview() );
  GRAPH_EXPECT( "toggle.state", "true" );  // carried
  TEST_ASSERT_EQUAL( MOTOR_OFF, motorState() );
  click();  // off
  click();  // on again: a fresh request
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( isRunning, 1000 ) );
}

// Renaming is the same configuration: Start does not fire again, the Timer goes on under the new id, and when it
// stops it keeps its total there.
static void test_rename_continues_the_configuration( void ) {

  control();
  activate( "{'caznic':1,'id':'aa','name':'A','nodes':[{'id':'s','type':'start'},{'id':'cnt','type':'counter'},"
            "{'id':'on','type':'const_bool','params':{'value':true}},{'id':'tm','type':'timer'}],"
            "'links':[['s.start','cnt.up'],['on.out','tm.run']]}" );
  harnessRun( 30000 );
  GRAPH_EXPECT( "cnt.value", "10" );
  ok( "{'cmd':'cfg.rename','id':'aa','name':'B','new_id':'bb'}" );
  harnessRun( 50 );
  TEST_ASSERT_EQUAL_STRING( "bb", configsActive() );
  GRAPH_EXPECT( "cnt.value", "10" );  // no second Start pulse
  float total = graphEnvValue( "tm.total_s" ).num;
  TEST_ASSERT_TRUE_MESSAGE( total >= 30, "the Timer started again" );
  ok( "{'cmd':'cfg.activate','id':'default'}" );
  harnessRun( 50 );
  float v = 0;
  TEST_ASSERT_TRUE( rememberGet( "bb", "tm", &v ) );  // kept as it stopped, under the new id
  TEST_ASSERT_TRUE( v >= total );
  TEST_ASSERT_FALSE( kept( "aa", "tm" ) );
}

// ---------------------------------------------------------------- the arm

// A preview that adds something that moves or commands (motor, a driver actuator) drops the arm; one that only changes
// other things keeps it.
static void test_a_preview_that_adds_a_mover_drops_the_arm( void ) {

  control();
  activate( kAlpha );
  preview( kAlpha );
  arm();
  preview( "{'caznic':1,'id':'alpha','name':'Alpha','nodes':[{'id':'trig','type':'button'},"
           "{'id':'toggle','type':'toggle'},{'id':'stat','type':'status_led'}],'links':[['trig.click','toggle.trigger']]}" );
  TEST_ASSERT_TRUE( safetyArmed() );  // nothing new that moves
  linkEnvClear( USB );
  preview( "{'caznic':1,'id':'alpha','name':'Alpha','nodes':[{'id':'trig','type':'button'},"
           "{'id':'relay','type':'drv:modbus_relay4'}],'links':[]}" );
  TEST_ASSERT_FALSE( safetyArmed() );
  expectDisarmEvent( USB );
  arm();
  linkEnvClear( USB );
  preview( kBeta );  // adds the motor
  TEST_ASSERT_FALSE( safetyArmed() );
  expectDisarmEvent( USB );
  arm();
  preview( kBeta );  // the same motor again
  TEST_ASSERT_TRUE( safetyArmed() );
}

// The controlling app leaves while another app only watches: the preview's actuators are held and the arm drops at
// once; the watcher sees it. Taking control does not arm again.
static void test_the_arm_ends_with_the_controlling_app( void ) {

  control();
  hello( BLE, false );
  activate( kBeta );
  preview( kBeta );
  arm();
  harnessRun( 100 );
  click();
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( isRunning, 1000 ) );
  linkEnvClear( BLE );
  linkEnvClose( USB );
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( notRunning, 30 ) );
  TEST_ASSERT_FALSE( safetyArmed() );
  TEST_ASSERT_TRUE( safetyActuatorsHeld() );
  expectDisarmEvent( BLE );
  cJSON_Delete( linkEnvOk( BLE, "{'cmd':'hello','control':true}" ) );
  harnessRun( 100 );
  TEST_ASSERT_TRUE( configsPreview() );
  TEST_ASSERT_FALSE( safetyArmed() );
  TEST_ASSERT_EQUAL( MOTOR_OFF == motorState() || MOTOR_STOPPING == motorState(), true );
}

// STOP ends the arm (with the event); after the reset the user arms again.
static void test_stop_drops_the_arm( void ) {

  control();
  activate( kBeta );
  preview( kBeta );
  arm();
  linkEnvClear( USB );
  ok( "{'cmd':'safety.stop'}" );
  harnessRun( 50 );
  TEST_ASSERT_FALSE( safetyArmed() );
  expectDisarmEvent( USB );
  safetyArm( true );  // nothing arms while STOP is latched
  TEST_ASSERT_FALSE( safetyArmed() );
  ok( "{'cmd':'safety.reset'}" );
  harnessRun( 50 );
  TEST_ASSERT_FALSE( safetyArmed() );
  arm();
  safetyReset();  // a reset always disarms, so an arm that raced a STOP cannot outlive it
  TEST_ASSERT_FALSE( safetyArmed() );
}

// A latched protection fault ends the arm as well.
static void test_a_latched_fault_drops_the_arm( void ) {

  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'trig','type':'button'},"
               "{'id':'speed','type':'const_num','params':{'value':80}},{'id':'motor','type':'motor',"
               "'params':{'ramp_up_s':0}}],'links':[['trig.down','motor.enable'],['speed.out','motor.speed']]}" );
  safetySetPreview( true );
  safetyArm( true );
  harnessButton( BTN_TRIG, true );
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( isRunning, 1000 ) );
  harnessRun( 500 );
  plantCfg()->fault = PLANT_FAULT_OVERCURRENT;
  harnessRun( 30 );
  TEST_ASSERT_TRUE( safetyHardCut() );
  TEST_ASSERT_FALSE( safetyArmed() );
  plantCfg()->fault = PLANT_FAULT_NONE;
  harnessButton( BTN_TRIG, false );
  harnessRun( 100 );
  safetyReset();
  harnessRun( 100 );
  TEST_ASSERT_FALSE( safetyArmed() );
  safetySetPreview( false );
}

// ---------------------------------------------------------------- set values

// A set value runs only where the running graph pins it: a preview without the pin runs the document's value.
static void test_a_set_value_runs_only_where_it_is_pinned( void ) {

  control();
  activate( kSmallKB );
  ok( "{'cmd':'values.set','values':{'m.b':3}}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "126" );
  preview( kSmallK );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "84" );
  ok( "{'cmd':'cfg.revert'}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "126" );
}

// A setting only the unsaved changes pin is refused: its set value would run nowhere after Revert.
static void test_a_preview_pin_needs_apply_first( void ) {

  control();
  activate( kSmallK );
  preview( kSmallKB );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'values.set','values':{'m.b':3}}" ) );
  TEST_ASSERT_EQUAL_STRING( "m.b is a setting only in the unsaved changes: Apply first", linkEnvLastMsg() );
  ok( "{'cmd':'values.set','values':{'k.value':50}}" );  // pinned by the stored one too
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "100" );
  ok( "{'cmd':'cfg.revert'}" );
  harnessRun( 20 );
  expectValues( "{'k.value':50}" );
  GRAPH_EXPECT( "m.out", "100" );
}

// values.reset while the next graph waits to start: busy (that graph was compiled with the old values).
static void test_reset_is_busy_while_a_swap_is_pending( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100]}}" );
  harnessRun( 50 );
  GRAPH_EXPECT( "speed.value", "40" );
  char *   text = quoted( "{'caznic':1,'id':'default','name':'Default','nodes':[{'id':'speed','type':'levels'}],"
                          "'links':[],'settings':[{'node':'speed','param':'levels'}]}" );
  unsigned x    = linkEnvUpload( USB, text, strlen( text ) );
  free( text );
  char two[160];
  snprintf( two, sizeof two, "{\"req\":901,\"cmd\":\"graph.load\",\"x\":%u}\n{\"req\":902,\"cmd\":\"values.reset\"}\n", x );
  linkEnvSendRaw( USB, two, strlen( two ) );
  harnessRun( 200 );
  const char * reply = linkEnvFind( USB, "\"req\":902" );
  TEST_ASSERT_NOT_NULL( reply );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( reply, "\"busy\"" ), reply );
  ok( "{'cmd':'values.reset'}" );
  harnessRun( 50 );
  GRAPH_EXPECT( "speed.value", "30" );
}

// cfg.write of the running configuration without activate: what it dropped does not come back with the next set.
static void test_write_without_activate_forgets_dropped_values( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100],'motor.max_speed':80}}" );
  cJSON * res = requestDoc( "{'cmd':'cfg.write','x':%u}",
                            "{'caznic':1,'id':'default','name':'Default','nodes':[{'id':'speed','type':'levels'},"
                            "{'id':'motor','type':'motor'}],'links':[['speed.value','motor.speed']],"
                            "'settings':[{'node':'motor','param':'max_speed'}]}" );
  char * reply = cJSON_PrintUnformatted( res );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( reply, "speed.levels" ), reply );  // reported as dropped
  cJSON_free( reply );
  cJSON_Delete( res );
  ok( "{'cmd':'values.set','values':{'motor.max_speed':70}}" );
  ok( "{'cmd':'cfg.activate','id':'default'}" );
  harnessRun( 50 );
  expectValues( "{'motor.max_speed':70}" );
}

// Many changes in a row are written once, about a second after the last; the reply does not wait for it.
static void test_a_burst_of_sets_is_written_once( void ) {

  control();
  harnessRun( 50 );
  uint32_t before = halHostFsChanges();
  for ( int k = 0; k < 10; ++k ) {

    char req[96];
    snprintf( req, sizeof req, "{'cmd':'values.set','values':{'speed.levels':[%d,70,100]}}", 20 + k );
    ok( req );
    harnessRun( 100 );
  }
  GRAPH_EXPECT( "speed.value", "29" );  // each one ran at once
  TEST_ASSERT_EQUAL_UINT32( before, halHostFsChanges() );
  harnessRun( 1100 );
  TEST_ASSERT_EQUAL_UINT32( before + 1, halHostFsChanges() );
  harnessRun( 3000 );
  TEST_ASSERT_EQUAL_UINT32( before + 1, halHostFsChanges() );
}

// A pending write is not lost to a reset or to switching the configuration.
static void test_pending_values_are_written_before_a_reset_or_a_switch( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100]}}" );
  ok( "{'cmd':'sys.reboot'}" );
  harnessRun( 600 );
  TEST_ASSERT_EQUAL( 1, halHostBoard()->resetRequests );
  GRAPH_EXPECT( "speed.value", "40" );
  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[50,70,100]}}" );
  activate( kAlpha );
  ok( "{'cmd':'cfg.activate','id':'default'}" );
  harnessRun( 50 );
  GRAPH_EXPECT( "speed.value", "50" );
  char buf[256];
  TEST_ASSERT_EQUAL( ERR_OK, readFile( "/cfg/default.values.json", buf, sizeof buf ) );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( buf, "50" ), buf );
}

// A refused cfg.write (no room) leaves the hardware profile as it was.
static void test_a_refused_write_keeps_the_hardware_profile( void ) {

  control();
  int k = 0;
  for ( ; k <= kMaxConfigs; ++k ) {

    char doc[160];
    snprintf( doc, sizeof doc, "{'caznic':1,'id':'c%d','name':'C','nodes':[],'links':[]}", k );
    cJSON * res  = requestDoc( "{'cmd':'cfg.write','x':%u}", doc );
    bool    done = !cJSON_IsTrue( cJSON_GetObjectItem( res, "ok" ) );
    cJSON_Delete( res );
    if ( done ) {

      break;
    }
  }
  TEST_ASSERT_TRUE( k <= kMaxConfigs );  // the store is full
  cJSON * res = requestDoc( "{'cmd':'cfg.write','x':%u}",
                            "{'caznic':1,'id':'leds','name':'L','nodes':[{'id':'s','type':'led_strip','params':{'count':12}}],"
                            "'links':[]}" );
  TEST_ASSERT_EQUAL_STRING( "storage", errCode( res ) );
  cJSON_Delete( res );
  expectHardware( "{}" );
}

// ---------------------------------------------------------------- kept values

static const char kKeep[] = "{'caznic':1,'id':'keep','name':'Keep','nodes':[{'id':'k','type':'const_num','params':{'value':5}},"
                            "{'id':'r','type':'remember'}],'links':[['k.out','r.in']]}";

// The factory reset erases the storage; nothing pending is written back into it before the reboot.
static void test_factory_reset_writes_nothing_back( void ) {

  control();
  activate( kKeep );
  harnessRun( 100 );
  TEST_ASSERT_TRUE( kept( "keep", "r" ) );
  ok( "{'cmd':'cfg.activate','id':'default'}" );
  harnessRun( 20 );
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100]}}" );
  ok( "{'cmd':'sys.factory_reset','confirm':'erase'}" );
  harnessRun( 3000 );
  TEST_ASSERT_EQUAL( 1, halHostBoard()->resetRequests );
  char buf[512];
  TEST_ASSERT_EQUAL( ERR_NOT_FOUND, readFile( "/sys/remember.json", buf, sizeof buf ) );
  TEST_ASSERT_EQUAL( ERR_NOT_FOUND, readFile( "/cfg/default.values.json", buf, sizeof buf ) );
  TEST_ASSERT_FALSE( kept( "keep", "r" ) );
  GRAPH_EXPECT( "speed.value", "30" );
}

// A kept value that could not be written is tried again, though it did not change since.
static void test_a_failed_remember_write_is_retried( void ) {

  char sys[64], blocker[96];
  snprintf( sys, sizeof sys, "fs-%ld/sys", (long)getpid() );  // the harness's storage root (sim_harness.c)
  snprintf( blocker, sizeof blocker, "%s/remember.json.tmp", sys );
  control();
  activate( kKeep );
  mkdir( sys, 0755 );
  TEST_ASSERT_EQUAL_INT( 0, mkdir( blocker, 0755 ) );  // the write's temporary file cannot be created
  harnessRun( 10500 );
  char buf[512];
  TEST_ASSERT_EQUAL( ERR_NOT_FOUND, readFile( "/sys/remember.json", buf, sizeof buf ) );
  rmdir( blocker );
  harnessRun( 10500 );
  TEST_ASSERT_EQUAL( ERR_OK, readFile( "/sys/remember.json", buf, sizeof buf ) );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( buf, "keep.r" ), buf );
}

// Kept values of nodes that left their configuration, and of previews that were never stored, are dropped.
static void test_kept_values_of_removed_nodes_and_drafts_go( void ) {

  control();
  activate( kKeep );
  harnessRun( 50 );
  TEST_ASSERT_TRUE( kept( "keep", "r" ) );
  activate( "{'caznic':1,'id':'keep','name':'Keep','nodes':[{'id':'k','type':'const_num','params':{'value':5}}],'links':[]}" );
  harnessRun( 50 );
  TEST_ASSERT_FALSE( kept( "keep", "r" ) );
  preview( "{'caznic':1,'id':'draft','name':'Draft','nodes':[{'id':'k','type':'const_num','params':{'value':5}},"
           "{'id':'r','type':'remember'}],'links':[['k.out','r.in']]}" );
  harnessRun( 50 );
  TEST_ASSERT_TRUE( kept( "draft", "r" ) );
  ok( "{'cmd':'cfg.revert'}" );
  harnessRun( 50 );
  TEST_ASSERT_FALSE( kept( "draft", "r" ) );
  // A new Remember under the old id starts with its own Start value.
  activate( "{'caznic':1,'id':'keep','name':'Keep','nodes':[{'id':'r','type':'remember','params':{'start':7}}],'links':[]}" );
  harnessRun( 50 );
  GRAPH_EXPECT( "r.out", "7" );
}

// When every place is in use, the node that keeps nothing says so.
static void test_a_full_table_is_reported( void ) {

  char * doc  = malloc( 4096 );
  int    used = snprintf( doc, 4096, "{'caznic':1,'id':'many','name':'Many','nodes':[{'id':'k','type':'const_num','params':{'value':5}}" );
  for ( int k = 0; k <= kRememberMax; ++k ) {

    used += snprintf( doc + used, 4096 - used, ",{'id':'r%d','type':'remember'}", k );
  }
  used += snprintf( doc + used, 4096 - used, "],'links':[" );
  for ( int k = 0; k <= kRememberMax; ++k ) {

    used += snprintf( doc + used, 4096 - used, "%s['k.out','r%d.in']", k ? "," : "", k );
  }
  snprintf( doc + used, 4096 - used, "]}" );
  harnessLoad( doc );
  free( doc );
  harnessRun( 100 );
  const graph_t * g    = runtimeGraph();
  int             full = 0;
  for ( uint16_t k = 0; k < g->count; ++k ) {

    const node_ctx_t * n = &g->nodes[k];
    full += NODE_ERROR == n->status && n->hasErr && 0 == strcmp( n->err.code, "full" );
  }
  TEST_ASSERT_EQUAL_INT( 1, full );
}

// Remember's Start value changes live while nothing is kept.
static void test_remember_start_value_changes_live( void ) {

  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'n','type':'remember','params':{'start':2}}],'links':[]}" );
  GRAPH_EXPECT( "n.out", "2" );
  cJSON *  v   = cJSON_CreateNumber( 7 );
  uint32_t gen = 0;
  TEST_ASSERT_EQUAL( ERR_OK, runtimeParam( "n", "start", v, NULL, &gen ) );
  cJSON_Delete( v );
  harnessRun( 50 );
  GRAPH_EXPECT( "n.out", "7" );
}

// A large kept total loads without a 32-bit overflow (lroundf returns a long, 32 bits on the device).
static void test_timer_loads_a_large_total( void ) {

  TEST_ASSERT_TRUE( rememberPut( "t", "n", 3e7f ) );
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'n','type':'timer'}],'links':[]}" );
  GRAPH_EXPECT( "n.total_s", "30000000" );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_activating_another_configuration_starts_fresh );
  RUN_TEST( test_revert_starts_the_stored_configuration_fresh );
  RUN_TEST( test_apply_with_the_request_on_waits_for_it_to_go_off );
  RUN_TEST( test_rename_continues_the_configuration );
  RUN_TEST( test_a_preview_that_adds_a_mover_drops_the_arm );
  RUN_TEST( test_the_arm_ends_with_the_controlling_app );
  RUN_TEST( test_stop_drops_the_arm );
  RUN_TEST( test_a_latched_fault_drops_the_arm );
  RUN_TEST( test_a_set_value_runs_only_where_it_is_pinned );
  RUN_TEST( test_a_preview_pin_needs_apply_first );
  RUN_TEST( test_reset_is_busy_while_a_swap_is_pending );
  RUN_TEST( test_write_without_activate_forgets_dropped_values );
  RUN_TEST( test_a_burst_of_sets_is_written_once );
  RUN_TEST( test_pending_values_are_written_before_a_reset_or_a_switch );
  RUN_TEST( test_a_refused_write_keeps_the_hardware_profile );
  RUN_TEST( test_factory_reset_writes_nothing_back );
  RUN_TEST( test_a_failed_remember_write_is_retried );
  RUN_TEST( test_kept_values_of_removed_nodes_and_drafts_go );
  RUN_TEST( test_a_full_table_is_reported );
  RUN_TEST( test_remember_start_value_changes_live );
  RUN_TEST( test_timer_loads_a_large_total );
  return UNITY_END();
}
