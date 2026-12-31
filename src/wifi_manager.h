#pragma once

#include <string>

namespace wifi_mgr {

enum class Status { Disconnected, Connected, Setup };

// Joins the saved network, or opens the setup hotspot when there is none or
// when `force_setup` is set.
void begin(bool force_setup);
void tick();

Status status();
std::string ip_string();

// Shown on screen while in setup. The password is new every time.
const char* setup_ssid();
std::string setup_password();

}  // namespace wifi_mgr
