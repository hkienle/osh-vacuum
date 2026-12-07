// test_values.c – Set values and the hardware profile end to end on the simulated device (proposal §5, PLAN §6.3):
// values.* change a pinned setting at once and keep it per configuration without touching the document; Apply keeps
// what still fits; hw.* change device-wide facts; stored configurations hand their hardware values to the profile.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "caznic/limits.h"
#include "link_env.h"
#include "sim_harness.h"
#include "unity.h"

#define USB LINK_USB

// A configuration with one pinned setting: m.out = k.value × 2.
static const char kPinned[] =
  "{'caznic':1,'id':'small','name':'Small','nodes':["
  "{'id':'k','type':'const_num','params':{'value':42}},"
  "{'id':'m','type':'math','params':{'op':'multiply','b':2}}],"
  "'links':[['k.out','m.a']],'settings':[{'node':'k','param':'value'}]}";

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

static char * quoted( const char * t_singleQuoted ) {

  size_t n   = strlen( t_singleQuoted );
  char * out = malloc( n + 1 );
  for ( size_t k = 0; k <= n; ++k ) {

    out[k] = '\'' == t_singleQuoted[k] ? '"' : t_singleQuoted[k];
  }
  return out;
}

static void control( void ) {

  linkEnvOpen( USB );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'hello','control':true}" ) );
}

static void ok( const char * t_req ) { cJSON_Delete( linkEnvOk( USB, t_req ) ); }

// cmd with an uploaded document ("{'cmd':'cfg.write','x':%u…}").
static cJSON * withDoc( const char * t_fmt, const char * t_doc ) {

  char *   text = quoted( t_doc );
  unsigned x    = linkEnvUpload( USB, text, strlen( text ) );
  free( text );
  char req[160];
  snprintf( req, sizeof req, t_fmt, x );
  return linkEnvOk( USB, req );
}

// The running document as text (free).
static char * runningDoc( void ) {

  cJSON * r   = linkEnvOk( USB, "{'cmd':'graph.get'}" );
  char *  doc = linkEnvDownload( USB, r );
  cJSON_Delete( r );
  return doc;
}

// The stored document of t_id as text (free).
static char * storedDoc( const char * t_id ) {

  char req[64];
  snprintf( req, sizeof req, "{'cmd':'cfg.read','id':'%s'}", t_id );
  cJSON * r   = linkEnvOk( USB, req );
  char *  doc = linkEnvDownload( USB, r );
  cJSON_Delete( r );
  return doc;
}

// values.get → the "values" object printed compactly (cJSON_free).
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

static char * hardware( void ) {

  cJSON * r    = linkEnvOk( USB, "{'cmd':'hw.get'}" );
  char *  text = cJSON_PrintUnformatted( cJSON_GetObjectItem( r, "params" ) );
  cJSON_Delete( r );
  return text;
}

static void expectHardware( const char * t_json ) {

  char * want = quoted( t_json );
  char * got  = hardware();
  TEST_ASSERT_EQUAL_STRING( want, got );
  free( want );
  cJSON_free( got );
}

// ---------------------------------------------------------------- set values

static void test_set_value_runs_at_once_and_survives_a_reset( void ) {

  control();
  expectValues( "{}" );
  cJSON * r = linkEnvOk( USB, "{'cmd':'values.set','values':{'speed.levels':[40,70,100]}}" );
  TEST_ASSERT_NOT_NULL( cJSON_GetObjectItem( cJSON_GetObjectItem( r, "values" ), "speed.levels" ) );
  cJSON_Delete( r );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "40" );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "\"k\":\"cfg.changed\",\"what\":\"values\",\"id\":\"default\"" ) );
  char * doc = runningDoc();
  TEST_ASSERT_NOT_NULL( strstr( doc, "\"levels\":[30,60,100]" ) );  // the document keeps its value
  free( doc );
  r = linkEnvOk( USB, "{'cmd':'hello'}" );
  TEST_ASSERT_FALSE( cJSON_IsTrue( cJSON_GetObjectItem( r, "preview" ) ) );
  cJSON_Delete( r );
  harnessRun( 1000 );  // the file is written about 1 s after the last change
  simDeviceReboot();
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "40" );
  control();
  expectValues( "{'speed.levels':[40,70,100]}" );
}

static void test_refuses_what_is_no_setting( void ) {

  control();
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'values.set','values':{'nope.value':1}}" ) );
  TEST_ASSERT_NOT_NULL( strstr( linkEnvLastMsg(), "No module \"nope\"" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'values.set','values':{'motor.ramp_down_s':1}}" ) );
  TEST_ASSERT_NOT_NULL( strstr( linkEnvLastMsg(), "not one of the configuration's settings" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'values.set','values':{'leds.count':20}}" ) );
  TEST_ASSERT_NOT_NULL( strstr( linkEnvLastMsg(), "hw.set" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'values.set','values':{'motor.max_speed':150}}" ) );
  TEST_ASSERT_NOT_NULL( strstr( linkEnvLastMsg(), "motor.max_speed" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'values.set','values':{'speed':1}}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'values.set','values':[]}" ) );
  // One bad entry and nothing changes.
  TEST_ASSERT_EQUAL_STRING( "bad_args",
                            linkEnvErr( USB, "{'cmd':'values.set','values':{'speed.levels':[50,80,100],'motor.max_speed':-1}}" ) );
  expectValues( "{}" );
  GRAPH_EXPECT( "speed.value", "30" );
}

static void test_reset_puts_the_document_value_back( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100],'motor.max_speed':80}}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "40" );
  ok( "{'cmd':'values.reset','keys':['speed.levels','nothing.here']}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "30" );
  expectValues( "{'motor.max_speed':80}" );
  ok( "{'cmd':'values.reset'}" );
  expectValues( "{}" );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'values.reset','keys':'speed.levels'}" ) );
}

static void test_editor_changes_the_default_under_a_set_value( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100]}}" );
  ok( "{'cmd':'graph.param','node':'speed','param':'levels','value':[20,50,100]}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "40" );  // the set value keeps running
  char * doc = runningDoc();
  TEST_ASSERT_NOT_NULL( strstr( doc, "\"levels\":[20,50,100]" ) );
  free( doc );
  cJSON * r = linkEnvOk( USB, "{'cmd':'cfg.save'}" );
  TEST_ASSERT_NULL( cJSON_GetObjectItem( r, "dropped" ) );
  cJSON_Delete( r );
  expectValues( "{'speed.levels':[40,70,100]}" );
  ok( "{'cmd':'values.reset'}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "20" );  // the new default
}

static void test_use_as_default_clears_the_set_value( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100]}}" );
  ok( "{'cmd':'graph.param','node':'speed','param':'levels','value':[40,70,100]}" );
  cJSON * r = linkEnvOk( USB, "{'cmd':'cfg.save'}" );
  TEST_ASSERT_NULL( cJSON_GetObjectItem( r, "dropped" ) );  // nothing lost: the value is the default now
  cJSON_Delete( r );
  expectValues( "{}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "40" );
}

static void test_apply_drops_values_that_no_longer_fit( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100],'motor.max_speed':80}}" );
  // A preview without the speed module: its set value stays on the device until Apply.
  cJSON_Delete( withDoc( "{'cmd':'graph.load','x':%u}",
                         "{'caznic':1,'id':'default','name':'Default','nodes':[{'id':'motor','type':'motor'}],'links':[],"
                         "'settings':[{'node':'motor','param':'max_speed'}]}" ) );
  expectValues( "{'speed.levels':[40,70,100],'motor.max_speed':80}" );
  cJSON * r       = linkEnvOk( USB, "{'cmd':'cfg.save'}" );
  cJSON * dropped = cJSON_GetObjectItem( r, "dropped" );
  TEST_ASSERT_EQUAL( 1, cJSON_GetArraySize( dropped ) );
  TEST_ASSERT_EQUAL_STRING( "speed.levels", cJSON_GetArrayItem( dropped, 0 )->valuestring );
  cJSON_Delete( r );
  expectValues( "{'motor.max_speed':80}" );
}

// The app's Apply stores its own document with cfg.write: the same rules as cfg.save.
static void test_apply_through_cfg_write_keeps_what_fits( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100],'motor.max_speed':80}}" );
  cJSON * r = withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}",
                       "{'caznic':1,'id':'default','name':'Default','nodes':[{'id':'motor','type':'motor',"
                       "'params':{'max_speed':80}}],'links':[],'settings':[{'node':'motor','param':'max_speed'}]}" );
  cJSON * dropped = cJSON_GetObjectItem( r, "dropped" );
  TEST_ASSERT_EQUAL( 1, cJSON_GetArraySize( dropped ) );
  TEST_ASSERT_EQUAL_STRING( "speed.levels", cJSON_GetArrayItem( dropped, 0 )->valuestring );
  cJSON_Delete( r );
  expectValues( "{}" );  // max_speed 80 is the stored value now
  ok( "{'cmd':'values.set','values':{'motor.max_speed':70}}" );
  // Saved as a new configuration and started: it starts with the set values that ran.
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}",
                         "{'caznic':1,'id':'fast','name':'Fast','nodes':[{'id':'motor','type':'motor'}],'links':[],"
                         "'settings':[{'node':'motor','param':'max_speed'}]}" ) );
  expectValues( "{'motor.max_speed':70}" );
  ok( "{'cmd':'values.set','values':{'motor.max_speed':60}}" );
  // Replaced without starting: its own values stay, and the running ones are not touched.
  ok( "{'cmd':'cfg.activate','id':'default'}" );
  expectValues( "{'motor.max_speed':70}" );
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u}",
                         "{'caznic':1,'id':'fast','name':'Fast','nodes':[{'id':'motor','type':'motor'}],'links':[]}" ) );
  expectValues( "{'motor.max_speed':70}" );
  ok( "{'cmd':'cfg.activate','id':'fast'}" );
  expectValues( "{}" );  // its setting is gone, and so is its set value
}

static void test_set_values_belong_to_their_configuration( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100]}}" );
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}", kPinned ) );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "84" );
  expectValues( "{}" );
  ok( "{'cmd':'values.set','values':{'k.value':7}}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "14" );
  ok( "{'cmd':'cfg.activate','id':'default'}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "40" );
  ok( "{'cmd':'cfg.rename','id':'small','name':'Tiny','new_id':'tiny'}" );
  ok( "{'cmd':'cfg.activate','id':'tiny'}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "14" );  // renamed with its set values
  ok( "{'cmd':'cfg.save','id':'copy','name':'Copy'}" );  // save as: the copy starts with them
  expectValues( "{'k.value':7}" );
  ok( "{'cmd':'cfg.activate','id':'default'}" );
  ok( "{'cmd':'cfg.delete','id':'tiny'}" );
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}", kPinned ) );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "84" );  // the deleted configuration's values went with it
  ok( "{'cmd':'cfg.activate','id':'copy'}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "14" );
}

// The device menu changes a pinned setting the same way: kept as a set value, the document untouched.
static void test_the_device_menu_keeps_what_it_changes( void ) {

  static const char kWithDisplay[] =
    "{'caznic':1,'id':'small','name':'Small','nodes':["
    "{'id':'k','type':'const_num','params':{'value':42}},"
    "{'id':'m','type':'math','params':{'op':'multiply','b':2}},{'id':'d','type':'drv:ssd1306_128x64'}],"
    "'links':[['k.out','m.a']],'settings':[{'node':'k','param':'value'}]}";
  harnessReplay( "ssd1306_128x64", 0, -1, 0x3D );  // the menu opens only on a display that works
  control();
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}", kWithDisplay ) );
  harnessRun( 20 );
  harnessButton( BTN_PLUS, true );
  harnessButton( BTN_MINUS, true );
  harnessRun( 2100 );
  harnessButton( BTN_PLUS, false );
  harnessButton( BTN_MINUS, false );
  harnessRun( 50 );
  static const hal_button_t kKeys[] = { BTN_TRIG, BTN_PLUS, BTN_PLUS, BTN_TRIG };  // edit, +2, confirm
  for ( size_t k = 0; k < sizeof kKeys / sizeof kKeys[0]; ++k ) {

    harnessButton( kKeys[k], true );
    harnessRun( 50 );
    harnessButton( kKeys[k], false );
    harnessRun( 50 );
  }
  GRAPH_EXPECT( "m.out", "88" );
  expectValues( "{'k.value':44}" );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "\"k\":\"cfg.changed\",\"what\":\"values\",\"id\":\"small\"" ) );
  char * doc = storedDoc( "small" );
  TEST_ASSERT_NOT_NULL( strstr( doc, "\"value\":42" ) );
  free( doc );
}

static void test_a_preview_runs_with_the_set_values( void ) {

  control();
  ok( "{'cmd':'values.set','values':{'speed.levels':[40,70,100]}}" );
  cJSON_Delete( withDoc( "{'cmd':'graph.load','x':%u}",
                         "{'caznic':1,'id':'default','name':'Default','nodes':[{'id':'speed','type':'levels'}],'links':[],"
                         "'settings':[{'node':'speed','param':'levels'}]}" ) );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "40" );
  ok( "{'cmd':'cfg.revert'}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "40" );
}

static void test_without_control_nothing_changes( void ) {

  linkEnvOpen( USB );
  ok( "{'cmd':'hello'}" );
  ok( "{'cmd':'values.get'}" );
  ok( "{'cmd':'hw.get'}" );
  linkEnvOpen( LINK_BLE );
  cJSON_Delete( linkEnvOk( LINK_BLE, "{'cmd':'hello','control':true}" ) );
  TEST_ASSERT_EQUAL_STRING( "busy", linkEnvErr( USB, "{'cmd':'values.set','values':{'motor.max_speed':80}}" ) );
  TEST_ASSERT_EQUAL_STRING( "busy", linkEnvErr( USB, "{'cmd':'hw.set','params':{'led_strip.count':20}}" ) );
}

// ---------------------------------------------------------------- hardware profile

static void test_hardware_profile_applies_and_survives_a_reset( void ) {

  control();
  expectHardware( "{}" );
  harnessRun( 30 );
  TEST_ASSERT_EQUAL_size_t( 10, halHostBoard()->ledCount );
  cJSON * r = linkEnvOk( USB, "{'cmd':'hw.set','params':{'led_strip.count':20,'motor.freq_hz':2000}}" );
  TEST_ASSERT_TRUE( cJSON_GetNumberValue( cJSON_GetObjectItem( r, "g" ) ) > 0 );
  cJSON_Delete( r );
  harnessRun( 30 );
  TEST_ASSERT_EQUAL_size_t( 20, halHostBoard()->ledCount );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "\"what\":\"hardware\"" ) );
  char * doc = runningDoc();
  TEST_ASSERT_NULL( strstr( doc, "\"count\"" ) );  // a fact of the vacuum, not of the configuration
  free( doc );
  simDeviceReboot();
  harnessRun( 30 );
  TEST_ASSERT_EQUAL_size_t( 20, halHostBoard()->ledCount );
  control();
  expectHardware( "{'led_strip.count':20,'motor.freq_hz':2000}" );
  ok( "{'cmd':'hw.set','params':{'motor.freq_hz':null}}" );
  expectHardware( "{'led_strip.count':20}" );
}

static void test_hardware_profile_refuses_what_does_not_fit( void ) {

  control();
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'hw.set','params':{'motor.max_speed':80}}" ) );
  TEST_ASSERT_NOT_NULL( strstr( linkEnvLastMsg(), "no hardware parameter" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'hw.set','params':{'led_strip.count':0}}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'hw.set','params':{'nope.count':3}}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'hw.set','params':{}}" ) );
  // Valid for the parameter, but the running configuration cannot use it: nothing changes.
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}",
                         "{'caznic':1,'id':'strip','name':'Strip','nodes':[{'id':'s','type':'led_strip','params':{'first':240}}],"
                         "'links':[]}" ) );
  TEST_ASSERT_EQUAL_STRING( "invalid_graph", linkEnvErr( USB, "{'cmd':'hw.set','params':{'led_strip.count':20}}" ) );
  expectHardware( "{}" );
}

static void test_stored_configurations_hand_their_facts_to_the_profile( void ) {

  control();
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u}",
                         "{'caznic':1,'id':'a','name':'A','nodes':[{'id':'motor','type':'motor','params':{'protocol':'servo',"
                         "'max_speed':90}},{'id':'leds','type':'led_strip','params':{'count':12}}],'links':[]}" ) );
  expectHardware( "{'motor.protocol':'servo','led_strip.count':12}" );
  char * doc = storedDoc( "a" );
  TEST_ASSERT_NULL( strstr( doc, "protocol" ) );
  TEST_ASSERT_NULL( strstr( doc, "\"count\"" ) );
  TEST_ASSERT_NOT_NULL( strstr( doc, "\"max_speed\":90" ) );  // a use setting stays
  free( doc );
  // Equal to the profile: dropped. Different: an override of this configuration, kept.
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u}",
                         "{'caznic':1,'id':'b','name':'B','nodes':[{'id':'motor','type':'motor','params':{'protocol':'pwm'}},"
                         "{'id':'leds','type':'led_strip','params':{'count':12}}],'links':[]}" ) );
  doc = storedDoc( "b" );
  TEST_ASSERT_NOT_NULL( strstr( doc, "\"protocol\":\"pwm\"" ) );
  TEST_ASSERT_NULL( strstr( doc, "\"count\"" ) );
  free( doc );
  expectHardware( "{'motor.protocol':'servo','led_strip.count':12}" );
  ok( "{'cmd':'cfg.activate','id':'a'}" );
  harnessRun( 30 );
  TEST_ASSERT_EQUAL_size_t( 12, halHostBoard()->ledCount );
}

// ---------------------------------------------------------------- kept values (Remember, Timer)

// PLUS and MINUS step the stage; Remember keeps it and sets it again after switching on.
static const char kKeep[] =
  "{'caznic':1,'id':'keep','name':'Keep','nodes':["
  "{'id':'up','type':'button','params':{'button':'plus'}},{'id':'dn','type':'button','params':{'button':'minus'}},"
  "{'id':'lv','type':'levels'},{'id':'r','type':'remember'}],"
  "'links':[['up.pressed','lv.up'],['dn.pressed','lv.down'],['lv.index','r.in'],['r.out','lv.set']]}";

static void press( hal_button_t t_btn ) {

  harnessButton( t_btn, true );
  harnessRun( 50 );
  harnessButton( t_btn, false );
  harnessRun( 50 );
}

static void test_kept_values_survive_power_off_once_stored( void ) {

  control();
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}", kKeep ) );
  harnessRun( 20 );
  press( BTN_PLUS );
  GRAPH_EXPECT( "lv.index", "1" );
  simDeviceReboot();  // a power cut within 10 s of the change: not stored yet
  harnessRun( 20 );
  GRAPH_EXPECT( "lv.index", "0" );
  harnessRun( 20000 );  // a stable run clears the boot-loop counter
  press( BTN_PLUS );
  press( BTN_PLUS );
  harnessRun( 10000 );  // stored within 10 s
  simDeviceReboot();
  harnessRun( 20 );
  GRAPH_EXPECT( "lv.index", "2" );
  GRAPH_EXPECT( "lv.value", "100" );
}

static void test_reboot_and_sleep_store_kept_values_at_once( void ) {

  control();
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}", kKeep ) );
  harnessRun( 20 );
  press( BTN_PLUS );
  ok( "{'cmd':'sys.reboot'}" );
  harnessRun( 600 );
  TEST_ASSERT_EQUAL( 1, halHostBoard()->resetRequests );
  GRAPH_EXPECT( "lv.index", "1" );
  harnessRun( 20000 );  // a stable run clears the boot-loop counter
  press( BTN_PLUS );
  control();
  ok( "{'cmd':'sys.sleep'}" );
  harnessRun( 600 );
  TEST_ASSERT_TRUE( simDeviceAsleep() );
  press( BTN_TRIG );  // wakes: a fresh boot
  harnessRun( 100 );
  TEST_ASSERT_FALSE( simDeviceAsleep() );
  GRAPH_EXPECT( "lv.index", "2" );
}

static void test_kept_values_follow_their_configuration( void ) {

  control();
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}", kKeep ) );
  harnessRun( 20 );
  press( BTN_PLUS );
  ok( "{'cmd':'cfg.activate','id':'default'}" );
  harnessRun( 20 );
  ok( "{'cmd':'cfg.rename','id':'keep','name':'Kept','new_id':'kept'}" );
  ok( "{'cmd':'cfg.activate','id':'kept'}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "lv.index", "1" );  // renamed with its kept value
  ok( "{'cmd':'cfg.activate','id':'default'}" );
  ok( "{'cmd':'cfg.delete','id':'kept'}" );
  cJSON_Delete( withDoc( "{'cmd':'cfg.write','x':%u,'activate':true}", kKeep ) );
  harnessRun( 20 );
  GRAPH_EXPECT( "lv.index", "0" );  // the deleted configuration's value went with it
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_set_value_runs_at_once_and_survives_a_reset );
  RUN_TEST( test_refuses_what_is_no_setting );
  RUN_TEST( test_reset_puts_the_document_value_back );
  RUN_TEST( test_editor_changes_the_default_under_a_set_value );
  RUN_TEST( test_use_as_default_clears_the_set_value );
  RUN_TEST( test_apply_drops_values_that_no_longer_fit );
  RUN_TEST( test_apply_through_cfg_write_keeps_what_fits );
  RUN_TEST( test_set_values_belong_to_their_configuration );
  RUN_TEST( test_the_device_menu_keeps_what_it_changes );
  RUN_TEST( test_a_preview_runs_with_the_set_values );
  RUN_TEST( test_without_control_nothing_changes );
  RUN_TEST( test_hardware_profile_applies_and_survives_a_reset );
  RUN_TEST( test_hardware_profile_refuses_what_does_not_fit );
  RUN_TEST( test_stored_configurations_hand_their_facts_to_the_profile );
  RUN_TEST( test_kept_values_survive_power_off_once_stored );
  RUN_TEST( test_reboot_and_sleep_store_kept_values_at_once );
  RUN_TEST( test_kept_values_follow_their_configuration );
  return UNITY_END();
}
