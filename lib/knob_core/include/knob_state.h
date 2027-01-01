#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace knob {

enum class Screen : uint8_t {
  NowPlaying = 0,
  VolumeOverlay = 1,
  SubSurround = 2,
  Rooms = 3,
  Favorites = 4,
  BoxRemote = 5,  // arrows / OK / Back for the TV box
  TvSound = 6,    // TV sound switches, reached from the TV box screen
  Settings = 7,  // options kept on the remote itself
};

enum class EqTarget : uint8_t {
  Volume = 0,
  Sub = 1,
  Surround = 2,
};

enum class InputEventType : uint8_t {
  TurnDelta,      // value = +/- detents
  Click,
  DoubleClick,
  LongPress,
  PowerOffHold,   // long hold -> deep sleep (knob click wakes)
  TimeoutTick,    // elapsed_ms since last interaction
};

struct InputEvent {
  InputEventType type;
  int value = 0;
};

struct RoomInfo {
  std::string name;
  std::string ip;
  std::string coordinator_ip;
  std::string coordinator_uuid;
  std::string grouped_with;
  std::string track_title;
  std::string track_artist;
  std::string format;       // what the speaker is decoding, e.g. "Dolby Atmos"; may be empty
  bool is_playing = false;
  bool is_muted = false;
  bool has_sub = false;
  bool has_surround = false;
  bool is_tv = false;       // soundbar is playing the TV input
  bool sub_on = true;
  bool surround_on = true;
  bool night_mode = false;
  bool speech_on = false;
  bool box_active = false;  // Home Assistant reports the TV box in use
  int volume = 20;          // 0..100
  int sub_level = 0;        // -15..+15
  int surround_level = 0;   // -15..+15
};

enum class ActionType : uint8_t {
  None = 0,
  SetVolume,
  ToggleMute,
  TogglePlayPause,
  NextTrack,
  PrevTrack,
  SetSubLevel,
  SetSurroundLevel,
  SelectRoom,
  PlayFavorite,
  ToggleUiSound,
  ToggleGroupRoom,
  ToggleSub,          // value = new on/off state, same for the three below
  ToggleSurround,
  ToggleNightMode,
  ToggleSpeech,
  BoxCommand,         // value = knob::ha::BoxKey
  ToggleFastConnect,
  NextSleepTime,
  NextBrightness,
  NextDimTime,
  NextChargeSpeed,
};

struct StateAction {
  ActionType type = ActionType::None;
  int value = 0;
  int room_index = -1;
};

class KnobState {
 public:
  static constexpr int kVolumeStep = 2;
  static constexpr int kVolumeOverlayTimeoutMs = 2500;
  static constexpr int kSubSurroundTimeoutMs = 6000;

  void set_rooms(std::vector<RoomInfo> rooms);
  const std::vector<RoomInfo>& rooms() const { return rooms_; }
  int active_room_index() const { return active_room_index_; }
  int cursor_room_index() const { return cursor_room_index_; }
  const RoomInfo* active_room() const;
  RoomInfo* active_room_mut();

  Screen screen() const { return screen_; }
  EqTarget eq_target() const { return eq_target_; }

  void set_screen(Screen s);
  void set_eq_target(EqTarget t) { eq_target_ = t; }
  void select_room(int index);
  // Takes fresh playing/TV flags (matched by IP) and switches to what is playing:
  // the current room if it plays, else a room with music, else one on TV.
  // Returns true if the active room changed.
  bool show_playing(const std::vector<RoomInfo>& scanned);
  // Flips mute, play/pause, Sub, Surround, Night or Speech on the active room.
  StateAction toggle(ActionType type);
  // Sets the active room's volume (touch slider). None if unchanged.
  StateAction set_volume(int volume);

  // Processes a knob/timer input and returns any Sonos action to execute.
  StateAction handle_input(const InputEvent& ev);

  static int clamp(int v, int lo, int hi);

 private:
  std::vector<RoomInfo> rooms_;
  int active_room_index_ = 0;
  int cursor_room_index_ = 0;
  Screen screen_ = Screen::NowPlaying;
  Screen overlay_return_ = Screen::NowPlaying;  // where the volume dial goes back
  EqTarget eq_target_ = EqTarget::Volume;
};

}  // namespace knob
