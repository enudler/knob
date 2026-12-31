#include "sonos_client.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <esp_attr.h>

#include "diag.h"
#include "http_body.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <WiFiUdp.h>

namespace sonos_client {

namespace {

// Survives deep sleep, so a wake can skip the ~2 s SSDP search.
RTC_DATA_ATTR char g_seed_ip[16] = "";

struct Service {
  const char* path;
  const char* urn;
};
constexpr Service kRendering{"/MediaRenderer/RenderingControl/Control",
                             "urn:schemas-upnp-org:service:RenderingControl:1"};
constexpr Service kTransport{"/MediaRenderer/AVTransport/Control",
                             "urn:schemas-upnp-org:service:AVTransport:1"};
constexpr Service kTopology{"/ZoneGroupTopology/Control",
                            "urn:schemas-upnp-org:service:ZoneGroupTopology:1"};
constexpr Service kContent{"/MediaServer/ContentDirectory/Control",
                           "urn:schemas-upnp-org:service:ContentDirectory:1"};

constexpr Service kDevice{"/DeviceProperties/Control",
                          "urn:schemas-upnp-org:service:DeviceProperties:1"};

// Music quality of the last track looked up. Only the network task touches it.
struct {
  std::string track;  // coordinator + track URI
  std::string format;
  int tries = 0;
} g_quality;

std::string soap_post(const std::string& ip, const Service& service, const char* action,
                      const std::string& body, int timeout_ms = 2500) {
  if (ip.empty() || WiFi.status() != WL_CONNECTED) return "";

  HTTPClient http;
  String url = String("http://") + ip.c_str() + ":1400" + service.path;
  http.setTimeout(timeout_ms);
  http.setReuse(false);
  if (!http.begin(url)) return "";

  String soap_action = String("\"") + service.urn + "#" + action + "\"";
  http.addHeader("Content-Type", "text/xml; charset=\"utf-8\"");
  http.addHeader("SOAPACTION", soap_action);

  int code = http.POST(reinterpret_cast<uint8_t*>(const_cast<char*>(body.data())), body.size());
  std::string resp;
  if (code == 200) {
    if (!read_http_body(http, resp, 256 * 1024, timeout_ms + 5000)) resp.clear();
  } else {
    Serial.printf("[SONOS] %s %s -> HTTP %d\n", ip.c_str(), action, code);
  }
  http.end();
  return resp;
}

// Transport commands go to the group's coordinator
const std::string& coordinator(const knob::RoomInfo& room) {
  return room.coordinator_ip.empty() ? room.ip : room.coordinator_ip;
}

std::string ssdp_find_any_sonos_ip(uint32_t listen_ms = 1800) {
  WiFiUDP udp;
  if (!udp.begin(0)) return "";

  const char* req =
      "M-SEARCH * HTTP/1.1\r\n"
      "HOST: 239.255.255.250:1900\r\n"
      "MAN: \"ssdp:discover\"\r\n"
      "MX: 1\r\n"
      "ST: urn:schemas-upnp-org:device:ZonePlayer:1\r\n\r\n";

  IPAddress mcast(239, 255, 255, 250);
  for (int i = 0; i < 2; ++i) {
    udp.beginPacket(mcast, 1900);
    udp.write(reinterpret_cast<const uint8_t*>(req), strlen(req));
    udp.endPacket();
    delay(60);
  }

  std::string found_ip;
  uint32_t t0 = millis();
  char buf[512];
  while (millis() - t0 < listen_ms) {
    int pkt = udp.parsePacket();
    if (pkt > 0) {
      int n = udp.read(buf, sizeof(buf) - 1);
      if (n > 0) {
        buf[n] = '\0';
        if (strstr(buf, "Sonos") || strstr(buf, "ZonePlayer")) {
          found_ip = udp.remoteIP().toString().c_str();
          Serial.printf("[SONOS] SSDP found speaker at %s\n", found_ip.c_str());
          break;
        }
      }
    }
    delay(20);
  }
  udp.stop();
  return found_ip;
}

}  // namespace

std::vector<knob::RoomInfo> discover_rooms() {
  auto body = knob::sonos::build_get_zone_group_state_body();
  auto topology = [&body](const std::string& ip, int timeout_ms) {
    return soap_post(ip, kTopology, "GetZoneGroupState",
                     body, timeout_ms);
  };

  std::string resp;
  if (g_seed_ip[0] != '\0') resp = topology(g_seed_ip, 1200);
  if (resp.empty()) {
    std::string seed_ip = ssdp_find_any_sonos_ip();
    if (seed_ip.empty()) {
      Serial.println("[SONOS] SSDP found no Sonos speakers.");
      return {};
    }
    resp = topology(seed_ip, 4000);
    if (resp.empty()) return {};
    snprintf(g_seed_ip, sizeof(g_seed_ip), "%s", seed_ip.c_str());
  }

  auto rooms = knob::sonos::parse_zone_group_state(resp);
  Serial.printf("[SONOS] Topology parsed %d rooms.\n", static_cast<int>(rooms.size()));
  for (auto& r : rooms) {
    // Quick volume fetch per room
    auto vresp = soap_post(r.ip, kRendering, "GetVolume",
                           knob::sonos::build_get_volume_body(), 1500);
    int vol = knob::sonos::parse_current_volume(vresp, -1);
    if (vol >= 0) r.volume = vol;

    auto tresp = soap_post(r.coordinator_ip, kTransport, "GetTransportInfo",
                           knob::sonos::build_transport_action_body("GetTransportInfo"), 1500);
    r.is_playing = (knob::sonos::parse_transport_state(tresp) == "PLAYING");
  }
  return rooms;
}

bool refresh_room(knob::RoomInfo& room, knob::sonos::TrackMeta* out_meta,
                  const std::function<bool()>& should_abort) {
  if (room.ip.empty() || WiFi.status() != WL_CONNECTED) return false;
  auto aborted = [&should_abort]() { return should_abort && should_abort(); };
  const std::string& coord = coordinator(room);

  // Volume
  auto vresp = soap_post(room.ip, kRendering, "GetVolume",
                         knob::sonos::build_get_volume_body(), 1500);
  int vol = knob::sonos::parse_current_volume(vresp, -1);
  if (vol >= 0) room.volume = vol;

  if (aborted()) return false;
  // Mute
  auto mresp = soap_post(room.ip, kRendering, "GetMute",
                         knob::sonos::build_get_mute_body(), 1500);
  if (!mresp.empty()) {
    room.is_muted = knob::sonos::parse_current_mute(mresp, room.is_muted);
  }

  if (aborted()) return false;
  auto read_switch = [&room](const char* eq_type, bool current) {
    auto resp = soap_post(room.ip, kRendering, "GetEQ",
                          knob::sonos::build_get_eq_body(eq_type), 1500);
    return knob::sonos::parse_current_eq(resp, current ? 1 : 0) != 0;
  };

  // Sub & Surround EQ if this room has them
  if (room.has_sub) room.sub_on = read_switch("SubEnable", room.sub_on);
  if (room.has_surround) room.surround_on = read_switch("SurroundEnable", room.surround_on);
  if (room.has_sub) {
    auto sresp = soap_post(room.ip, kRendering, "GetEQ",
                           knob::sonos::build_get_eq_body("SubGain"), 1500);
    if (!sresp.empty()) room.sub_level = knob::sonos::parse_current_eq(sresp, room.sub_level);
  }
  if (room.has_surround) {
    auto sresp = soap_post(room.ip, kRendering, "GetEQ",
                           knob::sonos::build_get_eq_body("SurroundLevel"), 1500);
    if (!sresp.empty()) {
      room.surround_level = knob::sonos::parse_current_eq(sresp, room.surround_level);
    }
  }

  if (aborted()) return false;
  // Transport state
  auto tresp = soap_post(coord, kTransport, "GetTransportInfo",
                         knob::sonos::build_transport_action_body("GetTransportInfo"), 1500);
  if (!tresp.empty()) {
    room.is_playing = (knob::sonos::parse_transport_state(tresp) == "PLAYING");
  }

  if (aborted()) return false;
  // Track position + metadata
  auto presp = soap_post(coord, kTransport, "GetPositionInfo",
                         knob::sonos::build_transport_action_body("GetPositionInfo"), 2000);
  if (!presp.empty()) {
    auto meta = knob::sonos::parse_position_info(presp, coord);
    room.track_title = meta.title;
    room.track_artist = meta.artist;
    if (out_meta) *out_meta = meta;
    // Only the soundbar itself has these, not a room grouped to it
    room.is_tv = meta.is_tv && coord == room.ip;
    if (room.is_tv && !aborted()) {
      room.night_mode = read_switch("NightMode", room.night_mode);
      room.speech_on = read_switch("DialogLevel", room.speech_on);
    }
    if (room.is_tv) {
      room.format = knob::sonos::parse_tv_format(
          soap_post(room.ip, kDevice, "GetZoneInfo",
                    knob::sonos::build_soap_envelope(kDevice.urn, "GetZoneInfo", ""), 1500));
    } else {
      room.format = g_quality.track == coord + meta.track_uri ? g_quality.format : "";
    }
    return true;
  }
  return !vresp.empty();
}

void lookup_music_format(knob::RoomInfo& room, const std::string& track_uri) {
  if (room.is_tv || !room.is_playing || track_uri.empty()) return;
  const std::string& coord = coordinator(room);
  if (g_quality.track != coord + track_uri) g_quality = {coord + track_uri, "", 0};
  if (!g_quality.format.empty() || g_quality.tries >= 3) return;
  ++g_quality.tries;

  // The speaker's local HTTPS interface. Undocumented: the key is the fixed
  // placeholder every local client sends, not a secret, and the certificate is
  // signed by Sonos itself. Without an answer the badge simply stays hidden.
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(3000);
  http.setTimeout(3000);
  if (!http.begin(client, ("https://" + coord +
                           ":1443/api/v1/groups/local/playbackMetadata").c_str())) {
    return;
  }
  http.addHeader("X-Sonos-Api-Key", "123e4567-e89b-12d3-a456-426655440000");
  const uint32_t t0 = millis();
  const int code = http.GET();
  std::string body;
  if (code == 200 && read_http_body(http, body, 32 * 1024, 4000)) {
    g_quality.format = knob::sonos::parse_music_format(body);
  }
  http.end();
  diag::note("music_format", "HTTP " + std::to_string(code) + ", " +
                                 (g_quality.format.empty() ? "none" : g_quality.format) + ", " +
                                 std::to_string(millis() - t0) + " ms");
  room.format = g_quality.format;
}

bool scan_playing(std::vector<knob::RoomInfo>& rooms, const std::function<bool()>& should_abort) {
  for (auto& r : rooms) {
    if (should_abort && should_abort()) return false;
    const std::string& coord = coordinator(r);
    auto state = soap_post(coord, kTransport, "GetTransportInfo",
                           knob::sonos::build_transport_action_body("GetTransportInfo"), 1500);
    r.is_playing = knob::sonos::parse_transport_state(state) == "PLAYING";
    r.is_tv = false;
    if (!r.is_playing || coord != r.ip) continue;
    auto pos = soap_post(coord, kTransport, "GetPositionInfo",
                         knob::sonos::build_transport_action_body("GetPositionInfo"), 2000);
    r.is_tv = knob::sonos::parse_position_info(pos, coord).is_tv;
  }
  return true;
}

namespace {
bool set_eq(const knob::RoomInfo& room, const char* eq_type, int value) {
  return !soap_post(room.ip, kRendering, "SetEQ", knob::sonos::build_set_eq_body(eq_type, value))
              .empty();
}
}  // namespace

bool set_switch(const knob::RoomInfo& room, const char* eq_type, bool on) {
  return set_eq(room, eq_type, on ? 1 : 0);
}

bool set_volume(const knob::RoomInfo& room, int volume) {
  return !soap_post(room.ip, kRendering, "SetVolume",
                    knob::sonos::build_set_volume_body(volume))
              .empty();
}

bool set_mute(const knob::RoomInfo& room, bool mute) {
  return !soap_post(room.ip, kRendering, "SetMute",
                    knob::sonos::build_set_mute_body(mute))
              .empty();
}

bool set_sub_level(const knob::RoomInfo& room, int level) {
  return set_eq(room, "SubGain", level);
}

bool set_surround_level(const knob::RoomInfo& room, int level) {
  return set_eq(room, "SurroundLevel", level);
}

namespace {
bool transport(const knob::RoomInfo& room, const char* action) {
  return !soap_post(coordinator(room), kTransport, action,
                    knob::sonos::build_transport_action_body(action))
              .empty();
}
}  // namespace

bool play(const knob::RoomInfo& room) { return transport(room, "Play"); }
bool pause(const knob::RoomInfo& room) { return transport(room, "Pause"); }
bool next_track(const knob::RoomInfo& room) { return transport(room, "Next"); }
bool prev_track(const knob::RoomInfo& room) { return transport(room, "Previous"); }

std::vector<knob::sonos::FavoriteItem> fetch_favorites(const std::string& speaker_ip) {
  auto resp = soap_post(speaker_ip, kContent, "Browse",
                        knob::sonos::build_browse_favorites_body(16), 4000);
  if (resp.empty()) return {};
  auto favs = knob::sonos::parse_favorites(resp);
  Serial.printf("[SONOS] Loaded %d playable favorites.\n", static_cast<int>(favs.size()));
  return favs;
}

bool play_favorite(const knob::RoomInfo& room, const knob::sonos::FavoriteItem& fav) {
  const std::string& coord = coordinator(room);
  Serial.printf("[SONOS] Playing favorite '%s' on %s (container=%d)\n",
                fav.title.c_str(), room.name.c_str(), fav.is_container ? 1 : 0);
  if (fav.is_container && !room.coordinator_uuid.empty()) {
    soap_post(coord, kTransport, "RemoveAllTracksFromQueue",
              knob::sonos::build_remove_all_tracks_body(), 3000);
    // Large Apple Music / Spotify playlists can take 4-8s for Sonos to fetch from cloud
    auto added = soap_post(coord, kTransport, "AddURIToQueue",
                           knob::sonos::build_add_uri_to_queue_body(fav.uri, fav.res_md), 10000);
    if (!added.empty()) {
      std::string queue_uri = "x-rincon-queue:" + room.coordinator_uuid + "#0";
      soap_post(coord, kTransport, "SetAVTransportURI",
                knob::sonos::build_set_av_transport_uri_body(queue_uri, ""), 3000);
      soap_post(coord, kTransport, "Seek",
                knob::sonos::build_seek_track_body(1), 2500);
      return play(room);
    }
    Serial.println("[SONOS] AddURIToQueue failed, trying direct SetAVTransportURI fallback...");
  }
  auto set_ok = soap_post(coord, kTransport, "SetAVTransportURI",
                          knob::sonos::build_set_av_transport_uri_body(fav.uri, fav.res_md), 6000);
  if (set_ok.empty()) return false;
  return play(room);
}

bool group_room(const knob::RoomInfo& target, const knob::RoomInfo& coordinator) {
  if (target.ip.empty() || coordinator.coordinator_uuid.empty()) return false;
  std::string rincon_uri = "x-rincon:" + coordinator.coordinator_uuid;
  Serial.printf("[SONOS] Grouping '%s' (%s) -> '%s' (%s)\n", target.name.c_str(),
                target.ip.c_str(), coordinator.name.c_str(), rincon_uri.c_str());
  return !soap_post(target.ip, kTransport, "SetAVTransportURI",
                    knob::sonos::build_set_av_transport_uri_body(rincon_uri, ""), 4000)
              .empty();
}

bool ungroup_room(const knob::RoomInfo& target) {
  if (target.ip.empty()) return false;
  Serial.printf("[SONOS] Ungrouping '%s' (%s)\n", target.name.c_str(), target.ip.c_str());
  return !soap_post(target.ip, kTransport,
                    "BecomeCoordinatorOfStandaloneGroup",
                    knob::sonos::build_become_standalone_body(), 4000)
              .empty();
}

bool fetch_album_art(const std::string& url, std::vector<uint8_t>& out_buf, size_t max_bytes) {
  out_buf.clear();
  if (!knob::sonos::is_fetchable_url(url) || WiFi.status() != WL_CONNECTED) return false;

  HTTPClient http;
  WiFiClientSecure secure_client;
  http.setTimeout(8000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  bool begun = false;
  if (url.rfind("https://", 0) == 0) {
    secure_client.setInsecure();  // pictures only, nothing secret is sent
    begun = http.begin(secure_client, url.c_str());
  } else {
    begun = http.begin(url.c_str());
  }
  if (!begun) return false;

  // Power saving makes a large download crawl, so switch it off for this one
  const auto sleep_mode = WiFi.getSleep();
  WiFi.setSleep(false);
  struct Restore {
    wifi_ps_type_t mode;
    ~Restore() { WiFi.setSleep(mode); }
  } restore{sleep_mode};

  const uint32_t t0 = millis();
  const std::string source = url.rfind("https://", 0) == 0          ? "https"
                             : url.find(":1400/") != std::string::npos ? "speaker"
                                                                       : "http";
  int code = http.GET();
  if (code != 200) {
    Serial.printf("[SONOS] Art GET HTTP %d\n", code);
    diag::note("art_download", source + " failed, HTTP " + std::to_string(code));
    http.end();
    return false;
  }

  const int expected = http.getSize();
  const bool ok = read_http_body(http, out_buf, max_bytes, 30000) && !out_buf.empty();
  http.end();
  diag::note("art_download", source + (ok ? " ok, " : " FAILED, ") +
                                 std::to_string(out_buf.size()) + " of " +
                                 std::to_string(expected) + " bytes, " +
                                 std::to_string(millis() - t0) + " ms");
  if (!ok) out_buf.clear();
  return ok;
}

}  // namespace sonos_client
