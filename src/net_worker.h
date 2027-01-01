#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ha_protocol.h"
#include "knob_state.h"
#include "sonos_protocol.h"

// Runs all Sonos network traffic on a background task so touch, knob and screen
// never wait for a speaker to answer.
namespace net_worker {

enum class Kind : uint8_t { Discover, Refresh, Action, Scan };

struct Job {
  Kind kind = Kind::Refresh;
  std::string key;  // coalescing key, see knob::JobQueue
  uint32_t epoch = 0;
  knob::ActionType action = knob::ActionType::None;
  int value = 0;
  knob::RoomInfo room;
  bool quick = false;  // Refresh: the speaker only, no picture or TV box
  knob::RoomInfo target;  // ToggleGroupRoom
  std::vector<knob::RoomInfo> rooms;  // Scan
  knob::sonos::FavoriteItem favorite;
  std::string known_art_url;  // Refresh: art already on screen
};

struct Result {
  Kind kind = Kind::Refresh;
  uint32_t epoch = 0;
  knob::ActionType action = knob::ActionType::None;
  bool ok = false;
  std::vector<knob::RoomInfo> rooms;
  std::vector<knob::sonos::FavoriteItem> favorites;
  knob::RoomInfo room;
  knob::sonos::TrackMeta meta;
  bool art_changed = false;
  std::string art_url;
  std::vector<uint8_t> art;
  knob::ha::BoxState box;
};

void begin();
void post(Job job);
// Non-blocking. Returns false when nothing has finished.
bool take_result(Result* out);

}  // namespace net_worker
