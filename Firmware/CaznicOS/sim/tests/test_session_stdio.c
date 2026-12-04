// test_session_stdio.c – A scripted session over stdio: `caznic-tool run --fast` (built next to this test) reads
// sim/tests/sessions/basic.jsonl on stdin; the protocol lines it prints on stdout are checked.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "hal_host.h"
#include "test_env.h"
#include "unity.h"

static char   m_out[256 * 1024];
static size_t m_len;
static char   m_fs[64];

void setUp( void ) {

  char cmd[1024];
  snprintf( m_fs, sizeof m_fs, "fs-session-%ld", (long)getpid() );
  snprintf( cmd, sizeof cmd, "./caznic-tool run --fast --fs %s < %s/sim/tests/sessions/basic.jsonl 2>/dev/null", m_fs,
            CAZNIC_ROOT );
  FILE * p = popen( cmd, "r" );
  TEST_ASSERT_NOT_NULL( p );
  m_len         = fread( m_out, 1, sizeof m_out - 1, p );
  m_out[m_len]  = 0;
  int status    = pclose( p );
  TEST_ASSERT_EQUAL_INT_MESSAGE( 0, status, "caznic-tool run failed" );
}

void tearDown( void ) {

  halHostSetFsRoot( m_fs );
  halHostDropFs();
}

static void expectLine( const char * t_text ) {

  char msg[200];
  snprintf( msg, sizeof msg, "no line contains %.150s", t_text );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( m_out, t_text ), msg );
}

static void test_basic_session( void ) {

  expectLine( "{\"req\":1,\"ok\":true,\"r\":{\"proto\":1," );
  expectLine( "{\"req\":2,\"ok\":true,\"r\":{\"ms\":" );
  expectLine( "{\"req\":3,\"ok\":true,\"r\":{\"x\":1,\"chunk\":1024}}" );
  expectLine( "{\"req\":4,\"ok\":true,\"r\":{\"o\":188}}" );
  expectLine( "{\"req\":5,\"ok\":true,\"r\":{\"g\":" );
  const char * write = strstr( m_out, "{\"req\":5," );
  const char * once  = strstr( write, "\"no_motor\"" );
  TEST_ASSERT_NOT_NULL( once );
  const char * again = strstr( once + 1, "\"no_motor\"" );
  TEST_ASSERT_TRUE_MESSAGE( !again || again > strchr( write, '\n' ), "cfg.write activate reports a warning twice" );
  expectLine( "{\"req\":7,\"ok\":true,\"r\":{\"active\":\"script\"" );
  expectLine( "{\"req\":8,\"ok\":true,\"r\":{\"g\":2,\"map\":[\"m.out\"]}}" );
  expectLine( "{\"req\":9,\"ok\":false,\"err\":{\"code\":\"unknown_cmd\"" );
  expectLine( "{\"req\":10,\"ok\":true,\"r\":{\"g\":2,\"nodes\":[{\"id\":\"k\"" );
  expectLine( "{\"t\":\"val\",\"g\":2,\"ms\":" );
  expectLine( ",\"v\":[42]}" );
  expectLine( "{\"t\":\"sys\"," );
  TEST_ASSERT_NULL( strstr( m_out, "ignored" ) );
  for ( const char * line = m_out; *line; ) {

    const char * end = strchr( line, '\n' );
    TEST_ASSERT_NOT_NULL_MESSAGE( end, "every line ends with a newline" );
    TEST_ASSERT_EQUAL_CHAR( '{', line[0] );
    TEST_ASSERT_TRUE( end - line < 2048 );
    line = end + 1;
  }
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_basic_session );
  return UNITY_END();
}
