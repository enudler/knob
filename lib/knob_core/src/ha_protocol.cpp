#include "ha_protocol.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "sonos_protocol.h"

namespace knob::ha {

namespace {

// Days since 1970-01-01 (Howard Hinnant's civil calendar algorithm).
int64_t days_from_civil(int y, int m, int d) {
  y -= m <= 2;
  const int era = y / 400;
  const int yoe = y - era * 400;
  const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  return era * 146097LL + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

int64_t to_unix(int y, int mo, int d, int h, int mi, int s) {
  if (y < 1970 || y > 9999 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
  return days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + s;
}

bool is_private_ipv4(const std::string& ip) {
  int a = 0, b = 0;
  if (!sonos::is_ipv4(ip) || std::sscanf(ip.c_str(), "%d.%d", &a, &b) != 2) return false;
  return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168);
}

int clamp_seconds(double v) { return v > 0 && v < 360000 ? static_cast<int>(v) : 0; }

}  // namespace

BoxType parse_box_type(const std::string& name) {
  if (name == "apple_tv") return BoxType::AppleTv;
  if (name == "android_tv") return BoxType::AndroidTv;
  if (name == "roku") return BoxType::Roku;
  return BoxType::None;
}

const char* box_command(BoxType type, BoxKey key) {
  struct Row {
    BoxKey key;
    const char* apple_tv;
    const char* android_tv;
    const char* roku;
  };
  static constexpr Row kRows[] = {
      {BoxKey::SkipBack, "skip_backward", "MEDIA_REWIND", nullptr},
      {BoxKey::SkipForward, "skip_forward", "MEDIA_FAST_FORWARD", nullptr},
      {BoxKey::Up, "up", "DPAD_UP", "up"},
      {BoxKey::Down, "down", "DPAD_DOWN", "down"},
      {BoxKey::Left, "left", "DPAD_LEFT", "left"},
      {BoxKey::Right, "right", "DPAD_RIGHT", "right"},
      {BoxKey::Select, "select", "DPAD_CENTER", "select"},
      {BoxKey::Back, "menu", "BACK", "back"},
      {BoxKey::Home, "home", "HOME", "home"},
  };
  for (const auto& r : kRows) {
    if (r.key != key) continue;
    switch (type) {
      case BoxType::AppleTv: return r.apple_tv;
      case BoxType::AndroidTv: return r.android_tv;
      case BoxType::Roku: return r.roku;
      case BoxType::None: return nullptr;
    }
  }
  return nullptr;
}

BoxState parse_box_state(const std::string& json, int64_t now) {
  JsonDocument filter;
  filter["state"] = true;
  for (const char* key : {"app_name", "media_title", "media_duration", "media_position",
                          "media_position_updated_at", "entity_picture"}) {
    filter["attributes"][key] = true;
  }
  JsonDocument doc;
  BoxState st;
  if (deserializeJson(doc, json, DeserializationOption::Filter(filter))) return st;
  if (!doc["state"].is<const char*>()) return st;

  JsonVariantConst a = doc["attributes"];
  st.valid = true;
  st.state = doc["state"] | "";
  st.app = sonos::truncate_utf8(a["app_name"] | "", 60);
  st.title = sonos::truncate_utf8(a["media_title"] | "", 200);
  st.picture = a["entity_picture"] | "";
  st.duration_sec = clamp_seconds(a["media_duration"] | 0.0);
  double position = a["media_position"] | 0.0;
  const int64_t updated = parse_iso8601(a["media_position_updated_at"] | "");
  if (st.playing() && updated > 0 && now > updated) position += static_cast<double>(now - updated);
  st.position_sec = clamp_seconds(position);
  return st;
}

bool valid_entity_id(const std::string& id, const std::string& domain) {
  if (id.size() <= domain.size() + 1 || id.size() > 128) return false;
  if (id.compare(0, domain.size() + 1, domain + ".") != 0) return false;
  return std::all_of(id.begin() + domain.size() + 1, id.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}

int64_t parse_iso8601(const std::string& s) {
  int y, mo, d, h, mi, sec;
  if (std::sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &sec) != 6) return 0;
  int64_t t = to_unix(y, mo, d, h, mi, sec);
  const size_t zone = s.find_first_of("+-", 19);
  int zh = 0, zm = 0;
  if (t > 0 && zone != std::string::npos &&
      std::sscanf(s.c_str() + zone + 1, "%2d:%2d", &zh, &zm) == 2) {
    const int offset = zh * 3600 + zm * 60;
    t += s[zone] == '+' ? -offset : offset;
  }
  return t;
}

int64_t parse_http_date(const std::string& s) {
  // "Wed, 30 Dec 2026 18:25:12 GMT"
  char month[4] = "";
  int d, y, h, mi, sec;
  if (std::sscanf(s.c_str(), "%*3s, %2d %3s %4d %2d:%2d:%2d", &d, month, &y, &h, &mi, &sec) != 6) {
    return 0;
  }
  const char* names = "JanFebMarAprMayJunJulAugSepOctNovDec";
  const char* hit = std::strstr(names, month);
  if (std::strlen(month) != 3 || !hit || (hit - names) % 3 != 0) return 0;
  return to_unix(y, static_cast<int>(hit - names) / 3 + 1, d, h, mi, sec);
}

bool local_ha_url(const std::string& url) {
  if (url.rfind("http://", 0) != 0) return false;
  const std::string rest = url.substr(7);
  if (rest.empty() || rest.find_first_of("/@?#\\") != std::string::npos) return false;

  std::string host = rest;
  const size_t colon = rest.rfind(':');
  if (colon != std::string::npos) {
    host = rest.substr(0, colon);
    const std::string port = rest.substr(colon + 1);
    if (port.empty() || port.size() > 5) return false;
    int value = 0;
    for (char c : port) {
      if (c < '0' || c > '9') return false;
      value = value * 10 + (c - '0');
    }
    if (value < 1 || value > 65535) return false;
  }
  if (host.empty()) return false;
  if (is_private_ipv4(host)) return true;
  if (host.size() < 7 || host.compare(host.size() - 6, 6, ".local") != 0) return false;
  if (host.front() == '.' || host.front() == '-' || host[host.size() - 7] == '.') return false;
  for (char c : host) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
    if (!ok) return false;
  }
  return host.find("..") == std::string::npos;
}

std::string plex_thumb_url(const std::string& picture, int size) {
  // ...&cache=https://192-168-1-2.<hash>.plex.direct:32400/library/...?X-Plex-Token=...
  const std::string domain = ".plex.direct:";
  size_t dom = picture.find(domain);
  size_t cache = picture.find("cache=http");
  if (dom == std::string::npos || cache == std::string::npos) return "";

  size_t host = picture.find("://", cache) + 3;
  size_t dot = picture.find('.', host);
  size_t path = picture.find('/', dom);
  size_t query = picture.find("?X-Plex-Token=", dom);
  if (dot == std::string::npos || dot > dom || path == std::string::npos ||
      query == std::string::npos || path > query) {
    return "";
  }
  std::string ip = picture.substr(host, dot - host);
  for (char& c : ip) {
    if (c == '-') c = '.';
  }
  // The Plex token goes over plain http, so only to a server on the home network
  if (!is_private_ipv4(ip)) return "";
  const std::string port = picture.substr(dom + domain.size(), path - dom - domain.size());
  std::string token = picture.substr(query + 14);
  token = token.substr(0, token.find('&'));
  const std::string px = std::to_string(size);
  return "http://" + ip + ":" + port + "/photo/:/transcode?width=" + px + "&height=" + px +
         "&url=" + picture.substr(path, query - path) + "&X-Plex-Token=" + token;
}

}  // namespace knob::ha
