#pragma once

#include <cstdint>
#include <string>

// What can be changed on the touchscreen. Saved on the board.
namespace options {

// Network settings remembered by Fast connect
struct StaticNet {
  uint32_t ip = 0, gateway = 0, mask = 0, dns = 0;
  std::string ssid;  // only used on the network it was saved on
};

void load();

bool fast_connect();
const StaticNet& static_net();
void enable_fast_connect(const StaticNet& net);
void disable_fast_connect();

int sleep_minutes();       // idle time before deep sleep, battery only
void next_sleep_minutes();

int brightness();          // 0 low, 1 medium, 2 high
void next_brightness();

int dim_seconds();         // idle time before the screen dims
void next_dim_seconds();

int charge_ma();           // battery charge current
void next_charge_ma();

}  // namespace options
