#include "knob_state.h"

#include <algorithm>

#include "ha_protocol.h"

namespace knob {

int KnobState::clamp(int v, int lo, int hi) {
  return std::max(lo, std::min(v, hi));
}

void KnobState::set_rooms(std::vector<RoomInfo> rooms) {
  std::string prev_ip;
  if (auto* cur = active_room()) {
    prev_ip = cur->ip;
  }
  rooms_ = std::move(rooms);
  if (rooms_.empty()) {
    active_room_index_ = 0;
    cursor_room_index_ = 0;
    return;
  }
  if (!prev_ip.empty()) {
    for (size_t i = 0; i < rooms_.size(); ++i) {
      if (rooms_[i].ip == prev_ip) {
        active_room_index_ = static_cast<int>(i);
        cursor_room_index_ = clamp(cursor_room_index_, 0, static_cast<int>(rooms_.size()) - 1);
        return;
      }
    }
  }
  active_room_index_ = clamp(active_room_index_, 0, static_cast<int>(rooms_.size()) - 1);
  cursor_room_index_ = clamp(cursor_room_index_, 0, static_cast<int>(rooms_.size()) - 1);
}

const RoomInfo* KnobState::active_room() const {
  if (rooms_.empty() || active_room_index_ < 0 ||
      active_room_index_ >= static_cast<int>(rooms_.size())) {
    return nullptr;
  }
  return &rooms_[active_room_index_];
}

RoomInfo* KnobState::active_room_mut() {
  if (rooms_.empty() || active_room_index_ < 0 ||
      active_room_index_ >= static_cast<int>(rooms_.size())) {
    return nullptr;
  }
  return &rooms_[active_room_index_];
}

void KnobState::set_screen(Screen s) {
  if (s == Screen::VolumeOverlay && screen_ != Screen::VolumeOverlay) {
    overlay_return_ = screen_ == Screen::TvSound ? screen_ : Screen::NowPlaying;
  }
  screen_ = s;
  if (s == Screen::Rooms) {
    cursor_room_index_ = active_room_index_;
  }
}

void KnobState::select_room(int index) {
  if (rooms_.empty()) return;
  active_room_index_ = clamp(index, 0, static_cast<int>(rooms_.size()) - 1);
  cursor_room_index_ = active_room_index_;
  eq_target_ = EqTarget::Volume;
  screen_ = Screen::NowPlaying;
}

bool KnobState::show_playing(const std::vector<RoomInfo>& scanned) {
  for (auto& r : rooms_) {
    for (const auto& s : scanned) {
      if (s.ip != r.ip) continue;
      r.is_playing = s.is_playing;
      r.is_tv = s.is_tv;
    }
  }
  screen_ = Screen::NowPlaying;
  eq_target_ = EqTarget::Volume;
  const RoomInfo* cur = active_room();
  if (!cur || cur->is_playing) return false;

  // Prefer music over TV, and a group's coordinator over its members
  int best = -1, best_score = 0;
  for (size_t i = 0; i < rooms_.size(); ++i) {
    const auto& r = rooms_[i];
    if (!r.is_playing) continue;
    int score = (r.is_tv ? 1 : 3) + (r.coordinator_ip == r.ip ? 1 : 0);
    if (score > best_score) {
      best_score = score;
      best = static_cast<int>(i);
    }
  }
  if (best < 0) return false;
  select_room(best);
  return true;
}

StateAction KnobState::toggle(ActionType type) {
  RoomInfo* room = active_room_mut();
  if (!room) return {};
  bool* flag = nullptr;
  switch (type) {
    case ActionType::ToggleMute: flag = &room->is_muted; break;
    case ActionType::TogglePlayPause: flag = &room->is_playing; break;
    case ActionType::ToggleSub: flag = room->has_sub ? &room->sub_on : nullptr; break;
    case ActionType::ToggleSurround:
      flag = room->has_surround ? &room->surround_on : nullptr;
      break;
    case ActionType::ToggleNightMode: flag = &room->night_mode; break;
    case ActionType::ToggleSpeech: flag = &room->speech_on; break;
    default: break;
  }
  if (!flag) return {};
  *flag = !*flag;
  return {type, *flag ? 1 : 0, active_room_index_};
}

StateAction KnobState::set_volume(int volume) {
  RoomInfo* room = active_room_mut();
  if (!room) return {};
  volume = clamp(volume, 0, 100);
  if (volume == room->volume) return {};
  room->volume = volume;
  room->is_muted = false;
  return {ActionType::SetVolume, volume, active_room_index_};
}

StateAction KnobState::handle_input(const InputEvent& ev) {
  RoomInfo* room = active_room_mut();

  if (ev.type == InputEventType::TimeoutTick) {
    if (screen_ == Screen::VolumeOverlay && ev.value >= kVolumeOverlayTimeoutMs) {
      screen_ = overlay_return_;
    } else if (screen_ == Screen::SubSurround && ev.value >= kSubSurroundTimeoutMs) {
      screen_ = Screen::NowPlaying;
      eq_target_ = EqTarget::Volume;
    }
    return {};
  }

  if (ev.type == InputEventType::LongPress) {
    if (screen_ == Screen::Rooms) {
      screen_ = Screen::NowPlaying;
    } else {
      cursor_room_index_ = active_room_index_;
      screen_ = Screen::Rooms;
    }
    return {};
  }

  if (screen_ == Screen::Rooms) {
    if (rooms_.empty()) return {};
    if (ev.type == InputEventType::TurnDelta && ev.value != 0) {
      cursor_room_index_ =
          clamp(cursor_room_index_ + (ev.value > 0 ? 1 : -1), 0, static_cast<int>(rooms_.size()) - 1);
      return {};
    }
    if (ev.type == InputEventType::Click) {
      select_room(cursor_room_index_);
      return {ActionType::SelectRoom, 0, active_room_index_};
    }
    return {};
  }

  if (!room) return {};

  if (ev.type == InputEventType::Click && screen_ == Screen::BoxRemote) {
    return {ActionType::BoxCommand, static_cast<int>(ha::BoxKey::Select), active_room_index_};
  }

  if (ev.type == InputEventType::DoubleClick) {
    if (screen_ != Screen::SubSurround) {
      screen_ = Screen::SubSurround;
      if (room->has_sub) {
        eq_target_ = EqTarget::Sub;
      } else if (room->has_surround) {
        eq_target_ = EqTarget::Surround;
      } else {
        eq_target_ = EqTarget::Volume;
      }
    } else {
      // Cycle Volume -> Sub -> Surround -> Volume
      if (eq_target_ == EqTarget::Volume) {
        eq_target_ = room->has_sub ? EqTarget::Sub
                                   : (room->has_surround ? EqTarget::Surround : EqTarget::Volume);
      } else if (eq_target_ == EqTarget::Sub) {
        eq_target_ = room->has_surround ? EqTarget::Surround : EqTarget::Volume;
      } else {
        eq_target_ = EqTarget::Volume;
      }
    }
    return {};
  }

  if (ev.type == InputEventType::Click) {
    if (screen_ == Screen::Settings) {
      screen_ = Screen::NowPlaying;
      return {};
    }
    if (screen_ == Screen::VolumeOverlay) return toggle(ActionType::ToggleMute);
    if (screen_ == Screen::SubSurround) {
      screen_ = Screen::NowPlaying;
      eq_target_ = EqTarget::Volume;
      return {};
    }
    // A click on a muted room always brings the sound back first.
    if (room->is_muted) return toggle(ActionType::ToggleMute);
    if (room->is_tv && room->box_active && screen_ == Screen::NowPlaying) {
      return {ActionType::BoxCommand, static_cast<int>(ha::BoxKey::PlayPause),
              active_room_index_};
    }
    // Sonos cannot pause the TV, so click mutes there.
    if (room->is_tv) return toggle(ActionType::ToggleMute);
    return toggle(ActionType::TogglePlayPause);
  }

  if (ev.type == InputEventType::TurnDelta && ev.value != 0) {
    if (screen_ == Screen::SubSurround) {
      if (eq_target_ == EqTarget::Sub) {
        room->sub_level = clamp(room->sub_level + ev.value, -15, 15);
        return {ActionType::SetSubLevel, room->sub_level, active_room_index_};
      }
      if (eq_target_ == EqTarget::Surround) {
        room->surround_level = clamp(room->surround_level + ev.value, -15, 15);
        return {ActionType::SetSurroundLevel, room->surround_level, active_room_index_};
      }
      room->volume = clamp(room->volume + ev.value * kVolumeStep, 0, 100);
      room->is_muted = false;
      return {ActionType::SetVolume, room->volume, active_room_index_};
    }

    // NowPlaying or VolumeOverlay: turn changes room volume and shows VolumeOverlay.
    if (screen_ != Screen::VolumeOverlay) {
      overlay_return_ = screen_ == Screen::BoxRemote || screen_ == Screen::TvSound
                            ? screen_
                            : Screen::NowPlaying;
    }
    screen_ = Screen::VolumeOverlay;
    eq_target_ = EqTarget::Volume;
    room->volume = clamp(room->volume + ev.value * kVolumeStep, 0, 100);
    room->is_muted = false;
    return {ActionType::SetVolume, room->volume, active_room_index_};
  }

  return {};
}

}  // namespace knob
