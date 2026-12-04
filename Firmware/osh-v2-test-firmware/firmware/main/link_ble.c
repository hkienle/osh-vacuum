// Adapted from AAT_001_01 src/ble_testbench/bridge/main/ble_link.c
#include "link_ble.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "proto.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char * TAG = "ble";

// NUS UUIDs, least-significant byte first
static const ble_uuid128_t s_svc_uuid = BLE_UUID128_INIT( 0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                                                          0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e );
static const ble_uuid128_t s_rx_uuid  = BLE_UUID128_INIT( 0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                                                          0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e );
static const ble_uuid128_t s_tx_uuid  = BLE_UUID128_INIT( 0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                                                          0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e );

static char              m_name[24];
static uint8_t           m_ownAddrType;
static volatile uint16_t m_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t          m_txHandle;
static volatile bool     m_notifyOn = false;
static volatile uint16_t m_mtu      = 23;

static void advertise( void );

static int gattAccess( uint16_t t_conn, uint16_t t_attr, struct ble_gatt_access_ctxt * t_ctxt, void * t_arg ) {

  (void)t_conn;
  (void)t_attr;
  (void)t_arg;
  if ( BLE_GATT_ACCESS_OP_WRITE_CHR == t_ctxt->op ) {

    uint8_t  buf[512];
    uint16_t len = 0;
    if ( 0 == ble_hs_mbuf_to_flat( t_ctxt->om, buf, sizeof buf, &len ) && len ) {

      protoFeed( LINK_BLE, buf, len );
    }
    return 0;
  }
  return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def s_svcs[] = {
  {
    .type            = BLE_GATT_SVC_TYPE_PRIMARY,
    .uuid            = &s_svc_uuid.u,
    .characteristics = (struct ble_gatt_chr_def[]){
      { .uuid = &s_rx_uuid.u, .access_cb = gattAccess, .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP },
      { .uuid = &s_tx_uuid.u, .access_cb = gattAccess, .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &m_txHandle },
      { 0 } },
  },
  { 0 } };

static int gapEvent( struct ble_gap_event * t_ev, void * t_arg ) {

  (void)t_arg;
  switch ( t_ev->type ) {

  case BLE_GAP_EVENT_CONNECT:
    if ( 0 == t_ev->connect.status ) {

      m_conn = t_ev->connect.conn_handle;
    }
    else {

      advertise();
    }
    return 0;

  case BLE_GAP_EVENT_DISCONNECT:
    m_conn     = BLE_HS_CONN_HANDLE_NONE;
    m_notifyOn = false;
    m_mtu      = 23;
    advertise();
    return 0;

  case BLE_GAP_EVENT_SUBSCRIBE:
    if ( t_ev->subscribe.attr_handle == m_txHandle ) {

      m_notifyOn = t_ev->subscribe.cur_notify;
    }
    return 0;

  case BLE_GAP_EVENT_MTU:
    m_mtu = t_ev->mtu.value;
    return 0;

  default:
    return 0;
  }
}

static void advertise( void ) {

  struct ble_hs_adv_fields f;
  memset( &f, 0, sizeof f );
  f.flags            = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
  f.name             = (uint8_t*)m_name;
  f.name_len         = strlen( m_name );
  f.name_is_complete = 1;
  if ( ble_gap_adv_set_fields( &f ) ) {

    ESP_LOGE( TAG, "adv fields" );
    return;
  }
  struct ble_hs_adv_fields r;
  memset( &r, 0, sizeof r );
  r.uuids128             = (ble_uuid128_t*)&s_svc_uuid;
  r.num_uuids128         = 1;
  r.uuids128_is_complete = 1;
  ble_gap_adv_rsp_set_fields( &r );
  struct ble_gap_adv_params p;
  memset( &p, 0, sizeof p );
  p.conn_mode = BLE_GAP_CONN_MODE_UND;
  p.disc_mode = BLE_GAP_DISC_MODE_GEN;
  ble_gap_adv_start( m_ownAddrType, NULL, BLE_HS_FOREVER, &p, gapEvent, NULL );
}

static void onSync( void ) {

  ble_hs_util_ensure_addr( 0 );
  ble_hs_id_infer_auto( 0, &m_ownAddrType );
  advertise();
}

static void onReset( int t_reason ) { ESP_LOGE( TAG, "nimble reset %d", t_reason ); }

static void hostTask( void * t_p ) {

  (void)t_p;
  nimble_port_run();
  nimble_port_freertos_deinit();
}

void bleLinkInit( const char * t_name ) {

  strncpy( m_name, t_name, sizeof m_name - 1 );
  ESP_ERROR_CHECK( nimble_port_init() );
  ble_hs_cfg.sync_cb  = onSync;
  ble_hs_cfg.reset_cb = onReset;
  ble_svc_gap_init();
  ble_svc_gatt_init();
  ESP_ERROR_CHECK( ble_gatts_count_cfg( s_svcs ) );
  ESP_ERROR_CHECK( ble_gatts_add_svcs( s_svcs ) );
  ble_svc_gap_device_name_set( m_name );
  ble_att_set_preferred_mtu( 247 );
  nimble_port_freertos_init( hostTask );
}

void bleLinkSend( const uint8_t * t_data, size_t t_len ) {

  if ( !m_notifyOn || BLE_HS_CONN_HANDLE_NONE == m_conn ) {

    return;
  }
  size_t chunk = m_mtu > 23 ? m_mtu - 3 : 20;
  for ( size_t off = 0; off < t_len; off += chunk ) {

    size_t           n  = ( t_len - off ) < chunk ? ( t_len - off ) : chunk;
    bool sent = false;
    for ( int tries = 0; tries < 20 && !sent && BLE_HS_CONN_HANDLE_NONE != m_conn; ++tries ) {

      struct os_mbuf * om = ble_hs_mbuf_from_flat( t_data + off, n );
      sent                = om && 0 == ble_gatts_notify_custom( m_conn, m_txHandle, om );
      if ( !sent ) {

        vTaskDelay( pdMS_TO_TICKS( 2 ) );  // mbufs busy: wait for the controller to drain
      }
    }
    if ( !sent ) {

      uint8_t nl = '\n';  // terminate the broken line so the host drops only this one
      struct os_mbuf * om = ble_hs_mbuf_from_flat( &nl, 1 );
      if ( om ) {

        ble_gatts_notify_custom( m_conn, m_txHandle, om );
      }
      return;
    }
  }
}

bool bleLinkConnected( void ) {

  return m_notifyOn && BLE_HS_CONN_HANDLE_NONE != m_conn;
}
