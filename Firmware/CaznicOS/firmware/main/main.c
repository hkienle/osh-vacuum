// main.c – app_main: the boot sequence of PLAN §3.7 on the ESP32-S3.
// Board bring-up and storage here, steps 4–9 in coreInit(), then the tasks and the links.
#include <stdio.h>

#include "assets.h"
#include "caznic/core.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "nvs_flash.h"
#include "port_esp32.h"
#include "tasks.h"

static const char * const kTag   = "main";
static const char * const kBoard = "main-pcb-v2";

enum { kBuildIdChars = 8 };  // the build id is the start of the image's ELF SHA-256

// NimBLE and the PHY keep their calibration in NVS; CaznicOS itself stores nothing there (PLAN §3.6).
static void nvsInit( void ) {

  esp_err_t e = nvs_flash_init();
  if ( ESP_ERR_NVS_NO_FREE_PAGES == e || ESP_ERR_NVS_NEW_VERSION_FOUND == e ) {

    ESP_ERROR_CHECK( nvs_flash_erase() );
    e = nvs_flash_init();
  }
  ESP_ERROR_CHECK( e );
}

// "Caznic-XXXX" from the last two bytes of the Bluetooth address (PLAN §3.7 step 9).
static void bluetoothName( char * t_out, size_t t_size ) {

  uint8_t mac[6] = { 0 };
  esp_read_mac( mac, ESP_MAC_BT );
  snprintf( t_out, t_size, "Caznic-%02X%02X", mac[4], mac[5] );
}

static void platformDescribe( core_platform_t * t_platform, char * t_build, size_t t_buildSize ) {

  const esp_app_desc_t * app = esp_app_get_description();
  esp_app_get_elf_sha256( t_build, t_buildSize );
  *t_platform = ( core_platform_t ){
    .fwVersion = app->version,  // PROJECT_VER: the version in package.json
    .build     = t_build,
    .board     = kBoard,
    .sim       = false,
    .vmTask    = true,  // the drvvm task runs the code-block jobs (tasks.c)
  };
  assetsFill( t_platform );
}

void app_main( void ) {

  halInit();  // step 2: outputs low, STAT LED on, fault ISR armed
  nvsInit();
  if ( ERR_OK != halFsMount() ) {  // step 5 (mount); the core then finds no stored files and boots the default

    ESP_LOGE( kTag, "storage could not be mounted" );
  }

  static char     build[kBuildIdChars + 1];
  core_platform_t platform;
  platformDescribe( &platform, build, sizeof build );
  coreInit( &platform );  // steps 4–9 of the core; the boot inhibit is lifted at its end

  // Step 3 comes after the core here: safetyStep reads services that coreInit sets up. Until then the outputs are
  // off, the fault ISR is armed and nothing can switch them on.
  tasksStart();

  char name[16];
  bluetoothName( name, sizeof name );
  halLinksStart( name );
}
