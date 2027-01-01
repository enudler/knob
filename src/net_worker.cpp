#include "net_worker.h"

#include <Arduino.h>

#include <deque>
#include <mutex>

#include "ha_client.h"
#include "job_queue.h"
#include "sonos_client.h"

namespace net_worker {

namespace {

std::mutex g_lock;
knob::JobQueue<Job> g_jobs;
std::deque<Result> g_results;
TaskHandle_t g_task = nullptr;
std::string g_muted_ip;  // room last seen muted; only the network task touches it

// A refresh gives way as soon as the user asks for something.
bool action_waiting() {
  std::lock_guard<std::mutex> guard(g_lock);
  return g_jobs.has_other_than("refresh");
}

void run_action(const Job& job) {
  const auto& room = job.room;
  switch (job.action) {
    case knob::ActionType::SetVolume:
      sonos_client::set_volume(room, job.value);
      // Changing the volume unmutes on screen, so tell the speaker too
      if (g_muted_ip == room.ip && sonos_client::set_mute(room, false)) g_muted_ip.clear();
      break;
    case knob::ActionType::ToggleMute:
      if (sonos_client::set_mute(room, job.value != 0)) {
        g_muted_ip = job.value != 0 ? room.ip : "";
      }
      break;
    case knob::ActionType::TogglePlayPause:
      job.value != 0 ? sonos_client::play(room) : sonos_client::pause(room);
      break;
    case knob::ActionType::NextTrack: sonos_client::next_track(room); break;
    case knob::ActionType::PrevTrack: sonos_client::prev_track(room); break;
    case knob::ActionType::SetSubLevel: sonos_client::set_sub_level(room, job.value); break;
    case knob::ActionType::SetSurroundLevel:
      sonos_client::set_surround_level(room, job.value);
      break;
    case knob::ActionType::ToggleSub:
      sonos_client::set_switch(room, "SubEnable", job.value != 0);
      break;
    case knob::ActionType::ToggleSurround:
      sonos_client::set_switch(room, "SurroundEnable", job.value != 0);
      break;
    case knob::ActionType::ToggleNightMode:
      sonos_client::set_switch(room, "NightMode", job.value != 0);
      break;
    case knob::ActionType::ToggleSpeech:
      sonos_client::set_switch(room, "DialogLevel", job.value != 0);
      break;
    case knob::ActionType::BoxCommand:
      ha_client::send_key(static_cast<knob::ha::BoxKey>(job.value));
      break;
    case knob::ActionType::PlayFavorite: sonos_client::play_favorite(room, job.favorite); break;
    case knob::ActionType::ToggleGroupRoom:
      // value != 0 means the target is already grouped
      job.value != 0 ? sonos_client::ungroup_room(job.target)
                     : sonos_client::group_room(job.target, room);
      break;
    default: break;
  }
}

void execute(const Job& job, Result& res) {
  res.kind = job.kind;
  res.epoch = job.epoch;
  res.action = job.action;

  if (job.kind == Kind::Discover) {
    res.rooms = sonos_client::discover_rooms();
    res.ok = !res.rooms.empty();
    if (res.ok) res.favorites = sonos_client::fetch_favorites(res.rooms.front().ip);
    return;
  }

  if (job.kind == Kind::Scan) {
    res.rooms = job.rooms;
    res.ok = sonos_client::scan_playing(res.rooms, action_waiting);
    return;
  }

  if (job.kind == Kind::Action) {
    run_action(job);
    if (job.action == knob::ActionType::ToggleGroupRoom) {
      res.rooms = sonos_client::discover_rooms();
    }
    res.ok = true;
    return;
  }

  res.room = job.room;
  res.ok = sonos_client::refresh_room(res.room, &res.meta, action_waiting);
  if (res.ok) g_muted_ip = res.room.is_muted ? res.room.ip : "";
  if (!res.ok || job.quick || action_waiting()) return;

  // While the soundbar plays TV, the picture and title come from the TV box
  std::string art_url = res.meta.album_art_uri;
  res.room.box_active = false;
  if (res.room.is_tv && ha_client::configured()) {
    res.box = ha_client::fetch_state();
    res.room.box_active = res.box.active();
    if (res.room.box_active) art_url = ha_client::picture_url(res.box.picture);
  }
  if (action_waiting()) return;
  if (art_url == job.known_art_url) {
    sonos_client::lookup_music_format(res.room, res.meta.track_uri);
    return;
  }
  res.art_changed = true;
  res.art_url = art_url;
  if (!res.art_url.empty() && !sonos_client::fetch_album_art(res.art_url, res.art, 600000)) {
    res.art.clear();
  }
}

void task(void*) {
  for (;;) {
    Job job;
    bool have;
    {
      std::lock_guard<std::mutex> guard(g_lock);
      have = g_jobs.pop(&job);
    }
    if (!have) {
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      continue;
    }
    Result res;
    execute(job, res);
    std::lock_guard<std::mutex> guard(g_lock);
    g_results.push_back(std::move(res));
  }
}

}  // namespace

void begin() {
  // Core 0 next to the Wi-Fi stack; the Arduino UI loop runs on core 1.
  xTaskCreatePinnedToCore(task, "sonos", 16384, nullptr, 1, &g_task, 0);
}

void post(Job job) {
  {
    std::lock_guard<std::mutex> guard(g_lock);
    g_jobs.push(std::move(job));
  }
  if (g_task) xTaskNotifyGive(g_task);
}

bool take_result(Result* out) {
  std::lock_guard<std::mutex> guard(g_lock);
  if (g_results.empty()) return false;
  *out = std::move(g_results.front());
  g_results.pop_front();
  return true;
}

}  // namespace net_worker
