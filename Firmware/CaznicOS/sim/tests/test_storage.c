// test_storage.c – Device files and the boot sequence (PLAN §3.6, §3.7): settings with validation and persistence,
// atomic documents, the active id, boot fallbacks with their boot note, safe mode from the boot counter and from
// PLUS+MINUS, the counter reset after 20 s, and what safe mode leaves out.
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_registry.h"
#include "graph/runtime.h"
#include "link/configs.h"
#include "link/device.h"
#include "services/safety.h"
#include "services/storage.h"
#include "sim_harness.h"
#include "test_env.h"
#include "unity.h"

static const char kSmall[] = "{\"caznic\":1,\"id\":\"small\",\"name\":\"Small\",\"nodes\":["
                             "{\"id\":\"k\",\"type\":\"const_num\",\"params\":{\"value\":7}}],\"links\":[]}";

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

// A reset after the given uptime (quick resets count towards safe mode).
static void rebootAfter( uint32_t t_ms ) {

  harnessRun( t_ms );
  simDeviceReboot();
  harnessRun( 20 );
}

static void writeFile( const char * t_path, const char * t_text ) { TEST_ASSERT_EQUAL( ERR_OK, halFsWrite( t_path, t_text, strlen( t_text ) ) ); }

// ---------------------------------------------------------------- settings

static void test_settings_defaults_and_patch( void ) {

  settings_t s;
  char       msg[96];
  storageSettingsDefaults( &s );
  TEST_ASSERT_EQUAL_STRING( "Caznic-CA21", s.name );
  TEST_ASSERT_EQUAL_FLOAT( 20.0f, s.currentA );
  TEST_ASSERT_EQUAL_FLOAT( 30.0f, s.peakA );
  TEST_ASSERT_EQUAL( 500, s.peakMs );
  TEST_ASSERT_EQUAL( BLE_MODE_ALWAYS, s.bleMode );
  const char * const bad[] = { "{\"name\":\"\"}", "{\"name\":\"a name that is far too long\"}", "{\"name\":\"tab\\tname\"}",
                               "{\"protect\":{\"current_a\":0.5}}", "{\"protect\":{\"cells\":8}}", "{\"protect\":{\"cells\":\"two\"}}",
                               "{\"protect\":{\"peak_a\":36}}", "{\"protect\":{\"peak_ms\":2500}}",
                               "{\"protect\":{\"peak_a\":15}}",  // below the current limit of 20 A
                               "{\"protect\":{\"cell_min_v\":4}}", "{\"protect\":{\"ntc_max_c\":130}}",
                               "{\"power\":{\"sleep_after_min\":300}}", "{\"ble\":{\"mode\":\"maybe\"}}", "{\"protect\":5}",
                               "{\"ble\":{\"mode\":1}}", "{\"power\":[1]}", "[1]" };
  for ( size_t k = 0; k < sizeof bad / sizeof bad[0]; ++k ) {

    cJSON * p = jsonParse( bad[k], strlen( bad[k] ) );
    msg[0]    = 0;
    TEST_ASSERT_EQUAL_MESSAGE( ERR_BAD_ARGS, storageSettingsPatch( &s, p, msg, sizeof msg ), bad[k] );
    TEST_ASSERT_TRUE_MESSAGE( msg[0], bad[k] );
    cJSON_Delete( p );
  }
  TEST_ASSERT_EQUAL_STRING( "Caznic-CA21", s.name );  // nothing changed
  const char * good = "{\"name\":\"Shop vac\",\"protect\":{\"cells\":\"auto\",\"current_a\":15},\"ble\":{\"mode\":\"off\"}}";
  cJSON *      p    = jsonParse( good, strlen( good ) );
  TEST_ASSERT_EQUAL( ERR_OK, storageSettingsPatch( &s, p, msg, sizeof msg ) );
  cJSON_Delete( p );
  TEST_ASSERT_EQUAL_STRING( "Shop vac", s.name );
  TEST_ASSERT_EQUAL( 0, s.cells );
  TEST_ASSERT_EQUAL( BLE_MODE_OFF, s.bleMode );
}

static void test_settings_persist_and_apply( void ) {

  char         msg[96];
  const char * patch = "{\"protect\":{\"current_a\":10,\"peak_a\":25,\"peak_ms\":800,\"cells\":6}}";
  cJSON *      p     = jsonParse( patch, strlen( patch ) );
  TEST_ASSERT_EQUAL( ERR_OK, deviceUpdateSettings( p, msg, sizeof msg ) );
  cJSON_Delete( p );
  safety_limits_t l;
  safetyGetLimits( &l );
  TEST_ASSERT_EQUAL_FLOAT( 10.0f, l.currentA );
  rebootAfter( 21000 );
  safetyGetLimits( &l );
  TEST_ASSERT_EQUAL_FLOAT( 10.0f, l.currentA );
  TEST_ASSERT_EQUAL_FLOAT( 25.0f, l.peakA );
  TEST_ASSERT_EQUAL( 800, l.peakMs );
  TEST_ASSERT_EQUAL( 6, l.cells );
  writeFile( "/sys/settings.json", "{\"protect\":{\"current_a\":99}}" );  // damaged: factory settings
  rebootAfter( 21000 );
  TEST_ASSERT_EQUAL_FLOAT( 20.0f, deviceSettings()->currentA );
}

// ---------------------------------------------------------------- documents

static void collect( void * t_ctx, const char * t_id, size_t t_size ) {

  char * out = t_ctx;
  (void)t_size;
  strcat( out, t_id );
  strcat( out, " " );
}

static void test_documents( void ) {

  char * text;
  size_t len;
  char   ids[128] = "";
  TEST_ASSERT_EQUAL( ERR_OK, storageWrite( kStorageCfgDir, "one", "{}", 2 ) );
  TEST_ASSERT_EQUAL( ERR_OK, storageWrite( kStorageCfgDir, "one", "{\"a\":1}", 7 ) );  // replaced atomically
  TEST_ASSERT_EQUAL( ERR_OK, storageRead( kStorageCfgDir, "one", 100, &text, &len ) );
  TEST_ASSERT_EQUAL_STRING( "{\"a\":1}", text );
  memFree( text );
  TEST_ASSERT_EQUAL( ERR_TOO_LARGE, storageRead( kStorageCfgDir, "one", 3, &text, &len ) );
  TEST_ASSERT_NULL( text );
  TEST_ASSERT_EQUAL( ERR_NOT_FOUND, storageRead( kStorageCfgDir, "two", 100, &text, &len ) );
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, storageWrite( kStorageCfgDir, "../x", "{}", 2 ) );
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, storageWrite( kStorageCfgDir, "", "{}", 2 ) );
  writeFile( "/cfg/notes.txt", "not listed" );
  storageList( kStorageCfgDir, collect, ids );
  TEST_ASSERT_EQUAL_STRING( "one ", ids );
  TEST_ASSERT_EQUAL( ERR_OK, storageRemove( kStorageCfgDir, "one" ) );
  TEST_ASSERT_EQUAL( ERR_NOT_FOUND, storageRemove( kStorageCfgDir, "one" ) );
  char id[40];
  TEST_ASSERT_EQUAL( ERR_OK, storageActiveGet( id, sizeof id ) );
  TEST_ASSERT_EQUAL_STRING( "default", id );  // stored by the first boot
  TEST_ASSERT_EQUAL( ERR_OK, halFsRemove( "/cfg/active" ) );
  TEST_ASSERT_EQUAL( ERR_NOT_FOUND, storageActiveGet( id, sizeof id ) );
  TEST_ASSERT_EQUAL( ERR_OK, storageActiveSet( "small" ) );
  TEST_ASSERT_EQUAL( ERR_OK, storageActiveGet( id, sizeof id ) );
  TEST_ASSERT_EQUAL_STRING( "small", id );
}

// ---------------------------------------------------------------- boot

static void test_boot_runs_stored_active( void ) {

  writeFile( "/cfg/small.json", kSmall );
  writeFile( "/cfg/active", "small\n" );
  rebootAfter( 21000 );
  GRAPH_EXPECT( "k.out", "7" );
  TEST_ASSERT_EQUAL_STRING( "small", configsActive() );
  TEST_ASSERT_EQUAL_STRING( "", deviceBootNote() );
}

static void test_boot_falls_back_to_default( void ) {

  writeFile( "/cfg/small.json", "{\"caznic\":1,\"id\":\"small\",\"nodes\":[{\"id\":\"k\",\"type\":\"nope\"}]}" );
  writeFile( "/cfg/active", "small" );
  rebootAfter( 21000 );
  GRAPH_EXPECT( "speed.value", "30" );
  TEST_ASSERT_EQUAL_STRING( "default", configsActive() );
  TEST_ASSERT_NOT_NULL( strstr( deviceBootNote(), "\"small\" did not start" ) );
  writeFile( "/cfg/active", "gone" );  // the active file names a configuration that does not exist
  rebootAfter( 21000 );
  TEST_ASSERT_NOT_NULL( strstr( deviceBootNote(), "\"gone\" did not start" ) );
  writeFile( "/cfg/active", "Not An Id" );  // garbage: the default, without a note
  rebootAfter( 21000 );
  GRAPH_EXPECT( "speed.value", "30" );
}

static void test_stored_default_overrides_builtin( void ) {

  writeFile( "/cfg/default.json", "{\"caznic\":1,\"id\":\"default\",\"name\":\"Mine\",\"nodes\":["
                                  "{\"id\":\"k\",\"type\":\"const_num\",\"params\":{\"value\":3}}],\"links\":[]}" );
  rebootAfter( 21000 );
  GRAPH_EXPECT( "k.out", "3" );
}

static void test_boot_counter_and_safe_mode( void ) {

  TEST_ASSERT_EQUAL( 1, halHostBoard()->bootCounter );
  writeFile( "/cfg/small.json", kSmall );
  writeFile( "/cfg/active", "small" );
  rebootAfter( 1000 );
  TEST_ASSERT_EQUAL( 2, halHostBoard()->bootCounter );
  TEST_ASSERT_FALSE( deviceSafeMode() );
  rebootAfter( 1000 );  // third quick boot
  TEST_ASSERT_TRUE( deviceSafeMode() );
  TEST_ASSERT_NOT_NULL( strstr( deviceBootNote(), "restarted repeatedly" ) );
  TEST_ASSERT_EQUAL_STRING( "", configsActive() );
  TEST_ASSERT_EQUAL( 0, runtimeGraph()->count );  // nothing stored runs
  harnessRun( 20000 );
  TEST_ASSERT_EQUAL( 0, halHostBoard()->bootCounter );  // 20 s of uptime: the boot counts as good
  rebootAfter( 10 );
  TEST_ASSERT_FALSE( deviceSafeMode() );
  GRAPH_EXPECT( "k.out", "7" );
}

static void test_safe_mode_from_buttons( void ) {

  halHostBoard()->bootCounter = 0;
  halHostBoard()->buttons[BTN_PLUS]  = true;
  halHostBoard()->buttons[BTN_MINUS] = true;
  simDeviceReboot();
  TEST_ASSERT_TRUE( deviceSafeMode() );
  TEST_ASSERT_NOT_NULL( strstr( deviceBootNote(), "PLUS and MINUS" ) );
}

static void test_safe_mode_skips_installed_drivers( void ) {

  size_t len;
  char   bundled[16];
  char * text = testDriverAs( "drivers/sht40.json", "90.0.9", bundled, &len );
  TEST_ASSERT_EQUAL( ERR_OK, halFsWrite( "/drv/sht40.json", text, len ) );
  memFree( text );
  rebootAfter( 21000 );
  TEST_ASSERT_EQUAL_STRING( "90.0.9", drvRegistryFind( "sht40" )->version );
  halHostBoard()->bootCounter = 5;
  simDeviceReboot();
  TEST_ASSERT_TRUE( deviceSafeMode() );
  TEST_ASSERT_EQUAL_STRING( bundled, drvRegistryFind( "sht40" )->version );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_settings_defaults_and_patch );
  RUN_TEST( test_settings_persist_and_apply );
  RUN_TEST( test_documents );
  RUN_TEST( test_boot_runs_stored_active );
  RUN_TEST( test_boot_falls_back_to_default );
  RUN_TEST( test_stored_default_overrides_builtin );
  RUN_TEST( test_boot_counter_and_safe_mode );
  RUN_TEST( test_safe_mode_from_buttons );
  RUN_TEST( test_safe_mode_skips_installed_drivers );
  return UNITY_END();
}
