#include "display_ui.h"

#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Wire.h>
#include <algorithm>
#include <cmath>

#include "board_pins.h"
#include "charge_eta.h"
#include "diag.h"
#include "sonos_protocol.h"

namespace display_ui {

namespace {

class KnobDisplay : public lgfx::LGFX_Device {
  lgfx::Panel_ST7796 _panel;
  lgfx::Bus_SPI _bus;

 public:
  KnobDisplay() {
    {
      auto cfg = _bus.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read = 16000000;
      cfg.spi_3wire = false;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = board_pins::kLcdSclk;
      cfg.pin_mosi = board_pins::kLcdMosi;
      cfg.pin_miso = board_pins::kLcdMiso;
      cfg.pin_dc = board_pins::kLcdDc;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs = board_pins::kLcdCs;
      cfg.pin_rst = board_pins::kLcdRst;
      cfg.pin_busy = -1;
      cfg.panel_width = 320;
      cfg.panel_height = 480;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.offset_rotation = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits = 1;
      cfg.readable = false;
      cfg.invert = true;
      cfg.rgb_order = false;
      cfg.dlen_16bit = false;
      cfg.bus_shared = false;
      _panel.config(cfg);
    }
    setPanel(&_panel);
  }
};

KnobDisplay g_tft;
lgfx::LGFX_Sprite g_canvas(&g_tft);
lgfx::LGFX_Sprite g_art_sprite(&g_canvas);
bool g_has_art = false;

// Brochure palette (warm obsidian + amber accent)
constexpr uint32_t kColBg        = 0x121212;
constexpr uint32_t kColSurface   = 0x1E1E1E;
constexpr uint32_t kColSurfaceHi = 0x2A2A2A;
constexpr uint32_t kColBorder    = 0x303030;
constexpr uint32_t kColText      = 0xF5F2EB;
constexpr uint32_t kColMuted     = 0x8E8B84;
constexpr uint32_t kColAmber     = 0xE5A93C;
constexpr uint32_t kColTrackBg   = 0x2E2E2E;

constexpr int kW = 480;
constexpr int kH = 320;

void draw_battery(int x, int y, const board_hw::PowerStatus& p) {
  g_canvas.setTextDatum(lgfx::middle_right);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  if (p.battery_percent >= 0) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", p.battery_percent);
    const uint32_t mark = p.is_charging ? 0x3CB371 : kColMuted;
    g_canvas.setTextColor(mark);
    g_canvas.drawString(buf, x - 26, y + 7);
    g_canvas.drawRoundRect(x - 22, y + 1, 20, 12, 2, mark);
    g_canvas.fillRect(x - 2, y + 4, 2, 6, mark);
    int fill_w = (16 * p.battery_percent) / 100;
    uint32_t col = p.is_charging ? 0x3CB371
                                 : (p.battery_percent > 20 ? kColText : 0xE05252);
    g_canvas.fillRect(x - 20, y + 3, fill_w, 8, col);
    if (p.is_charging) {
      g_canvas.setTextDatum(lgfx::middle_center);
      g_canvas.setTextColor(kColText);
      g_canvas.drawString("+", x - 12, y + 7);
      g_canvas.setTextDatum(lgfx::middle_right);
    }
  } else {
    g_canvas.drawString("USB", x, y + 7);
  }
}

void draw_album_art(int x, int y, int sz) {
  if (g_has_art) {
    g_art_sprite.pushSprite(&g_canvas, x, y);
    g_canvas.drawRoundRect(x, y, sz, sz, 14, kColBorder);
    return;
  }
  g_canvas.fillRoundRect(x, y, sz, sz, 14, 0x1D283A);
  g_canvas.fillCircle(x + sz * 46 / 100, y + sz * 48 / 100, sz * 28 / 100, kColAmber);
  g_canvas.fillCircle(x + sz * 70 / 100, y + sz * 68 / 100, sz * 18 / 100, 0x9BC1E6);
  g_canvas.drawRoundRect(x, y, sz, sz, 14, kColBorder);
}

// Trims on UTF-8 boundaries until the text fits the current font.
std::string fit(std::string text, int max_w) {
  if (g_canvas.textWidth(text.c_str()) <= max_w) return text;
  while (!text.empty()) {
    while (!text.empty() && (text.back() & 0xC0) == 0x80) text.pop_back();
    if (!text.empty()) text.pop_back();
    if (g_canvas.textWidth((text + "...").c_str()) <= max_w) break;
  }
  return text + "...";
}

void draw_top_bar(const knob::RoomInfo& room, const UiContext& ctx) {
  g_canvas.fillRoundRect(16, 10, 186, 36, 18, kColSurface);
  g_canvas.drawRoundRect(16, 10, 186, 36, 18, kColBorder);
  g_canvas.setTextDatum(lgfx::middle_left);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString(room.name.c_str(), 30, 28);
  g_canvas.setTextDatum(lgfx::middle_right);
  g_canvas.setTextColor(kColAmber);
  g_canvas.drawString("v", 190, 28);

  // Favorites pill
  g_canvas.fillRoundRect(210, 10, 92, 36, 18, kColSurface);
  g_canvas.drawRoundRect(210, 10, 92, 36, 18, kColBorder);
  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setTextColor(kColAmber);
  g_canvas.drawString("* Favs", 256, 28);

  // UI sound switch
  g_canvas.fillRoundRect(310, 10, 74, 36, 18, kColSurface);
  g_canvas.drawRoundRect(310, 10, 74, 36, 18, ctx.ui_sound_muted ? kColBorder : kColAmber);
  g_canvas.setTextColor(ctx.ui_sound_muted ? kColMuted : kColText);
  g_canvas.drawString(ctx.ui_sound_muted ? "Muted" : "Sound", 347, 28);

  // The battery pill opens Settings
  g_canvas.drawRoundRect(392, 10, 76, 36, 18, kColBorder);
  draw_battery(kW - 20, 22, ctx.power);
}

void draw_volume_bar(const knob::RoomInfo& room_ref, const char* label) {
  const auto* room = &room_ref;
  // Bottom volume bar + Knob mode pill
  int vy = 266;
  g_canvas.fillRoundRect(20, vy - 8, kW - 40, 42, 12, kColSurface);
  g_canvas.drawRoundRect(20, vy - 8, kW - 40, 42, 12, kColBorder);

  int bar_x = 46;
  int bar_w = 240;
  g_canvas.fillRoundRect(bar_x, vy + 10, bar_w, 6, 3, kColTrackBg);
  int vfill = (bar_w * room->volume) / 100;
  g_canvas.fillRoundRect(bar_x, vy + 10, vfill, 6, 3, room->is_muted ? kColMuted : kColAmber);
  g_canvas.fillCircle(bar_x + vfill, vy + 13, 6, kColText);

  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextDatum(lgfx::middle_left);
  g_canvas.setTextColor(room->is_muted ? kColMuted : kColText);
  char vbuf[16];
  snprintf(vbuf, sizeof(vbuf), "%d", room->volume);
  g_canvas.drawString(vbuf, bar_x + bar_w + 16, vy + 13);

  g_canvas.setTextDatum(lgfx::middle_right);
  g_canvas.setTextColor(kColAmber);
  g_canvas.drawString(room->is_muted ? "Click to unmute" : label, kW - 32, vy + 13);
}

void draw_toggle(int x, int y, int w, const char* name, bool on) {
  g_canvas.fillRoundRect(x, y, w, 42, 12, on ? kColAmber : kColSurface);
  if (!on) g_canvas.drawRoundRect(x, y, w, 42, 12, kColBorder);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setTextColor(on ? kColBg : kColMuted);
  std::string text = std::string(name) + (on ? " on" : " off");
  g_canvas.drawString(text.c_str(), x + w / 2, y + 21);
}

// TV screen toggles: four slots across, 104 wide with 8 between
constexpr int kTvToggleX = 20;
constexpr int kTvToggleY = 198;
constexpr int kTvToggleW = 104;
constexpr int kTvToggleStep = 112;

// Pill with small level bars and the audio format. Returns its width, 0 if unknown.
int draw_format_badge(int x, int y, const std::string& format, bool right_aligned) {
  if (format.empty()) return 0;
  constexpr int kBadgeH = 22;
  g_canvas.setFont(&fonts::Font2);
  const int w = g_canvas.textWidth(format.c_str()) + 36;
  if (right_aligned) x -= w;
  const bool atmos = format == "Dolby Atmos";
  const uint32_t ink = atmos ? kColBg : kColAmber;
  if (atmos) {
    g_canvas.fillRoundRect(x, y, w, kBadgeH, 7, kColAmber);
  } else {
    g_canvas.drawRoundRect(x, y, w, kBadgeH, 7, kColAmber);
  }
  constexpr int kBars[] = {6, 12, 8, 4};
  for (int i = 0; i < 4; ++i) {
    g_canvas.fillRect(x + 9 + i * 4, y + (kBadgeH - kBars[i]) / 2, 2, kBars[i], ink);
  }
  g_canvas.setTextDatum(lgfx::middle_left);
  g_canvas.setTextColor(ink);
  g_canvas.drawString(format.c_str(), x + 28, y + kBadgeH / 2);
  return w;
}

void draw_button(int x, int y, int w, int h, const char* label, bool primary = false) {
  g_canvas.fillRoundRect(x, y, w, h, 12, primary ? kColAmber : kColSurface);
  if (!primary) g_canvas.drawRoundRect(x, y, w, h, 12, kColBorder);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setTextColor(primary ? kColBg : kColText);
  g_canvas.drawString(label, x + w / 2, y + h / 2);
}

void draw_tv_box(const knob::KnobState& state, const UiContext& ctx) {
  const auto* room = state.active_room();
  if (!room) return;

  draw_top_bar(*room, ctx);
  draw_album_art(24, 58, 168);

  const int rx = 212, pw = kW - rx - 16;
  const auto& box = ctx.box;
  const int badge_w = draw_format_badge(rx + pw, 58, room->format, true);
  g_canvas.setTextDatum(lgfx::top_left);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  std::string hdr = std::string(box.playing() ? "ON TV" : "ON TV - PAUSED") +
                    (box.app.empty() ? "" : " - " + box.app);
  g_canvas.drawString(fit(hdr, pw - (badge_w ? badge_w + 8 : 0)).c_str(), rx, 62);

  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString(fit(!box.title.empty() ? box.title : !box.app.empty() ? box.app : "TV", pw).c_str(), rx, 84);

  if (box.duration_sec > 0) {
    int pos = std::min(box.position_sec, box.duration_sec);
    g_canvas.fillRoundRect(rx, 122, pw, 5, 2, kColTrackBg);
    g_canvas.fillRoundRect(rx, 122, static_cast<int>(static_cast<int64_t>(pw) * pos /
                                                     box.duration_sec), 5, 2, kColText);
    g_canvas.setFont(&fonts::Font2);
    g_canvas.setTextColor(kColMuted);
    g_canvas.setTextDatum(lgfx::top_left);
    g_canvas.drawString(knob::sonos::format_mm_ss(pos).c_str(), rx, 132);
    g_canvas.setTextDatum(lgfx::top_right);
    g_canvas.drawString(knob::sonos::format_mm_ss(box.duration_sec).c_str(), rx + pw, 132);
  } else {
    g_canvas.setFont(&fonts::Font2);
    g_canvas.setTextColor(kColMuted);
    g_canvas.drawString("This app does not report a timeline", rx, 126);
  }

  if (ctx.box_skip) draw_button(214, 164, 72, 44, "Back");
  draw_button(296, 160, 80, 52, box.playing() ? "Pause" : "Play", true);
  if (ctx.box_skip) draw_button(386, 164, 72, 44, "Skip");
  if (ctx.box_remote) draw_button(212, 218, 122, 30, "Remote");
  draw_button(344, 218, 122, 30, "TV sound");

  draw_volume_bar(*room, "Levels >");
}

// TV box remote keys: {centre x, centre y, half width, half height, label, command}
struct RemoteKey {
  int x, y, hw, hh;
  const char* label;
  knob::ha::BoxKey cmd;
};
constexpr RemoteKey kRemoteKeys[] = {
    {240, 90, 40, 30, "Up", knob::ha::BoxKey::Up},
    {150, 170, 40, 36, "Left", knob::ha::BoxKey::Left},
    {240, 170, 40, 36, "OK", knob::ha::BoxKey::Select},
    {330, 170, 40, 36, "Right", knob::ha::BoxKey::Right},
    {240, 250, 40, 30, "Down", knob::ha::BoxKey::Down},
    {56, 120, 40, 34, "Back", knob::ha::BoxKey::Back},
    {56, 220, 40, 34, "Home", knob::ha::BoxKey::Home},
    {424, 120, 44, 34, "Play/Pause", knob::ha::BoxKey::PlayPause},
    {424, 220, 44, 34, "Skip", knob::ha::BoxKey::SkipForward},
};

void draw_box_remote(const UiContext& ctx) {
  draw_button(16, 10, 74, 34, "< Back");
  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setTextColor(kColMuted);
  g_canvas.drawString("TV remote - turn the knob for volume", 284, 27);
  for (const auto& k : kRemoteKeys) {
    if (k.cmd == knob::ha::BoxKey::SkipForward && !ctx.box_skip) continue;
    draw_button(k.x - k.hw, k.y - k.hh, k.hw * 2, k.hh * 2, k.label,
                k.cmd == knob::ha::BoxKey::Select);
  }
}

void draw_tv(const knob::KnobState& state, const UiContext& ctx) {
  const auto* room = state.active_room();
  if (!room) return;

  draw_top_bar(*room, ctx);

  g_canvas.setTextDatum(lgfx::middle_left);
  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextColor(kColAmber);
  g_canvas.drawString("TV", 32, 108);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  if (draw_format_badge(32, 128, room->format, false) == 0) {
    g_canvas.drawString("Sound from the TV", 32, 140);
  }
  if (state.screen() == knob::Screen::TvSound) {
    draw_button(32, 156, 96, 32, "< Back");
  } else if (ctx.box_remote) {
    draw_button(32, 156, 96, 32, "Remote");
  }

  char vbuf[8];
  snprintf(vbuf, sizeof(vbuf), "%d", room->volume);
  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setFont(&fonts::Font7);
  g_canvas.setTextColor(room->is_muted ? kColMuted : kColText);
  g_canvas.drawString(vbuf, 340, 112);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  g_canvas.drawString(room->is_muted ? "Muted - tap to unmute" : "Tap to mute", 340, 160);

  draw_toggle(kTvToggleX, kTvToggleY, kTvToggleW, "Night", room->night_mode);
  draw_toggle(kTvToggleX + kTvToggleStep, kTvToggleY, kTvToggleW, "Speech", room->speech_on);
  if (room->has_sub) {
    draw_toggle(kTvToggleX + 2 * kTvToggleStep, kTvToggleY, kTvToggleW, "Sub", room->sub_on);
  }
  if (room->has_surround) {
    draw_toggle(kTvToggleX + 3 * kTvToggleStep, kTvToggleY, kTvToggleW, "Surr.",
                room->surround_on);
  }

  draw_volume_bar(*room, "Levels >");
}

void draw_now_playing(const knob::KnobState& state, const UiContext& ctx) {
  const auto* room = state.active_room();
  if (!room) return;

  draw_top_bar(*room, ctx);

  // Album art (left)
  draw_album_art(24, 62, 168);

  // Metadata (right)
  int rx = 212;
  const int badge_w = draw_format_badge(kW - 24, 62, room->format, true);
  g_canvas.setTextDatum(lgfx::top_left);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  std::string hdr = room->is_playing ? "NOW PLAYING" : "PAUSED";
  if (badge_w == 0) hdr += " - " + ctx.source_label;
  g_canvas.drawString(hdr.c_str(), rx, 66);

  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString(room->track_title.empty() ? "Nothing playing" : room->track_title.c_str(),
                      rx, 92);

  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  int artist_w = kW - rx - 24;
  if (ctx.power.is_charging) {
    const std::string eta = knob::format_charge_eta(
        knob::charge_minutes_left(ctx.power.battery_percent, ctx.charge_ma));
    if (!eta.empty()) {
      const std::string label = eta == "full" ? "Full" : "~" + eta;
      g_canvas.setTextDatum(lgfx::top_right);
      g_canvas.setTextColor(0x3CB371);
      g_canvas.drawString(label.c_str(), kW - 24, 124);
      artist_w -= g_canvas.textWidth(label.c_str()) + 12;
      g_canvas.setTextDatum(lgfx::top_left);
      g_canvas.setTextColor(kColMuted);
    }
  }
  g_canvas.drawString(fit(room->track_artist, artist_w).c_str(), rx, 124);

  // Progress bar
  int py = 156;
  int pw = kW - rx - 24;
  g_canvas.fillRoundRect(rx, py, pw, 5, 2, kColTrackBg);
  if (ctx.duration_sec > 0) {
    int fill = static_cast<int>(static_cast<int64_t>(pw) *
                                std::min(ctx.elapsed_sec, ctx.duration_sec) / ctx.duration_sec);
    g_canvas.fillRoundRect(rx, py, fill, 5, 2, kColText);
  }
  g_canvas.setTextColor(kColMuted);
  g_canvas.setTextDatum(lgfx::top_left);
  g_canvas.drawString(knob::sonos::format_mm_ss(ctx.elapsed_sec).c_str(), rx, py + 10);
  g_canvas.setTextDatum(lgfx::top_right);
  g_canvas.drawString(knob::sonos::format_mm_ss(ctx.duration_sec).c_str(), rx + pw, py + 10);

  // Transport buttons: Prev, Play/Pause, Next
  int cy = 208;
  int bx_prev = rx + 26;
  int bx_play = rx + 86;
  int bx_next = rx + 146;

  g_canvas.fillCircle(bx_prev, cy, 20, kColSurface);
  g_canvas.drawCircle(bx_prev, cy, 20, kColBorder);
  g_canvas.fillTriangle(bx_prev + 5, cy - 6, bx_prev + 5, cy + 6, bx_prev - 4, cy, kColText);
  g_canvas.fillRect(bx_prev - 7, cy - 6, 2, 12, kColText);

  g_canvas.fillCircle(bx_play, cy, 24, kColAmber);
  if (room->is_playing) {
    g_canvas.fillRect(bx_play - 6, cy - 8, 4, 16, kColBg);
    g_canvas.fillRect(bx_play + 2, cy - 8, 4, 16, kColBg);
  } else {
    g_canvas.fillTriangle(bx_play - 5, cy - 8, bx_play - 5, cy + 8, bx_play + 8, cy, kColBg);
  }

  g_canvas.fillCircle(bx_next, cy, 20, kColSurface);
  g_canvas.drawCircle(bx_next, cy, 20, kColBorder);
  g_canvas.fillTriangle(bx_next - 5, cy - 6, bx_next - 5, cy + 6, bx_next + 4, cy, kColText);
  g_canvas.fillRect(bx_next + 5, cy - 6, 2, 12, kColText);

  draw_volume_bar(*room, "Knob: Volume >");
}

void draw_volume_overlay(const knob::KnobState& state, const UiContext&) {
  const auto* room = state.active_room();
  if (!room) return;

  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextDatum(lgfx::top_left);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString(room->name.c_str(), 24, 18);

  g_canvas.setTextDatum(lgfx::top_right);
  g_canvas.setTextColor(kColMuted);
  std::string sub = room->is_tv ? "TV" : room->track_title + " - " + room->track_artist;
  g_canvas.drawString(sub.c_str(), kW - 24, 18);

  // Arc dial
  int cx = kW / 2;
  int cy = 166;
  int r_outer = 96;
  int r_inner = 84;
  // Background arc (135 deg to 405 deg = 270 deg sweep)
  g_canvas.fillArc(cx, cy, r_outer, r_inner, 135, 405, kColTrackBg);
  float end_angle = 135.0f + (270.0f * room->volume) / 100.0f;
  if (room->volume > 0) {
    g_canvas.fillArc(cx, cy, r_outer, r_inner, 135, end_angle,
                     room->is_muted ? kColMuted : kColAmber);
  }

  // Big volume number
  g_canvas.setFont(&fonts::Font7);
  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setTextColor(room->is_muted ? kColMuted : kColText);
  char vbuf[16];
  snprintf(vbuf, sizeof(vbuf), "%d", room->volume);
  g_canvas.drawString(vbuf, cx, cy - 6);

  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  g_canvas.drawString(room->is_muted ? "Muted" : "Volume", cx, cy + 40);

  // Touch - / + buttons on sides of arc
  g_canvas.fillCircle(72, cy, 28, kColSurface);
  g_canvas.drawCircle(72, cy, 28, kColBorder);
  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString("-", 72, cy);

  g_canvas.fillCircle(kW - 72, cy, 28, kColSurface);
  g_canvas.drawCircle(kW - 72, cy, 28, kColBorder);
  g_canvas.drawString("+", kW - 72, cy);

  // Footer hints
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  g_canvas.drawString("Turn: change   Click: mute   Double-click: Sub", cx, kH - 22);
}

void draw_sub_surround(const knob::KnobState& state, const UiContext& ctx) {
  const auto* room = state.active_room();
  if (!room) return;

  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextDatum(lgfx::top_left);
  g_canvas.setTextColor(kColText);
  std::string hdr = room->name;
  if (room->has_sub && room->has_surround) hdr += " - has a Sub and surrounds";
  g_canvas.drawString(hdr.c_str(), 24, 18);
  draw_battery(kW - 20, 18, ctx.power);

  // 3 segmented tabs: Volume | Sub | Surround
  const char* labels[3] = {"Volume", "Sub", "Surround"};
  int tab_w = 136;
  int tab_x0 = 24;
  for (int i = 0; i < 3; ++i) {
    bool active = static_cast<int>(state.eq_target()) == i;
    int tx = tab_x0 + i * (tab_w + 12);
    g_canvas.fillRoundRect(tx, 54, tab_w, 38, 10, active ? kColAmber : kColSurface);
    if (!active) g_canvas.drawRoundRect(tx, 54, tab_w, 38, 10, kColBorder);
    g_canvas.setTextDatum(lgfx::middle_center);
    g_canvas.setFont(&fonts::Font2);
    g_canvas.setTextColor(active ? kColBg : kColText);
    g_canvas.drawString(labels[i], tx + tab_w / 2, 73);
  }

  // Value display
  int val = room->volume;
  const char* caption = "Volume";
  int lo = 0, hi = 100;
  if (state.eq_target() == knob::EqTarget::Sub) {
    val = room->sub_level;
    caption = "Sub level";
    lo = -15;
    hi = 15;
  } else if (state.eq_target() == knob::EqTarget::Surround) {
    val = room->surround_level;
    caption = "Surround level";
    lo = -15;
    hi = 15;
  }

  char vbuf[16];
  if (lo < 0 && val > 0) {
    snprintf(vbuf, sizeof(vbuf), "+%d", val);
  } else {
    snprintf(vbuf, sizeof(vbuf), "%d", val);
  }
  g_canvas.setFont(&fonts::Font6);
  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString(vbuf, kW / 2, 152);

  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  g_canvas.drawString(caption, kW / 2, 192);

  if (state.eq_target() == knob::EqTarget::Sub && room->has_sub) {
    draw_toggle(180, 246, 120, "Sub", room->sub_on);
  } else if (state.eq_target() == knob::EqTarget::Surround && room->has_surround) {
    draw_toggle(180, 246, 120, "Surround", room->surround_on);
  }
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextDatum(lgfx::middle_center);

  // Touch - / + buttons
  g_canvas.fillCircle(72, 152, 26, kColSurface);
  g_canvas.drawCircle(72, 152, 26, kColBorder);
  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString("-", 72, 152);

  g_canvas.fillCircle(kW - 72, 152, 26, kColSurface);
  g_canvas.drawCircle(kW - 72, 152, 26, kColBorder);
  g_canvas.drawString("+", kW - 72, 152);

  // Scale bar (-15 .. 0 .. +15 or 0..100)
  int bx = 44, bw = kW - 88, by = 208;
  g_canvas.fillRoundRect(bx, by, bw, 8, 4, kColTrackBg);
  float frac = static_cast<float>(val - lo) / static_cast<float>(hi - lo);
  int px = bx + static_cast<int>(frac * bw);
  if (lo < 0) {
    int mid = bx + bw / 2;
    g_canvas.fillRoundRect(std::min(mid, px), by, std::abs(px - mid), 8, 4, kColAmber);
  } else {
    g_canvas.fillRoundRect(bx, by, px - bx, 8, 4, kColAmber);
  }
  g_canvas.fillCircle(px, by + 4, 8, kColText);

  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  g_canvas.setTextDatum(lgfx::top_left);
  g_canvas.drawString(lo < 0 ? "-15" : "0", bx, by + 16);
  g_canvas.setTextDatum(lgfx::top_center);
  g_canvas.drawString(lo < 0 ? "0" : "50", bx + bw / 2, by + 16);
  g_canvas.setTextDatum(lgfx::top_right);
  g_canvas.drawString(lo < 0 ? "+15" : "100", bx + bw, by + 16);

  g_canvas.setTextDatum(lgfx::bottom_center);
  g_canvas.drawString("Tap value to close - Double-click to switch", kW / 2, kH - 12);
}

void draw_rooms(const knob::KnobState& state, const UiContext&) {
  // Back pill + title
  g_canvas.fillRoundRect(16, 10, 74, 34, 14, kColSurface);
  g_canvas.drawRoundRect(16, 10, 74, 34, 14, kColBorder);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString("< Back", 53, 27);

  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextDatum(lgfx::middle_left);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString("Speakers", 104, 27);

  draw_button(354, 10, 110, 34, "* Favorites");

  const auto& rooms = state.rooms();
  const auto* active = state.active_room();
  int y = 56;
  int row_h = 62;
  for (size_t i = 0; i < rooms.size() && i < 4; ++i) {
    const auto& r = rooms[i];
    bool is_active = static_cast<int>(i) == state.active_room_index();
    bool selected = static_cast<int>(i) == state.cursor_room_index();
    bool in_same_group =
        active && !is_active && !active->coordinator_uuid.empty() &&
        r.coordinator_uuid == active->coordinator_uuid;

    g_canvas.fillRoundRect(16, y, kW - 32, row_h - 6, 12,
                           selected ? kColSurfaceHi : kColSurface);
    g_canvas.drawRoundRect(16, y, kW - 32, row_h - 6, 12,
                           is_active ? kColAmber : kColBorder);

    if (is_active) {
      g_canvas.fillCircle(32, y + 28, 5, kColAmber);
    }

    g_canvas.setTextDatum(lgfx::top_left);
    g_canvas.setFont(&fonts::Font2);
    g_canvas.setTextColor(kColText);
    g_canvas.drawString(r.name.c_str(), 46, y + 10);

    std::string sub;
    if (in_same_group) {
      sub = "Grouped with " + active->name;
    } else if (r.is_playing) {
      sub = "Playing";
      if (!r.grouped_with.empty()) {
        sub += " - with " + r.grouped_with;
      } else if (!r.track_title.empty()) {
        sub += " - " + r.track_title;
      }
    } else if (!r.grouped_with.empty()) {
      sub = "Grouped with " + r.grouped_with;
    } else {
      sub = "Idle";
    }
    g_canvas.setTextColor(in_same_group ? kColAmber : kColMuted);
    g_canvas.drawString(sub.c_str(), 46, y + 32);

    // Volume number
    g_canvas.setTextDatum(lgfx::middle_right);
    g_canvas.setFont(&fonts::Font4);
    g_canvas.setTextColor(kColMuted);
    char vbuf[16];
    snprintf(vbuf, sizeof(vbuf), "%d", r.volume);
    g_canvas.drawString(vbuf, is_active ? kW - 32 : 344, y + 28);

    // Group / Ungroup pill on every non-active room
    if (!is_active) {
      int gx = 356, gy = y + 11, gw = 98, gh = 34;
      g_canvas.fillRoundRect(gx, gy, gw, gh, 10, in_same_group ? kColAmber : kColBg);
      g_canvas.drawRoundRect(gx, gy, gw, gh, 10, in_same_group ? kColAmber : kColBorder);
      g_canvas.setFont(&fonts::Font2);
      g_canvas.setTextDatum(lgfx::middle_center);
      g_canvas.setTextColor(in_same_group ? kColBg : kColText);
      g_canvas.drawString(in_same_group ? "Grouped" : "+ Group", gx + gw / 2, gy + gh / 2);
    }

    y += row_h;
  }
}

void draw_favorites(const knob::KnobState& state, const UiContext& ctx) {
  g_canvas.fillRoundRect(16, 10, 74, 34, 14, kColSurface);
  g_canvas.drawRoundRect(16, 10, 74, 34, 14, kColBorder);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString("< Back", 53, 27);

  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextDatum(lgfx::middle_left);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString("Favorites", 104, 27);

  if (const auto* r = state.active_room()) {
    g_canvas.setFont(&fonts::Font2);
    g_canvas.setTextDatum(lgfx::middle_right);
    g_canvas.setTextColor(kColAmber);
    g_canvas.drawString(r->name.c_str(), kW - 20, 27);
  }

  if (!ctx.favorites || ctx.favorites->empty()) {
    g_canvas.setFont(&fonts::Font2);
    g_canvas.setTextDatum(lgfx::middle_center);
    g_canvas.setTextColor(kColMuted);
    g_canvas.drawString("No Sonos Favorites found", kW / 2, kH / 2);
    return;
  }

  const auto& favs = *ctx.favorites;
  int y = 54;
  int row_h = 52;
  for (size_t i = 0; i < favs.size() && i < 5; ++i) {
    const auto& f = favs[i];
    g_canvas.fillRoundRect(16, y, kW - 32, row_h - 6, 12, kColSurface);
    g_canvas.drawRoundRect(16, y, kW - 32, row_h - 6, 12, kColBorder);

    g_canvas.setTextDatum(lgfx::middle_left);
    g_canvas.setFont(&fonts::Font2);
    g_canvas.setTextColor(kColText);
    g_canvas.drawString(f.title.c_str(), 32, y + 23);

    g_canvas.setTextDatum(lgfx::middle_right);
    g_canvas.setTextColor(kColAmber);
    g_canvas.drawString(f.is_container ? "Playlist >" : "Radio >", kW - 30, y + 23);

    y += row_h;
  }
}

void draw_setting(int x, int y, int w, int h, const char* name, const std::string& value,
                  const std::string& hint) {
  g_canvas.fillRoundRect(x, y, w, h, 12, kColSurface);
  g_canvas.drawRoundRect(x, y, w, h, 12, kColBorder);
  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextDatum(lgfx::middle_right);
  g_canvas.setTextColor(kColAmber);
  g_canvas.drawString(value.c_str(), x + w - 12, y + 22);
  const int value_w = g_canvas.textWidth(value.c_str());
  g_canvas.setTextDatum(lgfx::middle_left);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString(fit(name, w - 28 - value_w).c_str(), x + 12, y + 22);
  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColMuted);
  g_canvas.drawString(fit(hint, w - 24).c_str(), x + 12, y + h - 16);
}

// Settings use two columns. Rows start here and repeat every kRowStep pixels.
constexpr int kRowTop = 52, kRowStep = 86, kRowH = 78;
constexpr int kColW = 220, kLeftX = 16, kRightX = 244;

std::string charge_hint(const UiContext& ctx) {
  if (!ctx.power.is_charging) return "300 is gentle, 1000 is fastest";
  const std::string eta = knob::format_charge_eta(
      knob::charge_minutes_left(ctx.power.battery_percent, ctx.charge_ma));
  if (eta.empty()) return "Charging";
  if (eta == "full") return "Battery is full";
  return "~" + eta + " left";
}

void draw_settings(const UiContext& ctx) {
  draw_button(16, 10, 74, 34, "< Back");
  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextDatum(lgfx::middle_left);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString("Settings", 104, 27);
  draw_battery(kW - 20, 18, ctx.power);

  draw_setting(kLeftX, kRowTop, kColW, kRowH, "Fast connect", ctx.fast_connect ? "On" : "Off",
               ctx.fast_connect ? "Reserve the address in the router"
                                : "Tap to keep this address");
  draw_setting(kLeftX, kRowTop + kRowStep, kColW, kRowH, "Sleep after",
               std::to_string(ctx.sleep_minutes) + " min", "Battery only. Click to wake.");
  draw_setting(kLeftX, kRowTop + 2 * kRowStep, kColW, kRowH, "Dim after",
               std::to_string(ctx.dim_seconds) + " s", "Then the screen dims");
  const char* levels[3] = {"Low", "Medium", "High"};
  draw_setting(kRightX, kRowTop, kColW, kRowH, "Brightness", levels[ctx.brightness],
               "On battery. Lower saves more.");
  draw_setting(kRightX, kRowTop + kRowStep, kColW, kRowH, "Charge",
               std::to_string(ctx.charge_ma) + " mA", charge_hint(ctx));
  draw_setting(kRightX, kRowTop + 2 * kRowStep, kColW, kRowH, "Sounds",
               ctx.ui_sound_muted ? "Off" : "On", "Clicks and chimes");
}

}  // namespace

bool init() {
  if (!g_tft.init()) {
    Serial.println("[UI] LovyanGFX init failed!");
    return false;
  }
  // Landscape 480x320, rotated 180 degrees
  g_tft.setRotation(3);
  g_tft.fillScreen(kColBg);

  g_canvas.setPsram(true);
  g_canvas.setColorDepth(16);
  if (!g_canvas.createSprite(kW, kH)) {
    Serial.println("[UI] PSRAM sprite alloc failed, trying internal RAM...");
    g_canvas.setPsram(false);
    g_canvas.createSprite(kW, kH);
  }
  g_art_sprite.setPsram(true);
  g_art_sprite.setColorDepth(16);
  g_art_sprite.createSprite(168, 168);
  Serial.printf("[UI] Display ready (%ldx%ld)\n", (long)g_tft.width(), (long)g_tft.height());
  return true;
}

void set_album_art(const std::vector<uint8_t>& img_bytes) {
  if (img_bytes.size() < 4) {
    g_has_art = false;
    return;
  }
  g_art_sprite.fillSprite(0x1D283A);
  bool ok = false;
  // Detect JPEG (FF D8) vs PNG (89 50 4E 47)
  if (img_bytes[0] == 0xFF && img_bytes[1] == 0xD8) {
    int w = 0, h = 0;
    float sx = 1.0f, sy = 1.0f;
    if (knob::sonos::parse_jpeg_dimensions(img_bytes.data(), img_bytes.size(), &w, &h) &&
        w > 0 && h > 0) {
      float scale = std::min(168.0f / static_cast<float>(w), 168.0f / static_cast<float>(h));
      sx = scale;
      sy = scale;
    }
    ok = g_art_sprite.drawJpg(img_bytes.data(), img_bytes.size(), 0, 0, 168, 168, 0, 0, sx, sy,
                              lgfx::middle_center);
  } else if (img_bytes[0] == 0x89 && img_bytes[1] == 0x50) {
    uint32_t w = 0, h = 0;
    ok = knob::sonos::parse_png_dimensions(img_bytes.data(), img_bytes.size(), &w, &h) &&
         w <= 2000 && h <= 2000 &&
         g_art_sprite.drawPng(img_bytes.data(), img_bytes.size(), 0, 0, 168, 168, 0, 0, 0.0f, 0.0f,
                              lgfx::middle_center);
  }
  g_has_art = ok;
  char head[8];
  snprintf(head, sizeof(head), "%02X%02X", img_bytes[0], img_bytes[1]);
  diag::note("art_decode", std::string(ok ? "ok" : "FAILED") + ", starts " + head);
  Serial.printf("[UI] Album art decode: %s\n", ok ? "OK" : "FAILED");
}

void clear_album_art() { g_has_art = false; }

void render_status_screen(const std::string& title, const std::string& line1,
                          const std::string& line2) {
  g_canvas.fillSprite(kColBg);
  g_canvas.fillRoundRect(36, 48, kW - 72, kH - 96, 16, kColSurface);
  g_canvas.drawRoundRect(36, 48, kW - 72, kH - 96, 16, kColBorder);

  g_canvas.setTextDatum(lgfx::middle_center);
  g_canvas.setFont(&fonts::Font4);
  g_canvas.setTextColor(kColAmber);
  g_canvas.drawString(title.c_str(), kW / 2, 108);

  g_canvas.setFont(&fonts::Font2);
  g_canvas.setTextColor(kColText);
  g_canvas.drawString(line1.c_str(), kW / 2, 162);

  if (!line2.empty()) {
    g_canvas.setTextColor(kColMuted);
    g_canvas.drawString(line2.c_str(), kW / 2, 198);
  }
  g_canvas.pushSprite(0, 0);
}

void set_display_sleep(bool sleeping) {
  if (sleeping) {
    g_tft.sleep();
  } else {
    g_tft.wakeup();
  }
}

TouchPoint poll_touch() {
  TouchPoint pt;
  Wire.beginTransmission(board_pins::kAddrFt6336);
  Wire.write(0x02);  // TD_STATUS
  if (Wire.endTransmission(false) != 0) return pt;
  if (Wire.requestFrom(board_pins::kAddrFt6336, static_cast<uint8_t>(5)) != 5) return pt;

  uint8_t td_status = Wire.read();
  uint8_t xh = Wire.read();
  uint8_t xl = Wire.read();
  uint8_t yh = Wire.read();
  uint8_t yl = Wire.read();

  uint8_t touches = td_status & 0x0F;
  if (touches == 0 || touches > 2) return pt;

  int16_t raw_x = static_cast<int16_t>(((xh & 0x0F) << 8) | xl);
  int16_t raw_y = static_cast<int16_t>(((yh & 0x0F) << 8) | yl);

  // Rotation 3 (landscape 480x320): map portrait (320x480) -> landscape
  pt.pressed = true;
  pt.raw_x = raw_x;
  pt.raw_y = raw_y;
  pt.x = (kW - 1) - raw_y;
  pt.y = raw_x;
  if (pt.x < 0) pt.x = 0;
  if (pt.x >= kW) pt.x = kW - 1;
  if (pt.y < 0) pt.y = 0;
  if (pt.y >= kH) pt.y = kH - 1;
  return pt;
}

void render(const knob::KnobState& state, const UiContext& ctx) {
  g_canvas.fillSprite(kColBg);
  switch (state.screen()) {
    case knob::Screen::NowPlaying:
      if (state.active_room() && state.active_room()->box_active &&
          state.active_room()->is_tv) {
        draw_tv_box(state, ctx);
      } else if (state.active_room() && state.active_room()->is_tv) {
        draw_tv(state, ctx);
      } else {
        draw_now_playing(state, ctx);
      }
      break;
    case knob::Screen::BoxRemote:
      draw_box_remote(ctx);
      break;
    case knob::Screen::TvSound:
      draw_tv(state, ctx);
      break;
    case knob::Screen::VolumeOverlay:
      draw_volume_overlay(state, ctx);
      break;
    case knob::Screen::SubSurround:
      draw_sub_surround(state, ctx);
      break;
    case knob::Screen::Rooms:
      draw_rooms(state, ctx);
      break;
    case knob::Screen::Favorites:
      draw_favorites(state, ctx);
      break;
    case knob::Screen::Settings:
      draw_settings(ctx);
      break;
  }

  if (ctx.connecting) {
    g_canvas.fillRoundRect(kW / 2 - 70, kH - 26, 140, 22, 11, kColAmber);
    g_canvas.setFont(&fonts::Font2);
    g_canvas.setTextDatum(lgfx::middle_center);
    g_canvas.setTextColor(kColBg);
    g_canvas.drawString("Connecting...", kW / 2, kH - 15);
  }

  g_canvas.pushSprite(0, 0);
}

knob::StateAction handle_tap(knob::KnobState& state, const UiContext& ctx, int16_t x, int16_t y) {
  auto box_key = [&state](knob::ha::BoxKey cmd) {
    return knob::StateAction{knob::ActionType::BoxCommand, static_cast<int>(cmd),
                             state.active_room_index()};
  };
  // Right end of the volume bar: Sub and Surround, or "Click to unmute"
  auto levels_or_unmute = [&state]() {
    const auto* r = state.active_room();
    if (r && r->is_muted) return state.toggle(knob::ActionType::ToggleMute);
    return state.handle_input({knob::InputEventType::DoubleClick, 0});
  };
  switch (state.screen()) {
    case knob::Screen::BoxRemote: {
      if (x <= 110 && y < 52) {
        state.set_screen(knob::Screen::NowPlaying);
        return {};
      }
      for (const auto& k : kRemoteKeys) {
        if (std::abs(x - k.x) <= k.hw + 4 && std::abs(y - k.y) <= k.hh + 4) return box_key(k.cmd);
      }
      return {};
    }
    case knob::Screen::TvSound:
    case knob::Screen::NowPlaying: {
      // Top-left room pill -> Rooms
      if (x <= 206 && y <= 58) {
        state.set_screen(knob::Screen::Rooms);
        return {};
      }
      if (x > 206 && x <= 306 && y <= 58) {
        state.set_screen(knob::Screen::Favorites);
        return {};
      }
      if (x > 306 && x <= 394 && y <= 58) {
        return {knob::ActionType::ToggleUiSound, 0, state.active_room_index()};
      }
      // Battery pill -> Settings
      if (x > 394 && y <= 58) {
        state.set_screen(knob::Screen::Settings);
        return {};
      }
      const auto* room = state.active_room();
      if (state.screen() == knob::Screen::NowPlaying && room && room->is_tv && room->box_active) {
        if (y >= 154 && y <= 214 && x >= 208) {
          if (x < 291) return ctx.box_skip ? box_key(knob::ha::BoxKey::SkipBack) : knob::StateAction{};
          if (x <= 381) return box_key(knob::ha::BoxKey::PlayPause);
          return ctx.box_skip ? box_key(knob::ha::BoxKey::SkipForward) : knob::StateAction{};
        }
        if (y > 214 && y < 250 && x >= 208) {
          if (x >= 339) state.set_screen(knob::Screen::TvSound);
          else if (ctx.box_remote) state.set_screen(knob::Screen::BoxRemote);
          return {};
        }
        if (x >= 320 && y >= 252) return levels_or_unmute();
        if (y >= 252) state.set_screen(knob::Screen::VolumeOverlay);
        return {};
      }
      if (room && room->is_tv) {
        // Remote / Back button under the TV label
        if (x < 160 && y >= 150 && y <= 192) {
          if (state.screen() == knob::Screen::TvSound) {
            state.set_screen(knob::Screen::NowPlaying);
          } else if (ctx.box_remote) {
            state.set_screen(knob::Screen::BoxRemote);
          }
          return {};
        }
        if (y >= kTvToggleY - 6 && y < 250 && x >= kTvToggleX) {
          const knob::ActionType types[4] = {
              knob::ActionType::ToggleNightMode, knob::ActionType::ToggleSpeech,
              knob::ActionType::ToggleSub, knob::ActionType::ToggleSurround};
          int slot = (x - kTvToggleX) / kTvToggleStep;
          return slot < 4 ? state.toggle(types[slot]) : knob::StateAction{};
        }
        // Big volume number mutes
        if (x >= 240 && y > 66 && y < kTvToggleY - 6) {
          return state.toggle(knob::ActionType::ToggleMute);
        }
        if (x >= 320 && y >= 252) return levels_or_unmute();
        if (y >= 252) state.set_screen(knob::Screen::VolumeOverlay);
        return {};
      }
      if (state.screen() == knob::Screen::TvSound) {
        state.set_screen(knob::Screen::NowPlaying);
        return {};
      }
      // Prev / Play-Pause / Next buttons
      if (x >= 212 && x < 268 && y >= 180 && y <= 240) {
        return {knob::ActionType::PrevTrack, 0, state.active_room_index()};
      }
      if (x >= 268 && x <= 332 && y >= 180 && y <= 240) {
        return state.toggle(knob::ActionType::TogglePlayPause);
      }
      if (x > 332 && x <= 390 && y >= 180 && y <= 240) {
        return {knob::ActionType::NextTrack, 0, state.active_room_index()};
      }
      // Bottom-right "Knob: Volume >" -> Sub & Surround
      if (x >= 320 && y >= 252) return levels_or_unmute();
      // Bottom volume bar -> open Volume overlay
      if (x < 320 && y >= 252) {
        state.set_screen(knob::Screen::VolumeOverlay);
        return {};
      }
      return {};
    }
    case knob::Screen::VolumeOverlay: {
      if (x < 130 && y > 90 && y < 240) {
        return state.handle_input({knob::InputEventType::TurnDelta, -2});
      }
      if (x > kW - 130 && y > 90 && y < 240) {
        return state.handle_input({knob::InputEventType::TurnDelta, 2});
      }
      // Tap center arc -> toggle mute
      if (x >= 160 && x <= 320 && y >= 90 && y <= 240) {
        return state.handle_input({knob::InputEventType::Click, 0});
      }
      state.set_screen(knob::Screen::NowPlaying);
      return {};
    }
    case knob::Screen::SubSurround: {
      // 3 tabs
      if (y >= 48 && y <= 98) {
        if (x < 166) state.set_eq_target(knob::EqTarget::Volume);
        else if (x < 314) state.set_eq_target(knob::EqTarget::Sub);
        else state.set_eq_target(knob::EqTarget::Surround);
        return {};
      }
      if (x < 130 && y >= 110 && y <= 200) {
        return state.handle_input({knob::InputEventType::TurnDelta, -1});
      }
      if (x > kW - 130 && y >= 110 && y <= 200) {
        return state.handle_input({knob::InputEventType::TurnDelta, 1});
      }
      // On/Off button under the level
      if (x >= 160 && x <= 320 && y >= 242 && y <= 292) {
        if (state.eq_target() == knob::EqTarget::Sub) {
          return state.toggle(knob::ActionType::ToggleSub);
        }
        if (state.eq_target() == knob::EqTarget::Surround) {
          return state.toggle(knob::ActionType::ToggleSurround);
        }
      }
      // Tap center or bottom -> back to Now Playing
      state.set_screen(knob::Screen::NowPlaying);
      return {};
    }
    case knob::Screen::Rooms: {
      // Back button (top-left)
      if (x <= 110 && y < 56) {
        state.set_screen(knob::Screen::NowPlaying);
        return {};
      }
      if (x >= 344 && y < 52) {
        state.set_screen(knob::Screen::Favorites);
        return {};
      }
      int idx = (y - 56) / 62;
      if (y >= 56 && idx >= 0 && idx < static_cast<int>(state.rooms().size())) {
        // Right side "+ Group / Grouped" pill on non-active rooms
        if (x >= 350 && idx != state.active_room_index()) {
          return {knob::ActionType::ToggleGroupRoom, idx, state.active_room_index()};
        }
        state.select_room(idx);
        return {knob::ActionType::SelectRoom, 0, idx};
      }
      return {};
    }
    case knob::Screen::Favorites: {
      if (x <= 110 && y < 54) {
        state.set_screen(knob::Screen::NowPlaying);
        return {};
      }
      int idx = (y - 54) / 52;
      if (y >= 54 && idx >= 0 && idx < 5) {
        state.set_screen(knob::Screen::NowPlaying);
        return {knob::ActionType::PlayFavorite, idx, state.active_room_index()};
      }
      return {};
    }
    case knob::Screen::Settings: {
      if (x <= 110 && y < 52) {
        state.set_screen(knob::Screen::NowPlaying);
        return {};
      }
      if (y < kRowTop) return {};
      const int row = (y - kRowTop) / kRowStep;
      if (row < 0 || row > 2) return {};
      const bool right = x >= kRightX;
      if (!right && (x < kLeftX || x >= kLeftX + kColW)) return {};
      if (right && x >= kRightX + kColW) return {};
      if (!right) {
        if (row == 0) return {knob::ActionType::ToggleFastConnect, 0, 0};
        if (row == 1) return {knob::ActionType::NextSleepTime, 0, 0};
        return {knob::ActionType::NextDimTime, 0, 0};
      }
      if (row == 0) return {knob::ActionType::NextBrightness, 0, 0};
      if (row == 1) return {knob::ActionType::NextChargeSpeed, 0, 0};
      return {knob::ActionType::ToggleUiSound, 0, 0};
    }
  }
  return {};
}

}  // namespace display_ui
