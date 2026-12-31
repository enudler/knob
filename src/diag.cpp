#include "diag.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

#ifndef KNOB_OTA_PASSWORD
namespace diag {
void note(const char*, const std::string&) {}
void tick() {}
}  // namespace diag
#else

#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>

#include <map>
#include <mutex>

namespace diag {

namespace {
std::mutex g_lock;
std::map<std::string, std::string> g_notes;
WebServer g_server(80);
bool g_started = false;

void send_status() {
  if (!g_server.authenticate("knob", KNOB_OTA_PASSWORD)) {
    g_server.requestAuthentication(DIGEST_AUTH);
    return;
  }
  std::string out = "uptime_s: " + std::to_string(millis() / 1000) +
                    "\nwifi_rssi_dbm: " + std::to_string(WiFi.RSSI()) +
                    "\nfree_heap: " + std::to_string(ESP.getFreeHeap()) +
                    "\nfree_psram: " + std::to_string(ESP.getFreePsram()) + "\n";
  {
    std::lock_guard<std::mutex> guard(g_lock);
    for (const auto& kv : g_notes) out += kv.first + ": " + kv.second + "\n";
  }
  g_server.send(200, "text/plain; charset=utf-8", out.c_str());
}
}  // namespace

void note(const char* key, const std::string& value) {
  std::lock_guard<std::mutex> guard(g_lock);
  g_notes[key] = value;
}

void tick() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (!g_started) {
    g_server.on("/status", HTTP_GET, send_status);
    g_server.begin();
    g_started = true;
  }
  g_server.handleClient();
}

}  // namespace diag

#endif
