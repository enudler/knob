#include <Arduino.h>
#include <WiFi.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>

#include <string>
#include <vector>

#include "audio_fx.h"
#include "board_hw.h"
#include "board_pins.h"
#include "diag.h"
#include "display_ui.h"
#include "ec11_input.h"
#include "ha_client.h"
#include "knob_state.h"
#include "net_worker.h"
#include "options.h"
#include "ota_updater.h"
#include "settings.h"
#include "sonos_client.h"
#include "wake_cache.h"
#include "wifi_manager.h"

namespace {

constexpr uint32_t kScreenOffAfterDimMs = 15000;  // screen off this long after dimming
constexpr uint32_t kStaleGiveUpMs    = 8000;    // no answer from the saved speaker
constexpr uint32_t kTouchDebounceMs  = 180;
constexpr int kBootButton = 0;
constexpr uint32_t kBoostMs          = 8000;    // full speed this long after input
constexpr uint32_t kPollActiveMs     = 3000;
constexpr uint32_t kPollDimmedMs     = 10000;

enum class PowerMode { Active, Dimmed, ScreenOff };

knob::KnobState g_state;
display_ui::UiContext g_ctx;
std::vector<knob::sonos::FavoriteItem> g_favorites;
PowerMode g_power_mode = PowerMode::Active;
bool g_was_pressed = false;
uint32_t g_last_tap_ms = 0;
// Slide on the bottom volume bar. Relative to where the finger landed, so
// touching the far end can never jump to full volume.
struct VolumeSlide {
  bool active = false;
  bool moved = false;
  int start_x = 0;
  int start_volume = 0;
  int misses = 0;  // consecutive empty touch reads
} g_slide;
constexpr int kVolumeBarTop = 248;
constexpr int kVolumeBarRight = 320;
constexpr int kVolumeBarWidth = 240;
constexpr int kSlideStartPx = 8;
uint32_t g_last_interaction_ms = 0;
uint32_t g_last_poll_ms = 0;
uint32_t g_last_render_ms = 0;
bool g_dirty = true;
bool g_was_charging = false;
std::string g_last_art_url;
uint32_t g_epoch = 0;            // bumps on each action; older refreshes are stale
uint32_t g_refresh_at = 0;       // extra refresh scheduled after an action
uint32_t g_last_power_read = 0;
bool g_refresh_pending = false;
bool g_discovering = false;
std::string g_busy_title;        // non-empty while a slow action runs
int g_art_failures = 0;
uint32_t g_scan_epoch = 0;       // a user action after the scan started cancels its switch
int g_cpu_mhz = 240;
wifi_ps_type_t g_wifi_power = WIFI_PS_NONE;

// After a wake the screen shows what was saved before sleep. Until the speaker
// answers, knob input waits, so an old volume is never sent to it.
bool g_stale = false;
uint32_t g_stale_since = 0;
std::vector<knob::InputEvent> g_held;
bool g_woke = false;
bool g_want_discovery = false;  // refresh the room list once things are quiet
bool g_quiet_discovery = false;
bool g_retried_dhcp = false;

uint8_t active_backlight() {
  constexpr uint8_t kBattery[3] = {30, 50, 70};
  return g_ctx.power.usb_connected ? 85 : kBattery[options::brightness()];
}

// How long each step of a wake took, shown on /status
void note_time(const char* key) {
  diag::note(key, std::to_string(millis()) + " ms after " + (g_woke ? "wake" : "start"));
}

void read_options() {
  g_ctx.fast_connect = options::fast_connect();
  g_ctx.sleep_minutes = options::sleep_minutes();
  g_ctx.brightness = options::brightness();
  g_ctx.dim_seconds = options::dim_seconds();
  g_ctx.charge_ma = options::charge_ma();
}

// CPU and Wi-Fi run flat out only while someone is using the remote.
void set_performance(int cpu_mhz, wifi_ps_type_t wifi_power) {
  if (cpu_mhz != g_cpu_mhz) {
    setCpuFrequencyMhz(cpu_mhz);
    g_cpu_mhz = cpu_mhz;
  }
  if (wifi_power != g_wifi_power && wifi_mgr::status() == wifi_mgr::Status::Connected) {
    WiFi.setSleep(wifi_power);
    g_wifi_power = wifi_power;
  }
}

void clear_art();

// Looks for what is playing so the remote can open on it.
void request_scan() {
  if (g_state.rooms().empty()) return;
  g_scan_epoch = g_epoch;
  net_worker::Job job;
  job.kind = net_worker::Kind::Scan;
  job.key = "scan";
  job.rooms = g_state.rooms();
  net_worker::post(std::move(job));
}

void wake_display(uint32_t now) {
  set_performance(240, WIFI_PS_NONE);
  if (g_power_mode == PowerMode::ScreenOff) {
    display_ui::set_display_sleep(false);
    if (!g_state.rooms().empty()) display_ui::render(g_state, g_ctx);
    board_hw::set_backlight(active_backlight());
    g_power_mode = PowerMode::Active;
    g_refresh_at = now;  // refresh Sonos immediately on wake
    request_scan();
    g_dirty = true;
    Serial.println("[PWR] Woke from screen-off sleep.");
  } else if (g_power_mode == PowerMode::Dimmed) {
    board_hw::set_backlight(active_backlight());
    g_power_mode = PowerMode::Active;
  }
  g_last_interaction_ms = now;
}

void enter_deep_sleep() {
  Serial.println("[PWR] Entering deep sleep (wake via knob SW IO21 or BOOT IO0)...");
  audio_fx::play(audio_fx::Effect::Sleep);
  display_ui::render_status_screen("Sleeping", "Click knob to wake", "");
  delay(600);
  // Wait for button release so it doesn't immediately re-wake
  uint32_t t0 = millis();
  while ((digitalRead(board_pins::kEc11Sw) == LOW || digitalRead(kBootButton) == LOW) &&
         (millis() - t0 < 3000)) {
    delay(20);
  }
  Serial.flush();
  wake_cache::save(g_state.rooms(), g_state.active_room_index());
  audio_fx::sleep_codec();
  board_hw::hold_backlight_off();
  display_ui::set_display_sleep(true);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);

  // Wake on EC11 push-button (IO21 LOW) or board BOOT button (IO0 LOW)
  uint64_t mask = (1ULL << board_pins::kEc11Sw) | (1ULL << 0);
  esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  // Keep IO21 pulled up while asleep so an unwired pin cannot wake the board
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  rtc_gpio_pulldown_dis(static_cast<gpio_num_t>(board_pins::kEc11Sw));
  rtc_gpio_pullup_en(static_cast<gpio_num_t>(board_pins::kEc11Sw));
  esp_deep_sleep_start();
}

void clear_art() {
  g_last_art_url.clear();
  display_ui::clear_album_art();
}

void show_busy(const std::string& title, const std::string& detail) {
  g_busy_title = title;
  display_ui::render_status_screen(title, detail, "");
}

void execute_sonos_action(const knob::StateAction& act) {
  if (act.type == knob::ActionType::ToggleUiSound) {
    audio_fx::set_muted(!audio_fx::is_muted());
    g_ctx.ui_sound_muted = audio_fx::is_muted();
    audio_fx::play(audio_fx::Effect::Click);
    g_dirty = true;
    return;
  }

  if (act.type == knob::ActionType::ToggleFastConnect ||
      act.type == knob::ActionType::NextSleepTime ||
      act.type == knob::ActionType::NextBrightness ||
      act.type == knob::ActionType::NextDimTime ||
      act.type == knob::ActionType::NextChargeSpeed) {
    if (act.type == knob::ActionType::NextSleepTime) {
      options::next_sleep_minutes();
    } else if (act.type == knob::ActionType::NextBrightness) {
      options::next_brightness();
      board_hw::set_backlight(active_backlight());
    } else if (act.type == knob::ActionType::NextDimTime) {
      options::next_dim_seconds();
    } else if (act.type == knob::ActionType::NextChargeSpeed) {
      options::next_charge_ma();
      board_hw::set_charge_current_ma(options::charge_ma());
    } else if (options::fast_connect()) {
      options::disable_fast_connect();
    } else {
      wifi_mgr::enable_fast_connect();
    }
    read_options();
    g_dirty = true;
    return;
  }

  auto* room = g_state.active_room_mut();
  if (!room || wifi_mgr::status() != wifi_mgr::Status::Connected) return;

  ++g_epoch;
  g_refresh_at = millis();

  if (act.type == knob::ActionType::SelectRoom) {
    Serial.printf("[UI] Switched active room to '%s' (%s)\n", room->name.c_str(),
                  room->ip.c_str());
    clear_art();
    return;
  }

  net_worker::Job job;
  job.kind = net_worker::Kind::Action;
  job.action = act.type;
  job.value = act.value;
  job.room = *room;

  switch (act.type) {
    case knob::ActionType::SetVolume: job.key = "vol:" + room->ip; break;
    case knob::ActionType::SetSubLevel: job.key = "sub:" + room->ip; break;
    case knob::ActionType::SetSurroundLevel: job.key = "sur:" + room->ip; break;
    case knob::ActionType::PlayFavorite:
      if (act.value < 0 || act.value >= static_cast<int>(g_favorites.size())) return;
      job.favorite = g_favorites[act.value];
      room->is_playing = true;
      clear_art();
      show_busy("Loading Favorite", job.favorite.title);
      break;
    case knob::ActionType::ToggleGroupRoom: {
      const auto& rooms = g_state.rooms();
      if (act.value < 0 || act.value >= static_cast<int>(rooms.size()) ||
          act.value == g_state.active_room_index()) {
        return;
      }
      job.target = rooms[act.value];
      bool grouped = !room->coordinator_uuid.empty() &&
                     job.target.coordinator_uuid == room->coordinator_uuid;
      job.value = grouped ? 1 : 0;
      show_busy(grouped ? "Ungrouping" : "Grouping", job.target.name);
      break;
    }
    default: break;
  }
  net_worker::post(std::move(job));
}

void request_refresh() {
  const auto* room = g_state.active_room();
  if (!room) return;
  net_worker::Job job;
  job.kind = net_worker::Kind::Refresh;
  job.key = "refresh";
  job.epoch = g_epoch;
  job.room = *room;
  job.known_art_url = g_last_art_url;
  job.quick = g_stale;
  g_refresh_pending = true;
  net_worker::post(std::move(job));
}

// Quiet keeps the current screen up while the room list is read again
void request_discovery(bool quiet = false) {
  if (g_discovering) return;
  g_discovering = true;
  g_quiet_discovery = quiet;
  if (!quiet) {
    display_ui::render_status_screen("Knob", "Finding Sonos speakers...",
                                     "Wi-Fi: " + wifi_mgr::ip_string());
  }
  net_worker::Job job;
  job.kind = net_worker::Kind::Discover;
  net_worker::post(std::move(job));
}

// The new room list knows the grouping; keep what only a refresh reads
std::vector<knob::RoomInfo> merge_rooms(std::vector<knob::RoomInfo> fresh) {
  for (auto& r : fresh) {
    for (const auto& old : g_state.rooms()) {
      if (old.ip != r.ip) continue;
      knob::RoomInfo kept = old;
      kept.name = r.name;
      kept.coordinator_ip = r.coordinator_ip;
      kept.coordinator_uuid = r.coordinator_uuid;
      kept.grouped_with = r.grouped_with;
      kept.has_sub = r.has_sub;
      kept.has_surround = r.has_surround;
      kept.is_playing = r.is_playing;
      kept.volume = r.volume;
      r = std::move(kept);
      break;
    }
  }
  return fresh;
}

void end_stale() {
  g_stale = false;
  g_ctx.connecting = false;
  g_dirty = true;
}

// Acts on one knob event
void apply_input(const knob::InputEvent& ev) {
  if (!g_busy_title.empty()) return;
  if (ev.type == knob::InputEventType::TurnDelta) {
    audio_fx::play(audio_fx::Effect::Tick);
  } else if (ev.type == knob::InputEventType::DoubleClick ||
             ev.type == knob::InputEventType::LongPress) {
    audio_fx::play(audio_fx::Effect::Switch);
  } else if (ev.type == knob::InputEventType::Click) {
    audio_fx::play(audio_fx::Effect::Click);
  }
  auto act = g_state.handle_input(ev);
  g_dirty = true;
  if (act.type != knob::ActionType::None) execute_sonos_action(act);
}

void apply_results() {
  net_worker::Result res;
  while (net_worker::take_result(&res)) {
    if (res.kind == net_worker::Kind::Discover) {
      g_discovering = false;
      if (!res.ok) {
        if (g_quiet_discovery) continue;
        if (!g_retried_dhcp && wifi_mgr::fall_back_to_dhcp()) {
          g_retried_dhcp = true;
          request_discovery();
          continue;
        }
        display_ui::render_status_screen("No Sonos Found", "Check Wi-Fi network and tap to retry",
                                         "IP: " + wifi_mgr::ip_string());
        continue;
      }
      g_state.set_rooms(merge_rooms(std::move(res.rooms)));
      g_favorites = std::move(res.favorites);
      g_ctx.favorites = &g_favorites;
      g_refresh_at = millis();
      g_dirty = true;
      note_time("time_room_list");
      // Do not jump to another room once the user has started using this one
      if (!g_quiet_discovery || g_epoch == 0) request_scan();
    } else if (res.kind == net_worker::Kind::Scan) {
      if (!res.ok || g_scan_epoch != g_epoch || g_slide.active || !g_busy_title.empty()) continue;
      if (g_state.show_playing(res.rooms)) {
        ++g_epoch;  // drop any refresh still running for the previous room
        clear_art();
        g_refresh_at = millis();
      }
      g_dirty = true;
    } else if (res.kind == net_worker::Kind::Action) {
      if (!res.rooms.empty()) g_state.set_rooms(std::move(res.rooms));
      if (res.action == knob::ActionType::PlayFavorite ||
          res.action == knob::ActionType::ToggleGroupRoom) {
        g_busy_title.clear();
      }
      // Speakers report a new track a moment after they accept the command
      g_refresh_at = millis() + 500;
      g_dirty = true;
    } else {
      g_refresh_pending = false;
      auto* room = g_state.active_room_mut();
      if (g_stale && !res.ok) {  // the saved speaker is gone: search again
        g_held.clear();
        end_stale();
        wifi_mgr::fall_back_to_dhcp();
        g_want_discovery = false;
        request_discovery();
        continue;
      }
      if (!res.ok || res.epoch != g_epoch || !room || room->ip != res.room.ip) continue;
      *room = res.room;
      g_ctx.box = res.box;
      g_ctx.elapsed_sec = res.meta.rel_time_sec;
      g_ctx.duration_sec = res.meta.duration_sec;
      if (res.art_changed) {
        if (res.art_url.empty()) {
          g_last_art_url.clear();
          display_ui::clear_album_art();
        } else if (!res.art.empty()) {
          g_last_art_url = res.art_url;
          g_art_failures = 0;
          display_ui::set_album_art(res.art);
        } else {
          // Leave the URL unrecorded so the next poll tries again, a few times
          display_ui::clear_album_art();
          g_last_art_url.clear();
          if (++g_art_failures >= 3) {
            g_last_art_url = res.art_url;
            g_art_failures = 0;
          }
        }
      }
      diag::note("room", room->name + (room->is_tv ? ", TV" : "") +
                             (room->is_playing ? ", playing" : ", not playing"));
      diag::note("format", room->format.empty() ? "not reported" : room->format);
      diag::note("art_wanted", res.meta.album_art_uri.empty() && !room->box_active ? "none" : "yes");
      diag::note("tv_box", !res.box.valid ? "no reply or not asked"
                                            : res.box.state + " " + res.box.app +
                                                  (res.box.picture.empty() ? ", no picture" : ""));
      g_dirty = true;
      if (g_stale) {
        end_stale();
        note_time("time_ready");
        std::vector<knob::InputEvent> held;
        held.swap(g_held);
        for (const auto& ev : held) apply_input(ev);
        g_refresh_at = millis();  // now fetch the picture too
      }
    }
  }
}

// Holding BOOT for 3 s opens the setup page; pressing it there leaves again.
void poll_setup_button(bool in_setup) {
  static uint32_t pressed_at = 0;
  static bool released = false;  // ignore a press that woke or started the board
  if (digitalRead(kBootButton) == HIGH) {
    released = true;
    pressed_at = 0;
    return;
  }
  if (!released) return;
  const uint32_t now = millis();
  if (pressed_at == 0) pressed_at = now;
  if (now - pressed_at < (in_setup ? 50 : 3000)) return;
  if (!in_setup) Settings::request_setup();
  ESP.restart();
}

}  // namespace

void setup() {
  const bool woke = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1;
  rtc_gpio_deinit(static_cast<gpio_num_t>(board_pins::kEc11Sw));
  rtc_gpio_deinit(GPIO_NUM_0);
  pinMode(kBootButton, INPUT_PULLUP);
  Serial.begin(115200);
  g_woke = woke;
  if (!woke) delay(500);
  options::load();
  read_options();
  Serial.println("\n=== Knob — Sonos Touchscreen Remote ===");

  board_hw::init_i2c_and_peripherals();
  board_hw::reset_lcd_via_expander();

  if (!display_ui::init()) {
    Serial.println("[MAIN] Display init failed!");
    while (true) delay(1000);
  }
  audio_fx::init(!woke);
  g_ctx.ui_sound_muted = audio_fx::is_muted();
  g_ctx.box_remote = ha_client::has_key(knob::ha::BoxKey::Up);
  g_ctx.box_skip = ha_client::has_key(knob::ha::BoxKey::SkipBack);
  ec11_input::init();
  net_worker::begin();
  if (!woke) audio_fx::play(audio_fx::Effect::Switch);

  g_ctx.power = board_hw::read_power_status();
  g_was_charging = g_ctx.power.is_charging;
  if (g_was_charging) audio_fx::play(audio_fx::Effect::Charge);
  board_hw::set_backlight(active_backlight());
  Serial.printf("[HW] Power: usb=%d batt=%d pct=%d charging=%d\n",
                g_ctx.power.usb_connected, g_ctx.power.battery_present,
                g_ctx.power.battery_percent, g_ctx.power.is_charging);

  const bool force_setup = Settings::take_setup_request();
  std::vector<knob::RoomInfo> saved;
  int saved_active = 0;
  if (woke && !force_setup && wake_cache::load(&saved, &saved_active)) {
    g_state.set_rooms(std::move(saved));
    g_state.select_room(saved_active);
    g_stale = true;
    g_ctx.connecting = true;
    g_ctx.favorites = &g_favorites;
    display_ui::render(g_state, g_ctx);
    note_time("time_first_screen");
  } else {
    display_ui::render_status_screen("Knob", "Connecting to Wi-Fi...", "");
  }
  wifi_mgr::begin(force_setup);
  note_time("time_wifi");
  g_ctx.ip = wifi_mgr::ip_string();

  if (wifi_mgr::status() == wifi_mgr::Status::Setup) {
    display_ui::render_status_screen("Setup",
                                     std::string("Join Wi-Fi ") + wifi_mgr::setup_ssid() +
                                         ", password " + wifi_mgr::setup_password(),
                                     "Then open http://192.168.4.1");
  } else {
    g_ctx.wifi_connected = true;
    ota_updater::begin();
    if (g_stale) {
      g_refresh_at = millis();
      g_want_discovery = true;
    } else {
      request_discovery();
    }
  }

  g_last_interaction_ms = millis();
  g_stale_since = millis();
  g_last_poll_ms = millis();
  g_last_render_ms = millis();
}

void loop() {
  wifi_mgr::tick();
  diag::tick();

  const bool in_setup = wifi_mgr::status() == wifi_mgr::Status::Setup;
  poll_setup_button(in_setup);
  if (in_setup) {
    delay(10);
    return;
  }

  // Handle incoming Wi-Fi OTA updates (pauses normal UI/sleep during transfer)
  if (ota_updater::tick()) {
    delay(5);
    return;
  }

  uint32_t now = millis();

  // 1. Poll EC11 rotary encoder
  knob::InputEvent enc_ev{};
  if (ec11_input::poll(&enc_ev)) {
    if (enc_ev.type == knob::InputEventType::PowerOffHold) {
      enter_deep_sleep();
    }
    bool was_off = (g_power_mode == PowerMode::ScreenOff);
    wake_display(now);
    if (!was_off) {
      if (g_stale) {
        if (g_held.size() < 32) g_held.push_back(enc_ev);
      } else {
        apply_input(enc_ev);
      }
    }
  }

  // 2. Poll FT6336 capacitive touch (with 180 ms debounce)
  auto pt = display_ui::poll_touch();
  if (g_slide.active) {
    if (pt.pressed) {
      g_slide.misses = 0;
      wake_display(now);
      int dx = pt.x - g_slide.start_x;
      if (abs(dx) >= kSlideStartPx) g_slide.moved = true;
      if (g_slide.moved) {
        auto act = g_state.set_volume(g_slide.start_volume + dx * 100 / kVolumeBarWidth);
        if (act.type != knob::ActionType::None) {
          execute_sonos_action(act);
          g_dirty = true;
        }
      }
    } else if (++g_slide.misses >= 3) {
      // A tap that never slid still opens the volume dial
      if (!g_slide.moved) {
        g_state.set_screen(knob::Screen::VolumeOverlay);
        audio_fx::play(audio_fx::Effect::Switch);
        g_dirty = true;
      }
      g_slide.active = false;
      g_was_pressed = false;
    }
  } else if (pt.pressed && !g_was_pressed && (now - g_last_tap_ms >= kTouchDebounceMs)) {
    g_was_pressed = true;
    g_last_tap_ms = now;
    Serial.printf("[TOUCH] raw=(%d,%d) mapped=(%d,%d) screen=%d\n",
                  pt.raw_x, pt.raw_y, pt.x, pt.y, static_cast<int>(g_state.screen()));

    if (g_power_mode == PowerMode::ScreenOff) {
      // First tap just wakes the screen cleanly without accidental button press
      wake_display(now);
    } else if (g_stale) {
      wake_display(now);  // taps wait for the speaker's answer
    } else {
      wake_display(now);
      if (g_state.rooms().empty()) {
        request_discovery();
      } else if (g_busy_title.empty() && (g_state.screen() == knob::Screen::NowPlaying ||
                  g_state.screen() == knob::Screen::TvSound) &&
                 pt.y >= kVolumeBarTop && pt.x < kVolumeBarRight) {
        g_slide = {true, false, pt.x, g_state.active_room()->volume, 0};
      } else if (g_busy_title.empty()) {
        auto before_screen = g_state.screen();
        auto act = display_ui::handle_tap(g_state, g_ctx, pt.x, pt.y);
        audio_fx::play(g_state.screen() != before_screen ? audio_fx::Effect::Switch
                                                         : audio_fx::Effect::Click);
        g_dirty = true;
        if (act.type != knob::ActionType::None) {
          execute_sonos_action(act);
        }
      }
    }
  } else if (!pt.pressed) {
    g_was_pressed = false;
  }

  apply_results();

  if (g_stale) {
    if (wifi_mgr::status() != wifi_mgr::Status::Connected) {
      g_stale_since = millis();
    } else if (millis() - g_stale_since >= kStaleGiveUpMs) {
      g_held.clear();
      end_stale();
    }
  } else if (g_want_discovery && millis() - g_last_interaction_ms >= 2000) {
    g_want_discovery = false;
    request_discovery(true);
  }

  // 3. Power management state machine (Active -> Dimmed -> ScreenOff -> DeepSleep on battery)
  if (now - g_last_power_read >= 1000) {
    g_last_power_read = now;
    const bool was_usb = g_ctx.power.usb_connected;
    const int was_pct = g_ctx.power.battery_percent;
    g_ctx.power = board_hw::read_power_status();
    if (g_power_mode == PowerMode::Active && was_usb != g_ctx.power.usb_connected) {
      board_hw::set_backlight(active_backlight());
      g_dirty = true;
    }
    if (g_ctx.power.is_charging && !g_was_charging) {
      audio_fx::play(audio_fx::Effect::Charge);
    }
    if (g_ctx.power.is_charging != g_was_charging ||
        g_ctx.power.battery_percent != was_pct) {
      g_dirty = true;
    }
    g_was_charging = g_ctx.power.is_charging;
  }
  // Results and input above can move g_last_interaction_ms past `now`
  uint32_t idle_ms = millis() - g_last_interaction_ms;
  const uint32_t dim_after_ms = static_cast<uint32_t>(options::dim_seconds()) * 1000u;
  const uint32_t screen_off_after_ms = dim_after_ms + kScreenOffAfterDimMs;
  if (g_power_mode == PowerMode::Active && idle_ms >= dim_after_ms) {
    board_hw::set_backlight(12);
    g_power_mode = PowerMode::Dimmed;
  } else if (g_power_mode == PowerMode::Dimmed && idle_ms >= screen_off_after_ms) {
    board_hw::set_backlight(0);
    display_ui::set_display_sleep(true);
    audio_fx::suspend();
    g_power_mode = PowerMode::ScreenOff;
    Serial.println("[PWR] Screen off (tap or knob to wake).");
  }

  if (g_power_mode == PowerMode::Active) {
    set_performance(idle_ms < kBoostMs ? 240 : 160,
                    idle_ms < kBoostMs ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM);
  } else {
    set_performance(80, g_power_mode == PowerMode::Dimmed ? WIFI_PS_MIN_MODEM : WIFI_PS_MAX_MODEM);
  }

  if (g_power_mode == PowerMode::ScreenOff) {
    if (idle_ms >= options::sleep_minutes() * 60000u && !g_ctx.power.usb_connected &&
        g_ctx.power.battery_present) {
      enter_deep_sleep();
    }
    // Short enough that a quick tap or knob click is never missed
    delay(40);
    return;
  }

  // 4. Auto-return timeout for VolumeOverlay / SubSurround
  if (g_state.screen() == knob::Screen::VolumeOverlay ||
      g_state.screen() == knob::Screen::SubSurround) {
    auto before = g_state.screen();
    g_state.handle_input(
        {knob::InputEventType::TimeoutTick, static_cast<int>(idle_ms)});
    if (g_state.screen() != before) {
      g_dirty = true;
    }
  }

  // 5. Keep Sonos state fresh, in the background
  uint32_t poll_ms = (g_power_mode == PowerMode::Active) ? kPollActiveMs : kPollDimmedMs;
  bool scheduled = g_refresh_at != 0 && static_cast<int32_t>(millis() - g_refresh_at) >= 0;
  if (!g_state.rooms().empty() && g_busy_title.empty() && !g_slide.active &&
      (scheduled || (!g_refresh_pending && now - g_last_poll_ms >= poll_ms))) {
    g_refresh_at = 0;
    g_last_poll_ms = now;
    request_refresh();
  }

  // 6. Render if dirty
  if (g_dirty && g_busy_title.empty() && !g_state.rooms().empty()) {
    display_ui::render(g_state, g_ctx);
    g_last_render_ms = now;
    g_dirty = false;
  }

  delay(g_power_mode == PowerMode::Active ? 5 : 20);
}
