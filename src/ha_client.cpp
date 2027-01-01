#include "ha_client.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include "http_body.h"
#include "settings.h"

namespace ha_client {

namespace {

using knob::ha::BoxKey;

const char* command_for(BoxKey key) {
  const auto& cfg = Settings::get();
  return cfg.box_remote.empty() ? nullptr
                                : knob::ha::box_command(knob::ha::parse_box_type(cfg.box_type), key);
}

// GET when body is null, else POST. The token goes only to the configured
// address: HTTPClient does not follow redirects unless told to.
bool request(const std::string& path, const std::string* body, std::string* reply, int64_t* date) {
  if (!configured() || WiFi.status() != WL_CONNECTED) return false;
  const auto& cfg = Settings::get();
  if (!knob::ha::local_ha_url(cfg.ha_url)) return false;
  HTTPClient http;
  http.setTimeout(2500);
  http.setReuse(false);
  if (!http.begin((cfg.ha_url + path).c_str())) return false;
  const char* headers[] = {"Date"};
  http.collectHeaders(headers, 1);
  http.addHeader("Authorization", ("Bearer " + cfg.ha_token).c_str());
  http.addHeader("Content-Type", "application/json");
  const int code =
      body ? http.POST(reinterpret_cast<uint8_t*>(const_cast<char*>(body->data())), body->size())
           : http.GET();
  bool ok = code == 200;
  if (ok && reply) ok = read_http_body(http, *reply, 64 * 1024, 5000);
  if (date) *date = knob::ha::parse_http_date(http.header("Date").c_str());
  http.end();
  if (code != 200) Serial.printf("[HA] HTTP %d\n", code);
  return ok;
}

}  // namespace

bool configured() {
  const auto& cfg = Settings::get();
  return !cfg.ha_url.empty() && !cfg.ha_token.empty() && !cfg.box_player.empty();
}

bool has_key(BoxKey key) {
  return configured() && (key == BoxKey::PlayPause || command_for(key) != nullptr);
}

knob::ha::BoxState fetch_state() {
  std::string reply;
  int64_t now = 0;
  if (!request("/api/states/" + Settings::get().box_player, nullptr, &reply, &now)) return {};
  return knob::ha::parse_box_state(reply, now);
}

bool send_key(BoxKey key) {
  const auto& cfg = Settings::get();
  if (key == BoxKey::PlayPause) {
    const std::string body = "{\"entity_id\":\"" + cfg.box_player + "\"}";
    return request("/api/services/media_player/media_play_pause", &body, nullptr, nullptr);
  }
  const char* command = command_for(key);
  if (!command) return false;
  const std::string body =
      "{\"entity_id\":\"" + cfg.box_remote + "\",\"command\":\"" + command + "\"}";
  return request("/api/services/remote/send_command", &body, nullptr, nullptr);
}

std::string picture_url(const std::string& picture) {
  const std::string small = knob::ha::plex_thumb_url(picture, 336);
  if (!small.empty()) return small;
  // A path belongs to Home Assistant and carries its own short-lived token
  if (picture.size() < 2 || picture[0] != '/' || picture[1] == '/') return picture;
  return Settings::get().ha_url + picture;
}

}  // namespace ha_client
