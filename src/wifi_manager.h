#pragma once

#include <string>

namespace wifi_mgr {

enum class Status { Disconnected, Connected, Setup };

// Joins the saved network, or opens the setup hotspot when there is none or
// when `force_setup` is set.
void begin(bool force_setup);
void tick();

// Saves the current address for next time. False if not connected.
bool enable_fast_connect();
// If the saved address is in use, drops it for this session. True if it did.
bool fall_back_to_dhcp();

Status status();
std::string ip_string();

// Shown on screen while in setup. The password is new every time.
const char* setup_ssid();
std::string setup_password();

}  // namespace wifi_mgr
