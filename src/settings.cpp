#include "settings.h"

#include <Preferences.h>

#if __has_include("secrets.h")
#include "secrets.h"
#endif

#ifndef KNOB_WIFI_SSID
#define KNOB_WIFI_SSID ""
#define KNOB_WIFI_PASS ""
#endif
#ifndef KNOB_HA_URL
#define KNOB_HA_URL ""
#endif
#ifndef KNOB_HA_TOKEN
#define KNOB_HA_TOKEN ""
#endif
#ifndef KNOB_BOX_PLAYER
#define KNOB_BOX_PLAYER ""
#endif
#ifndef KNOB_BOX_REMOTE
#define KNOB_BOX_REMOTE ""
#endif
#ifndef KNOB_BOX_TYPE
#define KNOB_BOX_TYPE ""
#endif

namespace {

struct Field {
  std::string Settings::*member;
  const char* area;
  const char* key;
  const char* fallback;
};

constexpr const char* kWifi = "knob_wifi";
constexpr const char* kBox = "knob_box";

const Field kFields[] = {
    {&Settings::wifi_ssid, kWifi, "ssid", KNOB_WIFI_SSID},
    {&Settings::wifi_pass, kWifi, "pass", KNOB_WIFI_PASS},
    {&Settings::ha_url, kBox, "ha_url", KNOB_HA_URL},
    {&Settings::ha_token, kBox, "ha_token", KNOB_HA_TOKEN},
    {&Settings::box_player, kBox, "player", KNOB_BOX_PLAYER},
    {&Settings::box_remote, kBox, "remote", KNOB_BOX_REMOTE},
    {&Settings::box_type, kBox, "type", KNOB_BOX_TYPE},
};

Settings load() {
  Settings s;
  for (const auto& f : kFields) {
    Preferences prefs;
    prefs.begin(f.area, true);
    s.*f.member = prefs.isKey(f.key) ? prefs.getString(f.key).c_str() : f.fallback;
    prefs.end();
  }
  return s;
}

}  // namespace

const Settings& Settings::get() {
  static const Settings current = load();
  return current;
}

void Settings::save(const Settings& next) {
  for (const auto& f : kFields) {
    if (next.*f.member == get().*f.member) continue;
    Preferences prefs;
    prefs.begin(f.area, false);
    prefs.putString(f.key, (next.*f.member).c_str());
    prefs.end();
  }
}

void Settings::request_setup() {
  Preferences prefs;
  prefs.begin("knob_boot", false);
  prefs.putBool("setup", true);
  prefs.end();
}

bool Settings::take_setup_request() {
  Preferences prefs;
  prefs.begin("knob_boot", false);
  const bool wanted = prefs.getBool("setup", false);
  if (wanted) prefs.remove("setup");
  prefs.end();
  return wanted;
}
