#include "wifi_manager.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_attr.h>
#include <esp_random.h>

#include "ha_protocol.h"
#include "options.h"
#include "settings.h"

namespace wifi_mgr {

namespace {

constexpr uint32_t kSetupTimeoutMs = 10 * 60 * 1000;

WebServer g_server(80);
DNSServer g_dns;
Status g_status = Status::Disconnected;
std::string g_setup_password;
uint32_t g_setup_started = 0;

// Access point of the last connection, kept across deep sleep to skip the scan.
RTC_DATA_ATTR uint8_t g_bssid[6];
RTC_DATA_ATTR int32_t g_channel = 0;

bool g_static_in_use = false;

// Fast connect reuses the saved address instead of asking the router for one
void apply_address(const std::string& ssid) {
  const auto& net = options::static_net();
  g_static_in_use = options::fast_connect() && net.ssid == ssid;
  if (g_static_in_use) {
    WiFi.config(IPAddress(net.ip), IPAddress(net.gateway), IPAddress(net.mask),
                IPAddress(net.dns));
  }
}

bool try_connect(uint32_t timeout_ms, bool use_cached_ap) {
  const auto& cfg = Settings::get();
  // After deep sleep the radio starts clean, so there is nothing to tear down
  if (!use_cached_ap) {
    WiFi.disconnect(true);
    delay(150);
  }
  WiFi.mode(WIFI_STA);
  apply_address(cfg.wifi_ssid);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  // Join the strongest mesh node, not the first one that answers the scan
  WiFi.setScanMethod(use_cached_ap ? WIFI_FAST_SCAN : WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  if (use_cached_ap) {
    WiFi.begin(cfg.wifi_ssid.c_str(), cfg.wifi_pass.c_str(), g_channel, g_bssid);
  } else {
    WiFi.begin(cfg.wifi_ssid.c_str(), cfg.wifi_pass.c_str());
  }
  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeout_ms) delay(20);
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WIFI] Connection attempt timed out.");
    return false;
  }
  memcpy(g_bssid, WiFi.BSSID(), sizeof(g_bssid));
  g_channel = WiFi.channel();
  g_status = Status::Connected;
  Serial.printf("[WIFI] Connected, IP %s\n", WiFi.localIP().toString().c_str());
  return true;
}

constexpr const char* kSetupPage = R"html(<!DOCTYPE html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Knob setup</title><style>
body{background:#121212;color:#f5f2eb;font-family:system-ui,sans-serif;max-width:420px;margin:32px auto;padding:0 20px}
h1{color:#e5a93c;font-size:24px}p,summary{color:#aaa}label{display:block;margin-top:12px}
input,select,button{width:100%;padding:12px;margin:6px 0;border-radius:10px;border:1px solid #303030;background:#1e1e1e;color:#f5f2eb;font-size:16px;box-sizing:border-box}
button{background:#e5a93c;color:#121212;font-weight:600;border:none;margin-top:20px}
</style></head><body><h1>Knob setup</h1>
<p>Use the same Wi-Fi network as your Sonos speakers. Fields you leave empty keep their saved value.</p>
<form method="POST" action="/save">
<label>Wi-Fi name<input name="ssid" maxlength="32"></label>
<label>Wi-Fi password<input name="pass" type="password" maxlength="63"></label>
<details><summary>Optional: TV box through Home Assistant</summary>
<label>Home Assistant address<input name="ha_url" placeholder="http://192.168.1.10:8123"></label>
<label>Access token<input name="ha_token" type="password"></label>
<label>Media player<input name="player" placeholder="media_player.living_room"></label>
<label>Remote<input name="remote" placeholder="remote.living_room"></label>
<label>Type<select name="type"><option value="">Keep as is</option><option value="apple_tv">Apple TV</option>
<option value="android_tv">Android TV / Google TV</option><option value="roku">Roku</option><option value="off">Turn TV box off</option></select></label>
</details><button>Save and restart</button></form></body></html>)html";

const char* save_form() {
  Settings next = Settings::get();
  auto field = [](const char* name) {
    String v = g_server.arg(name);
    v.trim();
    return std::string(v.c_str());
  };
  auto keep_or = [](std::string& target, const std::string& v) {
    if (!v.empty()) target = v;
  };

  const std::string ssid = field("ssid");
  if (!ssid.empty()) {
    next.wifi_ssid = ssid;
    next.wifi_pass = g_server.arg("pass").c_str();  // a new open network has none
  }
  if (next.wifi_ssid.empty()) return "Enter your Wi-Fi name.";

  if (field("type") == "off") {
    next.ha_url = next.ha_token = next.box_player = next.box_remote = next.box_type = "";
  } else {
    std::string url = field("ha_url");
    const std::string token = field("ha_token");
    while (!url.empty() && url.back() == '/') url.pop_back();
    // A new address must not reuse the saved token: that would send it to the new host.
    if (!url.empty() && url != Settings::get().ha_url && token.empty() &&
        !Settings::get().ha_token.empty()) {
      return "Enter the access token again for the new address.";
    }
    keep_or(next.ha_url, url);
    keep_or(next.ha_token, token);
    keep_or(next.box_player, field("player"));
    keep_or(next.box_remote, field("remote"));
    keep_or(next.box_type, field("type"));
    while (!next.ha_url.empty() && next.ha_url.back() == '/') next.ha_url.pop_back();
    if (!next.ha_url.empty() && !knob::ha::local_ha_url(next.ha_url)) {
      return "Use a home address, like http://192.168.1.10:8123 or http://homeassistant.local:8123";
    }
    if (!next.box_player.empty() && !knob::ha::valid_entity_id(next.box_player, "media_player")) {
      return "The media player must look like media_player.living_room";
    }
    if (!next.box_remote.empty() && !knob::ha::valid_entity_id(next.box_remote, "remote")) {
      return "The remote must look like remote.living_room";
    }
  }
  Settings::save(next);
  return nullptr;
}

void start_setup() {
  char pw[9];
  snprintf(pw, sizeof(pw), "%08u", static_cast<unsigned>(esp_random() % 100000000u));
  g_setup_password = pw;

  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(setup_ssid(), pw);
  delay(100);
  g_dns.start(53, "*", WiFi.softAPIP());

  g_server.on("/", HTTP_GET, []() { g_server.send(200, "text/html", kSetupPage); });
  g_server.on("/save", HTTP_POST, []() {
    if (const char* error = save_form()) {
      g_server.send(400, "text/plain", error);
      return;
    }
    g_server.send(200, "text/plain", "Saved. Knob is restarting.");
    delay(600);
    ESP.restart();
  });
  g_server.onNotFound([]() {
    g_server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
    g_server.send(302, "text/plain", "");
  });
  g_server.begin();
  g_setup_started = millis();
  g_status = Status::Setup;
}

}  // namespace

void begin(bool force_setup) {
  const bool have_wifi = !Settings::get().wifi_ssid.empty();
  if (force_setup || !have_wifi) {
    start_setup();
    return;
  }
  if (g_channel > 0 && try_connect(4000, true)) return;
  for (int attempt = 0; attempt < 3; ++attempt) {
    if (try_connect(10000, false)) return;
    delay(500);
  }
  // The driver keeps retrying; tick() notices when it succeeds
  g_status = Status::Disconnected;
}

void tick() {
  if (g_status == Status::Setup) {
    g_dns.processNextRequest();
    g_server.handleClient();
    // Do not leave the hotspot open when setup was opened and abandoned
    if (!Settings::get().wifi_ssid.empty() && millis() - g_setup_started > kSetupTimeoutMs) {
      ESP.restart();
    }
  } else if (g_status == Status::Connected && WiFi.status() != WL_CONNECTED) {
    g_status = Status::Disconnected;
    WiFi.reconnect();
  } else if (g_status == Status::Disconnected && WiFi.status() == WL_CONNECTED) {
    g_status = Status::Connected;
  }
}

Status status() { return g_status; }

bool enable_fast_connect() {
  if (g_status != Status::Connected) return false;
  options::StaticNet net;
  net.ip = static_cast<uint32_t>(WiFi.localIP());
  net.gateway = static_cast<uint32_t>(WiFi.gatewayIP());
  net.mask = static_cast<uint32_t>(WiFi.subnetMask());
  net.dns = static_cast<uint32_t>(WiFi.dnsIP());
  net.ssid = Settings::get().wifi_ssid;
  options::enable_fast_connect(net);
  return options::fast_connect();
}

bool fall_back_to_dhcp() {
  if (!g_static_in_use) return false;
  g_static_in_use = false;
  Serial.println("[WIFI] Saved address did not work, asking the router.");
  WiFi.config(IPAddress(), IPAddress(), IPAddress());
  const uint32_t t0 = millis();
  delay(200);
  while (static_cast<uint32_t>(WiFi.localIP()) == 0 && millis() - t0 < 6000) delay(50);
  return true;
}

std::string ip_string() {
  return g_status == Status::Connected ? WiFi.localIP().toString().c_str() : "";
}

const char* setup_ssid() { return "Knob-Setup"; }
std::string setup_password() { return g_setup_password; }

}  // namespace wifi_mgr
