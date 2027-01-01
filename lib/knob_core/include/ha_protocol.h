#pragma once

#include <cstdint>
#include <string>

// Optional "TV box" support: any Home Assistant media player behind the soundbar.
namespace knob::ha {

// Which command names the box's remote entity understands.
enum class BoxType : uint8_t { None = 0, AppleTv, AndroidTv, Roku };

BoxType parse_box_type(const std::string& name);  // "apple_tv", "android_tv", "roku"

// What the player reports. Some apps (Netflix) fill in only state and app.
struct BoxState {
  bool valid = false;
  std::string state;
  std::string app;
  std::string title;
  std::string picture;  // path on the Home Assistant server
  int duration_sec = 0;
  int position_sec = 0;

  bool active() const {
    return valid && (state == "playing" || state == "paused" || (state == "idle" && !app.empty()));
  }
  bool playing() const { return state == "playing"; }
};

enum class BoxKey : int {
  PlayPause = 0,
  SkipBack,
  SkipForward,
  Up,
  Down,
  Left,
  Right,
  Select,
  Back,
  Home,
};

// Command for remote.send_command, or nullptr if this box has no such key.
// PlayPause is always nullptr: it goes through media_player.media_play_pause.
const char* box_command(BoxType type, BoxKey key);

// Reads GET /api/states/<player>. `now` is Unix time, used to advance the
// position of something that is playing; pass 0 if unknown.
BoxState parse_box_state(const std::string& json, int64_t now);

// "domain.object_id" with only the characters Home Assistant allows.
bool valid_entity_id(const std::string& id, const std::string& domain);

int64_t parse_iso8601(const std::string& s);    // 0 if malformed
int64_t parse_http_date(const std::string& s);  // 0 if malformed

// Plex posters proxied by Home Assistant can be several MB. If the picture is a
// Plex one, returns a URL asking Plex itself for a small copy; else "".
std::string plex_thumb_url(const std::string& picture, int size);

// True for http:// plus a private IPv4 address or a .local name, with an optional port.
bool local_ha_url(const std::string& url);

}  // namespace knob::ha
