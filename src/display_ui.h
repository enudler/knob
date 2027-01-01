#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "board_hw.h"
#include "ha_protocol.h"
#include "knob_state.h"
#include "sonos_protocol.h"

namespace display_ui {

struct TouchPoint {
  bool pressed = false;
  int16_t x = 0;
  int16_t y = 0;
  int16_t raw_x = 0;
  int16_t raw_y = 0;
};

struct UiContext {
  board_hw::PowerStatus power;
  std::string source_label = "SONOS";
  int elapsed_sec = 0;
  int duration_sec = 0;
  bool wifi_connected = false;
  bool ui_sound_muted = false;
  bool box_remote = false;  // the TV box has arrow keys
  bool box_skip = false;    // and skip keys
  bool connecting = false;  // showing the screen saved before sleep
  bool fast_connect = false;
  int sleep_minutes = 3;
  int brightness = 1;
  int dim_seconds = 30;
  int charge_ma = 600;
  std::string ip;
  knob::ha::BoxState box;
  const std::vector<knob::sonos::FavoriteItem>* favorites = nullptr;
};

bool init();
TouchPoint poll_touch();
void set_display_sleep(bool sleeping);
void set_album_art(const std::vector<uint8_t>& img_bytes);
void clear_album_art();
void render(const knob::KnobState& state, const UiContext& ctx);
void render_status_screen(const std::string& title, const std::string& line1,
                          const std::string& line2 = "");

// Maps a tap on the current screen into a KnobState mutation / action.
knob::StateAction handle_tap(knob::KnobState& state, const UiContext& ctx, int16_t x, int16_t y);

}  // namespace display_ui
