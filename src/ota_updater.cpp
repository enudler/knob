#include "ota_updater.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

#ifndef KNOB_OTA_PASSWORD
// No password, no updates over Wi-Fi
namespace ota_updater {
void begin() {}
bool tick() { return false; }
}  // namespace ota_updater
#else
static_assert(sizeof(KNOB_OTA_PASSWORD) > 12, "KNOB_OTA_PASSWORD needs 12 characters or more");

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <WiFi.h>

#include "board_hw.h"
#include "display_ui.h"

namespace ota_updater {

namespace {
bool g_started = false;
bool g_in_progress = false;
int g_last_pct = -1;
}  // namespace

void begin() {
  if (g_started || WiFi.status() != WL_CONNECTED) return;

  ArduinoOTA.setHostname("knob");
  ArduinoOTA.setPassword(KNOB_OTA_PASSWORD);
  ArduinoOTA.setMdnsEnabled(true);

  ArduinoOTA.onStart([]() {
    g_in_progress = true;
    g_last_pct = -1;
    setCpuFrequencyMhz(240);
    WiFi.setSleep(false);
    display_ui::set_display_sleep(false);
    board_hw::set_backlight(85);
    display_ui::render_status_screen("Updating Firmware", "Receiving over Wi-Fi...", "0%");
    Serial.println("[OTA] Start updating firmware...");
  });

  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    if (total == 0) return;
    int pct = static_cast<int>((progress * 100u) / total);
    if (pct != g_last_pct && (pct % 5 == 0 || pct == 100)) {
      g_last_pct = pct;
      char buf[24];
      snprintf(buf, sizeof(buf), "%d%%", pct);
      display_ui::render_status_screen("Updating Firmware", "Do not power off...", buf);
      Serial.printf("[OTA] Progress: %d%%\n", pct);
    }
  });

  ArduinoOTA.onEnd([]() {
    g_in_progress = false;
    display_ui::render_status_screen("Update Complete", "Rebooting...", "");
    Serial.println("[OTA] Complete! Rebooting...");
  });

  ArduinoOTA.onError([](ota_error_t error) {
    g_in_progress = false;
    char buf[32];
    snprintf(buf, sizeof(buf), "Error code %u", static_cast<unsigned>(error));
    display_ui::render_status_screen("OTA Failed", buf, "Tap screen to continue");
    Serial.printf("[OTA] Error[%u]\n", static_cast<unsigned>(error));
  });

  ArduinoOTA.begin();
  g_started = true;
  Serial.printf("[OTA] Ready at knob.local (%s)\n", WiFi.localIP().toString().c_str());
}

bool tick() {
  if (!g_started && WiFi.status() == WL_CONNECTED) {
    begin();
  }
  if (g_started) {
    ArduinoOTA.handle();
  }
  return g_in_progress;
}

}  // namespace ota_updater

#endif
