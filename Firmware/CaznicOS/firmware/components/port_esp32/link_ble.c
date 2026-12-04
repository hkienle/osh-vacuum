// link_ble.c – The Bluetooth link: NimBLE peripheral with the Nordic UART Service (NUS), one connection.
// The app writes protocol bytes to RX and subscribes to TX notifications. Adapted from the V2 test suite (link_ble.c).
// Name and visibility come from the core (halBleSet, settings name and ble.mode); until then it does not advertise.
#include <string.h>

#include "caznic/core.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "hal/hal.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "port.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

enum {
  kNameMax       = 24,
  kPreferredMtu  = 247,
  kDefaultMtu    = 23,
  kAttHeader     = 3,    // notification payload = MTU - 3
  kRxFlatMax     = 512,  // largest write the app sends in one ATT packet
};

static const char * const kTag = "ble";

// NUS UUIDs 6E40000x-B5A3-F393-E0A9-E50E24DCCA9E, least significant byte first.
static const ble_uuid128_t kServiceUuid = BLE_UUID128_INIT( 0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                                                            0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e );
static const ble_uuid128_t kRxUuid      = BLE_UUID128_INIT( 0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                                                            0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e );
static const ble_uuid128_t kTxUuid      = BLE_UUID128_INIT( 0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                                                            0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e );

static portMUX_TYPE      m_mux = portMUX_INITIALIZER_UNLOCKED;  // m_name and m_state: link task vs. NimBLE host task
static char              m_name[kNameMax + 1];
static hal_ble_t         m_state  = HAL_BLE_HIDDEN;
static volatile bool     m_synced = false;
static uint8_t           m_ownAddrType;
static uint16_t          m_txHandle;
static volatile uint16_t m_conn     = BLE_HS_CONN_HANDLE_NONE;
static volatile bool     m_notifyOn = false;
static volatile uint16_t m_mtu      = kDefaultMtu;

static void advertise( void );

// RX characteristic: every write goes to the core as it arrives.
static int gattAccess( uint16_t t_conn, uint16_t t_attr, struct ble_gatt_access_ctxt * t_ctxt, void * t_arg ) {

  (void)t_conn;
  (void)t_attr;
  (void)t_arg;
  if ( BLE_GATT_ACCESS_OP_WRITE_CHR != t_ctxt->op ) {

    return BLE_ATT_ERR_UNLIKELY;
  }
  uint8_t  buf[kRxFlatMax];
  uint16_t len = 0;
  if ( 0 == ble_hs_mbuf_to_flat( t_ctxt->om, buf, sizeof buf, &len ) && len ) {

    linkRxBytes( LINK_BLE, buf, len );
  }
  return 0;
}

static const struct ble_gatt_chr_def kCharacteristics[] = {
  { .uuid = &kRxUuid.u, .access_cb = gattAccess, .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP },
  { .uuid = &kTxUuid.u, .access_cb = gattAccess, .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &m_txHandle },
  { 0 },
};

static const struct ble_gatt_svc_def kServices[] = {
  { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &kServiceUuid.u, .characteristics = kCharacteristics },
  { 0 },
};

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
    break;
  case BLE_GAP_EVENT_DISCONNECT:
    m_conn     = BLE_HS_CONN_HANDLE_NONE;
    m_notifyOn = false;
    m_mtu      = kDefaultMtu;
    advertise();
    break;
  case BLE_GAP_EVENT_SUBSCRIBE:
    if ( t_ev->subscribe.attr_handle == m_txHandle ) {

      m_notifyOn = t_ev->subscribe.cur_notify;
    }
    break;
  case BLE_GAP_EVENT_MTU:
    m_mtu = t_ev->mtu.value;
    break;
  default:
    break;
  }
  return 0;
}

// Name in the advertisement, the NUS UUID in the scan response (both do not fit into 31 bytes together). Only while
// visible, synced and nobody is connected.
static void advertise( void ) {

  char      name[kNameMax + 1];
  hal_ble_t state;
  taskENTER_CRITICAL( &m_mux );
  memcpy( name, m_name, sizeof name );
  state = m_state;
  taskEXIT_CRITICAL( &m_mux );
  if ( !m_synced || HAL_BLE_VISIBLE != state || BLE_HS_CONN_HANDLE_NONE != m_conn || !name[0] ) {

    return;
  }
  struct ble_hs_adv_fields adv = { 0 };
  adv.flags                    = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
  adv.name                     = (const uint8_t *)name;
  adv.name_len                 = (uint8_t)strlen( name );
  adv.name_is_complete         = 1;
  if ( 0 != ble_gap_adv_set_fields( &adv ) ) {

    ESP_LOGE( kTag, "advertising data rejected" );
    return;
  }
  struct ble_hs_adv_fields rsp = { 0 };
  rsp.uuids128                 = &kServiceUuid;
  rsp.num_uuids128             = 1;
  rsp.uuids128_is_complete     = 1;
  ble_gap_adv_rsp_set_fields( &rsp );
  struct ble_gap_adv_params params = { 0 };
  params.conn_mode                 = BLE_GAP_CONN_MODE_UND;
  params.disc_mode                 = BLE_GAP_DISC_MODE_GEN;
  ble_gap_adv_start( m_ownAddrType, NULL, BLE_HS_FOREVER, &params, gapEvent, NULL );
}

static void onSync( void ) {

  ble_hs_util_ensure_addr( 0 );
  ble_hs_id_infer_auto( 0, &m_ownAddrType );
  m_synced = true;
  advertise();
}

static void onReset( int t_reason ) { ESP_LOGE( kTag, "NimBLE host reset (%d)", t_reason ); }

static void hostTask( void * t_arg ) {

  (void)t_arg;
  nimble_port_run();
  nimble_port_freertos_deinit();
}

void portBleStart( const char * t_name ) {

  taskENTER_CRITICAL( &m_mux );
  if ( !m_name[0] ) {

    strncpy( m_name, t_name, kNameMax );  // the core may have named it already
  }
  taskEXIT_CRITICAL( &m_mux );
  if ( ESP_OK != nimble_port_init() ) {

    ESP_LOGE( kTag, "NimBLE did not start: Bluetooth is off" );
    return;
  }
  ble_hs_cfg.sync_cb  = onSync;
  ble_hs_cfg.reset_cb = onReset;
  ble_svc_gap_init();
  ble_svc_gatt_init();
  if ( 0 != ble_gatts_count_cfg( kServices ) || 0 != ble_gatts_add_svcs( kServices ) ) {

    ESP_LOGE( kTag, "GATT table rejected" );
    return;
  }
  ble_svc_gap_device_name_set( m_name );
  ble_att_set_preferred_mtu( kPreferredMtu );
  nimble_port_freertos_init( hostTask );
}

// Sends notifications of MTU − 3 bytes until the controller runs out of buffers; the core retries the rest.
size_t portBleWrite( const uint8_t * t_buf, size_t t_n ) {

  if ( !portBleConnected() ) {

    return 0;
  }
  size_t chunk = m_mtu > kDefaultMtu ? (size_t)( m_mtu - kAttHeader ) : (size_t)( kDefaultMtu - kAttHeader );
  size_t sent  = 0;
  while ( sent < t_n ) {

    size_t           n  = t_n - sent < chunk ? t_n - sent : chunk;
    struct os_mbuf * om = ble_hs_mbuf_from_flat( t_buf + sent, (uint16_t)n );
    if ( !om || 0 != ble_gatts_notify_custom( m_conn, m_txHandle, om ) ) {  // notify frees om either way

      break;
    }
    sent += n;
  }
  return sent;
}

bool portBleConnected( void ) { return m_notifyOn && BLE_HS_CONN_HANDLE_NONE != m_conn; }

void portBleSet( const char * t_name, hal_ble_t t_state ) {

  taskENTER_CRITICAL( &m_mux );
  bool renamed = 0 != strncmp( t_name, m_name, kNameMax );
  bool changed = renamed || t_state != m_state;
  strncpy( m_name, t_name, kNameMax );
  m_state = t_state;
  taskEXIT_CRITICAL( &m_mux );
  if ( !changed || !m_synced ) {

    return;  // before the host is up, onSync applies it
  }
  if ( renamed ) {

    ble_svc_gap_device_name_set( t_name );
  }
  ble_gap_adv_stop();  // start again with the new name, or stay quiet
  if ( HAL_BLE_OFF == t_state && BLE_HS_CONN_HANDLE_NONE != m_conn ) {

    ble_gap_terminate( m_conn, BLE_ERR_REM_USER_CONN_TERM );  // advertising stays off after the disconnect
  }
  advertise();
}
