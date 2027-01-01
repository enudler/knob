#include "options.h"

#include <Preferences.h>

namespace options {

namespace {

constexpr const char* kArea = "knob_opts";
constexpr int kSleepChoices[] = {1, 3, 5, 15};
constexpr int kDimChoices[] = {15, 30, 60};
constexpr int kChargeChoices[] = {300, 600, 1000};

StaticNet g_net;
bool g_fast = false;
int g_sleep_min = 3;
int g_brightness = 1;
int g_dim_s = 30;
int g_charge_ma = 600;

int next_choice(const int* choices, int count, int current) {
  int next = choices[0];
  for (int i = 0; i < count; ++i) {
    if (choices[i] > current) {
      next = choices[i];
      break;
    }
  }
  return next;
}

bool known_choice(const int* choices, int count, int value) {
  for (int i = 0; i < count; ++i) {
    if (choices[i] == value) return true;
  }
  return false;
}

void put_int(const char* key, int value) {
  Preferences prefs;
  prefs.begin(kArea, false);
  prefs.putInt(key, value);
  prefs.end();
}

}  // namespace

void load() {
  Preferences prefs;
  prefs.begin(kArea, false);
  g_fast = prefs.getBool("fast", false);
  if (g_fast) {
    g_net.ip = prefs.getUInt("ip", 0);
    g_net.gateway = prefs.getUInt("gw", 0);
    g_net.mask = prefs.getUInt("mask", 0);
    g_net.dns = prefs.getUInt("dns", 0);
    g_net.ssid = prefs.getString("ssid").c_str();
  }
  g_sleep_min = prefs.getInt("sleep", 3);
  g_brightness = prefs.getInt("bright", 1);
  g_dim_s = prefs.getInt("dim", 30);
  g_charge_ma = prefs.getInt("charge", 600);
  prefs.end();
  if (!known_choice(kSleepChoices, 4, g_sleep_min)) g_sleep_min = 3;
  if (g_brightness < 0 || g_brightness > 2) g_brightness = 1;
  if (!known_choice(kDimChoices, 3, g_dim_s)) g_dim_s = 30;
  if (!known_choice(kChargeChoices, 3, g_charge_ma)) g_charge_ma = 600;
}

bool fast_connect() { return g_fast; }
const StaticNet& static_net() { return g_net; }

void enable_fast_connect(const StaticNet& net) {
  if (net.ip == 0 || net.gateway == 0) return;
  g_net = net;
  g_fast = true;
  Preferences prefs;
  prefs.begin(kArea, false);
  prefs.putUInt("ip", net.ip);
  prefs.putUInt("gw", net.gateway);
  prefs.putUInt("mask", net.mask);
  prefs.putUInt("dns", net.dns);
  prefs.putString("ssid", net.ssid.c_str());
  prefs.putBool("fast", true);
  prefs.end();
}

void disable_fast_connect() {
  g_fast = false;
  Preferences prefs;
  prefs.begin(kArea, false);
  prefs.putBool("fast", false);
  prefs.end();
}

int sleep_minutes() { return g_sleep_min; }

void next_sleep_minutes() {
  g_sleep_min = next_choice(kSleepChoices, 4, g_sleep_min);
  put_int("sleep", g_sleep_min);
}

int brightness() { return g_brightness; }

void next_brightness() {
  g_brightness = (g_brightness + 1) % 3;
  put_int("bright", g_brightness);
}

int dim_seconds() { return g_dim_s; }

void next_dim_seconds() {
  g_dim_s = next_choice(kDimChoices, 3, g_dim_s);
  put_int("dim", g_dim_s);
}

int charge_ma() { return g_charge_ma; }

void next_charge_ma() {
  g_charge_ma = next_choice(kChargeChoices, 3, g_charge_ma);
  put_int("charge", g_charge_ma);
}

}  // namespace options
