#include "power.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_sleep.h>

#include "../button/button.h"
#include "../device_link/device_link.h"
#include "../device_protocol/device_protocol.h"
#include "../display/display.h"
#include "../led/led.h"
#include "../motor/motor.h"
#include "../settings/settings.h"
#include "../settings/settings_config.h"
#include "../wifi/wifi.h"

namespace {
uint32_t inactivitySleepMsForSettings() {
  const uint8_t m = getRuntimeSettings().sleepTimerMinutes;
  if (m == 0) {
    return UINT32_MAX;
  }
  return static_cast<uint32_t>(m) * 60UL * 1000UL;
}
constexpr uint32_t WAKE_GUARD_MS = 500UL;

uint32_t lastActivityMs = 0;
uint32_t wakeGuardUntilMs = 0;
bool setupWizardActive = false;

void configureWakeupButtons() {
  gpio_wakeup_enable(static_cast<gpio_num_t>(TRIGGER_PIN), GPIO_INTR_LOW_LEVEL);
  gpio_wakeup_enable(static_cast<gpio_num_t>(UP_PIN), GPIO_INTR_LOW_LEVEL);
  gpio_wakeup_enable(static_cast<gpio_num_t>(DOWN_PIN), GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
}

void disableWakeupButtons() {
  gpio_wakeup_disable(static_cast<gpio_num_t>(TRIGGER_PIN));
  gpio_wakeup_disable(static_cast<gpio_num_t>(UP_PIN));
  gpio_wakeup_disable(static_cast<gpio_num_t>(DOWN_PIN));
}

void notifyClientsBeforeStandbySleep() {
  if (!deviceLinkHasActiveClients()) {
    return;
  }

  char text[320];
  char host[40];
  getWiFiHostnameString(host, sizeof(host));
  char ip[20];
  getWiFiActiveIpString(ip, sizeof(ip));

  switch (getWiFiLinkRole()) {
    case WiFiLinkRole::Sta:
      snprintf(text,
               sizeof(text),
               "Entering standby sleep to save power. Press any button on the vacuum to wake it. "
               "Then reconnect in the app: WiFi (%s.local or %s) or Bluetooth (choose device again).",
               host[0] != '\0' ? host : SettingsConfig::DEVICE_HOSTNAME,
               ip);
      break;
    case WiFiLinkRole::AccessPoint:
      snprintf(text,
               sizeof(text),
               "Entering standby sleep to save power. Press any button on the vacuum to wake it. "
               "Then reconnect: join Wi-Fi \"%s\", open the app, and tap Connect (WiFi or Bluetooth).",
               ap_ssid != nullptr ? ap_ssid : SettingsConfig::DEVICE_HOSTNAME);
      break;
    default:
      snprintf(text,
               sizeof(text),
               "Entering standby sleep to save power. Press any button on the vacuum to wake it, "
               "then reconnect in the app via Bluetooth or WiFi.");
      break;
  }

  String notifyJson;
  deviceProtocolBuildNotifyJson(notifyJson, "standby_sleep", text, "info");
  deviceLinkBroadcast(notifyJson.c_str());
  Serial.println("[Power] Standby sleep notify sent to clients");

  // Give WebSocket / BLE time to deliver the message before the link drops in sleep.
  const uint32_t flushUntil = millis() + 1200UL;
  while (static_cast<int32_t>(millis() - flushUntil) < 0) {
    deviceLinkUpdate();
    delay(20);
  }
}
}  // namespace

void initPowerManagement() {
  lastActivityMs = millis();
  wakeGuardUntilMs = 0;
  setupWizardActive = false;
}

void setSetupWizardActive(bool active) {
  setupWizardActive = active;
  if (active) {
    lastActivityMs = millis();
    buttonExitDisplayInfoMode();
  } else {
    setLedBarPreview(false, 0);
  }
}

bool isSetupWizardActive() {
  return setupWizardActive;
}

bool updatePowerManagement(bool buttonActivity, bool motorActive, bool otaActive) {
  const uint32_t now = millis();
  if (buttonActivity || motorActive || otaActive || setupWizardActive) {
    lastActivityMs = now;
    return false;
  }

  if (static_cast<int32_t>(now - wakeGuardUntilMs) < 0) {
    return false;
  }

  const uint32_t sleepAfter = inactivitySleepMsForSettings();
  if (sleepAfter == UINT32_MAX) {
    lastActivityMs = now;
    return false;
  }
  if (now - lastActivityMs < sleepAfter) {
    return false;
  }

  stopMotor();
  setMotorState(false);
  turnOffLEDsNow();
  prepareDisplayForSleep();

  notifyClientsBeforeStandbySleep();

  configureWakeupButtons();
  Serial.println("[Power] Entering light sleep...");
  delay(10);
  esp_light_sleep_start();
  Serial.printf("[Power] Wakeup cause: %d\n", static_cast<int>(esp_sleep_get_wakeup_cause()));
  disableWakeupButtons();

  resetButtonRuntimeStateKeepSpeed();
  resumeDisplayAfterSleep();
  const uint32_t resumeNow = millis();
  wakeGuardUntilMs = resumeNow + WAKE_GUARD_MS;
  lastActivityMs = resumeNow;
  return true;
}
