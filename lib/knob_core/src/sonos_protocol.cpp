#include "sonos_protocol.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace knob::sonos {

std::string xml_extract_tag(const std::string& xml, const std::string& tag) {
  std::string open_prefix = "<" + tag;
  size_t pos = xml.find(open_prefix);
  while (pos != std::string::npos) {
    size_t after = pos + open_prefix.size();
    if (after < xml.size() && (xml[after] == '>' || xml[after] == ' ' || xml[after] == '/')) {
      size_t open_end = xml.find('>', after);
      if (open_end == std::string::npos) return "";
      if (xml[open_end - 1] == '/') return "";  // self-closing
      std::string close_tag = "</" + tag + ">";
      size_t close_pos = xml.find(close_tag, open_end + 1);
      if (close_pos == std::string::npos) return "";
      return xml.substr(open_end + 1, close_pos - (open_end + 1));
    }
    pos = xml.find(open_prefix, after);
  }
  return "";
}

std::string xml_extract_attr(const std::string& element, const std::string& attr) {
  std::string key = attr + "=\"";
  size_t pos = element.find(key);
  if (pos == std::string::npos) return "";
  pos += key.size();
  size_t end = element.find('"', pos);
  if (end == std::string::npos) return "";
  return element.substr(pos, end - pos);
}

std::string xml_unescape(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '&') {
      if (s.compare(i, 4, "&lt;") == 0) {
        out.push_back('<');
        i += 3;
      } else if (s.compare(i, 4, "&gt;") == 0) {
        out.push_back('>');
        i += 3;
      } else if (s.compare(i, 5, "&amp;") == 0) {
        out.push_back('&');
        i += 4;
      } else if (s.compare(i, 6, "&quot;") == 0) {
        out.push_back('"');
        i += 5;
      } else if (s.compare(i, 6, "&apos;") == 0) {
        out.push_back('\'');
        i += 5;
      } else {
        out.push_back(s[i]);
      }
    } else {
      out.push_back(s[i]);
    }
  }
  return out;
}

std::string xml_escape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 16);
  for (char c : s) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&apos;"; break;
      default: out.push_back(c); break;
    }
  }
  return out;
}

bool is_ipv4(const std::string& s) {
  int a, b, c, d, used = 0;
  return s.size() <= 15 && s.find_first_not_of("0123456789.") == std::string::npos &&
         std::sscanf(s.c_str(), "%3d.%3d.%3d.%3d%n", &a, &b, &c, &d, &used) == 4 &&
         used == static_cast<int>(s.size()) && a < 256 && b < 256 && c < 256 && d < 256;
}

bool is_fetchable_url(const std::string& url) {
  if (url.size() > 2048) return false;
  if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) return false;
  for (unsigned char c : url) {
    if (c <= 0x20 || c == 0x7F) return false;
  }
  return true;
}

std::string truncate_utf8(std::string s, size_t max_bytes) {
  if (s.size() <= max_bytes) return s;
  while (max_bytes > 0 && (static_cast<unsigned char>(s[max_bytes]) & 0xC0) == 0x80) --max_bytes;
  s.resize(max_bytes);
  return s;
}

int parse_hms_to_seconds(const std::string& hms) {
  if (hms.size() > 9) return 0;  // "999:59:59"; anything longer could overflow
  int h = 0, m = 0, s = 0;
  if (std::sscanf(hms.c_str(), "%d:%d:%d", &h, &m, &s) == 3) {
    return std::max(0, h * 3600 + m * 60 + s);
  }
  if (std::sscanf(hms.c_str(), "%d:%d", &m, &s) == 2) {
    return std::max(0, m * 60 + s);
  }
  return 0;
}

std::string format_mm_ss(int seconds) {
  if (seconds < 0) seconds = 0;
  int m = seconds / 60;
  int s = seconds % 60;
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
  return std::string(buf);
}

std::string build_soap_envelope(const std::string& service_urn,
                                const std::string& action,
                                const std::string& body_xml) {
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
         "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
         "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
         "<s:Body><u:" + action + " xmlns:u=\"" + service_urn + "\">" +
         body_xml +
         "</u:" + action + "></s:Body></s:Envelope>";
}

std::string build_get_volume_body() {
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:RenderingControl:1", "GetVolume",
      "<InstanceID>0</InstanceID><Channel>Master</Channel>");
}

std::string build_set_volume_body(int volume) {
  int v = std::max(0, std::min(100, volume));
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:RenderingControl:1", "SetVolume",
      "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>" +
          std::to_string(v) + "</DesiredVolume>");
}

std::string build_get_mute_body() {
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:RenderingControl:1", "GetMute",
      "<InstanceID>0</InstanceID><Channel>Master</Channel>");
}

std::string build_set_mute_body(bool mute) {
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:RenderingControl:1", "SetMute",
      "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredMute>" +
          std::string(mute ? "1" : "0") + "</DesiredMute>");
}

std::string build_set_eq_body(const std::string& eq_type, int value) {
  int v = std::max(-15, std::min(15, value));
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:RenderingControl:1", "SetEQ",
      "<InstanceID>0</InstanceID><EQType>" + eq_type + "</EQType><DesiredValue>" +
          std::to_string(v) + "</DesiredValue>");
}

std::string build_get_eq_body(const std::string& eq_type) {
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:RenderingControl:1", "GetEQ",
      "<InstanceID>0</InstanceID><EQType>" + eq_type + "</EQType>");
}

std::string build_transport_action_body(const std::string& action) {
  std::string inner = "<InstanceID>0</InstanceID>";
  if (action == "Play") {
    inner += "<Speed>1</Speed>";
  }
  return build_soap_envelope("urn:schemas-upnp-org:service:AVTransport:1", action, inner);
}

std::string build_get_zone_group_state_body() {
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:ZoneGroupTopology:1", "GetZoneGroupState", "");
}

std::string build_browse_favorites_body(int count) {
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:ContentDirectory:1", "Browse",
      "<ObjectID>FV:2</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag>"
      "<Filter>*</Filter><StartingIndex>0</StartingIndex><RequestedCount>" +
          std::to_string(count) + "</RequestedCount><SortCriteria></SortCriteria>");
}

std::string build_set_av_transport_uri_body(const std::string& uri, const std::string& metadata) {
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:AVTransport:1", "SetAVTransportURI",
      "<InstanceID>0</InstanceID><CurrentURI>" + xml_escape(uri) +
          "</CurrentURI><CurrentURIMetaData>" + xml_escape(metadata) + "</CurrentURIMetaData>");
}

std::string build_add_uri_to_queue_body(const std::string& uri, const std::string& metadata) {
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:AVTransport:1", "AddURIToQueue",
      "<InstanceID>0</InstanceID><EnqueuedURI>" + xml_escape(uri) +
          "</EnqueuedURI><EnqueuedURIMetaData>" + xml_escape(metadata) +
          "</EnqueuedURIMetaData><DesiredFirstTrackNumberEnqueued>0</DesiredFirstTrackNumberEnqueued>"
          "<EnqueueAsNext>0</EnqueueAsNext>");
}

std::string build_remove_all_tracks_body() {
  return build_soap_envelope("urn:schemas-upnp-org:service:AVTransport:1",
                             "RemoveAllTracksFromQueue", "<InstanceID>0</InstanceID>");
}

std::string build_become_standalone_body() {
  return build_soap_envelope("urn:schemas-upnp-org:service:AVTransport:1",
                             "BecomeCoordinatorOfStandaloneGroup", "<InstanceID>0</InstanceID>");
}

std::string build_seek_track_body(int track_nr) {
  return build_soap_envelope(
      "urn:schemas-upnp-org:service:AVTransport:1", "Seek",
      "<InstanceID>0</InstanceID><Unit>TRACK_NR</Unit><Target>" + std::to_string(track_nr) +
          "</Target>");
}

int parse_current_volume(const std::string& soap_xml, int fallback) {
  std::string val = xml_extract_tag(soap_xml, "CurrentVolume");
  if (val.empty()) return fallback;
  return std::max(0, std::min(100, std::atoi(val.c_str())));
}

bool parse_current_mute(const std::string& soap_xml, bool fallback) {
  std::string val = xml_extract_tag(soap_xml, "CurrentMute");
  if (val.empty()) return fallback;
  return val == "1" || val == "true" || val == "TRUE";
}

int parse_current_eq(const std::string& soap_xml, int fallback) {
  std::string val = xml_extract_tag(soap_xml, "CurrentValue");
  if (val.empty()) return fallback;
  return std::max(-15, std::min(15, std::atoi(val.c_str())));
}

std::string parse_transport_state(const std::string& soap_xml) {
  return xml_extract_tag(soap_xml, "CurrentTransportState");
}

namespace {
constexpr size_t kMaxText = 200;  // longer titles only slow the screen down
constexpr size_t kMaxFavorites = 16;
constexpr size_t kMaxRooms = 32;  // Sonos allows 32 products in a system
}  // namespace

TrackMeta parse_position_info(const std::string& soap_xml, const std::string& speaker_ip) {
  TrackMeta meta;
  meta.duration = xml_extract_tag(soap_xml, "TrackDuration");
  meta.rel_time = xml_extract_tag(soap_xml, "RelTime");
  meta.duration_sec = parse_hms_to_seconds(meta.duration);
  meta.rel_time_sec = parse_hms_to_seconds(meta.rel_time);
  meta.track_uri = xml_extract_tag(soap_xml, "TrackURI");
  meta.is_tv = meta.track_uri.rfind("x-sonos-htastream:", 0) == 0;

  std::string didl_escaped = xml_extract_tag(soap_xml, "TrackMetaData");
  if (!didl_escaped.empty() && didl_escaped != "NOT_IMPLEMENTED") {
    std::string didl = xml_unescape(didl_escaped);
    meta.title = truncate_utf8(xml_unescape(xml_extract_tag(didl, "dc:title")), kMaxText);
    meta.artist = truncate_utf8(xml_unescape(xml_extract_tag(didl, "dc:creator")), kMaxText);
    meta.album = truncate_utf8(xml_unescape(xml_extract_tag(didl, "upnp:album")), kMaxText);
    std::string art = xml_unescape(xml_extract_tag(didl, "upnp:albumArtURI"));
    if (!art.empty() && art[0] == '/' && !speaker_ip.empty()) {
      meta.album_art_uri = "http://" + speaker_ip + ":1400" + art;
    } else {
      meta.album_art_uri = art;
    }
  }
  return meta;
}

std::string parse_tv_format(const std::string& soap_xml) {
  const unsigned long code =
      std::strtoul(xml_extract_tag(soap_xml, "HTAudioIn").c_str(), nullptr, 10);
  // Short codes without a channel layout
  if (code == 2) return "Stereo";
  if (code == 7) return "Dolby 2.0";
  if (code == 18) return "Dolby 5.1";

  // Low 16 bits: codec. Top byte: main channels. Next four bits: subwoofer channels.
  const char* codec = nullptr;
  switch (code & 0xFFFF) {
    case 59: case 61: case 63: return "Dolby Atmos";
    case 2: case 62: codec = "PCM"; break;
    case 56: case 57: codec = "Dolby"; break;
    case 58: codec = "Dolby Digital+"; break;
    case 60: codec = "Dolby TrueHD"; break;
    case 64: codec = "AAC"; break;
    case 65: case 66: case 67: codec = "DTS"; break;
    default: return "";
  }
  const unsigned long mains = (code >> 24) & 0xFF, subs = (code >> 20) & 0xF;
  if (mains == 0 || mains > 9 || subs > 9) return codec;
  return std::string(codec) + " " + std::to_string(mains) + "." + std::to_string(subs);
}

std::string parse_music_format(const std::string& json) {
  JsonDocument filter;
  filter["currentItem"]["track"]["quality"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, json, DeserializationOption::Filter(filter))) return "";
  JsonObjectConst q = doc["currentItem"]["track"]["quality"];
  if (q["immersive"] | false) return "Dolby Atmos";
  if (!(q["lossless"] | false)) return "";
  const int bits = q["bitDepth"] | 0, rate = q["sampleRate"] | 0;
  if (bits < 8 || bits > 32 || rate < 8000 || rate > 768000) return "Lossless";
  std::string khz = std::to_string(rate / 1000);
  if (rate % 1000 >= 100) khz += "." + std::to_string(rate % 1000 / 100);
  return "Lossless " + std::to_string(bits) + "/" + khz;
}

namespace {
std::string extract_ip_from_location(const std::string& loc) {
  size_t pos = loc.find("://");
  if (pos == std::string::npos) return "";
  pos += 3;
  size_t end = loc.find_first_of(":/", pos);
  std::string host = loc.substr(pos, end == std::string::npos ? end : end - pos);
  return is_ipv4(host) ? host : "";
}
}  // namespace

std::vector<RoomInfo> parse_zone_group_state(const std::string& soap_xml) {
  std::vector<RoomInfo> rooms;
  std::string state_escaped = xml_extract_tag(soap_xml, "ZoneGroupState");
  std::string xml = state_escaped.empty() ? soap_xml : xml_unescape(state_escaped);

  size_t gpos = 0;
  while ((gpos = xml.find("<ZoneGroup ", gpos)) != std::string::npos) {
    size_t gopen_end = xml.find('>', gpos);
    if (gopen_end == std::string::npos) break;
    std::string gheader = xml.substr(gpos, gopen_end - gpos + 1);
    std::string coord_uuid = xml_extract_attr(gheader, "Coordinator");

    size_t gend = xml.find("</ZoneGroup>", gopen_end);
    if (gend == std::string::npos) break;
    std::string gbody = xml.substr(gopen_end + 1, gend - (gopen_end + 1));

    // First pass: find coordinator IP and coordinator room name in this group
    std::string coord_ip;
    std::string coord_name;
    std::vector<RoomInfo> group_rooms;

    size_t mpos = 0;
    while ((mpos = gbody.find("<ZoneGroupMember ", mpos)) != std::string::npos) {
      size_t mend = gbody.find('>', mpos);
      if (mend == std::string::npos) break;
      std::string mtag = gbody.substr(mpos, mend - mpos + 1);
      bool self_closing = (mend > mpos && gbody[mend - 1] == '/');
      std::string msub;
      if (!self_closing) {
        size_t mclose = gbody.find("</ZoneGroupMember>", mend);
        if (mclose != std::string::npos) {
          msub = gbody.substr(mend + 1, mclose - (mend + 1));
          mpos = mclose + 18;
        } else {
          mpos = mend + 1;
        }
      } else {
        mpos = mend + 1;
      }

      // Skip invisible members (Sub, bonded surrounds, right stereo pair speaker)
      if (xml_extract_attr(mtag, "Invisible") == "1") continue;

      std::string uuid = xml_extract_attr(mtag, "UUID");
      std::string name = xml_unescape(xml_extract_attr(mtag, "ZoneName"));
      std::string ip = extract_ip_from_location(xml_extract_attr(mtag, "Location"));
      if (name.empty() || ip.empty()) continue;

      RoomInfo r;
      r.name = name;
      r.ip = ip;
      // Check HTSatChanMapSet / Satellite children for Sub (:SW) and Surrounds (:LR / :RR)
      std::string htmap = xml_extract_attr(mtag, "HTSatChanMapSet");
      if (htmap.empty()) htmap = xml_extract_attr(mtag, "HTChanMapSet");
      if (htmap.find(":SW") != std::string::npos || msub.find(":SW") != std::string::npos ||
          htmap.find("SW,SW") != std::string::npos) {
        r.has_sub = true;
      }
      if (htmap.find(":LR") != std::string::npos || htmap.find(":RR") != std::string::npos ||
          msub.find(":LR") != std::string::npos || msub.find(":RR") != std::string::npos) {
        r.has_surround = true;
      }
      if (uuid == coord_uuid) {
        coord_ip = ip;
        coord_name = name;
      }
      if (!r.ip.empty() && rooms.size() + group_rooms.size() < kMaxRooms) {
        group_rooms.push_back(std::move(r));
      }
    }

    for (auto& r : group_rooms) {
      r.coordinator_ip = coord_ip.empty() ? r.ip : coord_ip;
      r.coordinator_uuid = coord_uuid;
      if (!coord_name.empty() && r.name != coord_name) {
        r.grouped_with = coord_name;
      }
      rooms.push_back(std::move(r));
    }
    gpos = gend + 12;
  }

  return rooms;
}

std::vector<FavoriteItem> parse_favorites(const std::string& soap_xml) {
  std::vector<FavoriteItem> out;
  std::string result_escaped = xml_extract_tag(soap_xml, "Result");
  std::string didl = result_escaped.empty() ? soap_xml : xml_unescape(result_escaped);

  size_t pos = 0;
  while ((pos = didl.find("<item", pos)) != std::string::npos && out.size() < kMaxFavorites) {
    size_t open_end = didl.find('>', pos);
    if (open_end == std::string::npos) break;
    size_t close = didl.find("</item>", open_end);
    if (close == std::string::npos) break;
    std::string item = didl.substr(open_end + 1, close - (open_end + 1));
    pos = close + 7;

    std::string title = xml_unescape(xml_extract_tag(item, "dc:title"));
    std::string uri = xml_unescape(xml_extract_tag(item, "res"));
    std::string res_md = xml_unescape(xml_extract_tag(item, "r:resMD"));
    if (title.empty() || uri.empty()) continue;

    FavoriteItem fav;
    fav.title = std::move(title);
    fav.uri = std::move(uri);
    fav.res_md = std::move(res_md);
    fav.is_container = (fav.uri.rfind("x-rincon-cpcontainer:", 0) == 0 ||
                        fav.uri.rfind("x-rincon-playlist:", 0) == 0);
    out.push_back(std::move(fav));
  }
  return out;
}

bool parse_png_dimensions(const uint8_t* data, size_t len, uint32_t* out_w, uint32_t* out_h) {
  if (len < 24 || data[0] != 0x89 || data[1] != 'P' || data[12] != 'I' || data[13] != 'H') {
    return false;
  }
  auto be32 = [data](size_t i) {
    return (uint32_t{data[i]} << 24) | (uint32_t{data[i + 1]} << 16) |
           (uint32_t{data[i + 2]} << 8) | data[i + 3];
  };
  *out_w = be32(16);
  *out_h = be32(20);
  return true;
}

bool parse_jpeg_dimensions(const uint8_t* data, size_t len, int* out_w, int* out_h) {
  if (!data || len < 12 || data[0] != 0xFF || data[1] != 0xD8) return false;
  size_t i = 2;
  while (i + 8 < len) {
    if (data[i] != 0xFF) return false;
    while (i < len && data[i] == 0xFF) ++i;
    if (i >= len) return false;
    uint8_t marker = data[i++];
    if (marker == 0xD9 || marker == 0xDA) return false;  // EOI or SOS
    if (i + 2 > len) return false;
    uint16_t seg_len = (static_cast<uint16_t>(data[i]) << 8) | data[i + 1];
    if (seg_len < 2 || i + seg_len > len) return false;
    if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) {
      if (i + 7 > len) return false;
      int h = (static_cast<int>(data[i + 3]) << 8) | data[i + 4];
      int w = (static_cast<int>(data[i + 5]) << 8) | data[i + 6];
      if (w > 0 && h > 0) {
        *out_w = w;
        *out_h = h;
        return true;
      }
      return false;
    }
    i += seg_len;
  }
  return false;
}

}  // namespace knob::sonos
