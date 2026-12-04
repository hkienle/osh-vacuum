// tool_run.c – `caznic-tool run`: the simulated device (sim_device) as a process the app or a script talks to over
// the line protocol, on stdin/stdout or a TCP port on 127.0.0.1 (PLAN §10.1). Real time scaled by sim.time; with
// --fast the virtual clock runs as fast as possible and the process ends shortly after stdin ends (scripted sessions).
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "caznic/core.h"
#include "caznic/limits.h"
#include "hal_host.h"
#include "sim_cmds.h"
#include "sim_device.h"
#include "tool.h"

enum { kDrainMs = 500, kCatchUpSlots = 40, kReadMax = 1024 };

typedef struct {
  int  listenFd;  // TCP listener, -1 for stdio
  int  inFd;      // where requests come from (-1 = no client)
  int  outFd;
  bool fast;
} run_t;

static run_t                 m_run;
static volatile sig_atomic_t m_stop;

static void onSignal( int t_sig ) {

  (void)t_sig;
  m_stop = 1;
}

static void onTx( hal_link_t t_link, const uint8_t * t_buf, size_t t_n ) {

  (void)t_link;
  while ( t_n && m_run.outFd >= 0 ) {

    ssize_t n = write( m_run.outFd, t_buf, t_n );
    if ( n <= 0 && EINTR != errno ) {

      return;  // the client went away; the read side notices
    }
    t_buf += n > 0 ? n : 0;
    t_n -= n > 0 ? (size_t)n : 0;
  }
}

static uint64_t realUs( void ) {

  struct timeval tv;
  gettimeofday( &tv, NULL );
  return (uint64_t)tv.tv_sec * 1000000u + (uint64_t)tv.tv_usec;
}

static int listenTcp( int t_port ) {

  struct sockaddr_in a  = { .sin_family = AF_INET, .sin_port = htons( (uint16_t)t_port ) };
  int                fd = socket( AF_INET, SOCK_STREAM, 0 );
  int                on = 1;
  a.sin_addr.s_addr     = htonl( INADDR_LOOPBACK );
  setsockopt( fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on );
  if ( fd < 0 || 0 != bind( fd, (struct sockaddr *)&a, sizeof a ) || 0 != listen( fd, 1 ) ) {

    fprintf( stderr, "run: cannot listen on 127.0.0.1:%d (%s)\n", t_port, strerror( errno ) );
    return -1;
  }
  fprintf( stderr, "run: listening on 127.0.0.1:%d\n", t_port );
  return fd;
}

static void connectClient( int t_fd ) {

  m_run.inFd  = t_fd;
  m_run.outFd = t_fd;
  halHostSetLink( LINK_USB, onTx, t_fd >= 0 );
}

static void dropClient( void ) {

  if ( m_run.listenFd >= 0 && m_run.inFd >= 0 ) {

    close( m_run.inFd );
    fprintf( stderr, "run: client disconnected\n" );
  }
  m_run.inFd = -1;
  if ( m_run.listenFd >= 0 ) {

    connectClient( -1 );
  }
}

// Waits up to t_us for input; reads what is there into the device. False when stdin ended (stdio mode).
static bool pollInput( uint64_t t_us ) {

  fd_set         fds;
  struct timeval tv  = { .tv_sec = (time_t)( t_us / 1000000u ), .tv_usec = (suseconds_t)( t_us % 1000000u ) };
  int            max = -1;
  FD_ZERO( &fds );
  if ( m_run.inFd >= 0 ) { FD_SET( m_run.inFd, &fds ); max = m_run.inFd; }
  if ( m_run.listenFd >= 0 && m_run.inFd < 0 ) { FD_SET( m_run.listenFd, &fds ); max = m_run.listenFd; }
  if ( select( max + 1, &fds, NULL, NULL, &tv ) <= 0 ) {

    return true;
  }
  if ( m_run.listenFd >= 0 && m_run.inFd < 0 ) {

    connectClient( accept( m_run.listenFd, NULL, NULL ) );
    fprintf( stderr, "run: client connected\n" );
    return true;
  }
  uint8_t buf[kReadMax];
  ssize_t n = read( m_run.inFd, buf, sizeof buf );
  if ( n > 0 ) {

    linkRxBytes( LINK_USB, buf, (size_t)n );
    return true;
  }
  dropClient();
  return m_run.listenFd >= 0;
}

// Fast mode: feed one line per slot, then drain for kDrainMs after the end of input.
static void runFast( void ) {

  bool open = true;
  while ( open && !m_stop ) {

    int c = 0;
    while ( open && '\n' != c ) {

      uint8_t b;
      open = 1 == read( m_run.inFd, &b, 1 );
      c    = open ? b : '\n';
      if ( open ) linkRxBytes( LINK_USB, &b, 1 );
    }
    simDeviceRun( kIoStepMs );
  }
  simDeviceRun( kDrainMs );
}

// Real time: virtual time follows the wall clock times sim.time's factor.
static void runRealTime( void ) {

  uint64_t last = realUs();
  double   due  = 0;
  while ( !m_stop ) {

    if ( !pollInput( kIoStepMs * 1000u ) ) {

      break;
    }
    uint64_t now = realUs();
    due += (double)( now - last ) * simCmdsSpeed() / ( kIoStepMs * 1000.0 );
    last = now;
    for ( int k = 0; due >= 1 && k < kCatchUpSlots; ++k, due -= 1 ) {

      simDeviceRun( kIoStepMs );
    }
    due = due > kCatchUpSlots ? 0 : due;  // far behind (paused in a debugger): skip ahead
  }
  simDeviceRun( kDrainMs / 10 );
}

static int usage( void ) {

  fprintf( stderr, "usage: caznic-tool run [--tcp <port>] [--fs <dir>] [--fast]\n" );
  return kToolUsage;
}

int toolRun( int t_argc, char ** t_argv ) {

  const char * fs   = "caznic-fs";
  int          port = 0;
  m_run             = ( run_t ){ .listenFd = -1, .inFd = STDIN_FILENO, .outFd = STDOUT_FILENO };
  m_run.fast        = toolTakeFlag( &t_argc, t_argv, "--fast" );
  for ( int k = 1; k < t_argc; ++k ) {

    if ( 0 == strcmp( t_argv[k], "--tcp" ) && k + 1 < t_argc ) port = atoi( t_argv[++k] );
    else if ( 0 == strcmp( t_argv[k], "--fs" ) && k + 1 < t_argc ) fs = t_argv[++k];
    else return usage();
  }
  signal( SIGINT, onSignal );
  signal( SIGTERM, onSignal );
  signal( SIGPIPE, SIG_IGN );
  if ( port > 0 && ( m_run.listenFd = listenTcp( port ) ) < 0 ) {

    return kToolFailed;
  }
  toolShutdown();  // the device boots its own core below
  halHostSetFsRoot( fs );
  simDeviceStart();
  halHostSetLogEcho( true );
  connectClient( port > 0 ? -1 : STDIN_FILENO );
  m_run.outFd = port > 0 ? -1 : STDOUT_FILENO;
  if ( m_run.fast ) runFast();
  else runRealTime();
  halHostSetLink( LINK_USB, NULL, false );
  simDeviceStop();
  toolInit();  // main shuts the tool modules down again
  if ( m_run.listenFd >= 0 ) close( m_run.listenFd );
  return kToolOk;
}
