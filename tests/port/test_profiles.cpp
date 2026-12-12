// The profile grid on the keyboard. The core draws a grid of Hermes profiles on boards with
// scroll buttons and no touchscreen (SDK #350): UP and DOWN move a highlight, TALK picks it,
// CANCEL closes it. Here those are the app's keys: F12 or the settings' "Hermes profile" row
// opens it, the arrow keys (and F/Z/X/C, since nothing can be typed there) move, Enter or
// Space pick, ESC or F12 close. With colour faces the device asks Hermes for the profiles'
// pictures (caps.faces.thumbs) and draws them in their cells.
#include <linux/input-event-codes.h>

#include <cstdlib>
#include <string>
#include <vector>

#include "check.hpp"
#include "harness.hpp"
#include "hg/i18n.hpp"
#include "hg/protocol.hpp"
#include "png.hpp"

namespace {

using hg::i18n::Msg;

const char* kProfiles =
    R"(,"profile":"default","profiles":[{"id":"default","name":"Hermes"},{"id":"ops","name":"Ops"},)"
    R"({"id":"home","name":"Home"}])";

int sel(czt::Rig& r) { return r.app->model().item_sel; }

std::string selected(czt::Rig& r) {
  const auto* m = r.sys.last("profile.select");
  return m ? (*m)["profile"].as_string() : std::string();
}

// Moves the core's settings list down to the row whose title is `title`.
bool settings_to(czt::Rig& r, Msg title) {
  for (int i = 0; i < 60; ++i) {
    if (r.app->model().detail == hg::i18n::english(title)) return true;
    r.tap(KEY_DOWN);
  }
  return false;
}

int thumb_px(czt::Rig& r) {
  const auto* hello = r.sys.last("hello");
  return hello ? static_cast<int>((*hello)["caps"]["faces"]["thumbs"].as_int(0)) : 0;
}

// A thumbnail for `profile` in one colour, as the plugin sends one (docs/protocol.md,
// "Profile thumbnails"): face.thumb.start, its pixels on the face channel, face.thumb.end.
void send_thumb(czt::Rig& r, const std::string& profile, uint16_t pixel) {
  const int px = thumb_px(r);
  r.server(R"({"type":"face.thumb.start","stream":9,"profile":")" + profile + R"(","hash":"h-)" + profile +
           R"(","width":)" + std::to_string(px) + R"(,"height":)" + std::to_string(px) + R"(,"format":"rgb565"})");
  const size_t total = static_cast<size_t>(px) * px * 2;
  uint16_t seq = 0;
  for (size_t off = 0; off < total; off += 1024, ++seq) {
    const size_t n = std::min<size_t>(1024, total - off);
    std::vector<uint8_t> frame(hg::proto::kBinaryHeader + n);
    hg::proto::write_binary_header(frame.data(), hg::proto::Channel::Face, 9, seq);
    for (size_t i = 0; i < n; i += 2) {
      frame[hg::proto::kBinaryHeader + i] = static_cast<uint8_t>(pixel & 0xFF);
      frame[hg::proto::kBinaryHeader + i + 1] = static_cast<uint8_t>(pixel >> 8);
    }
    r.app->on_transport_binary(frame.data(), frame.size());
  }
  r.server(R"({"type":"face.thumb.end","stream":9})");
}

size_t count_px(czt::Rig& r, uint16_t colour) {
  size_t n = 0;
  for (uint16_t p : r.panel.snapshot()) n += p == colour;
  return n;
}

// Compares the panel's picture with tests/golden/<name>.png; CZ_UPDATE_GOLDEN=1 rewrites it.
bool golden(czt::Rig& r, const std::string& name) {
  const std::string path = std::string(CZ_GOLDEN_DIR) + "/" + name + ".png";
  const auto px = r.panel.snapshot();
  if (std::getenv("CZ_UPDATE_GOLDEN")) return cz::write_png_rgb565(path, px.data(), 320, 170, false);
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  if (!cz::read_png_rgb(path, rgb, w, h) || w != 320 || h != 170) return false;
  for (size_t i = 0; i < px.size(); ++i) {
    const uint16_t c = static_cast<uint16_t>(((rgb[i * 3] >> 3) << 11) | ((rgb[i * 3 + 1] >> 2) << 5) | (rgb[i * 3 + 2] >> 3));
    if (c != px[i]) {
      const std::string actual = std::string(CZ_TEST_DIR) + "/" + name + ".actual.png";
      cz::write_png_rgb565(actual, px.data(), 320, 170, false);
      std::printf("  golden %s differs at pixel %zu; actual in %s\n", name.c_str(), i, actual.c_str());
      return false;
    }
  }
  return true;
}

}  // namespace

TEST("profiles: F12 opens the grid at the current profile; the arrows move, Enter asks for the highlighted one") {
  czt::Rig r;
  r.online(kProfiles);
  r.tap(KEY_F12);
  CHECK(r.app->profile_picker_open());
  CHECK(r.app->screen() == hg::Screen::Profiles);
  CHECK_EQ(sel(r), 0);  // the profile in use
  CHECK_EQ(r.app->model().hint, std::string(cz::device_profile().talk_label) + ": choose | ESC: back");
  r.tap(KEY_DOWN);
  CHECK_EQ(sel(r), 1);
  r.tap(KEY_RIGHT);  // Fn+C
  CHECK_EQ(sel(r), 2);
  r.tap(KEY_RIGHT);  // past the last profile: the Settings cell
  CHECK_EQ(sel(r), 3);
  r.tap(KEY_DOWN);  // and round to the first
  CHECK_EQ(sel(r), 0);
  r.tap(KEY_UP);
  CHECK_EQ(sel(r), 3);
  r.tap(KEY_LEFT);  // Fn+Z
  CHECK_EQ(sel(r), 2);
  r.tap(KEY_UP);
  CHECK_EQ(sel(r), 1);
  r.tap(KEY_ENTER);
  CHECK_EQ(selected(r), std::string("ops"));
  CHECK(!r.app->profile_picker_open());
  CHECK(!r.overlay.composing());  // Enter picked; it opened no message
}

TEST("profiles: nothing can be typed on the grid, so F/Z/X/C move and other letters do nothing") {
  czt::Rig r;
  r.online(kProfiles);
  r.tap(KEY_F12);
  CHECK(!r.keys->can_type());
  r.tap(KEY_X);
  CHECK_EQ(sel(r), 1);
  r.tap(KEY_C);
  CHECK_EQ(sel(r), 2);
  r.tap(KEY_Z);
  CHECK_EQ(sel(r), 1);
  r.tap(KEY_F);
  CHECK_EQ(sel(r), 0);
  r.tap(KEY_A);
  r.tap(KEY_5);
  CHECK(!r.overlay.composing());
  CHECK(r.app->profile_picker_open());
  CHECK_EQ(sel(r), 0);
  CHECK(r.sys.last("profile.select") == nullptr);
}

TEST("profiles: Space picks on the grid and records nothing, also without a microphone") {
  czt::Rig r;
  r.mic_present = false;  // Space would only say "No microphone" where it records
  r.online(kProfiles);
  const size_t audio = r.sys.count("audio.start");
  r.tap(KEY_F12);
  r.tap(KEY_DOWN);
  r.key(KEY_SPACE, 1);
  r.advance(600);  // held: no recording starts on the grid
  CHECK(r.app->screen() != hg::Screen::Listening);
  CHECK(!r.mic.on);
  r.key(KEY_SPACE, 0);
  r.advance(50);
  CHECK_EQ(selected(r), std::string("ops"));
  CHECK_EQ(r.sys.count("audio.start"), audio);
  CHECK(r.toasts.empty());
  r.server(R"({"type":"profile","profile":"ops"})");  // Hermes switched
  r.advance(50);
  // Open again: the highlight is on the profile in use, and picking it asks for nothing.
  r.tap(KEY_F12);
  CHECK_EQ(sel(r), 1);
  const size_t selects = r.sys.count("profile.select");
  r.tap(KEY_SPACE);
  CHECK(!r.app->profile_picker_open());
  CHECK_EQ(r.sys.count("profile.select"), selects);
  // Elsewhere Space still says there is no microphone.
  r.advance(3000);
  r.tap(KEY_SPACE);
  CHECK(!r.toasts.empty());
}

TEST("profiles: ESC, Backspace and F12 close the grid and ask for nothing") {
  for (uint16_t close : {uint16_t(KEY_ESC), uint16_t(KEY_BACKSPACE), uint16_t(KEY_F12)}) {
    czt::Rig r;
    r.online(kProfiles);
    r.tap(KEY_F12);
    r.tap(KEY_DOWN);
    CHECK(r.app->profile_picker_open());
    r.tap(close);
    CHECK(!r.app->profile_picker_open());
    CHECK(r.app->screen() == hg::Screen::Ready);
    CHECK(r.sys.last("profile.select") == nullptr);
  }
}

TEST("profiles: the settings' Hermes profile row opens the same grid; its Settings cell goes back to them") {
  czt::Rig r;
  r.online(kProfiles);
  r.tap(KEY_F2);
  CHECK(settings_to(r, Msg::ProfileSetting));
  r.tap(KEY_ENTER);
  CHECK(r.app->profile_picker_open());
  CHECK(!r.app->settings_open());
  CHECK_EQ(sel(r), 0);
  r.tap(KEY_UP);  // from the first profile back round to the Settings cell
  CHECK_EQ(sel(r), 3);
  r.tap(KEY_SPACE);
  CHECK(r.app->settings_open());
  CHECK(!r.app->profile_picker_open());
  r.tap(KEY_ESC);
  CHECK(!r.app->settings_open());
}

TEST("profiles: F12 with nothing to switch to opens nothing") {
  czt::Rig r;
  r.online(R"(,"profile":"default","profiles":[{"id":"default","name":"Hermes"}])");
  r.tap(KEY_F12);
  CHECK(!r.app->profile_picker_open());
  CHECK(r.app->screen() == hg::Screen::Ready);
}

TEST("profiles: the hello asks for thumbnails, and one Hermes sends is drawn in its cell") {
  czt::Rig r;
  r.online(kProfiles);
  const int px = thumb_px(r);
  std::printf("  thumbnails at %d px: %zu bytes for %d profiles\n", px,
              static_cast<size_t>(hg::App::kMaxProfiles) * px * px * 2, static_cast<int>(hg::App::kMaxProfiles));
  CHECK(px >= hg::App::kMinThumbPx && px <= hg::App::kMaxThumbPx);
  CHECK_EQ(px, r.app->thumb_px());
  constexpr uint16_t kRose = 0xF8B2;
  r.tap(KEY_F12);
  r.advance(50);
  CHECK_EQ(count_px(r, kRose), size_t(0));
  send_thumb(r, "ops", kRose);
  r.advance(50);
  CHECK(count_px(r, kRose) > 0);
  CHECK(r.app->model().thumbs.size() == 3 && r.app->model().thumbs[1] != nullptr && r.app->model().thumbs[2] == nullptr);
  r.tap(KEY_DOWN);
  r.advance(50);
  CHECK(golden(r, "profile-grid"));
}
