#include <unity.h>

#include "charge_eta.h"
#include "ha_protocol.h"
#include "job_queue.h"
#include "knob_state.h"
#include "sonos_protocol.h"

using namespace knob;

static std::vector<RoomInfo> make_sample_rooms() {
  RoomInfo arc;
  arc.name = "Arc";
  arc.ip = "192.168.1.11";
  arc.volume = 32;
  arc.has_sub = true;
  arc.has_surround = true;
  arc.sub_level = 3;
  arc.surround_level = 0;
  arc.is_playing = true;

  RoomInfo bedroom;
  bedroom.name = "Bedroom Sonos";
  bedroom.ip = "192.168.1.12";
  bedroom.volume = 18;
  bedroom.is_playing = false;

  RoomInfo balcony;
  balcony.name = "Balcony Sonos";
  balcony.ip = "192.168.1.13";
  balcony.volume = 15;
  balcony.is_playing = false;

  return {arc, bedroom, balcony};
}

void test_turn_opens_volume_overlay_and_clamps() {
  KnobState st;
  st.set_rooms(make_sample_rooms());

  auto act = st.handle_input({InputEventType::TurnDelta, 2});
  TEST_ASSERT_EQUAL(static_cast<int>(Screen::VolumeOverlay), static_cast<int>(st.screen()));
  TEST_ASSERT_EQUAL(static_cast<int>(ActionType::SetVolume), static_cast<int>(act.type));
  TEST_ASSERT_EQUAL(36, act.value);
  TEST_ASSERT_EQUAL(36, st.active_room()->volume);

  // Clamp at 100
  act = st.handle_input({InputEventType::TurnDelta, 50});
  TEST_ASSERT_EQUAL(100, act.value);

  // Timeout returns to NowPlaying
  st.handle_input({InputEventType::TimeoutTick, KnobState::kVolumeOverlayTimeoutMs});
  TEST_ASSERT_EQUAL(static_cast<int>(Screen::NowPlaying), static_cast<int>(st.screen()));
}

void test_click_mutes_in_volume_overlay_and_toggles_play_in_now_playing() {
  KnobState st;
  st.set_rooms(make_sample_rooms());

  // Click on NowPlaying toggles play/pause
  auto act = st.handle_input({InputEventType::Click, 0});
  TEST_ASSERT_EQUAL(static_cast<int>(ActionType::TogglePlayPause), static_cast<int>(act.type));
  TEST_ASSERT_FALSE(st.active_room()->is_playing);

  // Turn -> VolumeOverlay, then Click -> Mute
  st.handle_input({InputEventType::TurnDelta, 1});
  act = st.handle_input({InputEventType::Click, 0});
  TEST_ASSERT_EQUAL(static_cast<int>(ActionType::ToggleMute), static_cast<int>(act.type));
  TEST_ASSERT_TRUE(st.active_room()->is_muted);
}

void test_double_click_cycles_sub_and_surround() {
  KnobState st;
  st.set_rooms(make_sample_rooms());

  st.handle_input({InputEventType::DoubleClick, 0});
  TEST_ASSERT_EQUAL(static_cast<int>(Screen::SubSurround), static_cast<int>(st.screen()));
  TEST_ASSERT_EQUAL(static_cast<int>(EqTarget::Sub), static_cast<int>(st.eq_target()));

  auto act = st.handle_input({InputEventType::TurnDelta, 2});
  TEST_ASSERT_EQUAL(static_cast<int>(ActionType::SetSubLevel), static_cast<int>(act.type));
  TEST_ASSERT_EQUAL(5, act.value);

  // Double click switches to Surround
  st.handle_input({InputEventType::DoubleClick, 0});
  TEST_ASSERT_EQUAL(static_cast<int>(EqTarget::Surround), static_cast<int>(st.eq_target()));

  act = st.handle_input({InputEventType::TurnDelta, -20});
  TEST_ASSERT_EQUAL(static_cast<int>(ActionType::SetSurroundLevel), static_cast<int>(act.type));
  TEST_ASSERT_EQUAL(-15, act.value);  // clamped
}

void test_long_press_opens_rooms_and_selects() {
  KnobState st;
  st.set_rooms(make_sample_rooms());

  st.handle_input({InputEventType::LongPress, 0});
  TEST_ASSERT_EQUAL(static_cast<int>(Screen::Rooms), static_cast<int>(st.screen()));
  TEST_ASSERT_EQUAL(0, st.cursor_room_index());

  st.handle_input({InputEventType::TurnDelta, 1});
  TEST_ASSERT_EQUAL(1, st.cursor_room_index());

  auto act = st.handle_input({InputEventType::Click, 0});
  TEST_ASSERT_EQUAL(static_cast<int>(ActionType::SelectRoom), static_cast<int>(act.type));
  TEST_ASSERT_EQUAL(1, act.room_index);
  TEST_ASSERT_EQUAL(static_cast<int>(Screen::NowPlaying), static_cast<int>(st.screen()));
  TEST_ASSERT_EQUAL_STRING("Bedroom Sonos", st.active_room()->name.c_str());
}

void test_sonos_soap_builders_and_parsers() {
  auto vol_req = sonos::build_set_volume_body(120);
  TEST_ASSERT_TRUE(vol_req.find("<DesiredVolume>100</DesiredVolume>") != std::string::npos);

  auto eq_req = sonos::build_set_eq_body("SubGain", -20);
  TEST_ASSERT_TRUE(eq_req.find("<EQType>SubGain</EQType>") != std::string::npos);
  TEST_ASSERT_TRUE(eq_req.find("<DesiredValue>-15</DesiredValue>") != std::string::npos);

  std::string vol_resp =
      "<s:Envelope><s:Body><u:GetVolumeResponse><CurrentVolume>42</CurrentVolume>"
      "</u:GetVolumeResponse></s:Body></s:Envelope>";
  TEST_ASSERT_EQUAL(42, sonos::parse_current_volume(vol_resp));

  std::string pos_resp =
      "<TrackDuration>0:05:02</TrackDuration><RelTime>0:02:14</RelTime>"
      "<TrackMetaData>&lt;DIDL-Lite&gt;&lt;item&gt;"
      "&lt;dc:title&gt;Clair de lune &amp; Suite&lt;/dc:title&gt;"
      "&lt;dc:creator&gt;Claude Debussy&lt;/dc:creator&gt;"
      "&lt;upnp:albumArtURI&gt;/getaa?s=1&amp;u=foo&lt;/upnp:albumArtURI&gt;"
      "&lt;/item&gt;&lt;/DIDL-Lite&gt;</TrackMetaData>";
  auto meta = sonos::parse_position_info(pos_resp, "192.168.1.11");
  TEST_ASSERT_EQUAL_STRING("Clair de lune & Suite", meta.title.c_str());
  TEST_ASSERT_EQUAL_STRING("Claude Debussy", meta.artist.c_str());
  TEST_ASSERT_EQUAL_STRING("http://192.168.1.11:1400/getaa?s=1&u=foo",
                           meta.album_art_uri.c_str());
  TEST_ASSERT_EQUAL(302, meta.duration_sec);
  TEST_ASSERT_EQUAL(134, meta.rel_time_sec);
  TEST_ASSERT_EQUAL_STRING("2:14", sonos::format_mm_ss(meta.rel_time_sec).c_str());
}

void test_parse_zone_group_state_dedups_satellites() {
  std::string soap =
      "<ZoneGroupState>&lt;ZoneGroupState&gt;&lt;ZoneGroups&gt;"
      "&lt;ZoneGroup Coordinator=&quot;RINCON_ARC&quot; ID=&quot;RINCON_ARC:1&quot;&gt;"
      "&lt;ZoneGroupMember UUID=&quot;RINCON_ARC&quot; Location=&quot;http://192.168.1.11:1400/xml/device_description.xml&quot; ZoneName=&quot;Arc&quot; HTChanMapSet=&quot;RINCON_ARC:LF,RF;RINCON_SUB:SW,SW;RINCON_SUR:LR,RR&quot;&gt;"
      "&lt;Satellite UUID=&quot;RINCON_SUB&quot; ZoneName=&quot;Arc&quot;/&gt;"
      "&lt;/ZoneGroupMember&gt;"
      "&lt;ZoneGroupMember UUID=&quot;RINCON_SUB&quot; Location=&quot;http://192.168.1.14:1400/xml/device_description.xml&quot; ZoneName=&quot;Arc&quot; Invisible=&quot;1&quot;/&gt;"
      "&lt;ZoneGroupMember UUID=&quot;RINCON_BED&quot; Location=&quot;http://192.168.1.12:1400/xml/device_description.xml&quot; ZoneName=&quot;Bedroom Sonos&quot;/&gt;"
      "&lt;/ZoneGroup&gt;"
      "&lt;ZoneGroup Coordinator=&quot;RINCON_BAL&quot; ID=&quot;RINCON_BAL:1&quot;&gt;"
      "&lt;ZoneGroupMember UUID=&quot;RINCON_BAL&quot; Location=&quot;http://192.168.1.13:1400/xml/device_description.xml&quot; ZoneName=&quot;Balcony Sonos&quot;/&gt;"
      "&lt;/ZoneGroup&gt;"
      "&lt;/ZoneGroups&gt;&lt;/ZoneGroupState&gt;</ZoneGroupState>";

  auto rooms = sonos::parse_zone_group_state(soap);
  TEST_ASSERT_EQUAL(3, static_cast<int>(rooms.size()));
  TEST_ASSERT_EQUAL_STRING("Arc", rooms[0].name.c_str());
  TEST_ASSERT_EQUAL_STRING("192.168.1.11", rooms[0].ip.c_str());
  TEST_ASSERT_TRUE(rooms[0].has_sub);
  TEST_ASSERT_TRUE(rooms[0].has_surround);
  TEST_ASSERT_EQUAL_STRING("", rooms[0].grouped_with.c_str());

  TEST_ASSERT_EQUAL_STRING("Bedroom Sonos", rooms[1].name.c_str());
  TEST_ASSERT_EQUAL_STRING("192.168.1.11", rooms[1].coordinator_ip.c_str());
  TEST_ASSERT_EQUAL_STRING("Arc", rooms[1].grouped_with.c_str());

  TEST_ASSERT_EQUAL_STRING("Balcony Sonos", rooms[2].name.c_str());
  TEST_ASSERT_EQUAL_STRING("192.168.1.13", rooms[2].coordinator_ip.c_str());
}

void test_parse_jpeg_dimensions() {
  // Minimal valid JPEG header with SOF0 400x400
  const uint8_t jpg[] = {
      0xFF, 0xD8,
      0xFF, 0xC0, 0x00, 0x0B, 0x08,
      0x01, 0x90,  // height = 400
      0x01, 0x90,  // width  = 400
      0x03, 0x01, 0x11, 0x00,
      0xFF, 0xD9,
  };
  int w = 0, h = 0;
  TEST_ASSERT_TRUE(sonos::parse_jpeg_dimensions(jpg, sizeof(jpg), &w, &h));
  TEST_ASSERT_EQUAL(400, w);
  TEST_ASSERT_EQUAL(400, h);
}

void test_parse_favorites_filters_unplayable() {
  std::string soap =
      "<Result>&lt;DIDL-Lite&gt;"
      "&lt;item id=&quot;FV:2/1&quot;&gt;&lt;dc:title&gt;90s 100 Hits&lt;/dc:title&gt;"
      "&lt;res&gt;x-rincon-cpcontainer:1004206calbum%3A943232434?sid=204&amp;amp;sn=2&lt;/res&gt;"
      "&lt;r:resMD&gt;&amp;lt;DIDL-Lite&amp;gt;meta&amp;lt;/DIDL-Lite&amp;gt;&lt;/r:resMD&gt;&lt;/item&gt;"
      "&lt;item id=&quot;FV:2/2&quot;&gt;&lt;dc:title&gt;Discover Sonos Radio&lt;/dc:title&gt;&lt;/item&gt;"
      "&lt;item id=&quot;FV:2/3&quot;&gt;&lt;dc:title&gt;Feel Good&lt;/dc:title&gt;"
      "&lt;res&gt;x-sonosapi-radio:radio%3Ara.q-MLzEBw?sid=204&lt;/res&gt;&lt;/item&gt;"
      "&lt;/DIDL-Lite&gt;</Result>";
  auto favs = sonos::parse_favorites(soap);
  TEST_ASSERT_EQUAL(2, static_cast<int>(favs.size()));
  TEST_ASSERT_EQUAL_STRING("90s 100 Hits", favs[0].title.c_str());
  TEST_ASSERT_TRUE(favs[0].is_container);
  TEST_ASSERT_EQUAL_STRING("<DIDL-Lite>meta</DIDL-Lite>", favs[0].res_md.c_str());
  TEST_ASSERT_EQUAL_STRING("Feel Good", favs[1].title.c_str());
  TEST_ASSERT_FALSE(favs[1].is_container);
}

void test_group_and_seek_builders() {
  auto standalone = sonos::build_become_standalone_body();
  TEST_ASSERT_TRUE(standalone.find("BecomeCoordinatorOfStandaloneGroup") != std::string::npos);

  auto seek = sonos::build_seek_track_body(1);
  TEST_ASSERT_TRUE(seek.find("<Unit>TRACK_NR</Unit><Target>1</Target>") != std::string::npos);
}

struct TestJob {
  std::string key;
  int value;
};

void test_job_queue_keeps_only_latest_per_key() {
  knob::JobQueue<TestJob> q;
  q.push({"refresh", 0});
  TEST_ASSERT_FALSE(q.has_other_than("refresh"));
  q.push({"vol", 10});
  q.push({"", 1});
  q.push({"", 2});
  q.push({"vol", 14});
  q.push({"refresh", 9});
  TEST_ASSERT_TRUE(q.has_other_than("refresh"));
  TEST_ASSERT_EQUAL_INT(4, static_cast<int>(q.size()));
  const int expected[] = {1, 2, 14, 9};
  TestJob j;
  for (int want : expected) {
    TEST_ASSERT_TRUE(q.pop(&j));
    TEST_ASSERT_EQUAL_INT(want, j.value);
  }
  TEST_ASSERT_FALSE(q.pop(&j));
}

void test_tv_mode_and_switches() {
  knob::KnobState s;
  knob::RoomInfo r;
  r.ip = "1.1.1.1";
  r.has_sub = true;
  r.is_tv = true;
  s.set_rooms({r});

  auto a = s.toggle(knob::ActionType::ToggleSub);
  TEST_ASSERT_EQUAL(knob::ActionType::ToggleSub, a.type);
  TEST_ASSERT_EQUAL_INT(0, a.value);
  TEST_ASSERT_FALSE(s.active_room()->sub_on);
  // No surrounds in this room: nothing to switch
  TEST_ASSERT_EQUAL(knob::ActionType::None, s.toggle(knob::ActionType::ToggleSurround).type);

  a = s.handle_input({knob::InputEventType::Click, 0});
  TEST_ASSERT_EQUAL(knob::ActionType::ToggleMute, a.type);

  auto tv = knob::sonos::parse_position_info(
      "<TrackURI>x-sonos-htastream:RINCON_1:spdif</TrackURI>", "1.1.1.1");
  TEST_ASSERT_TRUE(tv.is_tv);
  auto music = knob::sonos::parse_position_info(
      "<TrackURI>x-sonos-http:song.mp4</TrackURI>", "1.1.1.1");
  TEST_ASSERT_FALSE(music.is_tv);
}

void test_volume_slide_clamps_and_unmutes() {
  knob::KnobState s;
  knob::RoomInfo r;
  r.volume = 20;
  r.is_muted = true;
  s.set_rooms({r});
  TEST_ASSERT_EQUAL(knob::ActionType::None, s.set_volume(20).type);
  TEST_ASSERT_EQUAL_INT(100, s.set_volume(140).value);
  TEST_ASSERT_FALSE(s.active_room()->is_muted);
  TEST_ASSERT_EQUAL_INT(0, s.set_volume(-5).value);
  TEST_ASSERT_EQUAL(knob::Screen::NowPlaying, s.screen());
}

void test_box_state_and_knob_click() {
  using namespace knob::ha;
  const std::string plex =
      R"({"state":"playing","attributes":{"app_name":"Plex","media_title":"A \"Movie\"",)"
      R"("media_duration":5840,"media_position":11,"source_list":["x","y"],)"
      R"("media_position_updated_at":"2026-12-30T18:25:12.604111+00:00","entity_picture":"/api/p?t=x"}})";
  const int64_t updated = parse_iso8601("2026-12-30T18:25:12.6+00:00");
  auto st = parse_box_state(plex, updated + 60);
  TEST_ASSERT_TRUE(st.active());
  TEST_ASSERT_EQUAL_STRING("A \"Movie\"", st.title.c_str());
  TEST_ASSERT_EQUAL_INT(5840, st.duration_sec);
  TEST_ASSERT_EQUAL_INT(71, st.position_sec);
  TEST_ASSERT_EQUAL_INT(11, parse_box_state(plex, 0).position_sec);
  // Netflix: app only, and nulls instead of numbers
  TEST_ASSERT_TRUE(parse_box_state(
      R"({"state":"playing","attributes":{"app_name":"Netflix","media_duration":null}})", 0).active());
  TEST_ASSERT_FALSE(parse_box_state(R"({"state":"off","attributes":{}})", 0).active());
  TEST_ASSERT_FALSE(parse_box_state("404: Not Found", 0).valid);
  TEST_ASSERT_FALSE(parse_box_state("[]", 0).valid);

  knob::KnobState s;
  knob::RoomInfo r;
  r.is_tv = true;
  r.box_active = true;
  s.set_rooms({r});
  auto a = s.handle_input({knob::InputEventType::Click, 0});
  TEST_ASSERT_EQUAL(knob::ActionType::BoxCommand, a.type);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(knob::ha::BoxKey::PlayPause), a.value);

  s.set_screen(knob::Screen::BoxRemote);
  a = s.handle_input({knob::InputEventType::Click, 0});
  TEST_ASSERT_EQUAL_INT(static_cast<int>(knob::ha::BoxKey::Select), a.value);
  // Volume dial returns to the remote it was opened from
  s.handle_input({knob::InputEventType::TurnDelta, 1});
  s.handle_input({knob::InputEventType::TurnDelta, 1});
  s.handle_input({knob::InputEventType::TimeoutTick, 3000});
  TEST_ASSERT_EQUAL(knob::Screen::BoxRemote, s.screen());
}

void test_wake_opens_on_what_is_playing() {
  auto room = [](const char* ip, bool playing, bool tv) {
    knob::RoomInfo r;
    r.ip = ip;
    r.coordinator_ip = ip;
    r.is_playing = playing;
    r.is_tv = tv;
    return r;
  };
  knob::KnobState s;
  s.set_rooms({room("a", false, false), room("b", false, false), room("c", false, false)});
  // Music beats TV
  TEST_ASSERT_TRUE(s.show_playing({room("b", true, true), room("c", true, false)}));
  TEST_ASSERT_EQUAL_STRING("c", s.active_room()->ip.c_str());
  // A current room that is playing is kept
  TEST_ASSERT_FALSE(s.show_playing({room("b", true, false), room("c", true, false)}));
  TEST_ASSERT_EQUAL_STRING("c", s.active_room()->ip.c_str());
  // Only the TV is on
  TEST_ASSERT_TRUE(s.show_playing({room("b", true, true), room("c", false, false)}));
  TEST_ASSERT_EQUAL_STRING("b", s.active_room()->ip.c_str());
  // Nothing playing: stay put
  TEST_ASSERT_FALSE(s.show_playing({room("b", false, false)}));
  TEST_ASSERT_EQUAL_STRING("b", s.active_room()->ip.c_str());
}

void test_plex_poster_is_requested_small() {
  const std::string picture =
      "/api/media_player_proxy/media_player.x?token=a&cache=https://192-168-1-9.abc123."
      "plex.direct:32400/library/metadata/2040/thumb/17?X-Plex-Token=TOK";
  TEST_ASSERT_EQUAL_STRING(
      "http://192.168.1.9:32400/photo/:/transcode?width=336&height=336"
      "&url=/library/metadata/2040/thumb/17&X-Plex-Token=TOK",
      knob::ha::plex_thumb_url(picture, 336).c_str());
  TEST_ASSERT_EQUAL_STRING(
      "", knob::ha::plex_thumb_url("/api/media_player_proxy/x?token=a&cache=b", 336).c_str());
}

void test_box_commands_dates_and_ids() {
  using namespace knob::ha;
  TEST_ASSERT_EQUAL_STRING("menu", box_command(BoxType::AppleTv, BoxKey::Back));
  TEST_ASSERT_EQUAL_STRING("DPAD_CENTER", box_command(BoxType::AndroidTv, BoxKey::Select));
  TEST_ASSERT_NULL(box_command(BoxType::Roku, BoxKey::SkipBack));
  TEST_ASSERT_NULL(box_command(BoxType::None, BoxKey::Up));

  TEST_ASSERT_TRUE(1798655112 == parse_http_date("Wed, 30 Dec 2026 18:25:12 GMT"));
  TEST_ASSERT_TRUE(1798655112 == parse_iso8601("2026-12-30T20:25:12+02:00"));
  TEST_ASSERT_TRUE(0 == parse_http_date("nonsense"));
  TEST_ASSERT_TRUE(0 == parse_iso8601(""));

  TEST_ASSERT_TRUE(valid_entity_id("media_player.living_room", "media_player"));
  TEST_ASSERT_FALSE(valid_entity_id("remote.x", "media_player"));
  TEST_ASSERT_FALSE(valid_entity_id("remote.x\",\"a\":\"b", "remote"));
  TEST_ASSERT_FALSE(valid_entity_id("remote.", "remote"));
}

void test_untrusted_input_is_bounded() {
  using namespace knob::sonos;
  TEST_ASSERT_TRUE(is_ipv4("192.168.1.10"));
  for (const char* bad : {"", "evil.example", "1.2.3", "1.2.3.4.5", "1.2.3.999", "1.2.3.4:80"}) {
    TEST_ASSERT_FALSE(is_ipv4(bad));
  }
  TEST_ASSERT_TRUE(is_fetchable_url("https://a.b/c?d=e"));
  TEST_ASSERT_FALSE(is_fetchable_url("http://a/\r\nX: y"));
  TEST_ASSERT_FALSE(is_fetchable_url("file:///etc/passwd"));
  TEST_ASSERT_EQUAL_STRING("a", truncate_utf8("a\xD7\x90", 2).c_str());
  TEST_ASSERT_EQUAL_INT(0, parse_hms_to_seconds("2147483647:59:59"));
  TEST_ASSERT_EQUAL_INT(100, parse_current_volume("<CurrentVolume>2147483647</CurrentVolume>"));

  std::string xml = "<ZoneGroupState>";
  for (int i = 0; i < 100; ++i) {
    const std::string n = std::to_string(i);
    xml += "<ZoneGroup Coordinator=\"R" + n + "\"><ZoneGroupMember UUID=\"R" + n +
           "\" Location=\"http://10.0.0." + n + ":1400/x\" ZoneName=\"Z" + n +
           "\"/></ZoneGroup>";
  }
  TEST_ASSERT_EQUAL_INT(32, static_cast<int>(parse_zone_group_state(xml).size()));

  // Plex tokens never leave the home network in the clear
  TEST_ASSERT_EQUAL_STRING("", knob::ha::plex_thumb_url(
      "/p?cache=https://203-0-113-9.abc.plex.direct:32400/library/x?X-Plex-Token=T", 336).c_str());

  TEST_ASSERT_TRUE(knob::ha::local_ha_url("http://192.168.1.10:8123"));
  TEST_ASSERT_TRUE(knob::ha::local_ha_url("http://homeassistant.local:8123"));
  TEST_ASSERT_FALSE(knob::ha::local_ha_url("http://example.com:8123"));
  TEST_ASSERT_FALSE(knob::ha::local_ha_url("http://8.8.8.8:8123"));
  TEST_ASSERT_FALSE(knob::ha::local_ha_url("https://192.168.1.10:8123"));
  TEST_ASSERT_FALSE(knob::ha::local_ha_url("http://192.168.1.10:8123/api"));
  TEST_ASSERT_FALSE(knob::ha::local_ha_url("http://user@192.168.1.10:8123"));
}

void test_click_on_muted_room_unmutes_first() {
  knob::RoomInfo r;
  r.is_playing = true;
  r.is_muted = true;
  for (int kind = 0; kind < 3; ++kind) {  // music, TV, TV box
    r.is_tv = kind > 0;
    r.box_active = kind == 2;
    knob::KnobState s;
    s.set_rooms({r});
    auto a = s.handle_input({knob::InputEventType::Click, 0});
    TEST_ASSERT_EQUAL(knob::ActionType::ToggleMute, a.type);
    TEST_ASSERT_EQUAL_INT(0, a.value);
    TEST_ASSERT_FALSE(s.active_room()->is_muted);
    TEST_ASSERT_TRUE(s.active_room()->is_playing);
  }
  // The next click pauses, and the on-screen play button ignores mute
  knob::KnobState s;
  r.is_tv = r.box_active = false;
  s.set_rooms({r});
  s.handle_input({knob::InputEventType::Click, 0});
  TEST_ASSERT_EQUAL(knob::ActionType::TogglePlayPause,
                    s.handle_input({knob::InputEventType::Click, 0}).type);
  s.set_rooms({r});
  TEST_ASSERT_EQUAL_INT(0, s.toggle(knob::ActionType::TogglePlayPause).value);
  TEST_ASSERT_TRUE(s.active_room()->is_muted);
}

void test_charge_eta(void) {
  TEST_ASSERT_EQUAL_INT(-1, knob::charge_minutes_left(-1, 600));
  TEST_ASSERT_EQUAL_INT(-1, knob::charge_minutes_left(40, 0));
  TEST_ASSERT_EQUAL_INT(0, knob::charge_minutes_left(100, 600));
  TEST_ASSERT_EQUAL_INT(204, knob::charge_minutes_left(32, 600));
  TEST_ASSERT_EQUAL_INT(122, knob::charge_minutes_left(32, 1000));
  TEST_ASSERT_EQUAL_INT(408, knob::charge_minutes_left(32, 300));
  TEST_ASSERT_EQUAL_INT(45, knob::charge_minutes_left(90, 600));  // slower finish above 85%
  TEST_ASSERT_EQUAL_STRING("full", knob::format_charge_eta(0).c_str());
  TEST_ASSERT_EQUAL_STRING("45 min", knob::format_charge_eta(45).c_str());
  TEST_ASSERT_EQUAL_STRING("2 h", knob::format_charge_eta(120).c_str());
  TEST_ASSERT_EQUAL_STRING("3 h 24 min", knob::format_charge_eta(204).c_str());
  TEST_ASSERT_EQUAL_STRING("", knob::format_charge_eta(-1).c_str());
}

void test_settings_screen_click_and_turn(void) {
  knob::KnobState state;
  knob::RoomInfo room;
  room.ip = "1";
  room.volume = 20;
  room.is_playing = true;
  state.set_rooms({room});

  state.set_screen(knob::Screen::Settings);
  auto act = state.handle_input({knob::InputEventType::Click, 0});
  TEST_ASSERT_TRUE(act.type == knob::ActionType::None);  // must not pause
  TEST_ASSERT_TRUE(state.screen() == knob::Screen::NowPlaying);

  state.set_screen(knob::Screen::Settings);
  act = state.handle_input({knob::InputEventType::TurnDelta, 1});
  TEST_ASSERT_TRUE(act.type == knob::ActionType::SetVolume);
  TEST_ASSERT_TRUE(state.screen() == knob::Screen::VolumeOverlay);
}

void test_audio_formats() {
  auto tv = [](const char* code) {
    return knob::sonos::parse_tv_format(std::string("<HTAudioIn>") + code + "</HTAudioIn>");
  };
  TEST_ASSERT_EQUAL_STRING("Dolby Atmos", tv("59").c_str());
  TEST_ASSERT_EQUAL_STRING("Dolby Atmos", tv("63").c_str());
  TEST_ASSERT_EQUAL_STRING("PCM 2.0", tv("33554434").c_str());
  TEST_ASSERT_EQUAL_STRING("Dolby 5.1", tv("84934713").c_str());
  TEST_ASSERT_EQUAL_STRING("Dolby Digital+ 5.1", tv("84934714").c_str());
  TEST_ASSERT_EQUAL_STRING("DTS 5.1", tv("84934721").c_str());
  TEST_ASSERT_EQUAL_STRING("PCM 7.1", tv("118489090").c_str());
  for (const char* silent : {"0", "21", "22", "33554454", "junk", ""}) {
    TEST_ASSERT_EQUAL_STRING("", tv(silent).c_str());
  }

  auto music = [](const std::string& quality) {
    return knob::sonos::parse_music_format(
        R"({"currentItem":{"track":{"name":"x","quality":)" + quality + "}}}");
  };
  TEST_ASSERT_EQUAL_STRING(
      "Lossless 24/44.1",
      music(R"({"bitDepth":24,"sampleRate":44100,"lossless":true,"immersive":false})").c_str());
  TEST_ASSERT_EQUAL_STRING(
      "Lossless 24/192", music(R"({"bitDepth":24,"sampleRate":192000,"lossless":true})").c_str());
  TEST_ASSERT_EQUAL_STRING("Dolby Atmos", music(R"({"immersive":true})").c_str());
  TEST_ASSERT_EQUAL_STRING("Lossless", music(R"({"lossless":true})").c_str());
  TEST_ASSERT_EQUAL_STRING("", music(R"({"_objectType":"trackQuality"})").c_str());
  TEST_ASSERT_EQUAL_STRING("", knob::sonos::parse_music_format("[]").c_str());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_turn_opens_volume_overlay_and_clamps);
  RUN_TEST(test_click_mutes_in_volume_overlay_and_toggles_play_in_now_playing);
  RUN_TEST(test_double_click_cycles_sub_and_surround);
  RUN_TEST(test_long_press_opens_rooms_and_selects);
  RUN_TEST(test_sonos_soap_builders_and_parsers);
  RUN_TEST(test_parse_zone_group_state_dedups_satellites);
  RUN_TEST(test_parse_jpeg_dimensions);
  RUN_TEST(test_parse_favorites_filters_unplayable);
  RUN_TEST(test_group_and_seek_builders);
  RUN_TEST(test_job_queue_keeps_only_latest_per_key);
  RUN_TEST(test_tv_mode_and_switches);
  RUN_TEST(test_volume_slide_clamps_and_unmutes);
  RUN_TEST(test_box_state_and_knob_click);
  RUN_TEST(test_box_commands_dates_and_ids);
  RUN_TEST(test_wake_opens_on_what_is_playing);
  RUN_TEST(test_plex_poster_is_requested_small);
  RUN_TEST(test_untrusted_input_is_bounded);
  RUN_TEST(test_click_on_muted_room_unmutes_first);
  RUN_TEST(test_audio_formats);
  RUN_TEST(test_charge_eta);
  RUN_TEST(test_settings_screen_click_and_turn);
  return UNITY_END();
}
