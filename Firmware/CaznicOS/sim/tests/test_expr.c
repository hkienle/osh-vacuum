// test_expr.c – Expression language (PLAN §5.5): parser, precedence, every function, error positions, NaN rules,
// short-circuit evaluation and the parser's limits (length, nesting, stop at the first error).
// Symbols: numbers a=1.5 b=2 c=-3 x=0x1234 nanv=NaN; buffers d (6 bytes), e (empty).
#include <math.h>
#include <string.h>

#include "base/expr.h"
#include "test_env.h"

static double  m_nums[5] = { 1.5, 2, -3, 0x1234, NAN };
static uint8_t m_d[6]    = { 0x66, 0x66, 0x93, 0x72, 0xB0, 0xDC };
static uint8_t m_e[1]    = { 0 };

static bool resolve( void * t_ctx, const char * t_name, size_t t_len, expr_sym_t * t_sym ) {

  (void)t_ctx;
  static const char * const kNums[] = { "a", "b", "c", "x", "nanv" };
  for ( uint8_t k = 0; k < 5; ++k ) {

    if ( strlen( kNums[k] ) == t_len && 0 == strncmp( kNums[k], t_name, t_len ) ) {

      t_sym->kind  = EXPR_SYM_NUM;
      t_sym->index = k;
      return true;
    }
  }
  if ( 1 == t_len && ( 'd' == t_name[0] || 'e' == t_name[0] ) ) {

    t_sym->kind  = EXPR_SYM_BUF;
    t_sym->index = 'd' == t_name[0] ? 0 : 1;
    return true;
  }
  return false;
}

static err_t evalStatus( const char * t_src, double * t_out ) {

  uint8_t      code[kExprMaxCode];
  size_t       used = 0;
  expr_error_t err;
  err_t        e = exprCompile( t_src, strlen( t_src ), resolve, NULL, code, sizeof code, &used, &err );
  if ( ERR_OK != e ) {

    TEST_FAIL_MESSAGE( err.msg );
  }
  const uint8_t * bufs[2] = { m_d, m_e };
  uint16_t        lens[2] = { 6, 0 };
  expr_env_t      env     = { .nums = m_nums, .bufs = bufs, .bufLens = lens };
  return exprEval( code, used, &env, t_out );
}

static double eval( const char * t_src ) {

  double v = 0;
  TEST_ASSERT_EQUAL( ERR_OK, evalStatus( t_src, &v ) );
  return v;
}

static void expectError( const char * t_src, int t_col, const char * t_msgPart ) {

  uint8_t      code[kExprMaxCode];
  size_t       used = 0;
  expr_error_t err;
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, exprCompile( t_src, strlen( t_src ), resolve, NULL, code, sizeof code, &used, &err ) );
  TEST_ASSERT_EQUAL_MESSAGE( t_col, err.col, t_src );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( err.msg, t_msgPart ), err.msg );
}

void setUp( void ) { testEnvBase(); }

void tearDown( void ) {}

static void test_literals( void ) {

  TEST_ASSERT_NUM( 1.5, eval( "1.5" ), 0 );
  TEST_ASSERT_NUM( 0.001, eval( "1e-3" ), 1e-12 );
  TEST_ASSERT_NUM( 31, eval( "0x1F" ), 0 );
  TEST_ASSERT_NUM( 1, eval( "true" ), 0 );
  TEST_ASSERT_NUM( 0, eval( "false" ), 0 );
  TEST_ASSERT_TRUE( isnan( eval( "nan" ) ) );
  TEST_ASSERT_NUM( 0.5, eval( ".5" ), 0 );
}

static void test_precedence( void ) {

  TEST_ASSERT_NUM( 7, eval( "1 + 2 * 3" ), 0 );
  TEST_ASSERT_NUM( 9, eval( "(1 + 2) * 3" ), 0 );
  TEST_ASSERT_NUM( 1, eval( "10 - 4 - 5" ), 0 );            // left associative
  TEST_ASSERT_NUM( 16, eval( "1 << 2 + 2" ), 0 );           // + binds tighter than <<
  TEST_ASSERT_NUM( 1, eval( "1 < 2 == 1" ), 0 );            // < before ==
  TEST_ASSERT_NUM( 2, eval( "6 & 3 | 0" ), 0 );             // & before |
  TEST_ASSERT_NUM( 1, eval( "1 | 2 ^ 2 & 2" ), 0 );         // 1 | (2 ^ (2 & 2))
  TEST_ASSERT_NUM( 1, eval( "0 || 1 && 1" ), 0 );
  TEST_ASSERT_NUM( 5, eval( "1 ? 5 : 6" ), 0 );
  TEST_ASSERT_NUM( 7, eval( "0 ? 5 : 0 ? 6 : 7" ), 0 );     // right associative
  TEST_ASSERT_NUM( 6, eval( "0 ? 5 : 1 ? 6 : 7" ), 0 );
  TEST_ASSERT_NUM( 10, eval( "1 + 1 ? 10 : 20" ), 0 );      // ?: has the lowest precedence
  TEST_ASSERT_NUM( -4, eval( "-2 * 2" ), 0 );
  TEST_ASSERT_NUM( 0, eval( "!a" ), 0 );
  TEST_ASSERT_NUM( 4294967294.0, eval( "~1" ), 0 );
  TEST_ASSERT_NUM( 1, eval( "7 % 3" ), 0 );
}

static void test_symbols( void ) {

  TEST_ASSERT_NUM( 3.5, eval( "a + b" ), 0 );
  TEST_ASSERT_NUM( 0x34, eval( "x & 0xFF" ), 0 );
  TEST_ASSERT_NUM( 0x12, eval( "x >> 8" ), 0 );
  TEST_ASSERT_NUM( 4294967293.0, eval( "c | 0" ), 0 );  // bit operators work on uint32
}

static void test_decode( void ) {

  TEST_ASSERT_NUM( 0x66, eval( "u8(d, 0)" ), 0 );
  TEST_ASSERT_NUM( -109, eval( "s8(d, 2)" ), 0 );
  TEST_ASSERT_NUM( 0x6666, eval( "u16be(d,0)" ), 0 );
  TEST_ASSERT_NUM( 0x7293, eval( "u16le(d,2)" ), 0 );
  TEST_ASSERT_NUM( (double)(int16_t)0xB0DC, eval( "s16be(d,4)" ), 0 );
  TEST_ASSERT_NUM( (double)(int16_t)0xDCB0, eval( "s16le(d,4)" ), 0 );
  TEST_ASSERT_NUM( 0x666693, eval( "u24be(d,0)" ), 0 );
  TEST_ASSERT_NUM( 0x936666, eval( "u24le(d,0)" ), 0 );
  TEST_ASSERT_NUM( (double)( 0x72B0DC - 0 ), eval( "s24be(d,3)" ), 0 );
  TEST_ASSERT_NUM( (double)( (int32_t)0xFFDCB072 ), eval( "s24le(d,3)" ), 0 );
  TEST_ASSERT_NUM( 0x66669372u, eval( "u32be(d,0)" ), 0 );
  TEST_ASSERT_NUM( 0x72936666u, eval( "u32le(d,0)" ), 0 );
  TEST_ASSERT_NUM( (double)(int32_t)0x9372B0DC, eval( "s32be(d,2)" ), 0 );
  TEST_ASSERT_NUM( (double)(int32_t)0xDCB07293, eval( "s32le(d,2)" ), 0 );
  TEST_ASSERT_NUM( 6, eval( "len(d)" ), 0 );
  TEST_ASSERT_NUM( 0, eval( "len(e)" ), 0 );
  // Sensirion CRC-8 (poly 0x31, init 0xFF) of 0x66 0x66 is 0x93
  TEST_ASSERT_NUM( 0x93, eval( "crc8(d, 0, 2, 0x31, 0xFF)" ), 0 );
  // CRC-16: CCITT-FALSE (MSB first) and Modbus (reflected), checked against a reference implementation
  TEST_ASSERT_NUM( 0xF767, eval( "crc16(d, 0, 6, 0x1021, 0xFFFF)" ), 0 );
  TEST_ASSERT_NUM( 0xD3F8, eval( "crc16r(d, 0, 6, 0xA001, 0xFFFF)" ), 0 );
  TEST_ASSERT_NUM( 25.0, eval( "-45 + 175 * u16be(d,0) / 65535" ), 0.01 );
}

static void test_decode_range( void ) {

  double v;
  TEST_ASSERT_EQUAL( ERR_RANGE, evalStatus( "u16be(d, 5)", &v ) );
  TEST_ASSERT_EQUAL( ERR_RANGE, evalStatus( "u8(e, 0)", &v ) );
  TEST_ASSERT_EQUAL( ERR_RANGE, evalStatus( "u8(d, -1)", &v ) );
  TEST_ASSERT_EQUAL( ERR_RANGE, evalStatus( "crc8(d, 4, 3, 0x31, 0xFF)", &v ) );
  TEST_ASSERT_EQUAL( ERR_RANGE, evalStatus( "crc16r(d, 0, 7, 0xA001, 0xFFFF)", &v ) );
}

static void test_math( void ) {

  TEST_ASSERT_NUM( 0x5, eval( "bits(0xB4, 2, 3)" ), 0 );
  TEST_ASSERT_NUM( -1, eval( "sx(0xFFF, 12)" ), 0 );
  TEST_ASSERT_NUM( 0x7FF, eval( "sx(0x7FF, 12)" ), 0 );
  TEST_ASSERT_NUM( 1.5, eval( "min(a, b)" ), 0 );
  TEST_ASSERT_NUM( 2, eval( "max(a, b)" ), 0 );
  TEST_ASSERT_NUM( 0, eval( "clamp(-6, 0, 100)" ), 0 );
  TEST_ASSERT_NUM( 100, eval( "clamp(120, 0, 100)" ), 0 );
  TEST_ASSERT_NUM( 3, eval( "abs(c)" ), 0 );
  TEST_ASSERT_NUM( 1, eval( "floor(a)" ), 0 );
  TEST_ASSERT_NUM( 2, eval( "ceil(a)" ), 0 );
  TEST_ASSERT_NUM( 2, eval( "round(a)" ), 0 );
  TEST_ASSERT_NUM( -2, eval( "round(-1.5)" ), 0 );
  TEST_ASSERT_NUM( 3, eval( "sqrt(9)" ), 0 );
  TEST_ASSERT_NUM( 8, eval( "pow(2, 3)" ), 0 );
  TEST_ASSERT_NUM( M_E, eval( "exp(1)" ), 1e-12 );
  TEST_ASSERT_NUM( 1, eval( "ln(exp(1))" ), 1e-12 );
  TEST_ASSERT_NUM( 2, eval( "log10(100)" ), 1e-12 );
  TEST_ASSERT_NUM( 1, eval( "sin(rad(90))" ), 1e-12 );
  TEST_ASSERT_NUM( -1, eval( "cos(rad(180))" ), 1e-12 );
  TEST_ASSERT_NUM( 45, eval( "deg(atan2(1, 1))" ), 1e-9 );
  TEST_ASSERT_NUM( 1, eval( "isnan(nanv)" ), 0 );
  TEST_ASSERT_NUM( 0, eval( "isnan(a)" ), 0 );
  TEST_ASSERT_NUM( 0xFF, eval( "r(0xFF5A00)" ), 0 );
  TEST_ASSERT_NUM( 0x5A, eval( "g(0xFF5A00)" ), 0 );
  TEST_ASSERT_NUM( 0x00, eval( "b(0xFF5A00)" ), 0 );
  TEST_ASSERT_NUM( 0xFF5A00, eval( "rgb(255, 90, 0)" ), 0 );
  TEST_ASSERT_NUM( 0xFF0000, eval( "rgb(300, -5, nan)" ), 0 );
}

static void test_nan_rules( void ) {

  TEST_ASSERT_TRUE( isnan( eval( "1 / 0" ) ) );
  TEST_ASSERT_TRUE( isnan( eval( "1 % 0" ) ) );
  TEST_ASSERT_TRUE( isnan( eval( "sqrt(-1)" ) ) );
  TEST_ASSERT_TRUE( isnan( eval( "ln(0)" ) ) );  // -inf is not a number either
  TEST_ASSERT_TRUE( isnan( eval( "nanv + 1" ) ) );
  TEST_ASSERT_NUM( 0, eval( "nanv == nanv" ), 0 );
  TEST_ASSERT_NUM( 1, eval( "nanv != nanv" ), 0 );
  TEST_ASSERT_NUM( 2, eval( "nanv ? 1 : 2" ), 0 );  // NaN is false
  TEST_ASSERT_NUM( 1, eval( "!nanv" ), 0 );
  TEST_ASSERT_NUM( 0, eval( "nanv && 1" ), 0 );
  TEST_ASSERT_TRUE( isnan( eval( "(u8(d,0) >> 4) == 0 ? 1 : nan" ) ) );
}

static void test_errors( void ) {

  expectError( "a + foo", 5, "unknown name 'foo'" );
  expectError( "1 + bar(2)", 5, "unknown function 'bar'" );
  expectError( "u16be(d)", 1, "u16be expects 2 arguments" );
  expectError( "u16be(a, 0)", 7, "'a' is not a buffer" );
  expectError( "d + 1", 1, "buffer 'd' can only be" );
  expectError( "(1 + 2", 7, "expected ')'" );
  expectError( "1 +", 4, "unexpected end" );
  expectError( "1 2", 3, "unexpected '2'" );
  expectError( "1 ? 2", 6, "expected ':'" );
  expectError( "1 $ 2", 3, "unexpected '$'" );
  expectError( "", 1, "empty expression" );
  expectError( "0x", 1, "unexpected '0x'" );
}

static void test_limits( void ) {

  char src[512] = "1";
  for ( int k = 0; k < 48; ++k ) {

    strcat( src, "+1" );  // 97 tokens
  }
  expectError( src, 97, "more than 96 tokens" );
  // nesting stops the compiler before 17 values could pile up on the stack
  expectError( "1+(1+(1+(1+(1+(1+(1+(1+(1+(1+(1+(1+(1+(1+(1+(1+(1+1))))))))))))))))", 25, "nested too deeply" );
  // with fewer levels, wide calls can still fill it
  expectError( "clamp(1,1,clamp(1,1,clamp(1,1,clamp(1,1,clamp(1,1,clamp(1,1,clamp(1,1,clamp(1,1,clamp(1,1,1)))))))))", 87, "16 stack entries" );
  // the parser stops at the first error: 2000 '(' (or unary operators) do not recurse 2000 levels
  static char deep[2100];
  memset( deep, '(', 2000 );
  deep[2000] = 0;
  expectError( deep, 1, "too long" );
  memset( deep, 0, sizeof deep );
  memset( deep, '(', 300 );
  expectError( deep, 17, "nested too deeply" );
  memset( deep, '-', 300 );
  expectError( deep, 17, "nested too deeply" );
  memset( deep, ' ', 401 );
  expectError( deep, 1, "more than 400 characters" );
}

static void test_short_circuit( void ) {

  // the unused branch never runs, so guarded decodes do not fail
  TEST_ASSERT_NUM( 0, eval( "len(d) > 9 ? u8(d, 9) : 0" ), 0 );
  TEST_ASSERT_NUM( 0x66, eval( "len(d) > 0 ? u8(d, 0) : u8(d, 9)" ), 0 );
  TEST_ASSERT_NUM( 0, eval( "len(e) > 0 && u8(e, 0) == 1" ), 0 );
  TEST_ASSERT_NUM( 1, eval( "len(e) == 0 || u8(e, 0) == 1" ), 0 );
  TEST_ASSERT_NUM( 1, eval( "a && b" ), 0 );  // results are 0 or 1
  TEST_ASSERT_NUM( 1, eval( "0 || 7" ), 0 );
  TEST_ASSERT_NUM( 0, eval( "nanv && 1" ), 0 );
  TEST_ASSERT_NUM( 1, eval( "0 || 0 || 3" ), 0 );
  TEST_ASSERT_NUM( 0, eval( "1 && 1 && 0" ), 0 );
  TEST_ASSERT_NUM( 12, eval( "(1 && 0 ? 5 : 6) * 2" ), 0 );
  TEST_ASSERT_NUM( 3, eval( "a > 1 ? b > 5 ? 1 : 3 : 4" ), 0 );  // nested in the then branch
  double v;
  TEST_ASSERT_EQUAL( ERR_RANGE, evalStatus( "len(d) > 0 && u8(d, 9)", &v ) );  // the deciding side still checks
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_literals );
  RUN_TEST( test_precedence );
  RUN_TEST( test_symbols );
  RUN_TEST( test_decode );
  RUN_TEST( test_decode_range );
  RUN_TEST( test_math );
  RUN_TEST( test_nan_rules );
  RUN_TEST( test_errors );
  RUN_TEST( test_limits );
  RUN_TEST( test_short_circuit );
  return UNITY_END();
}
