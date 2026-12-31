#pragma once

#include <string>
#include <vector>

#include "knob_state.h"

namespace knob::sonos {

struct TrackMeta {
  std::string title;
  std::string artist;
  std::string album;
  std::string album_art_uri;
  std::string track_uri;
  std::string duration;     // "H:MM:SS"
  std::string rel_time;     // "H:MM:SS"
  int duration_sec = 0;
  int rel_time_sec = 0;
  bool is_tv = false;
};

struct FavoriteItem {
  std::string title;
  std::string uri;
  std::string res_md;  // raw unescaped DIDL metadata from <r:resMD>
  bool is_container = false;
};

// Lightweight XML helpers (no DOM allocation overhead).
std::string xml_extract_tag(const std::string& xml, const std::string& tag);
std::string xml_extract_attr(const std::string& element, const std::string& attr);
std::string xml_unescape(const std::string& s);
std::string xml_escape(const std::string& s);
int parse_hms_to_seconds(const std::string& hms);
std::string format_mm_ss(int seconds);

// SOAP request builders.
std::string build_soap_envelope(const std::string& service_urn,
                                const std::string& action,
                                const std::string& body_xml);
std::string build_get_volume_body();
std::string build_set_volume_body(int volume);
std::string build_get_mute_body();
std::string build_set_mute_body(bool mute);
std::string build_set_eq_body(const std::string& eq_type, int value);
std::string build_get_eq_body(const std::string& eq_type);
std::string build_transport_action_body(const std::string& action);
std::string build_get_zone_group_state_body();
std::string build_browse_favorites_body(int count = 16);
std::string build_set_av_transport_uri_body(const std::string& uri, const std::string& metadata);
std::string build_add_uri_to_queue_body(const std::string& uri, const std::string& metadata);
std::string build_remove_all_tracks_body();
std::string build_become_standalone_body();
std::string build_seek_track_body(int track_nr = 1);

// SOAP response parsers.
int parse_current_volume(const std::string& soap_xml, int fallback = -1);
bool parse_current_mute(const std::string& soap_xml, bool fallback = false);
int parse_current_eq(const std::string& soap_xml, int fallback = 0);
std::string parse_transport_state(const std::string& soap_xml);
TrackMeta parse_position_info(const std::string& soap_xml, const std::string& speaker_ip);

// Name of the soundbar's TV input format from GetZoneInfo; empty when silent or unknown.
std::string parse_tv_format(const std::string& soap_xml);
// Music quality from the speaker's local playbackMetadata JSON; empty when not reported.
std::string parse_music_format(const std::string& json);

// Parses GetZoneGroupState SOAP XML into deduplicated rooms (merging Sub/surrounds/stereo pairs).
std::vector<RoomInfo> parse_zone_group_state(const std::string& soap_xml);

// Parses ContentDirectory Browse (FV:2) SOAP XML into playable favorites.
std::vector<FavoriteItem> parse_favorites(const std::string& soap_xml);

// Only an IPv4 literal may become a speaker address.
bool is_ipv4(const std::string& s);
// http(s) with no spaces or control characters, which could smuggle in headers.
bool is_fetchable_url(const std::string& url);
// Cuts at a UTF-8 character boundary.
std::string truncate_utf8(std::string s, size_t max_bytes);

// Reads width/height from a PNG header.
bool parse_png_dimensions(const uint8_t* data, size_t len, uint32_t* out_w, uint32_t* out_h);

// Extracts width/height from a JPEG byte buffer (returns true if SOF marker found).
bool parse_jpeg_dimensions(const uint8_t* data, size_t len, int* out_w, int* out_h);

}  // namespace knob::sonos
