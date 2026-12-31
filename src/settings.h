#pragma once

#include <string>

// Everything a user sets up. Saved on the board by the setup page; optional
// defaults come from src/secrets.h.
struct Settings {
  std::string wifi_ssid;
  std::string wifi_pass;

  // Optional TV box through Home Assistant
  std::string ha_url;      // http://host:port
  std::string ha_token;
  std::string box_player;  // media_player.*
  std::string box_remote;  // remote.*, may be empty
  std::string box_type;    // apple_tv, android_tv, roku

  static const Settings& get();             // loads on first use
  static void save(const Settings& next);   // restart to apply everywhere

  // One-shot flag: open the setup page on the next boot.
  static void request_setup();
  static bool take_setup_request();
};
