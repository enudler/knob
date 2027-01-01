#include "audio_fx.h"

#include <Arduino.h>
#include <ESP_I2S.h>
#include <Preferences.h>
#include <Wire.h>

#include <cmath>
#include <vector>

#include "board_hw.h"
#include "board_pins.h"

namespace audio_fx {

namespace {

constexpr uint32_t kSampleRate = 16000;
I2SClass g_i2s;
bool g_ready = false;
bool g_muted = false;
bool g_running = false;  // I2S clocks + codec powered

// Commands for the audio task; other values are Effect numbers.
constexpr int kCmdSuspend = -1;
// Keep the amp on briefly so a run of knob ticks has no 40 ms wake delay.
constexpr uint32_t kAmpHoldMs = 1200;
QueueHandle_t g_queue = nullptr;
volatile bool g_suspended = false;

bool es8311_write(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(board_pins::kAddrEs8311);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool init_es8311_dac() {
  // Software reset then normal mode (MCLK must already be running)
  if (!es8311_write(0x00, 0x1F)) return false;
  delay(20);
  es8311_write(0x00, 0x80);  // CSM power on (slave mode)

  // Clock config: MCLK = 256 * fs (4.096 MHz for 16 kHz)
  es8311_write(0x01, 0x3F);  // Enable all clocks, MCLK from pin
  es8311_write(0x02, 0x00);  // Pre-div = 1, mult = 1
  es8311_write(0x03, 0x10);  // fs mode
  es8311_write(0x04, 0x10);  // DAC OSR
  es8311_write(0x05, 0x00);  // ADC/DAC clk div = 1
  es8311_write(0x06, 0x03);  // BCLK div
  es8311_write(0x07, 0x00);
  es8311_write(0x08, 0xFF);  // LRCK div (256)

  // I2S format: standard Philips I2S, 16-bit
  es8311_write(0x09, 0x0C);  // SDP IN: 16-bit I2S
  es8311_write(0x0A, 0x0C);  // SDP OUT: 16-bit I2S

  // Internal analog/reference power-up (Espressif es8311.c sequence)
  es8311_write(0x0D, 0x01);  // Power up analog circuitry
  es8311_write(0x0E, 0x02);  // Enable analog PGA / DAC ref
  es8311_write(0x10, 0x1F);  // Analog bias
  es8311_write(0x11, 0x7F);  // Internal ref charge
  es8311_write(0x12, 0x00);  // Power up DAC
  es8311_write(0x13, 0x10);  // Enable HP/speaker drive output
  es8311_write(0x1C, 0x6A);
  es8311_write(0x31, 0x00);  // Unmute DAC
  es8311_write(0x32, 0xD8);  // Balanced, clearly audible yet soft DAC volume
  es8311_write(0x37, 0x08);  // Bypass EQ / soft ramp
  es8311_write(0x44, 0x58);  // Internal I2C/clock stability
  es8311_write(0x45, 0x00);
  delay(40);
  return true;
}

void append_tone(std::vector<int16_t>& pcm, float freq_hz, int duration_ms, float amp,
                 float decay_rate) {
  int samples = (static_cast<int>(kSampleRate) * duration_ms) / 1000;
  for (int i = 0; i < samples; ++i) {
    float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
    float env = expf(-decay_rate * t);
    // Quick 1 ms attack to prevent speaker pop
    if (i < 16) env *= static_cast<float>(i) / 16.0f;
    float s = sinf(2.0f * static_cast<float>(M_PI) * freq_hz * t) * env * amp;
    int16_t v = static_cast<int16_t>(s * 32767.0f);
    // Stereo (L + R)
    pcm.push_back(v);
    pcm.push_back(v);
  }
}

bool start_hardware() {
  g_i2s.setPins(board_pins::kI2sBclk, board_pins::kI2sLrck, board_pins::kI2sDout,
                board_pins::kI2sDin, board_pins::kI2sMclk);
  if (!g_i2s.begin(I2S_MODE_STD, kSampleRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
    Serial.println("[AUDIO] I2S begin failed!");
    return false;
  }
  // Prime I2S clocks so MCLK is stable before ES8311 CSM starts
  int16_t silence[256] = {0};
  g_i2s.write(reinterpret_cast<const uint8_t*>(silence), sizeof(silence));
  if (!init_es8311_dac()) {
    Serial.println("[AUDIO] ES8311 init failed!");
    g_i2s.end();
    return false;
  }
  g_running = true;
  return true;
}

void stop_hardware() {
  board_hw::set_pa_enable(false);
  if (!g_running) return;
  es8311_write(0x31, 0x60);  // Mute DAC
  es8311_write(0x12, 0x02);  // Power down DAC
  es8311_write(0x0D, 0xFC);  // Power down analog
  es8311_write(0x00, 0x00);  // Standby
  g_i2s.end();
  g_running = false;
}

void render_effect(Effect fx) {
  std::vector<int16_t> pcm;
  pcm.reserve(4096);
  switch (fx) {
    case Effect::Tick:
      append_tone(pcm, 1400.0f, 16, 0.55f, 180.0f);
      break;
    case Effect::Click:
      append_tone(pcm, 880.0f, 30, 0.58f, 80.0f);
      break;
    case Effect::Switch:
      append_tone(pcm, 660.0f, 55, 0.55f, 26.0f);
      append_tone(pcm, 990.0f, 75, 0.58f, 22.0f);
      break;
    case Effect::Sleep:
      append_tone(pcm, 780.0f, 65, 0.55f, 20.0f);
      append_tone(pcm, 520.0f, 90, 0.52f, 16.0f);
      break;
    case Effect::Charge:
      append_tone(pcm, 880.0f, 40, 0.60f, 30.0f);
      append_tone(pcm, 1175.0f, 60, 0.62f, 24.0f);
      break;
  }
  // Trailing silence so amp turn-off never clips
  pcm.insert(pcm.end(), 640, 0);
  g_i2s.write(reinterpret_cast<const uint8_t*>(pcm.data()), pcm.size() * sizeof(int16_t));
}

void audio_task(void*) {
  bool amp_on = false;
  for (;;) {
    int cmd = 0;
    TickType_t wait = amp_on ? pdMS_TO_TICKS(kAmpHoldMs) : portMAX_DELAY;
    if (xQueueReceive(g_queue, &cmd, wait) != pdTRUE) {
      board_hw::set_pa_enable(false);
      amp_on = false;
      continue;
    }
    if (cmd == kCmdSuspend) {
      stop_hardware();
      amp_on = false;
      g_suspended = true;
      continue;
    }
    if (!g_running && !start_hardware()) continue;
    if (!amp_on) {
      board_hw::set_pa_enable(true);
      delay(40);  // Let NS4150B wake cleanly from shutdown
      amp_on = true;
    }
    render_effect(static_cast<Effect>(cmd));
  }
}

}  // namespace

bool init(bool start_now) {
  board_hw::set_pa_enable(false);

  Preferences prefs;
  prefs.begin("knob_audio", true);
  g_muted = prefs.getBool("muted", false);
  prefs.end();

  // Otherwise the codec starts with the first sound
  if (start_now && !start_hardware()) return false;

  g_queue = xQueueCreate(3, sizeof(int));
  xTaskCreatePinnedToCore(audio_task, "audio", 4096, nullptr, 2, nullptr, 1);
  g_ready = true;
  Serial.printf("[AUDIO] ES8311 + NS4150B speaker ready (muted=%d).\n", g_muted ? 1 : 0);
  return true;
}

void set_muted(bool muted) {
  g_muted = muted;
  Preferences prefs;
  prefs.begin("knob_audio", false);
  prefs.putBool("muted", g_muted);
  prefs.end();
}

bool is_muted() { return g_muted; }

void play(Effect fx) {
  if (!g_ready || g_muted) return;
  int cmd = static_cast<int>(fx);
  xQueueSend(g_queue, &cmd, 0);  // drop the sound rather than block the UI
}

void suspend() {
  if (!g_ready) return;
  int cmd = kCmdSuspend;
  xQueueSend(g_queue, &cmd, pdMS_TO_TICKS(100));
}

void sleep_codec() {
  if (!g_ready) return;
  g_suspended = false;
  suspend();
  uint32_t t0 = millis();
  while (!g_suspended && millis() - t0 < 1000) delay(10);
}

}  // namespace audio_fx
