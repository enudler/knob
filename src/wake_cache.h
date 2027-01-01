#pragma once

#include <vector>

#include "knob_state.h"

// The room list as it was when the board went to sleep, so a wake can draw the
// screen before the network is up. Lost on power loss and restarts.
namespace wake_cache {

void save(const std::vector<knob::RoomInfo>& rooms, int active);
bool load(std::vector<knob::RoomInfo>* rooms, int* active);

}  // namespace wake_cache
