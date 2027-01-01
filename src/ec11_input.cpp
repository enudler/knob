#include "ec11_input.h"

#include <Arduino.h>

#include "board_pins.h"

namespace ec11_input {

knob::InputEvent ButtonDecoder::update(bool pressed, uint32_t now_ms, bool* has_event) {
  *has_event = false;

  if (pressed != last_raw_) {
    last_raw_ = pressed;
    last_change_ms_ = now_ms;
  }

  if ((now_ms - last_change_ms_) >= kDebounceMs && pressed != stable_pressed_) {
    stable_pressed_ = pressed;
    if (stable_pressed_) {
      press_start_ms_ = now_ms;
      long_fired_ = false;
      poweroff_fired_ = false;
    } else {
      if (!long_fired_) {
        if (pending_single_click_ && (now_ms - last_release_ms_) <= kDoubleClickMs) {
          pending_single_click_ = false;
          *has_event = true;
          return {knob::InputEventType::DoubleClick, 0};
        }
        pending_single_click_ = true;
        last_release_ms_ = now_ms;
      }
    }
  }

  if (stable_pressed_ && !poweroff_fired_ && (now_ms - press_start_ms_) >= kPowerOffHoldMs) {
    poweroff_fired_ = true;
    long_fired_ = true;
    pending_single_click_ = false;
    *has_event = true;
    return {knob::InputEventType::PowerOffHold, 0};
  }

  if (stable_pressed_ && !long_fired_ && (now_ms - press_start_ms_) >= kLongPressMs) {
    long_fired_ = true;
    pending_single_click_ = false;
    *has_event = true;
    return {knob::InputEventType::LongPress, 0};
  }

  if (pending_single_click_ && !stable_pressed_ && (now_ms - last_release_ms_) > kDoubleClickMs) {
    pending_single_click_ = false;
    *has_event = true;
    return {knob::InputEventType::Click, 0};
  }

  return {knob::InputEventType::Click, 0};
}

namespace {

volatile int32_t g_quad_steps = 0;
uint8_t g_prev_ab = 0;
ButtonDecoder g_btn;
// The click that woke the board may still be held; it must not count
bool g_wait_release = false;

// Standard 4-state quadrature lookup table
constexpr int8_t kQuadTable[16] = {
    0, -1, 1, 0,
    1, 0, 0, -1,
    -1, 0, 0, 1,
    0, 1, -1, 0,
};

void IRAM_ATTR on_encoder_edge() {
  uint8_t ab = (static_cast<uint8_t>(digitalRead(board_pins::kEc11Clk)) << 1) |
               static_cast<uint8_t>(digitalRead(board_pins::kEc11Dt));
  uint8_t idx = (g_prev_ab << 2) | ab;
  g_quad_steps += kQuadTable[idx & 0x0F];
  g_prev_ab = ab;
}

}  // namespace

void init() {
  pinMode(board_pins::kEc11Clk, INPUT_PULLUP);
  pinMode(board_pins::kEc11Dt, INPUT_PULLUP);
  pinMode(board_pins::kEc11Sw, INPUT_PULLUP);
  g_wait_release = digitalRead(board_pins::kEc11Sw) == LOW;
  g_prev_ab = (static_cast<uint8_t>(digitalRead(board_pins::kEc11Clk)) << 1) |
              static_cast<uint8_t>(digitalRead(board_pins::kEc11Dt));
  attachInterrupt(digitalPinToInterrupt(board_pins::kEc11Clk), on_encoder_edge, CHANGE);
  attachInterrupt(digitalPinToInterrupt(board_pins::kEc11Dt), on_encoder_edge, CHANGE);
}

bool poll(knob::InputEvent* out_event) {
  noInterrupts();
  int32_t steps = g_quad_steps;
  int32_t detents = steps / 4;
  if (detents != 0) {
    g_quad_steps -= detents * 4;
  }
  interrupts();

  if (detents != 0) {
    // Clockwise is positive with S1/CLK on GPIO17 and S2/DT on GPIO18 (docs/wiring.png)
    *out_event = {knob::InputEventType::TurnDelta, static_cast<int>(detents)};
    return true;
  }

  bool pressed = (digitalRead(board_pins::kEc11Sw) == LOW);
  if (g_wait_release) {
    g_wait_release = pressed;
    return false;
  }
  bool has_btn = false;
  auto ev = g_btn.update(pressed, millis(), &has_btn);
  if (has_btn) {
    *out_event = ev;
    return true;
  }
  return false;
}

}  // namespace ec11_input
