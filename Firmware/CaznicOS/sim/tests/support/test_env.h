// test_env.h – Shared setup for the C test suites: base modules on the virtual clock, helpers for expressions.
// Higher-level fixtures (a booted simulated device) live in sim_harness.h.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "unity.h"

// Resets the host board and the base modules (json hooks, events, log). Call from setUp().
void testEnvBase( void );

// Reads a repository file (path relative to Firmware/CaznicOS) into a new memAlloc block; aborts the test if missing.
char * testReadFile( const char * t_relPath, size_t * t_len );

// Reads a repository driver file with its "version" replaced by t_version (NULL keeps it) into a new memAlloc block.
// *t_was (optional, 16 bytes) receives the file's own version, so tests do not depend on the bundled version.
char * testDriverAs( const char * t_relPath, const char * t_version, char * t_was, size_t * t_len );

// A unique, empty scratch directory for one test (removed by the next call with the same name).
const char * testScratchDir( const char * t_name );

// The gate of tests that need wasm (M23 contract §2.12): true when the VM is built in (vmAvailable) and every named
// file exists (t_what: repository paths relative to Firmware/CaznicOS, separated by spaces; NULL or "" for none).
// Otherwise the test is ignored with the reason, or fails when the environment sets CAZNIC_REQUIRE_CODE=1.
bool testCodeReady( const char * t_what );

// Asserts two doubles are equal within t_tol, treating two NaNs as equal.
#define TEST_ASSERT_NUM( t_expected, t_actual, t_tol ) testAssertNum( (t_expected), (t_actual), (t_tol), __LINE__ )
void testAssertNum( double t_expected, double t_actual, double t_tol, int t_line );
