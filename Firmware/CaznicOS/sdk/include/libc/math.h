// math.h – Float math of code blocks (wasm builds only; native builds use the system header). The functions are musl
// v1.2.6 (sdk/runtime/musl, MIT). Code blocks compute in float: ports and parameters are float32.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// wasm evaluates float and double expressions in their own type (FLT_EVAL_METHOD 0).
typedef float  float_t;
typedef double double_t;

#define INFINITY  __builtin_inff()
#define NAN       __builtin_nanf( "" )
#define HUGE_VALF __builtin_huge_valf()
#define HUGE_VAL  __builtin_huge_val()

#define FP_NAN       0
#define FP_INFINITE  1
#define FP_ZERO      2
#define FP_SUBNORMAL 3
#define FP_NORMAL    4

#define fpclassify( x ) __builtin_fpclassify( FP_NAN, FP_INFINITE, FP_NORMAL, FP_SUBNORMAL, FP_ZERO, ( x ) )
#define isnan( x )      __builtin_isnan( x )
#define isinf( x )      __builtin_isinf( x )
#define isfinite( x )   __builtin_isfinite( x )
#define isnormal( x )   __builtin_isnormal( x )
#define signbit( x )    __builtin_signbit( x )

#define M_E        2.7182818284590452354
#define M_LOG2E    1.4426950408889634074
#define M_LOG10E   0.43429448190325182765
#define M_LN2      0.69314718055994530942
#define M_LN10     2.30258509299404568402
#define M_PI       3.14159265358979323846
#define M_PI_2     1.57079632679489661923
#define M_PI_4     0.78539816339744830962
#define M_1_PI     0.31830988618379067154
#define M_2_PI     0.63661977236758134308
#define M_2_SQRTPI 1.12837916709551257390
#define M_SQRT2    1.41421356237309504880
#define M_SQRT1_2  0.70710678118654752440

float sinf( float x );
float cosf( float x );
float tanf( float x );
float asinf( float x );
float acosf( float x );
float atanf( float x );
float atan2f( float y, float x );
float sqrtf( float x );
float expf( float x );
float exp2f( float x );
float logf( float x );
float log10f( float x );
float powf( float x, float y );
float fabsf( float x );
float floorf( float x );
float ceilf( float x );
float roundf( float x );
float truncf( float x );
float fmodf( float x, float y );
float hypotf( float x, float y );
float fminf( float x, float y );
float fmaxf( float x, float y );
float copysignf( float x, float y );

// Double versions that the float functions need themselves.
double sqrt( double x );
double floor( double x );
double scalbn( double x, int n );

#ifdef __cplusplus
}
#endif
