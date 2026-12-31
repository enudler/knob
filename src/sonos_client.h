#pragma once

#include <functional>
#include <string>
#include <vector>

#include "knob_state.h"
#include "sonos_protocol.h"

namespace sonos_client {

// Discovers Sonos rooms on LAN via SSDP + ZoneGroupTopology.
std::vector<knob::RoomInfo> discover_rooms();

// Fetches playable Sonos Favorites (FV:2) from any speaker IP.
std::vector<knob::sonos::FavoriteItem> fetch_favorites(const std::string& speaker_ip);

// Starts playing a Sonos Favorite (handles both radio streams and playlists/albums via queue).
bool play_favorite(const knob::RoomInfo& room, const knob::sonos::FavoriteItem& fav);

// Multi-room grouping: join target room into coordinator's group, or make it standalone.
bool group_room(const knob::RoomInfo& target, const knob::RoomInfo& coordinator);
bool ungroup_room(const knob::RoomInfo& target);

// Refreshes volume, mute, EQ (Sub/Surround if supported), transport state, and track metadata.
// Returns false early, without finishing, when should_abort() turns true.
bool refresh_room(knob::RoomInfo& room, knob::sonos::TrackMeta* out_meta,
                  const std::function<bool()>& should_abort = nullptr);

// Fills room.format for music. Asks the speaker at most three times per track,
// over HTTPS, which takes a moment: call it once title and art are on screen.
void lookup_music_format(knob::RoomInfo& room, const std::string& track_uri);

// Updates is_playing and is_tv for every room; false if aborted.
bool scan_playing(std::vector<knob::RoomInfo>& rooms, const std::function<bool()>& should_abort);

// Control actions (returns true on HTTP 200).
bool set_volume(const knob::RoomInfo& room, int volume);
bool set_mute(const knob::RoomInfo& room, bool mute);
bool set_sub_level(const knob::RoomInfo& room, int level);
bool set_surround_level(const knob::RoomInfo& room, int level);
// On/off settings: "SubEnable", "SurroundEnable", "NightMode", "DialogLevel".
bool set_switch(const knob::RoomInfo& room, const char* eq_type, bool on);
bool play(const knob::RoomInfo& room);
bool pause(const knob::RoomInfo& room);
bool next_track(const knob::RoomInfo& room);
bool prev_track(const knob::RoomInfo& room);

// Downloads album art JPEG/PNG bytes into out_buf (capped at max_bytes).
bool fetch_album_art(const std::string& url, std::vector<uint8_t>& out_buf, size_t max_bytes = 180000);

}  // namespace sonos_client
