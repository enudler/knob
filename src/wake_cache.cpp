#include "wake_cache.h"

#include <esp_attr.h>

#include <cstdio>
#include <string>

namespace wake_cache {

namespace {

constexpr int kMaxRooms = 8;

struct Room {
  char name[32];
  char ip[16];
  char coordinator_ip[16];
  char coordinator_uuid[40];
  char grouped_with[48];
  char title[64];
  char artist[48];
  bool is_playing, is_muted, has_sub, has_surround, is_tv, sub_on, surround_on, night_mode,
      speech_on;
  int8_t volume, sub_level, surround_level;
};

RTC_DATA_ATTR Room g_rooms[kMaxRooms];
RTC_DATA_ATTR int g_count = 0;
RTC_DATA_ATTR int g_active = 0;

// Cuts on a UTF-8 boundary so a long name never ends in half a character
template <size_t N>
void put(char (&dst)[N], const std::string& src) {
  size_t n = src.size() < N - 1 ? src.size() : N - 1;
  while (n > 0 && n < src.size() && (src[n] & 0xC0) == 0x80) --n;
  snprintf(dst, N, "%.*s", static_cast<int>(n), src.c_str());
}

}  // namespace

void save(const std::vector<knob::RoomInfo>& rooms, int active) {
  g_count = 0;
  for (const auto& r : rooms) {
    if (g_count == kMaxRooms) break;
    Room& c = g_rooms[g_count++];
    put(c.name, r.name);
    put(c.ip, r.ip);
    put(c.coordinator_ip, r.coordinator_ip);
    put(c.coordinator_uuid, r.coordinator_uuid);
    put(c.grouped_with, r.grouped_with);
    put(c.title, r.track_title);
    put(c.artist, r.track_artist);
    c.is_playing = r.is_playing;
    c.is_muted = r.is_muted;
    c.has_sub = r.has_sub;
    c.has_surround = r.has_surround;
    c.is_tv = r.is_tv;
    c.sub_on = r.sub_on;
    c.surround_on = r.surround_on;
    c.night_mode = r.night_mode;
    c.speech_on = r.speech_on;
    c.volume = static_cast<int8_t>(r.volume);
    c.sub_level = static_cast<int8_t>(r.sub_level);
    c.surround_level = static_cast<int8_t>(r.surround_level);
  }
  g_active = active < g_count ? active : 0;
}

bool load(std::vector<knob::RoomInfo>* rooms, int* active) {
  if (g_count <= 0 || g_count > kMaxRooms) return false;
  rooms->clear();
  for (int i = 0; i < g_count; ++i) {
    const Room& c = g_rooms[i];
    knob::RoomInfo r;
    r.name = c.name;
    r.ip = c.ip;
    r.coordinator_ip = c.coordinator_ip;
    r.coordinator_uuid = c.coordinator_uuid;
    r.grouped_with = c.grouped_with;
    r.track_title = c.title;
    r.track_artist = c.artist;
    r.is_playing = c.is_playing;
    r.is_muted = c.is_muted;
    r.has_sub = c.has_sub;
    r.has_surround = c.has_surround;
    r.is_tv = c.is_tv;
    r.sub_on = c.sub_on;
    r.surround_on = c.surround_on;
    r.night_mode = c.night_mode;
    r.speech_on = c.speech_on;
    r.volume = c.volume;
    r.sub_level = c.sub_level;
    r.surround_level = c.surround_level;
    rooms->push_back(std::move(r));
  }
  *active = g_active;
  return true;
}

}  // namespace wake_cache
