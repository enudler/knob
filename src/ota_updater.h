#pragma once

namespace ota_updater {

// Compiled in only when src/secrets.h sets KNOB_OTA_PASSWORD.
// Starts mDNS ("knob.local") and ArduinoOTA listener once Wi-Fi is connected.
void begin();

// Call frequently in loop(). Returns true while an OTA transfer is actively in progress.
bool tick();

}  // namespace ota_updater
