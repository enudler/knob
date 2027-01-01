#pragma once

#include <cstdint>

namespace audio_fx {

enum class Effect : uint8_t {
  Tick,    // Subtle crisp detent click (knob turn)
  Click,   // Warm tactile button blip (play/pause/mute)
  Switch,  // Ascending two-tone chime (room / Sub-Surround switch)
  Sleep,   // Gentle descending chime (entering deep sleep)
  Charge,  // Short rising beep when charging starts
};

// start_now false leaves the codec off until the first sound
bool init(bool start_now);
void play(Effect fx);
void set_muted(bool muted);
bool is_muted();
void sleep_codec();  // blocks until queued sounds finish and audio is off
// Stops the codec clocks to save power. The next play() restarts them.
void suspend();

}  // namespace audio_fx
