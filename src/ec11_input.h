#pragma once

#include <cstdint>

#include "knob_state.h"

namespace ec11_input {

// Pure C++ button state machine (click / double-click / long-press), testable natively.
class ButtonDecoder {
 public:
  static constexpr uint32_t kDebounceMs = 25;
  static constexpr uint32_t kDoubleClickMs = 250;
  static constexpr uint32_t kLongPressMs = 650;
  static constexpr uint32_t kPowerOffHoldMs = 5000;

  knob::InputEvent update(bool pressed, uint32_t now_ms, bool* has_event);

 private:
  bool stable_pressed_ = false;
  bool last_raw_ = false;
  uint32_t last_change_ms_ = 0;
  uint32_t press_start_ms_ = 0;
  uint32_t last_release_ms_ = 0;
  bool long_fired_ = false;
  bool poweroff_fired_ = false;
  bool pending_single_click_ = false;
};

void init();
// Polls hardware EC11 encoder + button and emits at most one InputEvent per call.
bool poll(knob::InputEvent* out_event);

}  // namespace ec11_input
